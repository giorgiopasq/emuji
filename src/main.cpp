// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - entry point.
//
//   emuji [game]                 open the player (optionally with a game)
//   emuji --selftest game [-n N] [-o frame.png]
//                                headless check: runs N frames, writes the
//                                last frame, verifies save-state determinism
#include <cstdlib>
#include <QSettings>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QFont>
#include <QFontDatabase>
#include <QPalette>
#include <QQmlApplicationEngine>
#include <QNetworkProxyFactory>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>

#include <QFileOpenEvent>
#include <QSocketNotifier>
#include <QSysInfo>
#include <QTimer>

#include <csignal>
#include <QFile>
#include <QMutex>
#include <QStandardPaths>

#include <cstdio>
#include <functional>
#ifndef _WIN32
#include <sys/socket.h>
#include <unistd.h>
#else
// Lean: windows.h's COM headers define "interface", a name Emuji uses.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#undef interface
#endif

#include "app/FolderMover.h"
#include "app/AltTapFilter.h"
#include "app/Settings.h"
#include "app/SingleInstance.h"
#include "app/UpdateNotice.h"
#include "app/BugReport.h"
#include "library/CoverImageProvider.h"
#include "library/GameImporter.h"
#include "core/Background.h"
#include "core/Platform.h"
#include "core/OldCores.h"
#include "core/CoreTags.h"
#include "core/CoreDownloader.h"
#include "core/CoreHost.h"
#include "core/Emulator.h"
#include "core/LibretroCore.h"
#include "core/SystemCatalog.h"
#include "library/LibraryModel.h"
#include "library/SbiFetcher.h"
#include "saves/SaveKeeper.h"
#include "input/GamepadNavigator.h"

using namespace emuji;

namespace {

// A log file that a user can send with a bug report, new at each start:
// emuji.log in Emuji's data folder (%LOCALAPPDATA%\\emuji on Windows,
// ~/.local/share/emuji on Linux). On Windows Emuji has no console, so the log
// is the only place for Qt's messages; elsewhere they also go to the terminal.
QString g_logPath;
QStringList g_warnings;
QtMessageHandler g_previousHandler = nullptr;

void logToFile(QtMsgType type, const QMessageLogContext &context, const QString &msg)
{
    {
        static QMutex mutex;
        QMutexLocker lock(&mutex);
        if (type != QtDebugMsg && g_warnings.size() < 12)
            g_warnings << msg;
        QFile f(g_logPath);
        if (!g_logPath.isEmpty() && f.open(QIODevice::Append | QIODevice::Text)) {
            const QString category = context.category && qstrcmp(context.category, "default") != 0
                                         ? QString::fromLatin1(context.category) + QStringLiteral(": ")
                                         : QString();
            f.write((category + msg + u'\n').toUtf8());
        }
    }
#ifndef _WIN32
    if (g_previousHandler)
        g_previousHandler(type, context, msg);
#endif
    if (type == QtFatalMsg)
        abort();
}

// The app writes emuji.log; the emulator process (one per game) writes
// emuji-core.log, with what the emulator itself reports.
void startLog(const char *name = "emuji.log")
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/emuji");
    QDir().mkpath(dir);
    g_logPath = dir + u'/' + QLatin1String(name);
    QFile::remove(g_logPath);
    g_previousHandler = qInstallMessageHandler(logToFile);
    // A crash, in Emuji or in an emulator, leaves its last line here.
    platform::installCrashLog(g_logPath);
}

#ifdef _WIN32
void startFailed()
{
    if (qEnvironmentVariableIsSet("EMUJI_SMOKE_TEST"))
        return;
    const QString text = QStringLiteral("Emuji could not start.\n\n") + g_warnings.join(u'\n')
        + QStringLiteral("\n\nLog: ") + QDir::toNativeSeparators(g_logPath)
        + QStringLiteral("\nPlease report it: https://github.com/giorgiopasq/emuji/issues");
    MessageBoxW(nullptr, reinterpret_cast<LPCWSTR>(text.utf16()), L"Emuji", MB_OK | MB_ICONERROR);
}
#endif

