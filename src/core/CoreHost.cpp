// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the core host: the child process that runs one game.
//
// Everything libretro-related happens here: loading the core, running frames,
// audio, gamepads, saves. The app sends commands and vsync ticks over the
// socket and reads frames from shared memory. If the core crashes, only this
// process dies.
#include "CoreHost.h"
#include "DiscImage.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QUuid>
#include <QLocale>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QTranslator>

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstring>
#include <utility>
#include <thread>

#include "Ipc.h"
#include "HwRenderer.h"
#include "LibretroCore.h"
#include "Picture.h"
#include "VkRenderer.h"
#include "Platform.h"
#include "CoreTags.h"
#include "ResumeManifest.h"
#include "WriteWhole.h"
#include "StateFile.h"
#include "SaveFiles.h"
#include "SavesLock.h"
#include "SystemCatalog.h"
#include "audio/AudioOutput.h"
#include "input/InputManager.h"
#include "input/PadNavigation.h"

Q_LOGGING_CATEGORY(lcHost, "emuji.corehost", QtInfoMsg)

namespace emuji {

namespace {
bool isPlainStateName(const QString &name) { return resume::isPlainName(name); }
} // namespace

namespace {

using clock = std::chrono::steady_clock;

constexpr int kFastForwardSpeed = 4;

bool writeFileAtomic(const QString &path, const QByteArray &data)
{
    return saves::writeWith({path, data});
}

QByteArray png(const QImage &image)
{
    QByteArray data;
    QBuffer buffer(&data);
    buffer.open(QIODevice::WriteOnly);
    return image.save(&buffer, "PNG") ? data : QByteArray();
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// The record Emuji leaves beside an emulator it installed has its commit.
QString tagOf(const LibretroCore &core, const QString &path)
{
    const QString commit = QJsonDocument::fromJson(readFile(path + QStringLiteral(".json"))).object()
                               .value(QStringLiteral("commit")).toString();
    return resume::coreTag(core.coreInfo().libraryName, core.coreInfo().libraryVersion, commit);
}

// lupdate files these strings under "emuji::Host" (they are called from class Host).
QString tr(const char *s)
{
    return QCoreApplication::translate("emuji::Host", s);
}

class Host {
public:
    Host(ipc::Channel &channel, void *frames)
        : m_channel(channel)
        , m_frames(frames)
        , m_header(static_cast<ipc::FramesHeader *>(frames))
    {
    }

    // Waits for room only briefly: if the app stops reading, the game keeps
    // running and still saves on exit.
    void send(ipc::Packet p) { m_channel.send(p); }
    void sendText(ipc::Msg type, const QString &text)
    {
        ipc::Packet p{type};
        const QByteArray utf8 = text.toUtf8();
        p.setText(utf8.constData(), size_t(utf8.size()));
        send(p);
    }

    // Publishes a frame through the triple buffer.
    void publish(const QImage &frame)
    {
        if (frame.width() > int(ipc::kMaxWidth) || frame.height() > int(ipc::kMaxHeight)) {
            // More than the shared buffers hold (a rare mode of the console, at
            // a high resolution): smaller, rather than a black screen.
            if (!std::exchange(m_tooBigReported, true))
                qCWarning(lcHost) << "Frame too large:" << frame.size() << "- shown smaller";
            publish(frame.scaled(ipc::kMaxWidth, ipc::kMaxHeight, Qt::KeepAspectRatio, Qt::FastTransformation));
            return;
        }
        uint8_t *dst = ipc::bufferAt(m_frames, m_back);
        const int lineBytes = frame.width() * 4;
        for (int y = 0; y < frame.height(); ++y)
            std::memcpy(dst + size_t(y) * size_t(lineBytes), frame.constScanLine(y), size_t(lineBytes));
        m_header->meta[m_back] = {uint32_t(frame.width()), uint32_t(frame.height()), uint32_t(lineBytes), ++m_seq};
        m_back = m_header->middle.exchange(m_back | ipc::kDirty, std::memory_order_acq_rel) & 3u;
    }

    // Reads every pending packet without blocking (or waits up to timeoutMs).
    void pump(int timeoutMs);

    int run(const QStringList &args);

private:
    void handle(const ipc::Packet &p);
    double measuredTickHz() const;

    ipc::Channel &m_channel;
    void *m_frames;
    ipc::FramesHeader *m_header;
    uint32_t m_back = 0;
    uint32_t m_seq = 0;

    FolderLock m_lock; // first: the last to go
    LibretroCore m_core;
    AudioOutput m_audio;
    InputManager m_input;
    PadCapture m_padCapture;
    bool m_keyFast = false, m_padFast = false; // fast forward held on the keyboard, on a controller
    PadNavigation m_navigation;
    const SystemDef *m_system = nullptr;
    QString m_stateDir;

    // Which disc of a multi-disc game is inserted, kept with its states.
    QString discFile() const { return QDir(m_stateDir).filePath(QStringLiteral("disc")); }
    void sendDiscs()
    {
        const int n = m_core.discCount();
        if (n < 2)
            return;
        ipc::Packet p{ipc::Msg::Discs};
        p.a = n;
        p.b = m_core.discIndex();
        QStringList labels = m_core.discLabels();
        for (int i = 0; i < labels.size(); ++i)
            if (labels[i].isEmpty())
                labels[i] = tr("Disc %1").arg(i + 1);
        const QByteArray text = labels.join(u'\n').toUtf8();
        p.setText(text.constData(), size_t(text.size()));
        send(p);
    }
    QString m_opening; // the save the game was started for, if any
    QString m_sramPath;
    QByteArray m_lastSram;
    QByteArray m_savedSram; // as found on disk, until this emulator first writes its own
    bool m_sramFailed = false;
    bool m_sramTaken = true; // the emulator has the save that was on disk

    // Before a new resume point is written: the one there, if the game didn't
    // start from it, becomes one of the game's saves. False if it could not be
    // moved: the new one must go elsewhere.
    bool keepOldPoint(resume::Status point, bool resumed, bool wanted)
    {
        const QFileInfo old(resume::statePath(m_stateDir));
        if (resumed || !old.exists())
            return true;
        const QString date = QLocale().toString(old.lastModified(), QLocale::ShortFormat);
        // The user chose to start over: the last three of those are kept. One
        // that could not be used was not a choice: kept until it is deleted.
        const bool chosen = !m_opening.isEmpty() || (point == resume::Status::Valid && !wanted);
        if (!resume::setAside(m_stateDir, resume::newStateName(chosen ? "before-" : "resume-"),
                              (chosen ? tr("Before starting over, %1") : tr("Resume point of %1")).arg(date))) {
            qCWarning(lcHost) << "Could not set the previous resume point aside";
            return false;
        }
        qCInfo(lcHost) << "Previous resume point set aside among the saves";
        const QDir dir(m_stateDir);
        const QStringList kept = dir.entryList({QStringLiteral("before-*.state")}, QDir::Files, QDir::Name);
        for (qsizetype i = 0; i + 3 < kept.size(); ++i)
            for (const char *ending : {".state", ".png", ".json", ".core"})
                QFile::remove(dir.filePath(QFileInfo(kept.at(i)).completeBaseName() + QLatin1String(ending)));
        return true;
    }

    // Writes the battery save if it changed. False when it couldn't.
    bool saveSram()
    {
        const QByteArray sram = m_core.saveRam();
        if (sram.isEmpty() || sram == m_lastSram)
            return true;
        // Another size than the file's (another emulator, or a new version of
        // it): what doesn't fit in this one would be lost. The file stays, as
        // a copy beside; without room for the copy, nothing is overwritten.
        bool ok = true;
        if (!m_savedSram.isEmpty() && (!m_sramTaken || m_savedSram.size() != sram.size())) {
            ok = saves::keepCopy(m_sramPath, m_savedSram);
            if (ok)
                qCWarning(lcHost) << "The save was" << m_savedSram.size() << "bytes," << m_coreTag << "uses"
                                  << sram.size() << ": the original stays in a copy beside it";
        }
        ok = ok && writeFileAtomic(m_sramPath, sram);
        if (ok) {
            m_lastSram = sram;
            m_savedSram.clear();
        } else if (!m_sramFailed) {
            qCWarning(lcHost) << "Game save not written:" << m_sramPath;
            sendText(ipc::Msg::Text, tr("The game's save could not be written: the disk may be full."));
        }
        m_sramFailed = !ok; // said once, until it works again
        return ok;
    }
    bool m_tooBigReported = false;

    bool m_stop = false;
    bool m_paused = false;
    bool m_fast = false;
    QString m_coreTag; // "SwanStation 1.0.0 c79458a": which emulator made a state
    double m_displayHz = 0;
    int m_pendingTicks = 0;
    clock::time_point m_lastTick{};
    double m_tickInterval = 0; // smoothed seconds between ticks
};

void Host::pump(int timeoutMs)
{
    int wait = timeoutMs;
    for (;;) {
        ipc::Packet p{};
        const int r = m_channel.receive(&p, wait);
        if (r < 0) {
            m_stop = true; // the app went away or the link broke: save and leave
            return;
        }
        if (r == 0)
            return;
        handle(p);
        wait = 0; // drain the rest without waiting
    }
}

double Host::measuredTickHz() const
{
    return m_tickInterval > 0 ? 1.0 / m_tickInterval : 0;
}

void Host::handle(const ipc::Packet &p)
{
    switch (p.type) {
    case ipc::Msg::Tick: {
        const auto now = clock::now();
        if (m_lastTick.time_since_epoch().count() != 0) {
            const double dt = std::chrono::duration<double>(now - m_lastTick).count();
            if (dt < 0.25)
                m_tickInterval = m_tickInterval > 0 ? m_tickInterval * 0.95 + dt * 0.05 : dt;
        }
        m_lastTick = now;
        m_pendingTicks = std::min(m_pendingTicks + 1, 2);
        break;
    }
    case ipc::Msg::Keys: m_input.setKeyboardBits(uint32_t(p.a)); break;
    case ipc::Msg::Pointer: m_input.setPointer(p.a, p.b, p.c != 0); break;
    case ipc::Msg::Pause:
        m_paused = p.a != 0;
        // The in-game save on disk as soon as the game is paused (as well as
        // every ~5 s while it changes): the menu is where people stop.
        if (m_paused)
            saveSram();
        break;
    case ipc::Msg::FastForward: m_keyFast = p.a != 0; break;
    case ipc::Msg::PadMap: m_input.setPadMap(PadMap::fromText(p.text)); break;
    case ipc::Msg::PadCapture:
        if (p.a)
            m_padCapture.start();
        else
            m_padCapture.cancel();
        m_navigation.reset();
        break;
    case ipc::Msg::DisplayRate:
        m_displayHz = p.d;
        m_core.setTargetRefreshRate(m_displayHz);
        break;
    case ipc::Msg::Reset:
        m_core.reset();
        sendText(ipc::Msg::Text, tr("Game restarted"));
        break;
    case ipc::Msg::SaveState: {
        const bool named = p.text[0] != 0;
        const QString name = named ? QString::fromUtf8(p.text) : resume::slotName(p.a);
        if (!isPlainStateName(name)) {
            qCWarning(lcHost) << "State name refused:" << name;
            break;
        }
        const QByteArray data = m_core.serialize();
        bool ok = false;
        if (data.isEmpty()) {
            sendText(ipc::Msg::Text, tr("This system does not support quick saves"));
        } else {
            const QString base = QDir(m_stateDir).filePath(name);
            QDir().mkpath(m_stateDir);
            platform::setCrashActivity(QStringLiteral("saving state ") + name);
            qCInfo(lcHost) << "Saving state" << name;
            const QByteArray picture = m_core.lastFrame().isNull() ? QByteArray() : png(m_core.lastFrame());
            const QByteArray file = state::pack(data, resume::noteFor(m_coreTag), picture);
            QList<saves::File> beside{{base + QStringLiteral(".core"), m_coreTag.toUtf8()}};
            if (!picture.isEmpty())
                beside.append({base + QStringLiteral(".png"), picture});
            ok = !file.isEmpty() && saves::writeWith({base + QStringLiteral(".state"), file}, beside);
            platform::setCrashActivity(QStringLiteral("game"));
            if (named)
                sendText(ipc::Msg::Text, ok ? tr("Save created") : tr("Could not write the quick save"));
            else
                sendText(ipc::Msg::Text, ok ? tr("Quick save %1 created").arg(p.a) : tr("Could not write the quick save"));
        }
        ipc::Packet done{ipc::Msg::StateSaved};
        done.a = ok;
        const QByteArray utf8 = name.toUtf8();
        done.setText(utf8.constData(), size_t(utf8.size()));
        send(done);
        break;
    }
    case ipc::Msg::LoadState: {
        const bool named = p.text[0] != 0;
        const QString name = named ? QString::fromUtf8(p.text) : resume::slotName(p.a);
        if (!isPlainStateName(name)) {
            qCWarning(lcHost) << "State name refused:" << name;
            break;
        }
        // A state from another version of the emulator: refused, not loaded
        // into this one (states without the note are older: still loaded).
        // The resume point has its note in the manifest.
        const QString made = resume::madeBy(m_stateDir, name);
        if (!made.isEmpty() && !resume::sameCore(made, m_coreTag)) {
            qCWarning(lcHost) << "State" << name << "made with" << made << ", not with" << m_coreTag << ": not loaded";
            sendText(ipc::Msg::Text, tr("This save was made with another version of the emulator and cannot be loaded"));
            break;
        }
        platform::setCrashActivity(QStringLiteral("loading state ") + name);
        qCInfo(lcHost) << "Loading state" << name;
        const QByteArray data = state::read(QDir(m_stateDir).filePath(name + QStringLiteral(".state")));
        const bool ok = !data.isEmpty() && m_core.unserialize(data);
        qCInfo(lcHost) << (ok ? "State loaded" : "State not loaded");
        platform::setCrashActivity(m_fast ? QStringLiteral("game, fast forward") : QStringLiteral("game"));
        if (ok)
            m_audio.clear();
        if (named)
            sendText(ipc::Msg::Text, ok ? tr("Save loaded") : tr("This save could not be loaded"));
        else
            sendText(ipc::Msg::Text, ok ? tr("Quick save %1 loaded").arg(p.a) : tr("No quick save in slot %1").arg(p.a));
        break;
    }
    case ipc::Msg::Stop: m_stop = true; break;
    case ipc::Msg::SetDisc:
        qCInfo(lcHost) << "Changing disc:" << p.a + 1;
        if (m_core.setDisc(p.a)) {
            writeFileAtomic(discFile(), QByteArray::number(m_core.discIndex()));
            sendDiscs();
            const QStringList labels = m_core.discLabels();
            const QString label = labels.value(p.a);
            sendText(ipc::Msg::Text, label.isEmpty() ? tr("Disc %1 inserted").arg(p.a + 1)
                                                     : tr("%1 inserted").arg(label));
        } else {
            sendText(ipc::Msg::Text, tr("Could not change disc"));
        }
        break;
    case ipc::Msg::SetOption: {
        const QByteArray kv(p.text);
        if (const int eq = kv.indexOf('='); eq > 0)
            m_core.setOption(kv.left(eq), kv.mid(eq + 1));
        break;
    }
    default: break;
    }
}

int Host::run(const QStringList &args)
{
    resume::setOwnLists(Paths::playlistsRoot());
    auto arg = [&args](const char *name) {
        const int i = args.indexOf(QLatin1String(name));
        return i >= 0 && i + 1 < args.size() ? args.at(i + 1) : QString();
    };
    const QString romPath = arg("--rom");
    const bool wantResume = args.contains(QStringLiteral("--resume"));
    m_system = SystemCatalog::instance().byId(arg("--system"));
    m_stateDir = arg("--state-dir");
    m_opening = arg("--load-state");
    m_sramPath = arg("--sram");
    m_displayHz = arg("--display-hz").toDouble();
    m_core.setTargetRefreshRate(m_displayHz);
    if (!m_system) {
        sendText(ipc::Msg::Error, QStringLiteral("Unknown system"));
        return 2;
    }
    m_input.setKeyboardStick(m_system->keyboardStick);
    m_input.setStickToDpad(!m_system->analogStick);
    QDir().mkpath(m_stateDir);
    QDir().mkpath(arg("--save-dir"));
    QDir().mkpath(arg("--system-dir"));
    // Until this process ends, last writes included. The one before may still
    // be saving, if its Emuji crashed.
    if (const QString file = arg("--lock"); !file.isEmpty() && !m_lock.acquire(file, 10000, saves::playingLock(arg("--save-dir")))) {
        sendText(ipc::Msg::Error, tr("Another game is still using the same saves. Wait a moment, then start the game again."));
        return 5;
    }

    // --- wire the core ---------------------------------------------------
    LibretroCore::Host host;
    host.onFrame = [this](const QImage &frame) { publish(frame); };
    host.onAudio = [this](const int16_t *samples, size_t frames) { m_audio.push(samples, frames); };
    host.onPollInput = [] {};
    host.onInputState = [this](unsigned port, unsigned device, unsigned index, unsigned id) {
        return m_input.state(port, device, index, id);
    };
    host.onRumble = [this](unsigned port, uint16_t strong, uint16_t weak) { m_input.rumble(port, strong, weak); };
    host.onMessage = [this](const QString &text, int) { sendText(ipc::Msg::Text, text); };
    host.onAvInfoChanged = [this](const AvInfo &av) {
        double aspect = av.aspectRatio;
        if (aspect <= 0 && av.baseHeight > 0)
            aspect = double(av.baseWidth) / av.baseHeight;
        ipc::Packet p{ipc::Msg::Geometry};
        p.e = aspect;
        send(p);
    };
    m_core.setHost(host);
    m_core.setSystemDirectory(arg("--system-dir"));
    m_core.setSharedContextAllowed(m_system->hwSharedContext);
    m_core.setPreferVulkan(m_system->preferVulkan);
    m_core.setPortDevice(m_system->portDevice);
    m_core.setSaveDirectory(arg("--save-dir"));
    // The game's language follows Emuji's: told to cores that ask, and set
    // in the systems whose emulator has its own option (languageOption).
    m_core.setLanguage(arg("--language"));
    // Curated options from systems.json, then those for this very game (by
    // the code on its disc), then the user's choices on top.
    QHash<QByteArray, QByteArray> options = m_system->options;
    if (!m_system->languageKey.isEmpty()) {
        const QByteArray lang = m_system->languageValues.value(arg("--language"));
        if (!lang.isEmpty())
            options.insert(m_system->languageKey, lang);
    }
    if (!m_system->gameOptions.isEmpty()) {
        const QString code = disc::gameCode(arg("--rom")).toUpper();
        const auto game = m_system->gameOptions.constFind(code);
        if (!code.isEmpty() && game != m_system->gameOptions.constEnd()) {
            for (auto it = game->begin(); it != game->end(); ++it)
                options.insert(it.key(), it.value());
            qCInfo(lcHost) << "Options for this game" << code << *game;
        }
    }
    // As much detail as this screen shows and this computer can draw.
    const picture::Steps &steps = m_system->resolution;
    int step = -1;
    QString gpu;
    const int screenLines = arg("--display-lines").toInt();
    // This very emulator: its commit, or at least its size.
    const QString commit = QJsonDocument::fromJson(readFile(arg("--core") + QStringLiteral(".json"))).object().value(QStringLiteral("commit")).toString();
    const QString coreFile = commit.isEmpty() ? QString::number(QFileInfo(arg("--core")).size()) : commit;
    const QString learnedAs = m_system->id + u'/' + QFileInfo(m_stateDir).fileName();
    bool noGpu = false;
    if (steps.isValid()) {
        picture::Gpu kind = picture::Gpu::Integrated;
        if (m_system->preferVulkan) {
            // The one VkRenderer takes: a discrete card first.
            const QStringList cards = VkRenderer::deviceNames();
            const auto discrete = std::find_if(cards.cbegin(), cards.cend(), [](const QString &c) { return c.contains(u"(discrete"); });
            gpu = discrete != cards.cend() ? *discrete : cards.value(0);
            kind = discrete != cards.cend() ? picture::Gpu::Discrete
                   : gpu.contains(u"(integrated") ? picture::Gpu::Integrated : picture::Gpu::Software;
        } else {
            gpu = HwRenderer::probe();
            kind = picture::gpuClass(gpu);
        }
        // For testing: a computer with another card.
        if (const QByteArray as = qgetenv("EMUJI_GPU"); !as.isEmpty())
            kind = as == "discrete" ? picture::Gpu::Discrete : as == "integrated" ? picture::Gpu::Integrated : picture::Gpu::Software;
        step = picture::choose(steps, kind, screenLines, picture::recall(learnedAs, gpu, coreFile));
        noGpu = kind == picture::Gpu::Software;
        options.insert(steps.key, steps.values.at(step).second);
        if (kind != picture::Gpu::Software)
            for (auto it = m_system->withGpu.cbegin(); it != m_system->withGpu.cend(); ++it)
                options.insert(it.key(), it.value());
        qCInfo(lcHost).noquote() << "Picture:" << steps.values.at(step).first << "times the console's, on" << (gpu.isEmpty() ? QStringLiteral("no graphics card") : gpu)
                                 << "for a screen of" << screenLines << "lines";
    }
    picture::Session session;
    for (int i = 0; i + 1 < args.size(); ++i) {
        if (args.at(i) == u"--option") {
            const QByteArray kv = args.at(i + 1).toUtf8();
            if (const int eq = kv.indexOf('='); eq > 0)
                options.insert(kv.left(eq), kv.mid(eq + 1));
        }
    }
    m_core.setOptionOverrides(options);

    QString error;
    platform::setCrashActivity(QStringLiteral("loading the emulator"));
    if (!m_core.load(arg("--core"), &error)) {
        sendText(ipc::Msg::Error, error);
        return 1;
    }
    m_coreTag = tagOf(m_core, arg("--core"));
    CoreTags::remember(arg("--core"), m_coreTag);
    // Multi-disc game resumed: start on the disc that was in the console,
    // or the saved state would wake up with the wrong disc inserted.
    if (wantResume && resume::check(m_stateDir, romPath, m_coreTag) == resume::Status::Valid)
        {
        // The disc of the state itself; the file beside it for older ones.
        const QJsonValue disc = state::note(resume::statePath(m_stateDir)).value(QStringLiteral("disc"));
        m_core.setInitialDisc(disc.isDouble() ? disc.toInt() : readFile(discFile()).trimmed().toInt(), romPath);
    }
    // 3DS: Azahar plays decrypted dumps only; say so in plain words rather
    // than let the core fail with a technical message.
    if (m_system->id == u"3ds" && disc::ctrHeader(romPath).encrypted) {
        sendText(ipc::Msg::Error, tr("This 3DS game is encrypted. Azahar, the emulator Emuji uses for the 3DS, "
                                     "plays only games dumped decrypted from your own console."));
        return 1;
    }
    // A save that is there but can't be read (in use, a disk or a network
    // folder in trouble, a synced file not downloaded yet) is not a new game:
    // played like that, it would be replaced by an empty one.
    QByteArray sram;
    if (!saves::read(m_sramPath, &sram)) {
        sendText(ipc::Msg::Error, tr("The save of this game is there but can't be read, so the game was not started: "
                                     "it would have been replaced. Check the disk or the synced folder, then try again. (%1)")
                                      .arg(m_sramPath));
        return 1;
    }
    const int errorsBefore = m_core.loggedErrors();
    if (!m_core.loadGame(romPath, &error)) {
        // The core speaks of the folder it sees; the user knows Bios/<system>.
        if (!m_system->biosLink.isEmpty()) {
            const QString link = arg("--system-dir") + u'/' + m_system->biosLink;
            if (const QString target = platform::linkTarget(link); !target.isEmpty())
                error.replace(link, target);
        }
        sendText(ipc::Msg::Error, error);
        return 1;
    }
    // The core complained while loading (missing track, bad BIOS...): what
    // runs may not be the game. No resume point of it, unless it is played for
    // a while: then it is, whatever was said.
    const bool loadedWithErrors = !m_system->usualLoadErrors && m_core.loggedErrors() > errorsBefore;
    if (loadedWithErrors)
        qCWarning(lcHost) << "The core reported errors while loading: no resume point if it is closed soon";
    sendDiscs();

    m_lastSram = m_savedSram = sram;
    m_sramTaken = sram.isEmpty() || m_core.setSaveRam(sram);
    if (!m_sramTaken)
        qCWarning(lcHost) << "The core didn't take the save: the original will stay in a copy if it is rewritten";

    const bool audioOk = m_audio.open(m_core.avInfo().sampleRate);

    m_input.setHotkeyHandler([this](InputManager::Hotkey k) {
        if (k == InputManager::Hotkey::TogglePause) {
            ipc::Packet p{ipc::Msg::Hotkey};
            p.a = 1;
            send(p);
        }
    });
    m_input.setConnectionHandler([this](const QString &text) { sendText(ipc::Msg::Text, text); });
    m_input.initGamepads();

    double fps = m_core.avInfo().fps > 0 ? m_core.avInfo().fps : 60.0;
    double sampleRate = m_core.avInfo().sampleRate;
    {
        ipc::Packet p{ipc::Msg::Started};
        p.d = fps;
        p.a = step >= 0 && !noGpu ? int(std::lround(steps.values.at(step).first * 100)) : 0;
        const AvInfo av = m_core.avInfo();
        p.e = av.aspectRatio > 0 ? av.aspectRatio : (av.baseHeight > 0 ? double(av.baseWidth) / av.baseHeight : 4.0 / 3);
        send(p);
    }

    const QString autoState = resume::statePath(m_stateDir);
    // The app has checked already, and told the user; checked again here, so
    // that no caller (tests, a stale command line) can load a state into other
    // files. A point not loaded, whatever the reason, is never written over:
    // it is set aside on closing.
    const resume::Status point = resume::check(m_stateDir, romPath, m_coreTag);
    const resume::Prints prints(romPath, m_stateDir); // for the point made on closing
    bool resumed = false;
    if (wantResume && point == resume::Status::Changed)
        sendText(ipc::Msg::Text, tr("The game files have changed: starting from the beginning. The resume point stays among the game's saves."));
    if (wantResume && point == resume::Status::OtherCore) {
        qCWarning(lcHost) << "Resume point made with another version of the emulator: starting from the beginning";
        sendText(ipc::Msg::Text, tr("The emulator was updated since you left: starting from the beginning. The resume point stays among the game's saves."));
    }
    if (wantResume && point == resume::Status::Valid) {
        platform::setCrashActivity(QStringLiteral("resuming from the automatic point"));
        const QByteArray data = state::read(autoState);
        resumed = !data.isEmpty() && m_core.unserialize(data);
        if (!resumed && !data.isEmpty()) {
            m_core.run();
            resumed = m_core.unserialize(data);
        }
        qCInfo(lcHost) << (resumed ? "Resumed from the automatic point" : "Could not resume from the automatic point");
        if (resumed) {
            sendText(ipc::Msg::Text, tr("Resumed where you left off"));
        } else {
            m_core.reset(); // half a state may be in it
            sendText(ipc::Msg::Text, tr("The resume point could not be loaded: starting from the beginning. It stays among the game's saves."));
        }
    }
    // Started again for a save only this version of the emulator can read
    // (Emulator::needsOtherCore).
    bool opened = false;
    if (const QString name = m_opening; !name.isEmpty() && isPlainStateName(name)) {
        const QString made = resume::madeBy(m_stateDir, name);
        const QByteArray data = state::read(QDir(m_stateDir).filePath(name + QStringLiteral(".state")));
        platform::setCrashActivity(QStringLiteral("loading state ") + name);
        if (!data.isEmpty() && (made.isEmpty() || resume::sameCore(made, m_coreTag))) {
            opened = m_core.unserialize(data);
            if (!opened) {
                m_core.run();
                opened = m_core.unserialize(data);
            }
            if (!opened)
                m_core.reset(); // half a state may be in it
        }
        qCInfo(lcHost) << (opened ? "State loaded" : "State not loaded") << name << made;
        sendText(ipc::Msg::Text, opened ? tr("Save loaded, with the version of the emulator that made it") : tr("This save could not be loaded"));
    }
    // A game that came back from its point is running, whatever was said while
    // it loaded.
    const bool doubtful = loadedWithErrors && !resumed && !opened;
    platform::setCrashActivity(QStringLiteral("game"));

    // Last, so that no other message covers it.
    if (m_core.hardwareRenderFailed()) {
        qCWarning(lcHost).noquote() << "Hardware rendering not available:" << m_core.hardwareRenderError();
        sendText(ipc::Msg::Text, tr("The graphics card could not be used (%1): the picture will be low resolution.")
                                     .arg(m_core.hardwareRenderError()));
    }

    // --- main loop -----------------------------------------------------------
    auto frameTimeFor = [](double rate) {
        return std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(1.0 / rate));
    };
    auto frameTime = frameTimeFor(fps);
    auto nextFrame = clock::now();
    bool wasPaused = false;
    bool wasFast = false;
    bool wasVsync = false;
    int frameCounter = 0;
    struct {
        clock::time_point since = clock::now(), last = clock::now();
        int frames = 0;
        double worstGap = 0, runTotal = 0, worstRun = 0;
    } perf;
    bool warm = false;
    // Fast forward: the audio is squeezed by the speed the emulator really
    // reaches, up to kFastForwardSpeed. Squeezed by 4 while the game only
    // manages 1.5x, it runs out every second (sound comes and goes).
    double ffTempo = kFastForwardSpeed;
    int ffFrames = 0;
    auto ffSince = clock::now();

    while (!m_stop) {
        pump(0);
        if (m_stop)
            break;

        if (m_paused) {
            if (!wasPaused) {
                m_audio.setPaused(true);
                wasPaused = true;
                // The buttons that paused (or were held in game) don't count
                // as menu presses until released.
                m_navigation.reset();
            }
            m_input.poll();
            // Asked for a button (the controls' window): it isn't for the menu.
            if (m_padCapture.on()) {
                const int button = m_padCapture.update(m_input.pressedButtons());
                m_navigation.reset();
                if (button >= 0) {
                    ipc::Packet p{ipc::Msg::Hotkey};
                    p.a = 3;
                    p.b = button;
                    send(p);
                }
            }
            // The pause menu with the controller: keys for the app.
            for (const int key : m_navigation.update(m_input.navigationBits(),
                                                     std::chrono::duration_cast<std::chrono::milliseconds>(
                                                         clock::now().time_since_epoch()).count())) {
                ipc::Packet p{ipc::Msg::Hotkey};
                p.a = 2;
                p.b = key;
                send(p);
            }
            pump(10);
            m_pendingTicks = 0;
            nextFrame = clock::now();
            continue;
        }
        if (wasPaused) {
            m_audio.clear();
            m_audio.setPaused(false);
            wasPaused = false;
            perf = {};
            perf.since = perf.last = clock::now();
        }

        if (const bool held = m_input.fastForward(); held != m_padFast) {
            m_padFast = held;
            ipc::Packet p{ipc::Msg::Hotkey};
            p.a = 4;
            p.b = held;
            send(p);
        }
        m_fast = m_keyFast || m_padFast;
        if (m_fast != wasFast) {
            qCInfo(lcHost) << (m_fast ? "Fast forward on" : "Fast forward off");
            platform::setCrashActivity(m_fast ? QStringLiteral("game, fast forward") : QStringLiteral("game"));
            m_core.setFastForwarding(m_fast);
            ffTempo = kFastForwardSpeed;
            ffFrames = 0;
            ffSince = clock::now();
            m_audio.setSpeed(m_fast ? ffTempo : 1.0);
            if (!m_fast)
                m_audio.clear();
            nextFrame = clock::now();
            wasFast = m_fast;
            perf = {};
            perf.since = perf.last = clock::now();
        }

        // Vsync: one core frame per presented frame, when the display runs at
        // (nearly) the core's rate and the app is really presenting at that
        // rate. Otherwise audio is the clock, as before.
        const double tickHz = measuredTickHz();
        const bool ticksAlive = std::chrono::duration<double>(clock::now() - m_lastTick).count() < 0.1;
        const bool vsync = !m_fast && m_displayHz > 0 && ticksAlive && std::abs(m_displayHz / fps - 1.0) < 0.02
            && std::abs(tickHz / m_displayHz - 1.0) < 0.03;
        if (vsync != wasVsync) {
            m_audio.setRateCorrection(vsync ? tickHz / fps : 1.0);
            ipc::Packet p{ipc::Msg::Pacing};
            p.a = vsync ? 1 : 0;
            send(p);
            qCInfo(lcHost) << (vsync ? "Vsync on at" : "Vsync off, audio clock;") << tickHz << "Hz";
            wasVsync = vsync;
            nextFrame = clock::now();
        }
        if (vsync) {
            if (m_pendingTicks == 0) {
                pump(20); // wait for the next presented frame
                continue;
            }
            --m_pendingTicks;
            // Follow small drifts of the real refresh rate.
            if (frameCounter % 60 == 0)
                m_audio.setRateCorrection(tickHz / fps);
        }

        m_input.poll();
        const auto runStart = clock::now();
        m_core.run();
        // A game that goes from 60 to 50 Hz (most European PlayStation 2 ones
        // do, after the console's own screen) or back: everything that keeps
        // time follows. Whether the screen still sets the pace is looked at
        // again before the next frame.
        if (const AvInfo av = m_core.avInfo(); av.fps > 1 && av.fps < 1000 && std::abs(av.fps - fps) > 1e-6) {
            qCInfo(lcHost) << "The game goes from" << fps << "to" << av.fps << "frames a second";
            fps = av.fps;
            frameTime = frameTimeFor(fps);
            nextFrame = clock::now();
            ffFrames = 0;
            ffSince = nextFrame;
            if (vsync)
                m_audio.setRateCorrection(tickHz / fps);
        }
        if (const double rate = m_core.avInfo().sampleRate; rate >= 1000 && rate != sampleRate) {
            qCInfo(lcHost) << "Game audio from" << sampleRate << "to" << rate << "Hz";
            sampleRate = rate;
            m_audio.setSourceRate(rate);
        }
        // For bug reports (emuji-core.log): every 10 s, the frame rate, the
        // slowest frame, the time the emulator itself took and audio gaps.
        {
            const auto runEnd = clock::now();
            const double runMs = std::chrono::duration<double, std::milli>(runEnd - runStart).count();
            const double gapMs = std::chrono::duration<double, std::milli>(runEnd - perf.last).count();
            perf.last = runEnd;
            ++perf.frames;
            perf.worstGap = std::max(perf.worstGap, gapMs);
            perf.runTotal += runMs;
            perf.worstRun = std::max(perf.worstRun, runMs);
            const double span = std::chrono::duration<double>(runEnd - perf.since).count();
            if (span >= 10.0) {
                if (!m_fast && std::exchange(warm, true)) // (not the first seconds: everything is loading)
                    session.add(perf.frames / span / fps, perf.runTotal / perf.frames * fps / 1000);
                if (!m_fast)
                    qCInfo(lcHost, "Performance: %.1f fps, slowest frame %.0f ms, emulator %.1f ms on average (max %.0f), audio gaps %d",
                           perf.frames / span, perf.worstGap, perf.runTotal / perf.frames, perf.worstRun,
                           m_audio.takeUnderruns());
                perf = {};
                perf.since = perf.last = runEnd;
            }
        }

        if (m_fast && audioOk) {
            ++ffFrames;
            const double elapsed = std::chrono::duration<double>(clock::now() - ffSince).count();
            if (elapsed >= 0.25) {
                const double reached = ffFrames / (elapsed * fps);
                const double target = AudioOutput::kTargetMs;
                const double queued = m_audio.queuedMs();
                if (queued < target * 0.5)
                    // Running dry: squeeze clearly less than what we reach,
                    // so the queue fills up again.
                    ffTempo = std::clamp(reached * 0.9, 1.0, double(kFastForwardSpeed));
                else if (queued > target * 1.5)
                    // Plenty queued: the emulator is held back, try a bit faster.
                    ffTempo = std::min(double(kFastForwardSpeed), ffTempo * 1.05);
                m_audio.setSpeed(ffTempo);
                qCDebug(lcHost) << "Fast forward:" << reached << "x reached, audio" << ffTempo << "x, queued"
                                << queued << "ms, gaps" << m_audio.takeUnderruns();
                ffFrames = 0;
                ffSince = clock::now();
            }
        }

        if (++frameCounter % 300 == 0)
            saveSram();

        if (vsync)
            continue;
        if (audioOk) {
            const auto deadline = clock::now() + std::chrono::milliseconds(100);
            while (m_audio.queuedMs() > AudioOutput::kTargetMs && clock::now() < deadline && !m_stop) {
                pump(0);
                std::this_thread::sleep_for(std::chrono::microseconds(500));
            }
        } else {
            nextFrame += m_fast ? frameTime / kFastForwardSpeed : frameTime;
            const auto now = clock::now();
            if (nextFrame < now - frameTime * 4)
                nextFrame = now;
            std::this_thread::sleep_until(nextFrame);
        }
    }

    if (step >= 0) {
        const picture::Learned before = picture::recall(learnedAs, gpu, coreFile);
        const picture::Learned after = session.lesson(steps, step, screenLines, before);
        if (after.scale != before.scale || after.ceiling != before.ceiling || after.settled != before.settled) {
            picture::remember(learnedAs, gpu, coreFile, after);
            qCInfo(lcHost) << "Picture: next time" << after.scale << "times the console's";
        }
    }

    // --- shutdown: never lose progress -----------------------------------
    platform::setCrashActivity(QStringLiteral("closing the game"));
    // The game's own save first: it is small, and matters most when there is
    // little room left.
    m_sramFailed = false; // said again: this is the last chance to know
    bool allSaved = saveSram();
    constexpr int kSurelyPlayed = 60; // seconds
    const bool noPoint = doubtful && frameCounter < kSurelyPlayed * fps;
    if (noPoint && m_system->saveStates)
        sendText(ipc::Msg::Text, tr("No resume point was made: the emulator reported a problem while loading the game, and it was closed soon after."));
    const QByteArray raw = noPoint ? QByteArray() : m_core.serialize();
    // The emulator has done its part: from here on it is only a matter of
    // writing, and a slow disk gets the time it needs.
    send(ipc::Packet{ipc::Msg::Saving});
    if (!raw.isEmpty()) {
        const int disc = m_core.discCount() > 1 ? m_core.discIndex() : -1;
        const QByteArray manifest = resume::build(romPath, m_coreTag, &prints);
        const QByteArray picture = m_core.lastFrame().isNull() ? QByteArray() : png(m_core.lastFrame());
        const QByteArray file = state::pack(raw, resume::noteFor(m_coreTag, manifest, disc), picture);
        QList<saves::File> beside{{resume::manifestPath(m_stateDir), manifest}};
        if (!picture.isEmpty())
            beside.append({QDir(m_stateDir).filePath(QStringLiteral("auto.png")), picture});
        if (disc >= 0)
            beside.append({discFile(), QByteArray::number(disc)});
        // The one there gives way only when the new one is whole on disk; if
        // it can't be moved, the new one goes beside it.
        bool moved = true;
        const bool ok = !file.isEmpty()
                        && (saves::writeWith({autoState, file}, beside, [&] { return moved = keepOldPoint(point, resumed, wantResume); })
                            || (!moved && saves::writeWith({QDir(m_stateDir).filePath(resume::newStateName("save-") + QStringLiteral(".state")), file})));
        if (!ok) {
            allSaved = false;
            qCWarning(lcHost) << "Resume point not written: the previous one stays";
            sendText(ipc::Msg::Text, tr("The resume point could not be saved: the disk may be full. The one from before, if any, is still there."));
        }
    }
    // Nothing left to do: the app may stop waiting for the emulator's own
    // shutdown (RPCS3's takes seconds).
    ipc::Packet done{ipc::Msg::Saved};
    done.a = allSaved ? 0 : 1;
    send(done);
    m_audio.close();
    m_input.shutdownGamepads();
    m_core.unloadGame();
    return 0;
}

} // namespace

int runCoreTag(const QStringList &args)
{
    auto arg = [&args](const char *name) { return args.value(args.indexOf(QLatin1String(name)) + 1); };
    LibretroCore core;
    core.setSystemDirectory(arg("--system-dir")); // some look at it while starting
    core.setSaveDirectory(QDir::tempPath());
    QString error;
    if (!core.load(arg("--core-tag"), &error)) {
        qCWarning(lcHost) << error;
        return 1;
    }
    return writeWhole(arg("--output"), tagOf(core, arg("--core-tag")).toUtf8()) ? 0 : 1;
}

int runCoreHost(const QStringList &args)
{
    // The frame loop waits in 0.5 ms steps: sleeps must be that fine (Windows).
    platform::FineTimers fineTimers;
#ifndef _WIN32
    // Closing the terminal, Ctrl+C, the end of the session reach this process
    // too. The app is the one that answers, by asking for the game to be saved;
    // and if the app is gone, so is the channel, which ends the game as well.
    for (const int sig : {SIGHUP, SIGINT, SIGTERM})
        std::signal(sig, SIG_IGN);
#endif
    // UI language for the messages we send.
    const int li = args.indexOf(QStringLiteral("--language"));
    QTranslator translator;
    if (li >= 0 && li + 1 < args.size()
        && translator.load(QStringLiteral(":/i18n/emuji_%1.qm").arg(args.at(li + 1))))
        QCoreApplication::installTranslator(&translator);

    ipc::Channel channel;
    void *frames = nullptr;
    if (!ipc::openHostSide(args, &channel, &frames))
        return 3;
    Host host(channel, frames);
    const int rc = host.run(args);
    ipc::closeHostSide(&channel, frames);
    return rc;
}

} // namespace emuji
