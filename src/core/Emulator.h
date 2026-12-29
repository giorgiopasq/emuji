// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - runs one game in a separate core host process.
//
// The Emulator object lives on the GUI thread and is exposed to QML. It
// starts "emuji --core-host" for each game, sends it commands, keyboard
// state and vsync ticks over a socket, and reads frames from shared memory.
// If the core crashes, the app shows an error and keeps running.
#pragma once

#include "Ipc.h"

#include <QHash>
#include <QImage>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <QPointer>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <memory>
#include <deque>
#include <mutex>

#include "input/InputManager.h"

class QSocketNotifier;

namespace emuji {

namespace ipc { struct Packet; }

class Emulator : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")

    Q_PROPERTY(bool running READ running NOTIFY runningChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    Q_PROPERTY(bool fastForward READ fastForward WRITE setFastForward NOTIFY fastForwardChanged)
    Q_PROPERTY(int fastForwardSpeed READ fastForwardSpeed CONSTANT)
    Q_PROPERTY(bool vsync READ vsync NOTIFY vsyncChanged)
    Q_PROPERTY(QString gameTitle READ gameTitle NOTIFY gameChanged)
    Q_PROPERTY(QString systemName READ systemName NOTIFY gameChanged)
    Q_PROPERTY(QString systemId READ systemId NOTIFY gameChanged)
    // False where the emulator can't save states (PS3, PS Vita).
    Q_PROPERTY(bool saveStates READ saveStates NOTIFY gameChanged)
    // Multi-disc games: number of discs (0 or 1 = nothing to change), the
    // inserted one and their names.
    Q_PROPERTY(int discCount READ discCount NOTIFY discsChanged)
    Q_PROPERTY(int discIndex READ discIndex NOTIFY discsChanged)
    Q_PROPERTY(QStringList discLabels READ discLabels NOTIFY discsChanged)
    Q_PROPERTY(QString coreName READ coreName NOTIFY gameChanged)
    Q_PROPERTY(QString keyboardProfile READ keyboardProfile NOTIFY gameChanged)
    // How many times the console's own resolution the game is drawn at. 0: not
    // known, or no graphics card to do anything more with the picture.
    Q_PROPERTY(double detail READ detail NOTIFY geometryChanged)
    Q_PROPERTY(double aspectRatio READ aspectRatio NOTIFY geometryChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY errorChanged)
    // Folder of the running game's save states.
    Q_PROPERTY(QString stateDirectory READ stateDirectory NOTIFY gameChanged)

public:
    explicit Emulator(QObject *parent = nullptr);
    ~Emulator() override;

    // Starts the game; returns false (and sets errorString) if it cannot even try.
    // gameId names the saves; empty means the file name.
    Q_INVOKABLE bool start(const QString &romPath, bool resume = true, const QString &gameId = QString(),
                           const QString &state = QString()); // a saved state to open at once
    // Resume point of a game, before starting it: { status: "none" | "valid"
    // | "changed", image: url of its picture }. "changed": there is an
    // auto.state, but its manifest is missing or the game files differ.
    Q_INVOKABLE QVariantMap resumeInfo(const QString &romPath, const QString &gameId = QString()) const;
    // Asks the game to save and close (asynchronous).
    Q_INVOKABLE void stop();
    // Same, waiting for the core host to finish (application exit).
    Q_INVOKABLE void stopAndWait();
    Q_INVOKABLE void togglePause();
    Q_INVOKABLE void setPaused(bool paused);
    Q_INVOKABLE void saveState(int slot);
    Q_INVOKABLE void loadState(int slot);
    Q_INVOKABLE void reset();
    // Named save states, by file base name inside stateDirectory.
    Q_INVOKABLE void saveStateAs(const QString &name);
    Q_INVOKABLE void loadStateNamed(const QString &name);

    // GUI -> input
    Q_INVOKABLE void keyEvent(int key, bool pressed);
    Q_INVOKABLE void clearKeys();
    Q_INVOKABLE void pointerEvent(double nx, double ny, bool pressed); // nx, ny in 0..1
    Q_INVOKABLE void setFastForward(bool on);

    // Keyboard maps by profile ("nintendo", "playstation").
    void setKeyMaps(const QHash<QString, QHash<int, uint32_t>> &maps);
    // The same for the controllers' buttons.
    void setPadMaps(const QHash<QString, PadMap> &maps);
    // With the game paused: the next button pressed, to padCaptured().
    Q_INVOKABLE void capturePad(bool on);
    // UI language, for the messages the core host sends.
    void setLanguage(const QString &code) { m_language = code; }
    // Core option chosen by the user ("ppsspp_internal_resolution" = "1920x1088").
    // Applied to the running game at once and to every game started later.
    void setOption(const QString &key, const QString &value);
    // Refresh rate of the screen showing the game.
    void setDisplayRate(double hz);
    // The screen's height, in its own pixels.
    void setDisplayLines(int lines) { m_displayLines = lines; }
    // Called by the view after each presented frame (any thread).
    void vsyncTick();

    bool running() const { return m_running; }
    bool paused() const { return m_paused; }
    bool fastForward() const { return m_fastForward || m_padFast; }
    int fastForwardSpeed() const { return 4; }
    bool vsync() const { return m_vsync; }
    QString gameTitle() const { return m_gameTitle; }
    QString systemName() const { return m_systemName; }
    double detail() const { return m_detail; }
    QString systemId() const { return m_systemId; }
    bool saveStates() const { return m_saveStates; }
    int discCount() const { return m_discCount; }
    int discIndex() const { return m_discIndex; }
    QStringList discLabels() const { return m_discLabels; }
    Q_INVOKABLE void setDisc(int index);
    QString coreName() const { return m_coreName; }
    QString keyboardProfile() const { return m_keyboardProfile; }
    double aspectRatio() const { return m_aspect; }
    QString errorString() const { return m_error; }
    QString stateDirectory() const { return m_stateDir; }

    // Latest frame for the renderer (render thread).
    QImage currentFrame();

Q_SIGNALS:
    // The state asked for needs `made`, the version of the emulator that made
    // it, which isn't on this computer: once it is, loadStateNamed() again.
    void olderCoreNeeded(const QString &systemId, const QString &made, const QString &state);
    // It is: the game is to be started again with start(..., state).
    void restartIntoState(const QString &gameId, const QString &state);
    // A controller key for the menus while the game is paused (Qt::Key).
    void navigationKey(int key);
    void runningChanged();
    void discsChanged();
    void pausedChanged();
    void fastForwardChanged();
    void padCaptured(int button);
    void vsyncChanged();
    void gameChanged();
    void geometryChanged();
    void errorChanged();
    void message(const QString &text);
    void finished();
    // A save state was written (or failed): name is its file base name.
    void stateSaved(const QString &name, bool ok);

private:
    void send(const ipc::Packet &p);
    bool needsOtherCore(QString name);
    bool sendWaiting(); // with m_ioMutex held; true when nothing is left
    void sendKeys();
    void readPackets();
    void hostExited();
    void reapHost(int attempt, quint64 generation);
    void hostEnded(bool crashed, const QString &why);
    void endIfStuck(int ms);
    void cleanup();
    void setError(const QString &e);

    ipc::HostProcess m_process;
    quint64 m_hostGeneration = 0; // bumped when a host is reaped synchronously
    // The socket and the shared frames are also used from the render thread
    // (vsync ticks, frames); m_ioMutex keeps them alive while in use there.
    std::mutex m_ioMutex;
    ipc::Channel m_channel;
    std::deque<ipc::Packet> m_outbox; // commands the core host has no room for yet
    QTimer m_outboxTimer;
    void *m_frames = nullptr;
    uint32_t m_front = 2;
    QImage m_frame;
    QSocketNotifier *m_notifier = nullptr;
    bool m_stopSent = false;
    bool m_savingOnStop = false; // it has begun to write them
    bool m_savedOnStop = false; // the host said everything is saved
    void hostSaved();
    int closingTime() const; // ms for an emulator to close, after its saves
    std::atomic<bool> m_started{false}; // read by the render thread

    std::unique_ptr<InputManager> m_input; // keyboard state only, on this side
    uint32_t m_sentKeys = 0;
    QHash<QString, QHash<int, uint32_t>> m_keyMaps;
    QString m_language = QStringLiteral("en");
    QHash<QString, QString> m_userOptions;
    double m_displayHz = 0;
    int m_displayLines = 0;
    double m_detail = 0;

    bool m_running = false;
    bool m_paused = false;
    bool m_fastForward = false; // held on the keyboard
    bool m_padFast = false;     // held on a controller
    QHash<QString, PadMap> m_padMaps;
    void sendPadMap();
    void setPadFast(bool on);
    bool m_vsync = false;
    double m_aspect = 4.0 / 3.0;
    QString m_gameTitle;
    QString m_systemName;
    QString m_systemId;
    QString m_corePath; // the emulator running: not always the one installed (OldCores.h)
    bool m_saveStates = true;
    int m_discCount = 0;
    int m_discIndex = 0;
    QStringList m_discLabels;
    QString m_coreName;
    QString m_keyboardProfile = QStringLiteral("nintendo");
    QString m_error;
    QString m_stateDir;
};

} // namespace emuji
