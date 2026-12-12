// SPDX-License-Identifier: GPL-3.0-or-later
#include "Emulator.h"

#include <SDL3/SDL.h>

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QSaveFile>

#include <algorithm>
#include <chrono>

#include "LibretroCore.h"
#include "SystemCatalog.h"
#include "audio/AudioOutput.h"

Q_LOGGING_CATEGORY(lcEmu, "emuji.emulator", QtInfoMsg)

namespace emuji {

namespace {

bool writeFileAtomic(const QString &path, const QByteArray &data)
{
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(data);
    return f.commit();
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString slotName(int slot)
{
    return slot < 0 ? QStringLiteral("auto") : QStringLiteral("slot%1").arg(slot);
}

} // namespace

// Everything owned by the emulation thread for one running game.
struct Session {
    LibretroCore core;
    AudioOutput audio;
    const SystemDef *system = nullptr;
    QString gameId;
    QString sramPath;
    QString stateDir;
    QByteArray lastSram;
    QImage lastFrame;
    bool audioOk = false;
};

Emulator::Emulator(QObject *parent)
    : QObject(parent)
    , m_input(std::make_unique<InputManager>())
{
}

Emulator::~Emulator()
{
    stop();
}

void Emulator::setError(const QString &e)
{
    m_error = e;
    Q_EMIT errorChanged();
}

void Emulator::post(std::function<void(Session &)> fn)
{
    if (!m_running.load())
        return;
    std::lock_guard lock(m_queueMutex);
    m_queue.push_back(std::move(fn));
}

void Emulator::drainQueue(Session &s)
{
    std::deque<std::function<void(Session &)>> pending;
    {
        std::lock_guard lock(m_queueMutex);
        pending.swap(m_queue);
    }
    for (auto &fn : pending)
        fn(s);
}

void Emulator::notify(std::function<void()> fn)
{
    QMetaObject::invokeMethod(this, std::move(fn), Qt::QueuedConnection);
}

bool Emulator::start(const QString &romPath, bool resume)
{
    if (m_running.load() || m_thread.joinable())
        stop();

    const QFileInfo fi(romPath);
    if (!fi.exists()) {
        setError(tr("File not found: %1").arg(romPath));
        return false;
    }
    const SystemDef *system = SystemCatalog::instance().byExtension(fi.suffix());
    if (!system) {
        setError(tr("No system uses .%1 files").arg(fi.suffix()));
        return false;
    }
    if (system->requiresHwRender) {
        setError(tr("%1 needs hardware rendering, which comes in a later phase").arg(system->name));
        return false;
    }
    if (const QString bios = SystemCatalog::biosProblem(*system); !bios.isEmpty()) {
        setError(bios);
        return false;
    }
    QString stem;
    if (SystemCatalog::findCore(*system, &stem).isEmpty()) {
        setError(tr("No emulator installed for %1 (looked for: %2)")
                     .arg(system->name, system->cores.join(QStringLiteral(", "))));
        return false;
    }

    m_gameTitle = fi.completeBaseName();
    m_systemName = system->name;
    m_keyboardProfile = system->keyboardProfile;
    m_input->setKeyMap(m_keyMaps.value(m_keyboardProfile));
    m_coreName = stem;
    m_error.clear();
    Q_EMIT errorChanged();
    Q_EMIT gameChanged();

    m_stopRequested = false;
    m_paused = false;
    m_running = true;
    Q_EMIT runningChanged();
    Q_EMIT pausedChanged();

    m_thread = std::thread(&Emulator::threadMain, this, fi.absoluteFilePath(), resume);
    return true;
}

void Emulator::stop()
{
    if (!m_thread.joinable())
        return;
    m_stopRequested = true;
    m_thread.join();
}

void Emulator::togglePause()
{
    setPaused(!m_paused.load());
}

void Emulator::setPaused(bool paused)
{
    if (!m_running.load() || m_paused.load() == paused)
        return;
    m_paused = paused;
    Q_EMIT pausedChanged();
}

void Emulator::saveState(int slot)
{
    post([this, slot](Session &s) {
        const QByteArray data = s.core.serialize();
        if (data.isEmpty()) {
            notify([this] { Q_EMIT message(tr("This system does not support quick saves")); });
            return;
        }
        const QString base = QDir(s.stateDir).filePath(slotName(slot));
        const bool ok = writeFileAtomic(base + QStringLiteral(".state"), data);
        if (!s.lastFrame.isNull())
            s.lastFrame.save(base + QStringLiteral(".png"));
        notify([this, ok, slot] {
            Q_EMIT message(ok ? tr("Quick save %1 created").arg(slot)
                              : tr("Could not write the quick save"));
        });
    });
}

void Emulator::loadState(int slot)
{
    post([this, slot](Session &s) {
        const QByteArray data = readFile(QDir(s.stateDir).filePath(slotName(slot) + QStringLiteral(".state")));
        const bool ok = !data.isEmpty() && s.core.unserialize(data);
        if (ok)
            s.audio.clear();
        notify([this, ok, slot] {
            Q_EMIT message(ok ? tr("Quick save %1 loaded").arg(slot)
                              : tr("No quick save in slot %1").arg(slot));
        });
    });
}

void Emulator::reset()
{
    post([this](Session &s) {
        s.core.reset();
        notify([this] { Q_EMIT message(tr("Game restarted")); });
    });
}

void Emulator::setKeyMaps(const QHash<QString, QHash<int, uint32_t>> &maps)
{
    m_keyMaps = maps;
    m_input->setKeyMap(m_keyMaps.value(m_keyboardProfile));
}

void Emulator::keyEvent(int key, bool pressed) { m_input->setKey(key, pressed); }

void Emulator::clearKeys()
{
    m_input->clearKeys();
    setFastForward(false);
}

void Emulator::setFastForward(bool on)
{
    if (m_fastForward.load() == on)
        return;
    m_fastForward = on;
    Q_EMIT fastForwardChanged();
}

void Emulator::pointerEvent(double nx, double ny, bool pressed)
{
    auto toRetro = [](double v) { return static_cast<int>(std::clamp(v, 0.0, 1.0) * 0xFFFE) - 0x7FFF; };
    m_input->setPointer(toRetro(nx), toRetro(ny), pressed);
}

QImage Emulator::currentFrame() const
{
    std::lock_guard lock(m_frameMutex);
    m_framePending.store(false);
    return m_frame;
}

void Emulator::threadMain(QString romPath, bool resume)
{
    using clock = std::chrono::steady_clock;

    Session s;
    const QFileInfo fi(romPath);
    s.system = SystemCatalog::instance().byExtension(fi.suffix());
    s.gameId = fi.completeBaseName();
    s.sramPath = QDir(Paths::saveDir(s.system->id)).filePath(s.gameId + QStringLiteral(".srm"));
    s.stateDir = Paths::stateDir(s.system->id, s.gameId);

    auto fail = [this](const QString &e) {
        notify([this, e] {
            setError(e);
            m_running = false;
            Q_EMIT runningChanged();
            Q_EMIT finished();
        });
    };

    // --- wire the core to the app ---------------------------------------
    LibretroCore::Host host;
    host.onFrame = [this, &s](const QImage &frame) {
        s.lastFrame = frame;
        {
            std::lock_guard lock(m_frameMutex);
            m_frame = frame.copy(); // the core reuses its buffer
        }
        if (!m_framePending.exchange(true))
            notify([this] { Q_EMIT frameReady(); });
    };
    host.onAudio = [&s](const int16_t *samples, size_t frames) { s.audio.push(samples, frames); };
    host.onPollInput = [] {}; // polled once per frame below
    host.onInputState = [this](unsigned port, unsigned device, unsigned index, unsigned id) {
        return m_input->state(port, device, index, id);
    };
    host.onRumble = [this](unsigned port, uint16_t strong, uint16_t weak) { m_input->rumble(port, strong, weak); };
    host.onMessage = [this](const QString &text, int) { notify([this, text] { Q_EMIT message(text); }); };
    host.onAvInfoChanged = [this](const AvInfo &av) {
        double aspect = av.aspectRatio;
        if (aspect <= 0 && av.baseHeight > 0)
            aspect = double(av.baseWidth) / av.baseHeight;
        if (aspect > 0) {
            m_aspect = aspect;
            notify([this] { Q_EMIT geometryChanged(); });
        }
    };

    s.core.setHost(host);
    s.core.setSystemDirectory(Paths::systemDir(*s.system));
    s.core.setSaveDirectory(Paths::saveDir(s.system->id));
    s.core.setOptionOverrides(s.system->options);

    QString error;
    const QString corePath = SystemCatalog::findCore(*s.system);
    if (!s.core.load(corePath, &error) || !s.core.loadGame(romPath, &error)) {
        fail(error);
        return;
    }

    // Battery save
    s.lastSram = readFile(s.sramPath);
    if (!s.lastSram.isEmpty())
        s.core.setSaveRam(s.lastSram);

    // Audio is the master clock; without a device we fall back to a timer.
    s.audioOk = s.audio.open(s.core.avInfo().sampleRate);

    // Gamepads
    m_input->setHotkeyHandler([this](InputManager::Hotkey k) {
        if (k == InputManager::Hotkey::TogglePause)
            notify([this] { togglePause(); });
    });
    m_input->setConnectionHandler([this](const QString &text) { notify([this, text] { Q_EMIT message(text); }); });
    m_input->initGamepads();

    // Resume where the player left off
    const QString autoState = QDir(s.stateDir).filePath(QStringLiteral("auto.state"));
    if (resume && QFileInfo::exists(autoState)) {
        const QByteArray data = readFile(autoState);
        bool ok = s.core.unserialize(data);
        if (!ok) { // some cores need one frame before accepting a state
            s.core.run();
            ok = s.core.unserialize(data);
        }
        if (ok)
            notify([this] { Q_EMIT message(tr("Resumed where you left off")); });
    }

    // --- main loop ------------------------------------------------------
    const double fps = s.core.avInfo().fps > 0 ? s.core.avInfo().fps : 60.0;
    const auto frameTime = std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / fps));
    auto nextFrame = clock::now();
    bool wasPaused = false;
    bool wasFast = false;
    int fpsFrames = 0;
    auto fpsStart = clock::now();
    int frameCounter = 0;

