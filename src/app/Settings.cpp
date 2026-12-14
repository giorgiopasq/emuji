// SPDX-License-Identifier: GPL-3.0-or-later
#include "Settings.h"

#include <QCoreApplication>

#include <algorithm>
#include <QDesktopServices>
#include <QDir>
#include <QKeySequence>
#include <QLibraryInfo>
#include <QLocale>
#include <QQmlEngine>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include "core/SystemCatalog.h"
#include "libretro.h"

namespace emuji {

namespace {

// Version 2: one Emuji folder with Bios/Games/Saves. Older setups redo onboarding.
const QString kOnboarding = QStringLiteral("onboarding/version");
constexpr int kOnboardingVersion = 2;
const QString kRoot = QStringLiteral("folders/root");
const QString kLanguage = QStringLiteral("ui/language");
const QString kSmooth = QStringLiteral("video/smoothPixels");
const QString kInteger = QStringLiteral("video/integerScaling");
const QString kCovers = QStringLiteral("library/autoCovers");

// Languages shipped with the app. The native name is never translated.
struct Language {
    const char *code;
    const char *nativeName;
};
constexpr Language kLanguages[] = {
    {"it", "Italiano"},
    {"en", "English"},
    {"fr", "Français"},
    {"de", "Deutsch"},
    {"es", "Español"},
};

// Keyboard actions, in the order shown on the controls page. Each system
// uses one keyboard profile: PlayStation pads have different button names
// and the confirm button sits elsewhere, so they get their own defaults.
// joypadId < 0: not a joypad button (fast forward, shared by all profiles).
struct KeyAction {
    const char *id;
    const char *label;   // Nintendo-style name, translated in the "Settings" context
    const char *psLabel; // PlayStation name
    int joypadId;
    int defaultKey;
    int psDefaultKey;
};
const KeyAction kKeyActions[] = {
    {"up", QT_TRANSLATE_NOOP("Settings", "Up"), QT_TRANSLATE_NOOP("Settings", "Up"), RETRO_DEVICE_ID_JOYPAD_UP, Qt::Key_Up, Qt::Key_Up},
    {"down", QT_TRANSLATE_NOOP("Settings", "Down"), QT_TRANSLATE_NOOP("Settings", "Down"), RETRO_DEVICE_ID_JOYPAD_DOWN, Qt::Key_Down, Qt::Key_Down},
    {"left", QT_TRANSLATE_NOOP("Settings", "Left"), QT_TRANSLATE_NOOP("Settings", "Left"), RETRO_DEVICE_ID_JOYPAD_LEFT, Qt::Key_Left, Qt::Key_Left},
    {"right", QT_TRANSLATE_NOOP("Settings", "Right"), QT_TRANSLATE_NOOP("Settings", "Right"), RETRO_DEVICE_ID_JOYPAD_RIGHT, Qt::Key_Right, Qt::Key_Right},
    // libretro B = bottom, A = right, Y = left, X = top
    {"b", QT_TRANSLATE_NOOP("Settings", "B"), QT_TRANSLATE_NOOP("Settings", "Cross ✕"), RETRO_DEVICE_ID_JOYPAD_B, Qt::Key_X, Qt::Key_Z},
    {"a", QT_TRANSLATE_NOOP("Settings", "A"), QT_TRANSLATE_NOOP("Settings", "Circle ○"), RETRO_DEVICE_ID_JOYPAD_A, Qt::Key_Z, Qt::Key_X},
    {"y", QT_TRANSLATE_NOOP("Settings", "Y"), QT_TRANSLATE_NOOP("Settings", "Square □"), RETRO_DEVICE_ID_JOYPAD_Y, Qt::Key_A, Qt::Key_A},
    {"x", QT_TRANSLATE_NOOP("Settings", "X"), QT_TRANSLATE_NOOP("Settings", "Triangle △"), RETRO_DEVICE_ID_JOYPAD_X, Qt::Key_S, Qt::Key_S},
    {"l", QT_TRANSLATE_NOOP("Settings", "L"), QT_TRANSLATE_NOOP("Settings", "L1"), RETRO_DEVICE_ID_JOYPAD_L, Qt::Key_Q, Qt::Key_Q},
    {"r", QT_TRANSLATE_NOOP("Settings", "R"), QT_TRANSLATE_NOOP("Settings", "R1"), RETRO_DEVICE_ID_JOYPAD_R, Qt::Key_W, Qt::Key_W},
    {"l2", QT_TRANSLATE_NOOP("Settings", "L2"), QT_TRANSLATE_NOOP("Settings", "L2"), RETRO_DEVICE_ID_JOYPAD_L2, Qt::Key_1, Qt::Key_E},
    {"r2", QT_TRANSLATE_NOOP("Settings", "R2"), QT_TRANSLATE_NOOP("Settings", "R2"), RETRO_DEVICE_ID_JOYPAD_R2, Qt::Key_2, Qt::Key_R},
    {"l3", QT_TRANSLATE_NOOP("Settings", "L3"), QT_TRANSLATE_NOOP("Settings", "L3"), RETRO_DEVICE_ID_JOYPAD_L3, Qt::Key_3, Qt::Key_3},
    {"r3", QT_TRANSLATE_NOOP("Settings", "R3"), QT_TRANSLATE_NOOP("Settings", "R3"), RETRO_DEVICE_ID_JOYPAD_R3, Qt::Key_4, Qt::Key_4},
    {"start", QT_TRANSLATE_NOOP("Settings", "Start"), QT_TRANSLATE_NOOP("Settings", "Start"), RETRO_DEVICE_ID_JOYPAD_START, Qt::Key_Return, Qt::Key_Return},
    {"select", QT_TRANSLATE_NOOP("Settings", "Select"), QT_TRANSLATE_NOOP("Settings", "Select"), RETRO_DEVICE_ID_JOYPAD_SELECT, Qt::Key_Backspace, Qt::Key_Backspace},
    {"fastforward", QT_TRANSLATE_NOOP("Settings", "Fast forward (hold)"), QT_TRANSLATE_NOOP("Settings", "Fast forward (hold)"), -1, Qt::Key_Space, Qt::Key_Space},
};

const QString kPlayStation = QStringLiteral("playstation");
const QString kNintendo = QStringLiteral("nintendo");

// Fast forward is shared; buttons are per profile.
QString keyKey(const QString &profile, const char *id)
{
    if (qstrcmp(id, "fastforward") == 0)
        return QStringLiteral("keyboard/fastforward");
    return QStringLiteral("keyboard/") + profile + u'/' + QLatin1String(id);
}

int boundKey(const QSettings &s, const QString &profile, const KeyAction &a)
{
    const int def = profile == kPlayStation ? a.psDefaultKey : a.defaultKey;
    return s.value(keyKey(profile, a.id), def).toInt();
}

QString systemLanguage()
{
    const QString code = QLocale::system().name().left(2);
    for (const auto &l : kLanguages)
        if (code == QLatin1String(l.code))
            return code;
    return QStringLiteral("en");
}

} // namespace

Settings::Settings(QObject *parent)
    : QObject(parent)
{
    migrateBiosFolders();
    migrateKeyBindings();
    applyPaths();
}

void Settings::migrateBiosFolders()
{
    // 0.5 named the BIOS folders after emulators; they are now ps1, ps2, ps3.
    const QString bios = biosDir();
    if (bios.isEmpty() || !QDir(bios).exists())
        return;
    const QList<QPair<QString, QString>> renames = {
        {QStringLiteral("psx"), QStringLiteral("ps1")},
        {QStringLiteral("pcsx2"), QStringLiteral("ps2")},
        {QStringLiteral("rpcs3"), QStringLiteral("ps3")},
    };
    QDir dir(bios);
    for (const auto &[from, to] : renames) {
        if (!dir.exists(from))
            continue;
        const QDir target(dir.filePath(to));
        if (!target.exists()) {
            dir.rename(from, to);
        } else if (target.isEmpty()) {
            dir.rmdir(to);
            dir.rename(from, to);
        } else if (QDir(dir.filePath(from)).isEmpty()) {
            dir.rmdir(from);
        }
        // Both full: leave them alone rather than guess.
    }
    for (const QString &b : biosSubfolders())
        dir.mkpath(b);
}

Settings::~Settings()
{
    if (m_translator)
        QCoreApplication::removeTranslator(m_translator.get());
    if (m_qtTranslator)
        QCoreApplication::removeTranslator(m_qtTranslator.get());
}

void Settings::applyStartupLanguage()
{
    QSettings s;
    loadTranslator(s.value(kLanguage, systemLanguage()).toString());
}

bool Settings::onboardingDone() const
{
    QSettings s;
    return s.value(kOnboarding, 0).toInt() >= kOnboardingVersion && !s.value(kRoot).toString().isEmpty();
}

QString Settings::rootDir() const
{
    return QSettings().value(kRoot).toString();
}

static QString sub(const QString &root, const char *name)
{
    return root.isEmpty() ? QString() : QDir(root).filePath(QLatin1String(name));
}

QString Settings::gamesDir() const { return sub(rootDir(), "Games"); }
QString Settings::saveDir() const { return sub(rootDir(), "Saves"); }
QString Settings::biosDir() const { return sub(rootDir(), "Bios"); }

QStringList Settings::biosSubfolders()
{
    QStringList list;
    for (const auto &s : SystemCatalog::instance().systems())
        if (!s.biosFolder.isEmpty() && !list.contains(s.biosFolder))
            list << s.biosFolder;
    return list;
}

QVariantList Settings::languages() const
{
    QVariantList list;
    for (const auto &l : kLanguages)
        list << QVariantMap{{QStringLiteral("code"), QString::fromLatin1(l.code)},
                            {QStringLiteral("name"), QString::fromUtf8(l.nativeName)}};
    return list;
}

int Settings::pspScale() const { return qBound(1, QSettings().value(QStringLiteral("video/pspScale"), 4).toInt(), 5); }

void Settings::setPspScale(int scale)
{
    scale = qBound(1, scale, 5);
    if (scale == pspScale())
        return;
    QSettings().setValue(QStringLiteral("video/pspScale"), scale);
    Q_EMIT pspScaleChanged();
}

int Settings::ps2Scale() const
{
    const int v = QSettings().value(QStringLiteral("video/ps2Scale"), 2).toInt();
    // 8x (5120x3584) is beyond the shared frame buffers (4096) and a 73 MB
    // readback per frame: not offered.
    return v == 1 || v == 4 ? v : 2;
}

void Settings::setPs2Scale(int scale)
{
    if (scale != 1 && scale != 2 && scale != 4)
        scale = 2;
    if (scale == ps2Scale())
        return;
    QSettings().setValue(QStringLiteral("video/ps2Scale"), scale);
    Q_EMIT ps2ScaleChanged();
}

QString Settings::ps2ResolutionValue(int scale)
{
    return scale == 1 ? QStringLiteral("1x (Native)") : QStringLiteral("%1x").arg(scale);
}

QString Settings::pspResolutionValue(int scale)
{
    // PPSSPP's values: 480x272 times the scale, height rounded to 16.
    static const char *values[] = {"480x272", "960x544", "1440x816", "1920x1088", "2400x1360"};
    return QString::fromLatin1(values[qBound(1, scale, 5) - 1]);
}

int Settings::pspTextureScale() const
{
    return qBound(1, QSettings().value(QStringLiteral("video/pspTextureScale"), 3).toInt(), 4);
}

void Settings::setPspTextureScale(int scale)
{
    scale = qBound(1, scale, 4);
    if (scale == pspTextureScale())
        return;
    QSettings().setValue(QStringLiteral("video/pspTextureScale"), scale);
    Q_EMIT pspTextureScaleChanged();
}

int Settings::pspSharpen() const
{
    return qBound(0, QSettings().value(QStringLiteral("video/pspSharpen"), 0).toInt(), 3);
}

void Settings::setPspSharpen(int level)
{
    level = qBound(0, level, 3);
    if (level == pspSharpen())
        return;
    QSettings().setValue(QStringLiteral("video/pspSharpen"), level);
    Q_EMIT pspSharpenChanged();
}

bool Settings::pspSmoothTextures() const { return QSettings().value(QStringLiteral("video/pspSmoothTextures"), false).toBool(); }

void Settings::setPspSmoothTextures(bool on)
{
    if (on == pspSmoothTextures())
        return;
    QSettings().setValue(QStringLiteral("video/pspSmoothTextures"), on);
    Q_EMIT pspSmoothTexturesChanged();
}

bool Settings::pspRoundBlocky() const { return QSettings().value(QStringLiteral("video/pspRoundBlocky"), true).toBool(); }

void Settings::setPspRoundBlocky(bool on)
{
    if (on == pspRoundBlocky())
        return;
    QSettings().setValue(QStringLiteral("video/pspRoundBlocky"), on);
    Q_EMIT pspRoundBlockyChanged();
}

QString Settings::appVersion() const { return QCoreApplication::applicationVersion(); }

bool Settings::smoothPixels() const { return QSettings().value(kSmooth, true).toBool(); }
bool Settings::integerScaling() const { return QSettings().value(kInteger, false).toBool(); }
bool Settings::autoCovers() const { return QSettings().value(kCovers, true).toBool(); }
int Settings::coverSize() const { return QSettings().value(QStringLiteral("library/coverSize"), 190).toInt(); }

QString Settings::theme() const
{
    return QSettings().value(QStringLiteral("ui/theme"), QStringLiteral("dark")).toString();
}

void Settings::setTheme(const QString &theme)
{
    if (theme == this->theme())
        return;
    QSettings().setValue(QStringLiteral("ui/theme"), theme);
    Q_EMIT themeChanged();
}

void Settings::setCoverSize(int px)
{
    px = std::clamp(px, 120, 340);
    if (px == coverSize())
        return;
    QSettings().setValue(QStringLiteral("library/coverSize"), px);
    Q_EMIT coverSizeChanged();
}

void Settings::setSmoothPixels(bool on)
{
    if (on == smoothPixels())
        return;
    QSettings().setValue(kSmooth, on);
    Q_EMIT videoChanged();
}

void Settings::setIntegerScaling(bool on)
{
    if (on == integerScaling())
        return;
    QSettings().setValue(kInteger, on);
    Q_EMIT videoChanged();
}

void Settings::setAutoCovers(bool on)
{
    if (on == autoCovers())
        return;
    QSettings().setValue(kCovers, on);
    Q_EMIT autoCoversChanged();
}

QVariantList Settings::keyboardProfiles() const
{
    return {
        QVariantMap{{QStringLiteral("id"), kNintendo},
                    {QStringLiteral("name"), QCoreApplication::translate("Settings", "Nintendo, Sega and others")}},
        QVariantMap{{QStringLiteral("id"), kPlayStation},
                    {QStringLiteral("name"), QCoreApplication::translate("Settings", "PlayStation")}},
    };
}

QVariantMap Settings::keyBindings() const
{
    QSettings s;
    QVariantMap all;
    for (const QString &profile : {kNintendo, kPlayStation}) {
        QVariantList list;
        for (const auto &a : kKeyActions) {
            const int key = boundKey(s, profile, a);
            QString name = key == 0 ? QStringLiteral("—") : QKeySequence(key).toString(QKeySequence::NativeText);
            if (key == Qt::Key_Space)
                name = QCoreApplication::translate("Settings", "Space");
            list << QVariantMap{
                {QStringLiteral("id"), QString::fromLatin1(a.id)},
                {QStringLiteral("label"), QCoreApplication::translate("Settings", profile == kPlayStation ? a.psLabel : a.label)},
                {QStringLiteral("key"), key},
                {QStringLiteral("keyName"), name},
            };
        }
        all.insert(profile, list);
    }
    return all;
}

int Settings::fastForwardKey() const
{
    for (const auto &a : kKeyActions)
        if (a.joypadId < 0)
            return boundKey(QSettings(), kNintendo, a);
    return Qt::Key_Space;
}

QHash<int, uint32_t> Settings::joypadKeyMap(const QString &profile) const
{
    QSettings s;
    QHash<int, uint32_t> map;
    for (const auto &a : kKeyActions) {
        const int key = boundKey(s, profile, a);
        if (a.joypadId >= 0 && key != 0)
            map[key] |= 1u << a.joypadId;
    }
    return map;
}

void Settings::setKeyBinding(const QString &profile, const QString &id, int key)
{
    if (isReservedKey(key))
        return;
    QSettings s;
    int previous = 0;
    for (const auto &a : kKeyActions)
        if (id == QLatin1String(a.id))
            previous = boundKey(s, profile, a);
    for (const auto &a : kKeyActions) {
        if (id == QLatin1String(a.id))
            s.setValue(keyKey(profile, a.id), key);
        else if (boundKey(s, profile, a) == key)
            s.setValue(keyKey(profile, a.id), previous); // swap
    }
    // Fast forward is shared: a profile we are not editing must not keep the same key.
    const int ff = fastForwardKey();
    for (const QString &other : {kNintendo, kPlayStation}) {
        if (other == profile)
            continue;
        for (const auto &a : kKeyActions)
            if (a.joypadId >= 0 && boundKey(s, other, a) == ff)
                s.setValue(keyKey(other, a.id), 0); // unassigned, shown as "—"
    }
    Q_EMIT keyBindingsChanged();
}

void Settings::resetKeyBindings(const QString &profile)
{
    QSettings s;
    s.remove(QStringLiteral("keyboard/") + profile);
    s.remove(QStringLiteral("keyboard/fastforward"));
    Q_EMIT keyBindingsChanged();
}

void Settings::migrateKeyBindings()
{
    // 0.4-0.7 kept one layout under keyboard/<id>: it was the Nintendo one.
    QSettings s;
    for (const auto &a : kKeyActions) {
        const QString old = QStringLiteral("keyboard/") + QLatin1String(a.id);
        if (a.joypadId < 0 || !s.contains(old))
            continue;
        if (!s.contains(keyKey(kNintendo, a.id)))
            s.setValue(keyKey(kNintendo, a.id), s.value(old));
        s.remove(old);
    }
}

bool Settings::isReservedKey(int key) const
{
    switch (key) {
    case Qt::Key_Escape:
    case Qt::Key_F11:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_Meta:
    case Qt::Key_AltGr:
    case Qt::Key_unknown:
    case 0:
        return true;
    default:
        return false;
    }
}


QString Settings::defaultLocation() const
{
    return QStandardPaths::writableLocation(QStandardPaths::HomeLocation);
}

void Settings::setLanguage(const QString &code)
{
    if (code == m_language)
        return;
    QSettings().setValue(kLanguage, code);
    loadTranslator(code);
}

void Settings::loadTranslator(const QString &code)
{
    for (auto *t : {&m_translator, &m_qtTranslator}) {
        if (*t) {
            QCoreApplication::removeTranslator(t->get());
            t->reset();
        }
    }
    // Qt's own strings follow the chosen language, not the system one.
    {
        auto qt = std::make_unique<QTranslator>();
        if (qt->load(QStringLiteral("qt_") + code, QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
            QCoreApplication::installTranslator(qt.get());
            m_qtTranslator = std::move(qt);
        }
    }
    m_language = code;
    // English is the source language: no translator needed.
    if (code != QLatin1String("en")) {
        auto t = std::make_unique<QTranslator>();
        if (t->load(QStringLiteral(":/i18n/emuji_%1.qm").arg(code))) {
            QCoreApplication::installTranslator(t.get());
            m_translator = std::move(t);
        }
    }
    QLocale::setDefault(QLocale(code));
    if (m_engine)
        m_engine->retranslate();
    Q_EMIT languageChanged();
    Q_EMIT keyBindingsChanged(); // labels are translated
}

QString Settings::resolveRoot(const QString &location) const
{
    if (location.isEmpty())
        return {};
    const QDir dir(QDir::cleanPath(location));
    if (dir.dirName() == QLatin1String("Emuji")
        || (dir.exists(QStringLiteral("Games")) && dir.exists(QStringLiteral("Saves"))))
        return dir.absolutePath();
    return dir.filePath(QStringLiteral("Emuji"));
}

bool Settings::completeOnboarding(const QString &location)
{
    const QString root = resolveRoot(location);
    if (root.isEmpty())
        return false;
    QDir d;
    bool ok = d.mkpath(sub(root, "Games")) && d.mkpath(sub(root, "Saves")) && d.mkpath(sub(root, "Bios"));
    for (const QString &b : biosSubfolders())
        ok = ok && d.mkpath(QDir(sub(root, "Bios")).filePath(b));
    if (!ok)
        return false;
    QSettings s;
    s.remove(QStringLiteral("folders")); // drop the pre-0.5 layout keys
    s.setValue(kRoot, root);
    s.setValue(kLanguage, m_language); // keep the choice even if the system language changes later
    s.setValue(kOnboarding, kOnboardingVersion);
    s.remove(QStringLiteral("onboarding/done"));
    s.sync();
    applyPaths();
    Q_EMIT changed();
    return true;
}

QString Settings::urlToPath(const QUrl &url) const
{
    return url.isLocalFile() ? QDir::cleanPath(url.toLocalFile()) : url.toString();
}

void Settings::openFolder(const QString &path) const
{
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void Settings::applyPaths()
{
    Paths::configure(saveDir(), biosDir());
}

QString Settings::resumeBehavior() const
{
    const QString v = QSettings().value(QStringLiteral("play/resumeBehavior")).toString();
    return v == u"always" || v == u"never" ? v : QStringLiteral("ask");
}

void Settings::setResumeBehavior(const QString &behavior)
{
    const QString v = behavior == u"always" || behavior == u"never" ? behavior : QStringLiteral("ask");
    if (v == resumeBehavior())
        return;
    QSettings().setValue(QStringLiteral("play/resumeBehavior"), v);
    Q_EMIT resumeBehaviorChanged();
}

} // namespace emuji
