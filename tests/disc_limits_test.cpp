// SPDX-License-Identifier: GPL-3.0-or-later
// Damaged and hostile disc images: refused quickly, with little memory. Good
// ones beside them are still recognised. Files given as arguments are real
// images (made with chdman, for example) that must be recognised as PlayStation.
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <cstdio>

#ifdef __linux__
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "core/DiscImage.h"
#include "core/ResumeManifest.h"

using namespace emuji;

static int bad = 0;
static void check(bool ok, const char *what)
{
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}

static QByteArray be32(quint32 v) { v = qToBigEndian(v); return QByteArray(reinterpret_cast<const char *>(&v), 4); }
static QByteArray be64(quint64 v) { return be32(quint32(v >> 32)) + be32(quint32(v)); }
static QByteArray both(quint32 v)
{
    const quint32 l = qToLittleEndian(v);
    return QByteArray(reinterpret_cast<const char *>(&l), 4) + be32(v);
}

static QByteArray record(const QByteArray &name, quint32 lba, quint32 size)
{
    QByteArray r = QByteArray(2, '\0') + both(lba) + both(size) + QByteArray(14, '\0') + char(name.size()) + name;
    if (r.size() % 2)
        r += '\0';
    r[0] = char(r.size());
    return r;
}

static QByteArray ps1Disc()
{
    QByteArray pvd = QByteArray("\x01" "CD001").leftJustified(156, '\0') + record(QByteArray(1, '\0'), 17, 2048);
    const QByteArray cnf = "BOOT = cdrom:\\SLES_040.34;1\r\n";
    return QByteArray(16 * 2048, '\0') + pvd.leftJustified(2048, '\0')
           + record("SYSTEM.CNF;1", 18, quint32(cnf.size())).leftJustified(2048, '\0') + cnf.leftJustified(2048, '\0');
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc == 3 && app.arguments().at(1) == u"--make") {
        QFile f(app.arguments().at(2));
        return f.open(QIODevice::WriteOnly) && f.write(ps1Disc()) > 0 ? 0 : 1;
    }
    for (const QString &f : app.arguments().mid(1))
        check(disc::detectSystem(f) == u"psx" && disc::gameCode(f) == u"SLES-04034", qPrintable(QStringLiteral("recognised: ") + f.section(u'/', -1)));
    if (argc > 1)
        return bad ? 1 : 0;

    QTemporaryDir tmp;
    auto write = [&tmp](const char *name, const QByteArray &data) {
        QFile f(tmp.filePath(QLatin1String(name)));
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size())
            qFatal("cannot write");
        return f.fileName();
    };
    const QString bin = write("Game.bin", ps1Disc());
    check(disc::detectSystem(bin) == u"psx" && disc::gameCode(bin) == u"SLES-04034", "a good disc is recognised");
    check(disc::detectSystem(write("Game.m3u", "#EXTM3U\nGame.bin|Disc 1\n")) == u"psx", "a playlist with disc names is recognised");

#if defined(__linux__) && !defined(__SANITIZE_ADDRESS__) // its own memory is far more
    // Allocations past this fail: a huge one would end the process or be refused late.
    rlimit mem{quint64(1) << 30, quint64(1) << 30};
    setrlimit(RLIMIT_AS, &mem);
#endif
    auto v5 = [](quint32 codec, quint64 logical, quint64 map, quint32 hunk) {
        return QByteArray("MComprHD") + be32(124) + be32(5) + be32(codec) + QByteArray(12, '\0') + be64(logical) + be64(map)
               + be64(0) + be32(hunk) + be32(2448) + QByteArray(60, '\0');
    };
    constexpr quint32 cdzl = 0x63647a6c;
    check(disc::detectSystem(write("map.chd", v5(cdzl, 2448 * 8, 124, 2448 * 8) + be32(0xF0B08000) + QByteArray(40, '\0'))).isEmpty(),
          "chd: a map longer than the file is refused");
    check(disc::detectSystem(write("hunks.chd", v5(0, quint64(100) << 30, 124, 2448))).isEmpty(), "chd: billions of blocks are refused");
    check(disc::detectSystem(write("size.chd", v5(0, ~quint64(0), 124, 2448 * 8))).isEmpty(), "chd: an impossible size is refused");
    check(disc::detectSystem(write("short.chd", "MComprHD")).isEmpty(), "chd: a cut header is refused");
    check(disc::detectSystem(write("size.cso", QByteArray("CISO\x18\0\0\0\xff\xff\xff\xff\xff\xff\xff\x7f\0\x08\0\0\x01\0\0\0", 24))).isEmpty(),
          "cso: an impossible size is refused");

    QByteArray n(0x200, '\0');
    n.replace(0x100, 4, "NCCH").replace(0x150, 10, "CTR-P-\xdf\xdf\xdf\xdf");
    check(disc::ctrHeader(write("odd.cxi", n)).productCode.isEmpty(), "3DS: a product code is plain letters and digits");

    check(resume::gameFiles(write("dot.m3u", ".\n./\nGame.bin\n")) == QStringList{tmp.filePath(QStringLiteral("dot.m3u")), bin},
          "a playlist's own folder is not one of its files");
#ifdef __linux__
    mkfifo(QFile::encodeName(tmp.filePath(QStringLiteral("pipe.bin"))).constData(), 0600);
    alarm(20); // a reader that waits for the pipe ends here, failing the test
    check(disc::detectSystem(write("pipe.cue", "FILE \"pipe.bin\" BINARY\n")).isEmpty(), "a cue sheet naming a pipe doesn't block");
#endif
    return bad ? 1 : 0;
}
