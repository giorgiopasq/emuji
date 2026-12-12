// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - runs one game on a dedicated emulation thread.
//
// The Emulator object lives on the GUI thread and is exposed to QML. It owns
// a std::thread that does everything libretro-related: loading the core,
// running frames, audio, gamepads, saves. Audio is the master clock: the
// thread runs a frame, then waits while enough audio is queued.
#pragma once

#include <QImage>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "input/InputManager.h"

namespace emuji {

struct Session; // emulation-thread state, defined in Emulator.cpp

class Emulator : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")

    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(bool fastForward READ fastForward WRITE setFastForward NOTIFY fastForwardChanged)
    Q_PROPERTY(int fastForwardSpeed READ fastForwardSpeed CONSTANT)
    Q_PROPERTY(QString gameTitle READ gameTitle NOTIFY gameChanged)
    Q_PROPERTY(QString systemName READ systemName NOTIFY gameChanged)
    Q_PROPERTY(QString coreName READ coreName NOTIFY gameChanged)
    Q_PROPERTY(QString keyboardProfile READ keyboardProfile NOTIFY gameChanged)
    Q_PROPERTY(double aspectRatio READ aspectRatio NOTIFY geometryChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorChanged)

public:
    explicit Emulator(QObject *parent = nullptr);
    ~Emulator() override;

    // Starts the game; returns false (and sets errorString) if it cannot even try.
    Q_INVOKABLE bool start(const QString &romPath, bool resume = true);
    Q_INVOKABLE void stop();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void setPaused(bool paused);
    Q_INVOKABLE void saveState(int slot);
    Q_INVOKABLE void loadState(int slot);
    Q_INVOKABLE void reset();

    // GUI -> input
    Q_INVOKABLE void keyEvent(int key, bool pressed);
    Q_INVOKABLE void clearKeys();
    // Keyboard maps by profile ("nintendo", "playstation"); the running
    // system picks its own.
    void setKeyMaps(const QHash<QString, QHash<int, uint32_t>> &maps);
    // Held-key fast forward.
    Q_INVOKABLE void setFastForward(bool on);
    bool fastForward() const { return m_fastForward.load(); }
    int fastForwardSpeed() const { return kFastForwardSpeed; }
    static constexpr int kFastForwardSpeed = 4; // times normal speed, at most
    Q_INVOKABLE void pointerEvent(double nx, double ny, bool pressed); // nx, ny in 0..1

    bool running() const { return m_running.load(); }
    bool paused() const { return m_paused.load(); }
    QString gameTitle() const { return m_gameTitle; }
    QString systemName() const { return m_systemName; }
    QString coreName() const { return m_coreName; }
    QString keyboardProfile() const { return m_keyboardProfile; }
    double aspectRatio() const { return m_aspect.load(); }
    QString errorString() const { return m_error; }

    // Latest frame for the renderer (GUI/render thread). Cheap: implicit sharing.
    QImage currentFrame() const;

Q_SIGNALS:
    void runningChanged();
    void pausedChanged();
    void fastForwardChanged();
    void gameChanged();
    void geometryChanged();
    void errorChanged();
    void frameReady();
    void message(const QString &text);
    void finished();

private:
    void threadMain(QString romPath, bool resume);
    void post(std::function<void(Session &)> fn); // run on emulation thread
    void drainQueue(Session &s);
    void notify(std::function<void()> fn); // run on GUI thread
    void setError(const QString &e);

    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_stopRequested{false};
    std::atomic<bool> m_paused{false};
    std::atomic<bool> m_fastForward{false};
    std::atomic<double> m_aspect{4.0 / 3.0};
    mutable std::atomic<bool> m_framePending{false};

    mutable std::mutex m_frameMutex;
    QImage m_frame;

    std::mutex m_queueMutex;
    std::deque<std::function<void(Session &)>> m_queue;

    std::unique_ptr<InputManager> m_input;

    QString m_gameTitle;
    QString m_systemName;
    QString m_coreName;
    QString m_keyboardProfile = QStringLiteral("nintendo");
    QHash<QString, QHash<int, uint32_t>> m_keyMaps;
    QString m_error;
};

} // namespace emuji
