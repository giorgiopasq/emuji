// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - entry point.
//
//   emuji [game]                 open the player (optionally with a game)
//   emuji --selftest game [-n N] [-o frame.png]
//                                headless check: runs N frames, writes the
//                                last frame, verifies save-state determinism
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QNetworkProxyFactory>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTextStream>

#include <QSocketNotifier>
#include <QTimer>

#include <csignal>
#include <cstdio>
#include <sys/socket.h>
#include <unistd.h>

#include "app/AltTapFilter.h"
#include "app/Settings.h"
#include "core/CoreDownloader.h"
#include "core/CoreHost.h"
#include "core/Emulator.h"
#include "core/LibretroCore.h"
#include "core/SystemCatalog.h"
#include "library/LibraryModel.h"

using namespace emuji;

namespace {

// SIGTERM / SIGINT (logout, shutdown, Ctrl+C) quit cleanly, so the game is
// saved exactly like when the window is closed.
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

int runSelfTest(const QString &romPath, int frames, const QString &outPng)
{
    QTextStream out(stdout);
    const QFileInfo fi(romPath);
    const SystemDef *system = SystemCatalog::instance().byExtension(fi.suffix());
    if (!system) {
        out << "FAIL: sistema sconosciuto per ." << fi.suffix() << Qt::endl;
        return 2;
    }
    if (const QString bios = SystemCatalog::biosProblem(*system); !bios.isEmpty()) {
        out << "FAIL: " << bios << Qt::endl;
        return 3;
    }
    QString stem;
    const QString corePath = SystemCatalog::findCore(*system, &stem);
    if (corePath.isEmpty()) {
        out << "FAIL: nessun core per " << system->name << Qt::endl;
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
    core.setSaveDirectory(QDir::tempPath());
    core.setOptionOverrides(system->options);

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
        out << "FAIL: il core non ha prodotto immagini" << Qt::endl;
        return 1;
    }
    const double expectedAudio = av.sampleRate * frames / av.fps;
    out << "frames=" << frames << " last=" << last.width() << 'x' << last.height() << " audio="
        << audioFrames << " (atteso ~" << qRound(expectedAudio) << ')' << Qt::endl;
    if (!outPng.isEmpty())
        last.save(outPng);

    // Save-state determinism: state -> run 120 -> A; restore -> run 120 -> B; A must equal B.
    const QByteArray state = core.serialize();
    if (state.isEmpty()) {
        out << "WARN: il core non supporta i salvataggi rapidi" << Qt::endl;
        return 0;
    }
    for (int i = 0; i < 120; ++i)
        core.run();
    const QImage a = last;
    if (!core.unserialize(state)) {
        out << "FAIL: unserialize rifiutato" << Qt::endl;
        return 1;
    }
    for (int i = 0; i < 120; ++i)
        core.run();
    const bool same = (a == last);
    out << "savestate=" << state.size() << " byte, ripristino deterministico: " << (same ? "OK" : "DIVERSO")
        << Qt::endl;
    return same ? 0 : 1;
}

} // namespace

int main(int argc, char *argv[])
{
    // Core host: the child process that runs a game (see Emulator / CoreHost).
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--core-host") == 0) {
            QCoreApplication host(argc, argv);
            QCoreApplication::setOrganizationName(QStringLiteral("emuji"));
            QCoreApplication::setApplicationName(QStringLiteral("emuji"));
            return runCoreHost(QCoreApplication::arguments());
        }
    }

    // Self-test runs without any window.
    for (int i = 1; i < argc; ++i) {
        if (qstrcmp(argv[i], "--selftest") == 0) {
            qputenv("QT_QPA_PLATFORM", "offscreen");
            break;
        }
    }

    QGuiApplication app(argc, argv);
    QGuiApplication::setOrganizationName(QStringLiteral("emuji"));
    QGuiApplication::setApplicationName(QStringLiteral("emuji"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("Emuji"));
    QGuiApplication::setApplicationVersion(QStringLiteral(EMUJI_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("io.github.emuji.Emuji"));
    QGuiApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("io.github.emuji.Emuji"),
                                                    QIcon(QStringLiteral(":/emuji/data/icons/io.github.emuji.Emuji-256.png"))));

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
    parser.addOptions({selftest, frames, output, noResume});
    parser.addPositionalArgument(QStringLiteral("game"), QStringLiteral("Game file to start"));
    parser.process(app);

    const QStringList args = parser.positionalArguments();

    if (parser.isSet(selftest)) {
        if (args.isEmpty())
            parser.showHelp(2);
        return runSelfTest(args.first(), parser.value(frames).toInt(), parser.value(output));
    }

    // Native look on Plasma (Breeze through qqc2-desktop-style), sane fallback elsewhere.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE"))
        QQuickStyle::setFallbackStyle(QStringLiteral("Fusion"));

    // Honour the desktop / environment proxy settings for downloads.
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    Settings settings;
    settings.applyStartupLanguage();
    Emulator emulator;
    auto applyKeyMaps = [&] {
        emulator.setKeyMaps({{QStringLiteral("nintendo"), settings.joypadKeyMap(QStringLiteral("nintendo"))},
                             {QStringLiteral("playstation"), settings.joypadKeyMap(QStringLiteral("playstation"))}});
    };
    applyKeyMaps();
    QObject::connect(&settings, &Settings::keyBindingsChanged, &emulator, applyKeyMaps);
    emulator.setLanguage(settings.language());
    QObject::connect(&settings, &Settings::languageChanged, &emulator, [&] { emulator.setLanguage(settings.language()); });
    LibraryModel library;
    CoreDownloader coreDownloader;
    library.setCoverFetching(settings.autoCovers());
    QObject::connect(&settings, &Settings::autoCoversChanged, &library,
                     [&] { library.setCoverFetching(settings.autoCovers()); });
    QQmlApplicationEngine engine;
    settings.attachEngine(&engine);
    engine.setInitialProperties({
        {QStringLiteral("emulator"), QVariant::fromValue(&emulator)},
        {QStringLiteral("settings"), QVariant::fromValue(&settings)},
        {QStringLiteral("library"), QVariant::fromValue(&library)},
        {QStringLiteral("coreDownloader"), QVariant::fromValue(&coreDownloader)},
    });
    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app,
                     [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.addImportPath(QStringLiteral("qrc:/"));
    engine.load(QUrl(QStringLiteral("qrc:/Emuji/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!args.isEmpty() && settings.onboardingDone()) {
        QMetaObject::invokeMethod(engine.rootObjects().first(), "play",
                                  Q_ARG(QVariant, args.first()), Q_ARG(QVariant, !parser.isSet(noResume)),
                                  Q_ARG(QVariant, QString()));
    }

    QObject::connect(&app, &QGuiApplication::aboutToQuit, &emulator, &Emulator::stopAndWait);
    installQuitOnSignal(app);

    // Alt on its own opens the menu bar (KDE behaviour).
    AltTapFilter altTap;
    app.installEventFilter(&altTap);
    QObject::connect(&altTap, &AltTapFilter::tapped, engine.rootObjects().first(),
                     [&engine] { QMetaObject::invokeMethod(engine.rootObjects().first(), "openMenuBar"); });

    // Development aid: EMUJI_DEBUG_GRAB="seconds:file.png" saves a screenshot of the window.
    const QString grab = qEnvironmentVariable("EMUJI_DEBUG_GRAB");
    if (!grab.isEmpty()) {
        const auto parts = grab.split(u':');
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QTimer::singleShot(int(parts.value(0).toDouble() * 1000), window, [window, parts] {
            window->grabWindow().save(parts.value(1));
        });
    }
    return app.exec();
}
