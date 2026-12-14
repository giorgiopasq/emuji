// SPDX-License-Identifier: GPL-3.0-or-later
// disc_test <file>... : prints console, game code and Emuji system for each file.
#include <QCoreApplication>
#include <QTextStream>

#include "core/DiscImage.h"
#include "core/SystemCatalog.h"

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QTextStream out(stdout);
    for (int i = 1; i < argc; ++i) {
        const QString path = QString::fromLocal8Bit(argv[i]);
        const emuji::SystemDef *s = emuji::SystemCatalog::instance().forFile(path);
        out << path.section(u'/', -2) << " -> disc=" << emuji::disc::detectSystem(path)
            << " serial=" << emuji::disc::pspSerial(path) << " ps1=" << emuji::disc::ps1Serial(path) << " system=" << (s ? s->id : QStringLiteral("-"))
            << Qt::endl;
    }
    return 0;
}
