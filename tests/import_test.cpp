// SPDX-License-Identifier: GPL-3.0-or-later
// import_test <games dir> <file or folder...>: runs "Add games" and prints
// what happened to each game.
#include <QCoreApplication>
#include <QTextStream>
#include <QVariantMap>

#include "library/GameImporter.h"

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments().mid(1);
    if (args.size() < 2) {
        QTextStream(stderr) << "usage: import_test <games dir> <file...>\n";
        return 2;
    }
    QTextStream out(stdout);
    for (const QVariant &v : emuji::GameImporter::importNow(args.mid(1), args.first())) {
        const QVariantMap r = v.toMap();
        out << r.value("status").toString() << "\t" << r.value("system").toString() << "\t"
            << r.value("name").toString() << "\t" << r.value("detail").toString() << "\n";
    }
    return 0;
}