#ifndef _WIN32
// SIGTERM / SIGINT (logout, shutdown, Ctrl+C) quit cleanly, so the game is
// saved exactly like when the window is closed. (Windows: logging off closes
// the window, which saves the same way.)
int g_signalFd[2] = {-1, -1};

void onSignal(int)
{
    const char c = 1;
    [[maybe_unused]] auto r = ::write(g_signalFd[0], &c, 1);
}

void installQuitOnSignal(QCoreApplication &app)
{
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_signalFd) != 0)
        return;
    auto *notifier = new QSocketNotifier(g_signalFd[1], QSocketNotifier::Read, &app);
    QObject::connect(notifier, &QSocketNotifier::activated, &app, [notifier] {
        char c;
        [[maybe_unused]] auto r = ::read(g_signalFd[1], &c, 1);
        notifier->setEnabled(false);
        QCoreApplication::quit();
    });
    struct sigaction sa {};
    sa.sa_handler = onSignal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    sigaction(SIGTERM, &sa, nullptr);
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGHUP, &sa, nullptr);
}
#else
void installQuitOnSignal(QCoreApplication &) {}
#endif

int runSelfTest(const QString &romPath, int frames, const QString &outPng, const QStringList &extraOptions)
{
    QTextStream out(stdout);
    const QFileInfo fi(romPath);
    const SystemDef *system = SystemCatalog::instance().forFile(romPath);
    if (!system) {
        out << "FAIL: unknown system for ." << fi.suffix() << Qt::endl;
        return 2;
    }
    if (const QString bios = SystemCatalog::biosProblem(*system); !bios.isEmpty()) {
        out << "FAIL: " << bios << Qt::endl;
        return 3;
    }
    QString stem;
    const QString corePath = SystemCatalog::findCore(*system, &stem);
    if (corePath.isEmpty()) {
        out << "FAIL: no core for " << system->name << Qt::endl;
        return 2;
    }

    LibretroCore core;
    QImage last;
    size_t audioFrames = 0;
    LibretroCore::Host host;
    host.onFrame = [&](const QImage &f) { last = f.copy(); };
    host.onAudio = [&](const int16_t *, size_t n) { audioFrames += n; };
    host.onInputState = [](unsigned, unsigned, unsigned, unsigned) -> int16_t { return 0; };
    core.setHost(host);
    core.setSystemDirectory(Paths::systemDir(*system));
    core.setSharedContextAllowed(system->hwSharedContext);
    core.setPortDevice(system->portDevice);
    core.setSaveDirectory(QDir::tempPath());
    QHash<QByteArray, QByteArray> options = system->options;
    for (const QString &kv : extraOptions) // --option key=value, as the app passes them
        if (const int eq = kv.indexOf(u'='); eq > 0)
            options.insert(kv.left(eq).toUtf8(), kv.mid(eq + 1).toUtf8());
    core.setOptionOverrides(options);

    QString error;
    if (!core.load(corePath, &error) || !core.loadGame(romPath, &error)) {
        out << "FAIL: " << error << Qt::endl;
        return 1;
    }
    const AvInfo av = core.avInfo();
    out << "system=" << system->id << " core=" << stem << " (" << core.coreInfo().libraryName << ' '
        << core.coreInfo().libraryVersion << ") geometry=" << av.baseWidth << 'x' << av.baseHeight
        << " aspect=" << av.aspectRatio << " fps=" << av.fps << " rate=" << av.sampleRate << Qt::endl;

    for (int i = 0; i < frames; ++i)
        core.run();
    if (last.isNull()) {
        out << "FAIL: the core produced no picture" << Qt::endl;
        return 1;
    }
    const double expectedAudio = av.fps > 0 ? av.sampleRate * frames / av.fps : 0;
    out << "frames=" << frames << " last=" << last.width() << 'x' << last.height() << " audio="
        << audioFrames << " (expected ~" << qRound(expectedAudio) << ')' << Qt::endl;
    if (!outPng.isEmpty())
        last.save(outPng);

    // Save-state determinism: state -> run 120 -> A; restore -> run 120 -> B; A must equal B.
    const QByteArray state = core.serialize();
    if (state.isEmpty()) {
        out << "WARN: the core does not support quick saves" << Qt::endl;
        return 0;
    }
    for (int i = 0; i < 120; ++i)
        core.run();
    const QImage a = last;
    if (!core.unserialize(state)) {
        out << "FAIL: unserialize refused" << Qt::endl;
        return 1;
    }
    for (int i = 0; i < 120; ++i)
        core.run();
    const bool same = (a == last);
    out << "savestate=" << state.size() << " bytes, deterministic restore: " << (same ? "OK" : "DIFFERENT")
        << Qt::endl;
    return same ? 0 : 1;
}

} // namespace

