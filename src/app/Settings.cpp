// SPDX-License-Identifier: GPL-3.0-or-later
#include "Settings.h"
#include <QGuiApplication>
#include <QColor>
#include <QPalette>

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

// The controller's: "controller/<profile>/<action>" = the button, by the name of
// the action it stands for when nothing is changed ("-": none).
QString padKey(const QString &profile, const char *id) { return QStringLiteral("controller/") + profile + u'/' + QLatin1String(id); }

int boundButton(const QSettings &s, const QString &profile, const KeyAction &a)
{
    const QString name = s.value(padKey(profile, a.id)).toString();
    if (name.isEmpty())
        return a.joypadId; // fast forward: none
    for (const auto &b : kKeyActions)
        if (b.joypadId >= 0 && name == QLatin1String(b.id))
            return b.joypadId;
    return -1;
}

void bindButton(QSettings &s, const QString &profile, const KeyAction &a, int button)
{
    QString name = QStringLiteral("-");
    for (const auto &b : kKeyActions)
        if (button >= 0 && b.joypadId == button)
            name = QString::fromLatin1(b.id);
    s.setValue(padKey(profile, a.id), name);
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

QString Settings::appVersion() const { return QCoreApplication::applicationVersion(); }

int Settings::textScale() const
{
    const int v = QSettings().value(QStringLiteral("accessibility/textScale"), 100).toInt();
    return v == 115 || v == 130 ? v : 100;
}

void Settings::setTextScale(int percent)
{
    if (percent != 115 && percent != 130)
        percent = 100;
    if (percent == textScale())
        return;
    QSettings().setValue(QStringLiteral("accessibility/textScale"), percent);
    Q_EMIT accessibilityChanged();
}

#define EMUJI_BOOL_SETTING(getter, setter, key)                         \
    bool Settings::getter() const { return QSettings().value(QStringLiteral(key), false).toBool(); } \
    void Settings::setter(bool on)                                      \
    {                                                                   \
        if (on == getter())                                             \
            return;                                                     \
        QSettings().setValue(QStringLiteral(key), on);                  \
        Q_EMIT accessibilityChanged();                                  \
    }
EMUJI_BOOL_SETTING(highContrast, setHighContrast, "accessibility/highContrast")
EMUJI_BOOL_SETTING(reduceMotion, setReduceMotion, "accessibility/reduceMotion")
EMUJI_BOOL_SETTING(systemFont, setSystemFont, "accessibility/systemFont")
#undef EMUJI_BOOL_SETTING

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

void Settings::setAutoCovers(bool on)
{
    if (on == autoCovers())
        return;
    QSettings().setValue(kCovers, on);
    Q_EMIT autoCoversChanged();
}

bool Settings::updateNotice() const { return QSettings().value(QStringLiteral("updates/notice"), true).toBool(); }

void Settings::setUpdateNotice(bool on)
{
    if (on == updateNotice())
        return;
    QSettings().setValue(QStringLiteral("updates/notice"), on);
    Q_EMIT updateNoticeChanged();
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

PadMap Settings::padMap(const QString &profile) const
{
    QSettings s;
    PadMap map;
    for (const auto &a : kKeyActions) {
        const int button = boundButton(s, profile, a);
        if (a.joypadId >= 0)
            map.from[size_t(a.joypadId)] = int8_t(button);
        else
            map.fastForward = int8_t(button);
    }
    return map;
}

QVariantMap Settings::padBindings() const
{
    QSettings s;
    QVariantMap all;
    for (const QString &profile : {kNintendo, kPlayStation}) {
        QVariantList list;
        for (const auto &a : kKeyActions)
            list << QVariantMap{
                {QStringLiteral("id"), QString::fromLatin1(a.id)},
                {QStringLiteral("label"), QCoreApplication::translate("Settings", profile == kPlayStation ? a.psLabel : a.label)},
                {QStringLiteral("button"), boundButton(s, profile, a)},
            };
        all.insert(profile, list);
    }
    return all;
}

void Settings::setPadBinding(const QString &profile, const QString &id, int button)
{
    if (button < 0 || button >= PadMap::kButtons)
        return;
    QSettings s;
    const KeyAction *action = nullptr, *other = nullptr;
    for (const auto &a : kKeyActions) {
        if (id == QLatin1String(a.id))
            action = &a;
        else if (boundButton(s, profile, a) == button)
            other = &a;
    }
    if (!action)
        return;
    const int previous = boundButton(s, profile, *action);
    bindButton(s, profile, *action, button);
    if (other)
        bindButton(s, profile, *other, previous); // swap
    Q_EMIT padBindingsChanged();
}

void Settings::resetPadBindings(const QString &profile)
{
    QSettings().remove(QStringLiteral("controller/") + profile);
    Q_EMIT padBindingsChanged();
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
    bool known = false;
    for (const auto &l : kLanguages)
        known |= code == QLatin1String(l.code);
    if (!known || code == m_language)
        return;
    QSettings().setValue(kLanguage, code);
    loadTranslator(code);
}

void Settings::loadTranslator(const QString &requested)
{
    // Only Emuji's languages: the code also names a file on disk (qt_<code>).
    QString code = systemLanguage();
    for (const auto &l : kLanguages)
        if (requested == QLatin1String(l.code))
            code = requested;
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

// The settings are on disk: said only when they are.
static bool written(QSettings &s)
{
    s.sync();
    if (s.status() == QSettings::NoError)
        return true;
    qWarning() << "Settings not written to" << s.fileName();
    return false;
}

bool Settings::setupFolders(const QString &location)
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
    const QVariant before = s.value(kRoot);
    s.setValue(kRoot, root);
    if (!written(s)) {
        s.setValue(kRoot, before);
        return false;
    }
    applyPaths();
    Q_EMIT changed();
    return true;
}

bool Settings::completeOnboarding(const QString &location)
{
    if (!setupFolders(location))
        return false;
    QSettings s;
    // Drop the pre-0.5 layout keys: not the whole group, the folder just
    // chosen is in it. (It was lost, and the first steps began again.)
    s.beginGroup(QStringLiteral("folders"));
    for (const QString &key : s.childKeys())
        if (key != u"root")
            s.remove(key);
    s.endGroup();
    s.setValue(kLanguage, m_language); // keep the choice even if the system language changes later
    s.setValue(kOnboarding, kOnboardingVersion);
    s.remove(QStringLiteral("onboarding/done"));
    if (!written(s))
        return false;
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

namespace emuji {

void Settings::applyPalette(const QVariantMap &c)
{
    auto col = [&c](const char *key) { return c.value(QLatin1String(key)).value<QColor>(); };
    QPalette p;
    for (const QPalette::ColorGroup g : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const bool off = g == QPalette::Disabled;
        auto text = [off](QColor t) {
            if (off)
                t.setAlphaF(0.45);
            return t;
        };
        p.setColor(g, QPalette::Window, col("window"));
        p.setColor(g, QPalette::WindowText, text(col("text")));
        p.setColor(g, QPalette::Base, col("base"));
        p.setColor(g, QPalette::AlternateBase, col("alternateBase"));
        p.setColor(g, QPalette::Text, text(col("text")));
        p.setColor(g, QPalette::Button, col("base"));
        p.setColor(g, QPalette::ButtonText, text(col("text")));
        p.setColor(g, QPalette::BrightText, text(col("text")));
        p.setColor(g, QPalette::Highlight, col("accent"));
        p.setColor(g, QPalette::HighlightedText, col("accentText"));
        p.setColor(g, QPalette::PlaceholderText, col("textDim"));
        p.setColor(g, QPalette::ToolTipBase, col("base"));
        p.setColor(g, QPalette::ToolTipText, col("text"));
        p.setColor(g, QPalette::Light, col("light"));
        p.setColor(g, QPalette::Midlight, col("midlight"));
        p.setColor(g, QPalette::Mid, col("border"));
        p.setColor(g, QPalette::Dark, col("dark"));
        p.setColor(g, QPalette::Shadow, Qt::black);
        p.setColor(g, QPalette::Link, col("accent"));
        p.setColor(g, QPalette::LinkVisited, col("accent"));
    }
    QGuiApplication::setPalette(p);
}

} // namespace emuji
