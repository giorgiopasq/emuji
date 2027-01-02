// SPDX-License-Identifier: GPL-3.0-or-later
#include "Emulator.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocale>
#include <QDateTime>
#include <QUrl>
#include <QLoggingCategory>
#include <QSocketNotifier>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <cstring>
#include <thread>

#include "Ipc.h"
#include "CoreTags.h"
#include "OldCores.h"
#include "ResumeManifest.h"
#include "SavesLock.h"
#include "StateFile.h"
#include "SystemCatalog.h"


Q_LOGGING_CATEGORY(lcEmu, "emuji.emulator", QtInfoMsg)

namespace emuji {

Emulator::Emulator(QObject *parent)
    : QObject(parent)
    , m_input(std::make_unique<InputManager>())
{
    resume::setOwnLists(Paths::playlistsRoot());
    m_outboxTimer.setInterval(10);
    connect(&m_outboxTimer, &QTimer::timeout, this, [this] {
        std::lock_guard lock(m_ioMutex);
        if (sendWaiting())
            m_outboxTimer.stop();
    });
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
    if (!m_channel.valid())
        return;
    // Ticks are disposable, and leave the room to commands that wait for some.
    if (p.type == ipc::Msg::Tick) {
        if (m_outbox.empty())
            m_channel.send(p, true);
        return;
    }
    // Commands (pause, save, a key let go...) must arrive, in order, but this
    // is the interface's thread: with an emulator that is stuck, or loading,
    // they wait here instead of it. Of keys and pointer the last word is enough.
    if (!m_outbox.empty() && m_outbox.back().type == p.type && (p.type == ipc::Msg::Keys || p.type == ipc::Msg::Pointer))
        m_outbox.back() = p;
    else
        m_outbox.push_back(p);
    if (!sendWaiting() && !m_outboxTimer.isActive())
        m_outboxTimer.start();
}

bool Emulator::sendWaiting()
{
    while (!m_outbox.empty() && m_channel.valid() && m_channel.send(m_outbox.front(), true))
        m_outbox.pop_front();
    return m_outbox.empty();
}

using CoreTags::hostBinary;

QVariantMap Emulator::resumeInfo(const QString &romPath, const QString &requestedGameId) const
{
    QVariantMap info{{QStringLiteral("status"), QStringLiteral("none")}};
    const QFileInfo fi(romPath);
    const SystemDef *system = fi.exists() ? SystemCatalog::instance().forFile(romPath) : nullptr;
    if (!system)
        return info;
    const QString gameId = requestedGameId.isEmpty() ? fi.completeBaseName() : requestedGameId;
    const QString dir = Paths::statePath(system->id, gameId);
    // With the emulator that would read it: the user is told before choosing.
    QString core;
    if (const QString made = resume::madeBy(dir, QStringLiteral("auto")); QFileInfo::exists(resume::statePath(dir)) && !made.isEmpty()) {
        QString path = OldCores::thatMade(made, *system, hostBinary());
        if (path.isEmpty())
            path = SystemCatalog::findCore(*system);
        if (!path.isEmpty())
            core = CoreTags::of(path, Paths::systemDir(*system), hostBinary());
    }
    switch (resume::check(dir, fi.absoluteFilePath(), core)) {
    case resume::Status::None: break;
    case resume::Status::Valid: info[QStringLiteral("status")] = QStringLiteral("valid"); break;
    case resume::Status::Changed: info[QStringLiteral("status")] = QStringLiteral("changed"); break;
    case resume::Status::OtherCore:
        info[QStringLiteral("status")] = QStringLiteral("updated");
        info[QStringLiteral("made")] = resume::madeBy(dir, QStringLiteral("auto"));
        info[QStringLiteral("system")] = system->id;
        break;
    }
    if (const QFileInfo point(resume::statePath(dir)); point.exists())
        info[QStringLiteral("date")] = QLocale().toString(point.lastModified(), QLocale::ShortFormat);
    const QFileInfo png(state::picture(dir, QStringLiteral("auto")));
    if (png.isFile()) {
        QUrl url = QUrl::fromLocalFile(png.absoluteFilePath());
        url.setQuery(QStringLiteral("t=%1").arg(png.lastModified().toMSecsSinceEpoch())); // not the cached one
        info[QStringLiteral("image")] = url;
    }
    return info;
}

// To answer when asked to stop, and to write everything then.
constexpr int kAnswerTime = 15000, kSavingTime = 30000;

bool Emulator::start(const QString &romPath, bool resume, const QString &requestedGameId, const QString &state)
{
    if (m_process.running())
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
    QString corePath = SystemCatalog::findCore(*system, &stem);
    if (corePath.isEmpty()) {
        setError(tr("No emulator installed for %1 (looked for: %2)")
                     .arg(system->name, system->cores.join(QStringLiteral(", "))));
        return false;
    }

    // The last word on who writes here, whatever became of the other checks.
    QDir().mkpath(Paths::dataRoot());
    if (!saves::claim(Paths::dataRoot())) {
        setError(tr("Another Emuji is open and is using the same saves. Close it, then start the game again."));
        return false;
    }

    // Paths an emulator remembered from where the Emuji folder used to be.
    Paths::prepareStart(*system);

    m_front = 2; // the producer starts with 0, the middle is 1 (HostProcess::start)
    m_frame = QImage();

    // --- start the core host -------------------------------------------
    const QString gameId = requestedGameId.isEmpty() ? fi.completeBaseName() : requestedGameId;
    // A state opens with the version of the emulator that made it, which an
    // update may have replaced. From the beginning: the one installed.
    if (resume || !state.isEmpty()) {
        const QString made = resume::madeBy(Paths::statePath(system->id, gameId), state.isEmpty() ? QStringLiteral("auto") : state);
        if (const QString path = OldCores::thatMade(made, *system, hostBinary()); !path.isEmpty() && path != corePath) {
            qCInfo(lcEmu) << "State made with" << made << "- using" << path;
            corePath = path;
        }
    }
    QStringList args = {
        QStringLiteral("--core-host"),
        QStringLiteral("--rom"), fi.absoluteFilePath(),
        QStringLiteral("--system"), system->id,
        QStringLiteral("--core"), corePath,
        QStringLiteral("--system-dir"), Paths::systemDir(*system),
        QStringLiteral("--save-dir"), Paths::saveDirFor(*system),
        QStringLiteral("--sram"), QDir(Paths::saveDir(system->id)).filePath(gameId + QStringLiteral(".srm")),
        QStringLiteral("--lock"), saves::playingLock(Paths::dataRoot()),
        QStringLiteral("--state-dir"), Paths::statePath(system->id, gameId),
        QStringLiteral("--language"), m_language,
        QStringLiteral("--display-hz"), QString::number(m_displayHz),
        QStringLiteral("--display-lines"), QString::number(m_displayLines),
    };
    if (resume)
        args << QStringLiteral("--resume");
    if (!state.isEmpty())
        args << QStringLiteral("--load-state") << state;
    for (auto it = m_userOptions.cbegin(); it != m_userOptions.cend(); ++it)
        args << QStringLiteral("--option") << it.key() + u'=' + it.value();

    void *frames = nullptr;
    QString startError;
    bool hosted = false;
    {
        std::lock_guard lock(m_ioMutex);
        hosted = m_process.start(hostBinary(), args, &m_channel, &frames, &startError);
        m_frames = hosted ? frames : nullptr;
    }
    if (!hosted) { // Emuji's own file gone from its place (an update while it is open), no memory left
        cleanup();
        setError(startError);
        return false;
    }
    ++m_hostGeneration; // retries for an earlier host do nothing
    if (const intptr_t fd = m_channel.watchHandle(); fd >= 0) {
        m_notifier = new QSocketNotifier(qintptr(fd), QSocketNotifier::Read, this);
        connect(m_notifier, &QSocketNotifier::activated, this, &Emulator::readPackets);
    } else {
        // Windows: the channel's reader thread says when packets arrive.
        QPointer<Emulator> self(this);
        const quint64 generation = m_hostGeneration;
        m_channel.setOnArrival([self, generation] {
            QMetaObject::invokeMethod(self, [self, generation] {
                if (self && self->m_hostGeneration == generation)
                    self->readPackets();
            }, Qt::QueuedConnection);
        });
        QTimer::singleShot(0, this, &Emulator::readPackets); // any that came before
    }

    m_gameTitle = gameId;
    m_stateDir = Paths::statePath(system->id, gameId);
    m_systemName = system->name;
    m_systemId = system->id;
    m_corePath = corePath;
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
    sendPadMap();
    m_padFast = false;
    m_sentKeys = 0;
    m_stopSent = false;
    m_savedOnStop = false;
    m_savingOnStop = false;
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
    if (!m_channel.valid() || !m_process.running())
        return;
    for (;;) {
        ipc::Packet p{};
        const int r = m_channel.receive(&p, 0);
        if (r < 0) { // the core host closed the link: it exited
            hostExited();
            return;
        }
        if (r == 0)
            return; // nothing more for now
        switch (p.type) {
        case ipc::Msg::Started:
            m_started = true;
            m_aspect = p.e > 0 ? p.e : m_aspect;
            m_detail = p.a / 100.0;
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
        case ipc::Msg::Saving: m_savingOnStop = true; break;
        case ipc::Msg::Saved:
            if (p.a != 0)
                qCWarning(lcEmu) << "The core host could not write all the saves";
            hostSaved();
            break;
        case ipc::Msg::Hotkey:
            if (p.a == 2)
                Q_EMIT navigationKey(p.b);
            else if (p.a == 3)
                Q_EMIT padCaptured(p.b);
            else if (p.a == 4)
                setPadFast(p.b != 0);
            else
                togglePause();
            break;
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
    reapHost(0, m_hostGeneration);
}

void Emulator::reapHost(int attempt, quint64 generation)
{
    // A retry scheduled for a host that stopAndWait() has already reaped, or
    // for an earlier game, does nothing.
    if (!m_process.running() || generation != m_hostGeneration)
        return;
    bool crashed = false;
    QString why;
    if (!m_process.reap(&crashed, &why)) {
        // The link closes a moment before the process is fully gone.
        if (attempt < 100) {
            QTimer::singleShot(10, this, [this, attempt, generation] { reapHost(attempt + 1, generation); });
            return;
        }
        m_process.kill();
        crashed = true;
        why = QStringLiteral("killed");
    }
    hostEnded(crashed, why);
}

void Emulator::hostEnded(bool crashed, const QString &why)
{
    // Ended by us after it had saved everything: not a crash.
    if (m_savedOnStop)
        crashed = false;
    const bool signalled = why.startsWith(u"signal") || why.startsWith(u"exception");
    if (crashed && m_error.isEmpty()) {
        if (signalled)
            setError(tr("The emulator stopped unexpectedly (%1). Your battery saves up to a few seconds ago are safe.")
                         .arg(why));
        else
            setError(tr("The emulator could not run this game."));
    }
    if (crashed)
        Q_EMIT message(m_error);
    qCInfo(lcEmu) << "Core host ended:" << why;
    cleanup();
    m_running = false;
    m_vsync = false;
    setFastForward(false);
    setPadFast(false);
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
    m_channel.close();
    m_outbox.clear();
    m_outboxTimer.stop();
    m_frames = nullptr;
    if (!m_process.running())
        m_process.release(); // the frames' memory and what goes with it
}

int Emulator::closingTime() const
{
    // Normally over in an instant: this is for a slow disk, or an emulator
    // stuck while closing. RPCS3 takes seconds to end its threads, with the
    // games' saves long written: not worth all the wait.
    return m_systemId == u"ps3" ? 3000 : 10000;
}

void Emulator::hostSaved()
{
    // Emuji's part is saved. The emulator still closes the game, and may write
    // something of its own then (a memory card): it gets the time to.
    m_savedOnStop = true;
    const quint64 generation = m_hostGeneration;
    QTimer::singleShot(closingTime(), this, [this, generation] {
        if (generation != m_hostGeneration || !m_process.running())
            return;
        qCInfo(lcEmu) << "Core host has saved but closes slowly: ending it";
        m_process.kill();
        hostEnded(false, QStringLiteral("ended after saving"));
    });
}

// Asked to stop, it may never answer: an emulator stuck in a loop. It isn't
// waited for ever, or the game could be neither closed nor started again.
void Emulator::endIfStuck(int ms)
{
    const quint64 generation = m_hostGeneration;
    QTimer::singleShot(ms, this, [this, generation, wasSaving = m_savingOnStop] {
        if (generation != m_hostGeneration || !m_process.running() || m_savedOnStop)
            return;
        if (m_savingOnStop && !wasSaving) { // writing, on a slow disk
            endIfStuck(kSavingTime);
            return;
        }
        qCWarning(lcEmu) << "Core host asked to stop, no answer: ending it";
        m_process.kill();
        if (m_error.isEmpty())
            setError(tr("The emulator no longer answered and was closed. Your battery saves up to a few seconds ago are safe."));
        hostEnded(true, QStringLiteral("no answer"));
    });
}

void Emulator::stop()
{
    if (!m_process.running() || m_stopSent)
        return;
    m_stopSent = true;
    send({ipc::Msg::Stop});
    endIfStuck(kAnswerTime);
}

void Emulator::stopAndWait()
{
    if (!m_process.running())
        return;
    ++m_hostGeneration; // any reapHost() retry still queued is now stale
    if (m_notifier)
        m_notifier->setEnabled(false); // we reap here, not in hostExited()
    stop();
    // The host saves and exits; give it time, then insist.
    QElapsedTimer t;
    t.start();
    bool crashed = false;
    QString why;
    bool saved = m_savedOnStop, killed = false;
    QElapsedTimer sinceSaved;
    sinceSaved.start();
    // What it says while it closes.
    auto listen = [&] {
        ipc::Packet p{};
        while (!saved && m_channel.valid() && m_channel.receive(&p, 0) == 1) {
            m_savingOnStop = m_savingOnStop || p.type == ipc::Msg::Saving;
            saved = p.type == ipc::Msg::Saved;
            if (saved) {
                sinceSaved.start();
                if (p.a != 0)
                    qCWarning(lcEmu) << "The core host could not write all the saves";
            }
            if (p.type == ipc::Msg::Text) // a save that could not be written
                Q_EMIT message(QString::fromUtf8(p.text));
        }
    };
    while (!m_process.reap(&crashed, &why)) {
        {
            std::lock_guard lock(m_ioMutex);
            sendWaiting(); // Stop itself may be waiting
        }
        listen();
        if (saved && !killed && sinceSaved.elapsed() > closingTime()) {
            qCWarning(lcEmu) << "Core host has saved but closes slowly: ending it";
            m_process.kill();
            killed = true;
            continue;
        }
        if (!saved && t.elapsed() > (m_savingOnStop ? kSavingTime : 8000)) {
            m_process.kill();
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    listen(); // it may have ended since the last time: its last words are there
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
    if (needsOtherCore(resume::slotName(slot)))
        return;
    ipc::Packet p{ipc::Msg::LoadState};
    p.a = slot;
    send(p);
}

// A state from another version of the emulator than the one running: the game
// is started again with that one, straight into the state.
bool Emulator::needsOtherCore(QString name)
{
    const SystemDef *system = SystemCatalog::instance().byId(m_systemId);
    if (!m_running || !system || !resume::isPlainName(name))
        return false;
    const QString made = resume::madeBy(m_stateDir, name);
    const QString now = CoreTags::of(m_corePath, Paths::systemDir(*system), hostBinary());
    if (made.isEmpty() || now.isEmpty() || resume::sameCore(made, now))
        return false;
    const QString path = OldCores::thatMade(made, *system, hostBinary());
    if (path == m_corePath)
        return false;
    if (path.isEmpty()) {
        Q_EMIT olderCoreNeeded(m_systemId, made, name);
        return true;
    }
    // Closing the game makes a new resume point, and tidies up the oldest of
    // those left by starting over: what is being opened is neither any more.
    if (const QString kept = resume::keepForGood(m_stateDir, name); !kept.isEmpty())
        name = kept;
    Q_EMIT restartIntoState(m_gameTitle, name);
    return true;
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
    if (needsOtherCore(name))
        return;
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

void Emulator::setPadMaps(const QHash<QString, PadMap> &maps)
{
    m_padMaps = maps;
    sendPadMap();
}

void Emulator::sendPadMap()
{
    if (!m_process.running())
        return;
    ipc::Packet p{ipc::Msg::PadMap};
    const QByteArray text = m_padMaps.value(m_keyboardProfile).toText();
    p.setText(text.constData(), size_t(text.size()));
    send(p);
}

void Emulator::capturePad(bool on)
{
    ipc::Packet p{ipc::Msg::PadCapture};
    p.a = on;
    send(p);
}

void Emulator::setPadFast(bool on)
{
    if (m_padFast == on)
        return;
    m_padFast = on;
    Q_EMIT fastForwardChanged();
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
    if (!m_process.running() || index < 0 || index >= m_discCount || index == m_discIndex)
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
    if (m_process.running()) {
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
        const unsigned taken = header->middle.exchange(m_front, std::memory_order_acq_rel) & 3u;
        // The shared memory comes from the core's process: a core that
        // corrupts it must not make Emuji read outside it. Three buffers
        // (0-2): anything else keeps the last good frame (and the buffer we
        // had, so the producer still finds one free).
        if (taken > 2)
            return m_frame;
        m_front = taken;
        const ipc::FrameMeta meta = header->meta[m_front];
        if (meta.width && meta.height && meta.width <= ipc::kMaxWidth && meta.height <= ipc::kMaxHeight
            && meta.stride >= meta.width * 4 && meta.stride % 4 == 0
            && quint64(meta.stride) * meta.height <= ipc::kBufferBytes) {
            // Copy out of shared memory: the producer reuses the buffer later.
            const QImage view(ipc::bufferAt(m_frames, m_front), int(meta.width), int(meta.height),
                              int(meta.stride), QImage::Format_RGB32);
            m_frame = view.copy();
        }
    }
    return m_frame;
}

} // namespace emuji