int main(int argc, char *argv[])
{
    // Core host: the child process that runs a game (see Emulator / CoreHost).
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--core-tag") == 0) {
            QCoreApplication host(argc, argv);
            return runCoreTag(QCoreApplication::arguments());
        }
        if (qstrcmp(argv[i], "--core-host") == 0) {
            QCoreApplication host(argc, argv);
            QCoreApplication::setOrganizationName(QStringLiteral("emuji"));
            QCoreApplication::setApplicationName(QStringLiteral("emuji"));
            startLog("emuji-core.log");
            return runCoreHost(QCoreApplication::arguments());
        }
    }

    // Self-test runs without any window.
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--selftest") == 0) {
            // (Unless told: the packages for Windows and macOS have no "offscreen".)
            if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
                qputenv("QT_QPA_PLATFORM", "offscreen");
            break;
        }
    }

    // QApplication, not QGuiApplication: with it the desktop's own dialogs
    // (KDE's file dialog, through the Plasma integration) replace Qt Quick's
    // fallback ones, with the desktop's look and multiple selection.
    QApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("emuji"));
    QGuiApplication::setApplicationName(QStringLiteral("emuji"));
    QGuiApplication::setApplicationVersion(QStringLiteral(EMUJI_VERSION));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Emuji"));
    QGuiApplication::setDesktopFileName(QStringLiteral("io.github.emuji.Emuji"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Emuji - emulation for the Linux desktop"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption selftest(QStringLiteral("selftest"), QStringLiteral("Headless check of a game"));
    QCommandLineOption frames({QStringLiteral("n"), QStringLiteral("frames")}, QStringLiteral("Frames to run"),
                              QStringLiteral("N"), QStringLiteral("600"));
    QCommandLineOption output({QStringLiteral("o"), QStringLiteral("output")},
                              QStringLiteral("PNG of the last frame"), QStringLiteral("file"));
    QCommandLineOption noResume(QStringLiteral("no-resume"), QStringLiteral("Do not resume the last session"));
    QCommandLineOption coreOption(QStringLiteral("option"), QStringLiteral("Core option, for testing (also with --selftest); repeat for more"), QStringLiteral("key=value"));
    // Packaging check (CI): download a system's emulator from emuji-cores and
    // load it, as the first use of that system would.
    QCommandLineOption fetchCore(QStringLiteral("fetch-core"), QStringLiteral("Download and load a system's emulator (check)"),
                                 QStringLiteral("system"));
    fetchCore.setFlags(QCommandLineOption::HiddenFromHelp);
    // Packaging check (CI): look a PlayStation disc's name up in Redump's
    // LibCrypt pack; exit 0 if its .sbi was found.
    QCommandLineOption fetchSbi(QStringLiteral("fetch-sbi"), QStringLiteral("Look up a PlayStation disc's LibCrypt data (check)"),
                                QStringLiteral("disc"));
    fetchSbi.setFlags(QCommandLineOption::HiddenFromHelp);
    // Packaging check (CI): fetch a console's system software from Sony.
    QCommandLineOption fetchFirmware(QStringLiteral("fetch-firmware"), QStringLiteral("Download a console's system software (check)"),
                                     QStringLiteral("system"));
    fetchFirmware.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOptions({selftest, frames, output, noResume, coreOption, fetchCore, fetchSbi, fetchFirmware});
    parser.addPositionalArgument(QStringLiteral("game"), QStringLiteral("Game file to start"));
    parser.process(app);

    const QStringList args = parser.positionalArguments();

    // Emuji already open: the game goes to its window. Before the log, which
    // is the other's. (The checks from the command line are nobody's business.)
    SingleInstance instance;
    if (![&] {
            for (const auto *check : {&selftest, &fetchCore, &fetchSbi, &fetchFirmware})
                if (parser.isSet(*check))
                    return true;
            return instance.acquire(args.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(args.first()).absoluteFilePath()),
                                    !parser.isSet(noResume));
        }())
        return 0;

    startLog();
    qInfo("Emuji %s, Qt %s, %s", EMUJI_VERSION, qVersion(), qPrintable(QSysInfo::prettyProductName()));
    // The interface font, shipped with Emuji: Outfit (SIL OFL 1.1, see
    // data/fonts/OFL.txt), as in Heroic 3. One file per weight, medium for
    // text, so the interface reads bolder than the desktop's.
    // EMUJI_FONT=a.ttf:b.ttf tries others.
    {
        QStringList files;
        const QString env = qEnvironmentVariable("EMUJI_FONT");
        if (!env.isEmpty())
            files = env.split(u':', Qt::SkipEmptyParts);
        else
            for (const QString &f : QDir(QStringLiteral(":/emuji/data/fonts")).entryList({QStringLiteral("*.ttf")}))
                files << QStringLiteral(":/emuji/data/fonts/") + f;
        QString family;
        for (const QString &f : std::as_const(files)) {
            const int id = QFontDatabase::addApplicationFont(f);
            if (id >= 0 && family.isEmpty() && !QFontDatabase::applicationFontFamilies(id).isEmpty())
                family = QFontDatabase::applicationFontFamilies(id).first();
        }
        const QFont desktop = QGuiApplication::font();
        Settings::setFonts(desktop, desktop);
        if (!family.isEmpty()) {
            QFont font(family);
            // Outfit has a small x-height: a tenth larger than the desktop's
            // font reads the same size.
            font.setPointSizeF(QGuiApplication::font().pointSizeF() * 1.1);
            font.setWeight(QFont::Medium);
            QGuiApplication::setFont(font);
            Settings::setFonts(desktop, font);
        }
    }
    QGuiApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("io.github.emuji.Emuji"),
                                                    QIcon(QStringLiteral(":/emuji/data/icons/io.github.emuji.Emuji-256.png"))));

    if (parser.isSet(selftest)) {
        if (args.isEmpty())
            parser.showHelp(2);
        return runSelfTest(args.first(), parser.value(frames).toInt(), parser.value(output), parser.values(coreOption));
    }

    if (parser.isSet(fetchSbi)) {
        const QString disc = parser.value(fetchSbi);
        SbiFetcher fetcher;
        QObject::connect(&fetcher, &SbiFetcher::finished, &app, [] { QCoreApplication::quit(); });
        fetcher.lookup(disc, QString());
        app.exec();
        bool ok = !SbiFetcher::discsOf(disc).isEmpty();
        for (const QString &d : SbiFetcher::discsOf(disc))
            ok = ok && QFileInfo::exists(SbiFetcher::sbiPathFor(d));
        qInfo("%s: %s", qPrintable(SbiFetcher::sbiPathFor(disc)), ok ? "written" : "not found");
        return ok ? 0 : 1;
    }

    if (parser.isSet(fetchFirmware)) {
        const SystemDef *system = SystemCatalog::instance().byId(parser.value(fetchFirmware));
        if (!system)
            return 2;
        CoreDownloader downloader;
        int result = 1;
        QObject::connect(&downloader, &CoreDownloader::finished, &app, [&](bool ok, const QString &error, const QString &) {
            const QString problem = SystemCatalog::biosProblem(*system);
            if (!ok)
                qCritical("firmware download failed: %s", qPrintable(error));
            else if (!problem.isEmpty())
                qCritical("still missing: %s", qPrintable(problem));
            else {
                qInfo("%s: system software in %s", qPrintable(system->id), qPrintable(Paths::biosDir(*system)));
                result = 0;
            }
            QCoreApplication::quit();
        });
        downloader.downloadFirmware(system->id, QString());
        app.exec();
        return result;
    }

    if (parser.isSet(fetchCore)) {
        const QString id = parser.value(fetchCore);
        const SystemDef *system = SystemCatalog::instance().byId(id);
        if (!system) {
            qCritical("unknown system %s", qPrintable(id));
            return 2;
        }
        CoreDownloader downloader;
        int result = 1;
        QObject::connect(&downloader, &CoreDownloader::finished, &app,
                         [&](bool ok, const QString &error, const QString &) {
            if (!ok) {
                qCritical("download failed: %s", qPrintable(error));
            } else {
                const QString path = SystemCatalog::findCore(*system);
                // Set up as a game would be (some cores read these while loading).
                LibretroCore core;
                core.setSystemDirectory(Paths::systemDir(*system));
                core.setSaveDirectory(QDir::tempPath());
                core.setPortDevice(system->portDevice);
                QString loadError;
                if (path.isEmpty() || !core.load(path, &loadError))
                    qCritical("could not load %s: %s", qPrintable(path), qPrintable(loadError));
                else {
                    qInfo("%s: %s loaded", qPrintable(id), qPrintable(path));
                    result = 0;
                }
            }
            QCoreApplication::quit();
        });
        downloader.download(id, QString());
        app.exec();
        return result;
    }

    // Does the desktop use dark colours? Asked before we install our palette.
    const bool systemDark = QGuiApplication::palette().color(QPalette::Window).lightness() < 128;

    // One look everywhere (Fusion + our palette, dark or light from QML);
    // menus and dialogs match the library. QT_QUICK_CONTROLS_STYLE still wins if set.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        QQuickStyle::setStyle(QStringLiteral("Fusion"));
    {
        QPalette p;
        const QColor bg(0x15, 0x17, 0x1b), surface(0x23, 0x26, 0x2d), text(0xec, 0xef, 0xf4);
        p.setColor(QPalette::Window, QColor(0x1b, 0x1e, 0x23));
        p.setColor(QPalette::WindowText, text);
        p.setColor(QPalette::Base, surface);
        p.setColor(QPalette::AlternateBase, bg);
        p.setColor(QPalette::Text, text);
        p.setColor(QPalette::Button, surface);
        p.setColor(QPalette::ButtonText, text);
        p.setColor(QPalette::ToolTipBase, surface);
        p.setColor(QPalette::ToolTipText, text);
        p.setColor(QPalette::PlaceholderText, QColor(0x9a, 0xa1, 0xad));
        p.setColor(QPalette::Highlight, QColor(0xf5, 0xc5, 0x18));
        p.setColor(QPalette::HighlightedText, bg);
        p.setColor(QPalette::Light, QColor(0x3a, 0x3f, 0x48));
        p.setColor(QPalette::Midlight, QColor(0x30, 0x34, 0x3c));
        p.setColor(QPalette::Mid, QColor(0x2f, 0x33, 0x3b));
        p.setColor(QPalette::Dark, QColor(0x10, 0x12, 0x15));
        p.setColor(QPalette::Shadow, Qt::black);
        p.setColor(QPalette::Disabled, QPalette::Text, QColor(0x6b, 0x71, 0x7c));
        p.setColor(QPalette::Disabled, QPalette::ButtonText, QColor(0x6b, 0x71, 0x7c));
        p.setColor(QPalette::Disabled, QPalette::WindowText, QColor(0x6b, 0x71, 0x7c));
        QGuiApplication::setPalette(p);
    }

    // Honour the desktop / environment proxy settings for downloads.
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    FolderMover::recover(); // before anything looks at the folder
    Settings settings;
    settings.setSystemPrefersDark(systemDark);
    settings.applyStartupLanguage();
    Emulator emulator;
    auto applyKeyMaps = [&] {
        emulator.setKeyMaps({{QStringLiteral("nintendo"), settings.joypadKeyMap(QStringLiteral("nintendo"))},
                             {QStringLiteral("playstation"), settings.joypadKeyMap(QStringLiteral("playstation"))}});
    };
    applyKeyMaps();
    QObject::connect(&settings, &Settings::keyBindingsChanged, &emulator, applyKeyMaps);
    auto applyPadMaps = [&] {
        emulator.setPadMaps({{QStringLiteral("nintendo"), settings.padMap(QStringLiteral("nintendo"))},
                             {QStringLiteral("playstation"), settings.padMap(QStringLiteral("playstation"))}});
    };
    applyPadMaps();
    QObject::connect(&settings, &Settings::padBindingsChanged, &emulator, applyPadMaps);
    emulator.setLanguage(settings.language());
    // Testing only, no menu: emuji --option "pcsx2_deinterlace_mode=Blend TFF"
    // wins over the catalog and the settings for this run.
    for (const QString &kv : parser.values(coreOption)) {
        const qsizetype eq = kv.indexOf(u'=');
        if (eq > 0)
            emulator.setOption(kv.left(eq), kv.mid(eq + 1));
    }
    QObject::connect(&settings, &Settings::languageChanged, &emulator, [&] { emulator.setLanguage(settings.language()); });
    LibraryModel library;
    SaveKeeper keeper;
    // Saves are moved by one at a time: a game, the library, or the keeper.
    auto savesInUse = [&] { library.setPlaying(emulator.running() || keeper.working()); };
    QObject::connect(&emulator, &Emulator::runningChanged, &library, savesInUse);
    QObject::connect(&keeper, &SaveKeeper::workingChanged, &library, savesInUse);
    savesInUse();
    // Once the library knows whose the saves are.
    QObject::connect(&library, &LibraryModel::identified, &keeper, &SaveKeeper::syncNow, Qt::ConnectionType(Qt::SingleShotConnection));
    QObject::connect(&settings, &Settings::languageChanged, &library, &LibraryModel::languageChanged);
    CoreDownloader coreDownloader;
    SbiFetcher sbiFetcher;
    GamepadNavigator gamepadNavigator;
    GameImporter importer;
    FolderMover mover(&settings, &library, &keeper);
    coreDownloader.checkUpdates();
    background::run([] { OldCores::learn(CoreTags::hostBinary()); });
    library.setCoverFetching(settings.autoCovers());
    QObject::connect(&settings, &Settings::autoCoversChanged, &library,
                     [&] { library.setCoverFetching(settings.autoCovers()); });
    BugReport bugReport(&settings, &library, QUrl(QStringLiteral("https://report.emuji.org/")));
    UpdateNotice updateNotice(&settings, QStringLiteral(EMUJI_VERSION),
                              QUrl(qEnvironmentVariable("EMUJI_RELEASES", QStringLiteral("https://api.github.com/repos/giorgiopasq/emuji/releases?per_page=10"))));
    if (settings.onboardingDone() && !qEnvironmentVariableIsSet("EMUJI_SMOKE_TEST"))
        updateNotice.check();
    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("cover"), new CoverImageProvider); // the engine owns it
    settings.attachEngine(&engine);
    engine.setInitialProperties({
        {QStringLiteral("emulator"), QVariant::fromValue(&emulator)},
        {QStringLiteral("settings"), QVariant::fromValue(&settings)},
        {QStringLiteral("library"), QVariant::fromValue(&library)},
        {QStringLiteral("mover"), QVariant::fromValue(&mover)},
        {QStringLiteral("importer"), QVariant::fromValue(&importer)},
        {QStringLiteral("coreDownloader"), QVariant::fromValue(&coreDownloader)},
        {QStringLiteral("sbiFetcher"), QVariant::fromValue(&sbiFetcher)},
        {QStringLiteral("navigator"), QVariant::fromValue(&gamepadNavigator)},
        {QStringLiteral("bugReport"), QVariant::fromValue(&bugReport)},
        {QStringLiteral("updateNotice"), QVariant::fromValue(&updateNotice)},
        {QStringLiteral("keeper"), QVariant::fromValue(&keeper)},
    });
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.addImportPath(QStringLiteral("qrc:/"));
#ifdef __APPLE__
    // A game opened from the Finder comes as an event, not on the command line.
    struct OpenedFiles : QObject {
        std::function<void(const QString &)> open;
        bool eventFilter(QObject *to, QEvent *e) override
        {
            if (e->type() != QEvent::FileOpen)
                return QObject::eventFilter(to, e);
            open(static_cast<QFileOpenEvent *>(e)->file());
            return true;
        }
    } openedFiles;
    openedFiles.open = [&](const QString &file) {
        if (!file.isEmpty() && settings.onboardingDone() && !engine.rootObjects().isEmpty())
            QMetaObject::invokeMethod(engine.rootObjects().first(), "openedAgain", Q_ARG(QVariant, QDir::cleanPath(file)), Q_ARG(QVariant, true));
    };
    app.installEventFilter(&openedFiles);
