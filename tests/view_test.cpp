// SPDX-License-Identifier: GPL-3.0-or-later
// The game's picture in a window that changes size.
// view_test <emuji> <fakesave core>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QProperty>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTemporaryDir>

#include <cstdio>

#include "isolate.h"
#include "core/Emulator.h"
#include "core/Platform.h"
#include "ui/GameView.h"

using namespace emuji;

int main(int argc, char **argv)
{
    qputenv("QT_QUICK_BACKEND", "software");
    qputenv("SDL_AUDIODRIVER", "dummy");
    isolateData();
    QTemporaryDir tmp;
    for (const char *v : {"XDG_DATA_HOME", "XDG_CONFIG_HOME", "XDG_CACHE_HOME", "LOCALAPPDATA"})
        qputenv(v, QFile::encodeName(tmp.path()));
    QGuiApplication app(argc, argv);
    int bad = 0;
    auto check = [&bad](bool ok, const char *what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        bad += !ok;
    };
    const QString cores = tmp.filePath(QStringLiteral("cores"));
    QDir().mkpath(cores);
    QFile::copy(app.arguments().value(2), cores + QStringLiteral("/mgba") + platform::coreSuffix());
    qputenv("EMUJI_CORE_DIR", QFile::encodeName(cores));
    qputenv("EMUJI_CORE_HOST", QFile::encodeName(app.arguments().value(1)));
    qputenv("EMUJI_DATA_DIR", QFile::encodeName(tmp.filePath(QStringLiteral("Saves"))));
    QFile game(tmp.filePath(QStringLiteral("Game.gba")));
    game.open(QIODevice::WriteOnly);
    game.write("game");
    game.close();

    Emulator emulator;
    QQuickWindow window;
    window.resize(800, 600);
    auto *view = new GameView;
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(800, 600));
    view->setEmulator(&emulator);
    window.show();
    check(emulator.start(game.fileName(), false), "(started)");
    QElapsedTimer t;
    t.start();
    while (view->pictureRect().isEmpty() && t.elapsed() < 20000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 20);
        view->update();
    }
    check(!view->pictureRect().isEmpty(), "the game is on screen");

    // As a QML binding on view.picture does. Dependent on the width itself, it
    // would be evaluated again in the middle of the notification of a resize:
    // memory already freed was read, now and then a crash.
    int evaluated = 0;
    QProperty<QRectF> bound;
    bound.setBinding([&] {
        ++evaluated;
        return view->pictureRect();
    });
    const int before = evaluated;
    int told = 0;
    QObject::connect(view, &GameView::pictureChanged, view, [&] { ++told; });
    view->setSize(QSizeF(500, 900));
    check(told > 0 && evaluated == before, "a resize is told by pictureChanged alone");
    const QRectF r = view->pictureRect();
    check(QRectF(0, 0, 500, 900).contains(r) && qAbs(r.width() - 500) < 1 && qAbs(r.center().y() - 450) < 1,
          "and the picture fits the new size, in the middle");
    emulator.stopAndWait();
    return bad ? 1 : 0;
}
