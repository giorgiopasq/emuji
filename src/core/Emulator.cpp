// SPDX-License-Identifier: GPL-3.0-or-later
#include "Emulator.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QDateTime>
#include <QUrl>
#include <QLoggingCategory>
#include <QSocketNotifier>
#include <QTimer>

#include <algorithm>
#include <csignal>
#include <cstring>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "Ipc.h"
#include "ResumeManifest.h"
#include "SystemCatalog.h"

extern char **environ;

Q_LOGGING_CATEGORY(lcEmu, "emuji.emulator", QtInfoMsg)

namespace emuji {

Emulator::Emulator(QObject *parent)
    : QObject(parent)
    , m_input(std::make_unique<InputManager>())
{
}

Emulator::~Emulator()
{
    stopAndWait();
}

void Emulator::setError(const QString &e)
{
    m_error = e;
    Q_EMIT errorChanged();
}

void Emulator::send(const ipc::Packet &p)
{
    std::lock_guard lock(m_ioMutex);
    if (m_sock < 0)
        return;
    // Ticks are disposable: never wait for them. Commands (pause, save,
    // stop...) must arrive: they wait for room, at most SO_SNDTIMEO.
    const bool disposable = p.type == ipc::Msg::Tick;
    const ssize_t n = ::send(m_sock, &p, sizeof p, MSG_NOSIGNAL | (disposable ? MSG_DONTWAIT : 0));
    if (n < 0 && !disposable)
        qCWarning(lcEmu) << "Comando non consegnato al core host:" << int(p.type) << strerror(errno);
}

QVariantMap Emulator::resumeInfo(const QString &romPath, const QString &requestedGameId) const
{
    QVariantMap info{{QStringLiteral("status"), QStringLiteral("none")}};
    const QFileInfo fi(romPath);
    const SystemDef *system = fi.exists() ? SystemCatalog::instance().forFile(romPath) : nullptr;
    if (!system)
        return info;
    const QString gameId = requestedGameId.isEmpty() ? fi.completeBaseName() : requestedGameId;
    const QString dir = Paths::statePath(system->id, gameId);
    switch (resume::check(dir, fi.absoluteFilePath())) {
    case resume::Status::None: break;
    case resume::Status::Valid: info[QStringLiteral("status")] = QStringLiteral("valid"); break;
    case resume::Status::Changed: info[QStringLiteral("status")] = QStringLiteral("changed"); break;
    }
    const QFileInfo png(QDir(dir).filePath(QStringLiteral("auto.png")));
    if (png.exists()) {
        QUrl url = QUrl::fromLocalFile(png.absoluteFilePath());
        url.setQuery(QStringLiteral("t=%1").arg(png.lastModified().toMSecsSinceEpoch())); // not the cached one
        info[QStringLiteral("image")] = url;
    }
    return info;
}

bool Emulator::start(const QString &romPath, bool resume, const QString &requestedGameId)
{
    if (m_pid > 0)
        stopAndWait();

    const QFileInfo fi(romPath);
    if (!fi.exists()) {
        setError(tr("File not found: %1").arg(romPath));
        return false;
    }
    const SystemDef *system = SystemCatalog::instance().forFile(romPath);
    if (!system) {
        setError(tr("No system uses .%1 files").arg(fi.suffix()));
        return false;
    }
    if (const QString bios = SystemCatalog::biosProblem(*system); !bios.isEmpty()) {
        setError(bios);
        return false;
    }
    QString stem;
    const QString corePath = SystemCatalog::findCore(*system, &stem);
    if (corePath.isEmpty()) {
        setError(tr("No emulator installed for %1 (looked for: %2)")
                     .arg(system->name, system->cores.join(QStringLiteral(", "))));
        return false;
    }

    // --- shared memory + socket ----------------------------------------
    int sv[2];
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) != 0) {
        setError(QStringLiteral("socketpair: %1").arg(QString::fromLocal8Bit(strerror(errno))));
        return false;
    }
    m_framesFd = ::memfd_create("emuji-frames", MFD_CLOEXEC);
    if (m_framesFd < 0 || ::ftruncate(m_framesFd, off_t(ipc::kFramesBytes)) != 0) {
        setError(QStringLiteral("memfd: %1").arg(QString::fromLocal8Bit(strerror(errno))));
        ::close(sv[0]);
        ::close(sv[1]);
        cleanup();
        return false;
    }
    void *frames = ::mmap(nullptr, ipc::kFramesBytes, PROT_READ | PROT_WRITE, MAP_SHARED, m_framesFd, 0);
    if (frames == MAP_FAILED) {
        setError(QStringLiteral("mmap: %1").arg(QString::fromLocal8Bit(strerror(errno))));
        ::close(sv[0]);
        ::close(sv[1]);
        cleanup();
        return false;
    }
    m_frames = frames;
    auto *header = static_cast<ipc::FramesHeader *>(m_frames);
    header->middle.store(1); // producer starts with 0, consumer with 2
    m_front = 2;
    m_frame = QImage();

    // --- start the core host -------------------------------------------
    const QString gameId = requestedGameId.isEmpty() ? fi.completeBaseName() : requestedGameId;
    // The core host is this same program; tests can point elsewhere.
    const QString hostBinary = qEnvironmentVariable("EMUJI_CORE_HOST", QCoreApplication::applicationFilePath());
    QStringList args = {
        hostBinary,
        QStringLiteral("--core-host"),
        QStringLiteral("--rom"), fi.absoluteFilePath(),
        QStringLiteral("--system"), system->id,
        QStringLiteral("--core"), corePath,
        QStringLiteral("--system-dir"), Paths::systemDir(*system),
        QStringLiteral("--save-dir"), Paths::saveDirFor(*system),
        QStringLiteral("--sram"), QDir(Paths::saveDir(system->id)).filePath(gameId + QStringLiteral(".srm")),
        QStringLiteral("--state-dir"), Paths::statePath(system->id, gameId),
        QStringLiteral("--language"), m_language,
        QStringLiteral("--display-hz"), QString::number(m_displayHz),
    };
    if (resume)
        args << QStringLiteral("--resume");
    for (auto it = m_userOptions.cbegin(); it != m_userOptions.cend(); ++it)
        args << QStringLiteral("--option") << it.key() + u'=' + it.value();

    std::vector<QByteArray> argBytes;
    for (const QString &a : std::as_const(args))
        argBytes.push_back(QFile::encodeName(a));
    std::vector<char *> argv;
    for (auto &b : argBytes)
        argv.push_back(b.data());
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, sv[1], ipc::kSocketFd);
    posix_spawn_file_actions_adddup2(&actions, m_framesFd, ipc::kFramesFd);
    pid_t pid = -1;
    const int rc = posix_spawn(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    ::close(sv[1]);
    if (rc != 0) {
        ::close(sv[0]);
        cleanup();
        setError(QStringLiteral("posix_spawn: %1").arg(QString::fromLocal8Bit(strerror(rc))));
        return false;
    }
    m_pid = pid;
    ++m_hostGeneration; // retries for an earlier host (and a reused pid) do nothing
    {
        const timeval timeout{1, 0}; // a stuck core host must not freeze the app
        ::setsockopt(sv[0], SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
        std::lock_guard lock(m_ioMutex);
        m_sock = sv[0];
    }
    m_notifier = new QSocketNotifier(sv[0], QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this, &Emulator::readPackets);

    m_gameTitle = gameId;
    m_stateDir = Paths::statePath(system->id, gameId);
    m_systemName = system->name;
    m_systemId = system->id;
    m_saveStates = system->saveStates;
    if (m_discCount) {
        m_discCount = 0;
        m_discIndex = 0;
        m_discLabels.clear();
        Q_EMIT discsChanged();
    }
    m_coreName = stem;
    m_keyboardProfile = system->keyboardProfile;
    m_input->setKeyMap(m_keyMaps.value(m_keyboardProfile));
    m_sentKeys = 0;
    m_stopSent = false;
    m_started = false;
    m_error.clear();
    Q_EMIT errorChanged();
    Q_EMIT gameChanged();

    m_paused = false;
    m_running = true;
    m_vsync = false;
    Q_EMIT runningChanged();
    Q_EMIT pausedChanged();
    Q_EMIT vsyncChanged();
    return true;
}

void Emulator::readPackets()
{
    const int fd = m_sock; // only this (GUI) thread changes it
    if (fd < 0)
        return;
    for (;;) {
        ipc::Packet p{};
        const ssize_t n = ::recv(fd, &p, sizeof p, MSG_DONTWAIT);
        if (n == 0) { // the core host closed the socket: it exited
            hostExited();
            return;
        }
        if (n < 0)
            return; // EAGAIN: nothing more for now
        if (n != ssize_t(sizeof p))
            continue;
        switch (p.type) {
        case ipc::Msg::Started:
            m_started = true;
            m_aspect = p.e > 0 ? p.e : m_aspect;
            Q_EMIT geometryChanged();
            break;
        case ipc::Msg::Geometry:
            if (p.e > 0) {
                m_aspect = p.e;
                Q_EMIT geometryChanged();
            }
            break;
        case ipc::Msg::Text: Q_EMIT message(QString::fromUtf8(p.text)); break;
        case ipc::Msg::Error: setError(QString::fromUtf8(p.text)); break;
        case ipc::Msg::Hotkey: togglePause(); break;
        case ipc::Msg::StateSaved: Q_EMIT stateSaved(QString::fromUtf8(p.text), p.a != 0); break;
        case ipc::Msg::Discs:
            m_discCount = p.a;
            m_discIndex = p.b;
            m_discLabels = QString::fromUtf8(p.text).split(u'\n');
            Q_EMIT discsChanged();
            break;
        case ipc::Msg::Pacing:
            m_vsync = p.a != 0;
            Q_EMIT vsyncChanged();
            break;
        default: break;
        }
    }
}

void Emulator::hostExited()
{
    // Stop reading and ticking now; reap the process without blocking the UI.
    if (m_notifier)
        m_notifier->setEnabled(false);
    reapHost(0, m_pid, m_hostGeneration);
}

void Emulator::reapHost(int attempt, pid_t pid, quint64 generation)
{
    // A retry scheduled for a host that stopAndWait() has already reaped, or
    // for an earlier game, must do nothing: with pid -1, waitpid() would
    // collect any child and kill() would signal every process of the user.
    if (pid <= 0 || pid != m_pid || generation != m_hostGeneration)
        return;
    int status = 0;
    pid_t r = ::waitpid(pid, &status, WNOHANG);
    if (r == 0) {
        // The socket closes a moment before the process is fully gone.
        if (attempt < 100) {
            QTimer::singleShot(10, this, [this, attempt, pid, generation] { reapHost(attempt + 1, pid, generation); });
            return;
        }
        ::kill(pid, SIGKILL);
        ::waitpid(pid, &status, 0);
    }
    const bool crashed = WIFSIGNALED(status) || (WIFEXITED(status) && WEXITSTATUS(status) != 0);
    if (crashed && m_error.isEmpty()) {
        if (WIFSIGNALED(status))
            setError(tr("The emulator stopped unexpectedly (signal %1). Your battery saves up to a few seconds ago are safe.")
                         .arg(WTERMSIG(status)));
        else
            setError(tr("The emulator could not run this game."));
    }
    if (crashed)
        Q_EMIT message(m_error);
    qCInfo(lcEmu) << "Core host terminato, stato" << status;
    m_pid = -1;
    cleanup();
    m_running = false;
    m_vsync = false;
    setFastForward(false);
    Q_EMIT vsyncChanged();
    Q_EMIT runningChanged();
    Q_EMIT finished();
}

void Emulator::cleanup()
{
    if (m_notifier) {
        m_notifier->setEnabled(false);
        m_notifier->deleteLater();
        m_notifier = nullptr;
    }
    m_started = false;
    std::lock_guard lock(m_ioMutex); // waits for a tick or frame read in progress
    if (m_sock >= 0) {
        ::close(m_sock);
        m_sock = -1;
    }
    if (m_frames) {
        ::munmap(m_frames, ipc::kFramesBytes);
        m_frames = nullptr;
    }
    if (m_framesFd >= 0) {
        ::close(m_framesFd);
        m_framesFd = -1;
    }
}

void Emulator::stop()
{
    if (m_pid <= 0 || m_stopSent)
        return;
    m_stopSent = true;
    send({ipc::Msg::Stop});
}

void Emulator::stopAndWait()
{
    if (m_pid <= 0)
        return;
    ++m_hostGeneration; // any reapHost() retry still queued is now stale
    if (m_notifier)
        m_notifier->setEnabled(false); // we reap here, not in hostExited()
    stop();
    // The host saves and exits; give it time, then insist.
    QElapsedTimer t;
    t.start();
    int status = 0;
    while (::waitpid(m_pid, &status, WNOHANG) == 0) {
        if (t.elapsed() > 8000) {
            ::kill(m_pid, SIGKILL);
            ::waitpid(m_pid, &status, 0);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    m_pid = -1;
    cleanup();
    m_running = false;
    Q_EMIT runningChanged();
    Q_EMIT finished();
}

void Emulator::togglePause()
{
    setPaused(!m_paused);
}

void Emulator::setPaused(bool paused)
{
    if (!m_running || m_paused == paused)
        return;
    m_paused = paused;
    ipc::Packet p{ipc::Msg::Pause};
    p.a = paused;
    send(p);
    Q_EMIT pausedChanged();
}

void Emulator::saveState(int slot)
{
    ipc::Packet p{ipc::Msg::SaveState};
    p.a = slot;
    send(p);
}

void Emulator::loadState(int slot)
{
    ipc::Packet p{ipc::Msg::LoadState};
    p.a = slot;
    send(p);
}

void Emulator::saveStateAs(const QString &name)
{
    ipc::Packet p{ipc::Msg::SaveState};
    const QByteArray utf8 = name.toUtf8();
    p.setText(utf8.constData(), size_t(utf8.size()));
    send(p);
}

void Emulator::loadStateNamed(const QString &name)
{
    ipc::Packet p{ipc::Msg::LoadState};
    const QByteArray utf8 = name.toUtf8();
    p.setText(utf8.constData(), size_t(utf8.size()));
    send(p);
}

void Emulator::reset()
{
    send({ipc::Msg::Reset});
}

void Emulator::setKeyMaps(const QHash<QString, QHash<int, uint32_t>> &maps)
{
    m_keyMaps = maps;
    m_input->setKeyMap(m_keyMaps.value(m_keyboardProfile));
    sendKeys();
}

void Emulator::sendKeys()
{
    const uint32_t bits = m_input->keyboardBits();
    if (bits == m_sentKeys)
        return;
    m_sentKeys = bits;
    ipc::Packet p{ipc::Msg::Keys};
    p.a = int32_t(bits);
    send(p);
}

void Emulator::keyEvent(int key, bool pressed)
{
    m_input->setKey(key, pressed);
    sendKeys();
}

void Emulator::clearKeys()
{
    m_input->clearKeys();
    sendKeys();
    setFastForward(false);
}

void Emulator::setFastForward(bool on)
{
    if (m_fastForward == on)
        return;
    m_fastForward = on;
    ipc::Packet p{ipc::Msg::FastForward};
    p.a = on;
    send(p);
    Q_EMIT fastForwardChanged();
}

void Emulator::pointerEvent(double nx, double ny, bool pressed)
{
    auto toRetro = [](double v) { return static_cast<int>(std::clamp(v, 0.0, 1.0) * 0xFFFE) - 0x7FFF; };
    ipc::Packet p{ipc::Msg::Pointer};
    p.a = toRetro(nx);
    p.b = toRetro(ny);
    p.c = pressed;
    send(p);
}

void Emulator::setDisc(int index)
{
    if (m_pid <= 0 || index < 0 || index >= m_discCount || index == m_discIndex)
        return;
    ipc::Packet p{ipc::Msg::SetDisc};
    p.a = index;
    send(p);
}

void Emulator::setOption(const QString &key, const QString &value)
{
    if (m_userOptions.value(key) == value)
        return;
    m_userOptions.insert(key, value);
    if (m_pid > 0) {
        ipc::Packet p{ipc::Msg::SetOption};
        const QByteArray kv = (key + u'=' + value).toUtf8();
        p.setText(kv.constData(), size_t(kv.size()));
        send(p);
    }
}

void Emulator::setDisplayRate(double hz)
{
    if (hz == m_displayHz)
        return;
    m_displayHz = hz;
    ipc::Packet p{ipc::Msg::DisplayRate};
    p.d = hz;
    send(p);
}

void Emulator::vsyncTick()
{
    if (m_started)
        send({ipc::Msg::Tick});
}

QImage Emulator::currentFrame()
{
    // Called by the view during Qt Quick's sync phase, when the GUI thread is
    // blocked, so cleanup() cannot run meanwhile; the lock makes it safe for
    // any other caller too.
    std::lock_guard lock(m_ioMutex);
    if (!m_frames)
        return m_frame;
    auto *header = static_cast<ipc::FramesHeader *>(m_frames);
    if (header->middle.load(std::memory_order_acquire) & ipc::kDirty) {
        m_front = header->middle.exchange(m_front, std::memory_order_acq_rel) & 3u;
        const ipc::FrameMeta meta = header->meta[m_front];
        if (meta.width && meta.height && meta.width <= ipc::kMaxWidth && meta.height <= ipc::kMaxHeight) {
            // Copy out of shared memory: the producer reuses the buffer later.
            const QImage view(ipc::bufferAt(m_frames, m_front), int(meta.width), int(meta.height),
                              int(meta.stride), QImage::Format_RGB32);
            m_frame = view.copy();
        }
    }
    return m_frame;
}

} // namespace emuji