#endif
#ifdef _WIN32
    // Qt's QML modules travel beside Emuji.exe (qml\), wherever it is unpacked.
    engine.addImportPath(QCoreApplication::applicationDirPath() + QStringLiteral("/qml"));
#endif
    engine.load(QUrl(QStringLiteral("qrc:/Emuji/qml/Main.qml")));
    if (engine.rootObjects().isEmpty()) {
#ifdef _WIN32
        startFailed();
#endif
        return 1;
    }
    // Packaging check (CI): the interface loaded, quit.
    if (qEnvironmentVariableIsSet("EMUJI_SMOKE_TEST"))
        QTimer::singleShot(3000, &app, [] { QCoreApplication::exit(0); });

    if (!args.isEmpty() && settings.onboardingDone()) {
        QMetaObject::invokeMethod(engine.rootObjects().first(), "open",
                                  Q_ARG(QVariant, QDir::cleanPath(QFileInfo(args.first()).absoluteFilePath())),
                                  Q_ARG(QVariant, !parser.isSet(noResume)));
    }

    QObject::connect(&instance, &SingleInstance::requested, engine.rootObjects().first(),
                     [&](const QString &path, bool resume, const QString &token) {
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QMetaObject::invokeMethod(window, "openedAgain", Q_ARG(QVariant, settings.onboardingDone() ? path : QString()),
                                  Q_ARG(QVariant, resume));
        if (window->windowStates() & Qt::WindowMinimized)
            window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
        if (!token.isEmpty())
            qputenv("XDG_ACTIVATION_TOKEN", token.toUtf8()); // Wayland: Qt takes it from here
        window->raise();
        window->requestActivate();
    });

    QObject::connect(&app, &QGuiApplication::aboutToQuit, &emulator, &Emulator::stopAndWait);
    installQuitOnSignal(app);

    // Alt on its own opens the menu bar (KDE behaviour).
    AltTapFilter altTap;
    app.installEventFilter(&altTap);
    QObject::connect(&altTap, &AltTapFilter::toggleFullScreen, engine.rootObjects().first(),
                     [&engine] { QMetaObject::invokeMethod(engine.rootObjects().first(), "toggleFullScreen"); });
    QObject::connect(&altTap, &AltTapFilter::escapePressed, engine.rootObjects().first(),
                     [&engine] { QMetaObject::invokeMethod(engine.rootObjects().first(), "escapePressed"); });
    QObject::connect(&altTap, &AltTapFilter::escapeTapped, engine.rootObjects().first(),
                     [&engine] { QMetaObject::invokeMethod(engine.rootObjects().first(), "escapeTapped"); });
    QObject::connect(&altTap, &AltTapFilter::escapeHeld, engine.rootObjects().first(),
                     [&engine] { QMetaObject::invokeMethod(engine.rootObjects().first(), "leaveFullScreen"); });

    // Development aid: EMUJI_DEBUG_GRAB="seconds:file.png" saves a screenshot of the window.
    const QString grab = qEnvironmentVariable("EMUJI_DEBUG_GRAB");
    if (!grab.isEmpty()) {
        const auto parts = grab.split(u':');
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QTimer::singleShot(int(parts.value(0).toDouble() * 1000), window, [window, parts] {
            window->grabWindow().save(parts.value(1));
        });
    }
    QObject::connect(&app, &QGuiApplication::aboutToQuit, &instance, &SingleInstance::closing);
    const int rc = app.exec();
    for (QWindow *w : QGuiApplication::topLevelWindows())
        w->hide();
    keeper.finish(8000); // the saves of the last game, on their way to the server
    // Scans, imports and cover lookups run on threads of their own and post
    // their results to the app: let them finish before it goes away. One
    // still busy after a few seconds (a big archive being unpacked): leave
    // at once, settings saved, rather than destroy what it still uses.
    if (!background::waitAll(3000)) {
        qWarning() << "Background jobs still running: closing at once";
        QSettings().sync();
        std::_Exit(rc);
    }
    return rc;
}