    while (!m_stopRequested.load()) {
        drainQueue(s);

        if (m_paused.load()) {
            if (!wasPaused) {
                s.audio.setPaused(true);
                wasPaused = true;
            }
            m_input->poll(); // keep the guide button alive
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            nextFrame = clock::now();
            continue;
        }
        if (wasPaused) {
            s.audio.clear();
            s.audio.setPaused(false);
            wasPaused = false;
        }

        // Fast forward (held key): kFastForwardSpeed times faster; the audio
        // plays faster too and keeps being the clock.
        const bool fast = m_fastForward.load();
        if (fast != wasFast) {
            s.core.setFastForwarding(fast);
            s.audio.setSpeed(fast ? kFastForwardSpeed : 1.0);
            if (!fast)
                s.audio.clear(); // leftover sped-up audio would add latency
            nextFrame = clock::now();
            wasFast = fast;
        }

        m_input->poll();
        s.core.run();

        // Diagnostics: QT_LOGGING_RULES="emuji.emulator.debug=true" prints the real frame rate.
        ++fpsFrames;
        if (clock::now() - fpsStart >= std::chrono::seconds(1)) {
            qCDebug(lcEmu) << "fps" << fpsFrames << (fast ? "(fast forward)" : "");
            fpsFrames = 0;
            fpsStart = clock::now();
        }

        // Flush battery saves every ~5 seconds when they change.
        if (++frameCounter % 300 == 0) {
            const QByteArray sram = s.core.saveRam();
            if (!sram.isEmpty() && sram != s.lastSram && writeFileAtomic(s.sramPath, sram))
                s.lastSram = sram;
        }

        // Pacing
        if (s.audioOk) {
            const auto deadline = clock::now() + std::chrono::milliseconds(100);
            while (s.audio.queuedMs() > AudioOutput::kTargetMs && clock::now() < deadline
                   && !m_stopRequested.load())
                std::this_thread::sleep_for(std::chrono::microseconds(500));
        } else {
            nextFrame += fast ? frameTime / kFastForwardSpeed : frameTime;
            const auto now = clock::now();
            if (nextFrame < now - frameTime * 4)
                nextFrame = now; // we fell far behind, do not try to catch up
            std::this_thread::sleep_until(nextFrame);
        }
    }

    // --- shutdown: never lose progress ----------------------------------
    drainQueue(s);
    const QByteArray state = s.core.serialize();
    if (!state.isEmpty()) {
        writeFileAtomic(autoState, state);
        if (!s.lastFrame.isNull())
            s.lastFrame.save(QDir(s.stateDir).filePath(QStringLiteral("auto.png")));
    }
    const QByteArray sram = s.core.saveRam();
    if (!sram.isEmpty() && sram != s.lastSram)
        writeFileAtomic(s.sramPath, sram);

    s.audio.close();
    m_input->shutdownGamepads();
    s.core.unloadGame();

    notify([this] {
        m_running = false;
        setFastForward(false);
        Q_EMIT runningChanged();
        Q_EMIT finished();
    });
}

} // namespace emuji
