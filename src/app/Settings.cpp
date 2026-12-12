// SPDX-License-Identifier: GPL-3.0-or-later
#include "Settings.h"

#include <QCoreApplication>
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

// Keyboard actions, in the order shown on the controls page.
// joypadId < 0: not a joypad button (handled by the UI).
struct KeyAction {
    const char *id;
    const char *label; // translated in the "Settings" context
    int joypadId;
    int defaultKey;
};
const KeyAction kKeyActions[] = {
    {"up", QT_TRANSLATE_NOOP("Settings", "Up"), RETRO_DEVICE_ID_JOYPAD_UP, Qt::Key_Up},
    {"down", QT_TRANSLATE_NOOP("Settings", "Down"), RETRO_DEVICE_ID_JOYPAD_DOWN, Qt::Key_Down},
    {"left", QT_TRANSLATE_NOOP("Settings", "Left"), RETRO_DEVICE_ID_JOYPAD_LEFT, Qt::Key_Left},
    {"right", QT_TRANSLATE_NOOP("Settings", "Right"), RETRO_DEVICE_ID_JOYPAD_RIGHT, Qt::Key_Right},
    {"a", QT_TRANSLATE_NOOP("Settings", "A"), RETRO_DEVICE_ID_JOYPAD_A, Qt::Key_Z},
    {"b", QT_TRANSLATE_NOOP("Settings", "B"), RETRO_DEVICE_ID_JOYPAD_B, Qt::Key_X},
    {"x", QT_TRANSLATE_NOOP("Settings", "X"), RETRO_DEVICE_ID_JOYPAD_X, Qt::Key_S},
    {"y", QT_TRANSLATE_NOOP("Settings", "Y"), RETRO_DEVICE_ID_JOYPAD_Y, Qt::Key_A},
    {"l", QT_TRANSLATE_NOOP("Settings", "L"), RETRO_DEVICE_ID_JOYPAD_L, Qt::Key_Q},
    {"r", QT_TRANSLATE_NOOP("Settings", "R"), RETRO_DEVICE_ID_JOYPAD_R, Qt::Key_W},
    {"l2", QT_TRANSLATE_NOOP("Settings", "L2"), RETRO_DEVICE_ID_JOYPAD_L2, Qt::Key_1},
    {"r2", QT_TRANSLATE_NOOP("Settings", "R2"), RETRO_DEVICE_ID_JOYPAD_R2, Qt::Key_2},
    {"l3", QT_TRANSLATE_NOOP("Settings", "L3"), RETRO_DEVICE_ID_JOYPAD_L3, Qt::Key_3},
    {"r3", QT_TRANSLATE_NOOP("Settings", "R3"), RETRO_DEVICE_ID_JOYPAD_R3, Qt::Key_4},
    {"start", QT_TRANSLATE_NOOP("Settings", "Start"), RETRO_DEVICE_ID_JOYPAD_START, Qt::Key_Return},
    {"select", QT_TRANSLATE_NOOP("Settings", "Select"), RETRO_DEVICE_ID_JOYPAD_SELECT, Qt::Key_Backspace},
    {"fastforward", QT_TRANSLATE_NOOP("Settings", "Fast forward (hold)"), -1, Qt::Key_Space},
};

QString keyKey(const char *id)
{
    return QStringLiteral("keyboard/") + QLatin1String(id);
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

bool Settings::smoothPixels() const { return QSettings().value(kSmooth, true).toBool(); }
bool Settings::integerScaling() const { return QSettings().value(kInteger, false).toBool(); }
bool Settings::autoCovers() const { return QSettings().value(kCovers, true).toBool(); }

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

QVariantList Settings::keyBindings() const
{
    QSettings s;
    QVariantList list;
    for (const auto &a : kKeyActions) {
        const int key = s.value(keyKey(a.id), a.defaultKey).toInt();
        QString name = QKeySequence(key).toString(QKeySequence::NativeText);
        if (key == Qt::Key_Space)
            name = QCoreApplication::translate("Settings", "Space");
        list << QVariantMap{
            {QStringLiteral("id"), QString::fromLatin1(a.id)},
            {QStringLiteral("label"), QCoreApplication::translate("Settings", a.label)},
            {QStringLiteral("key"), key},
            {QStringLiteral("keyName"), name},
        };
    }
    return list;
}

int Settings::fastForwardKey() const
{
    for (const auto &a : kKeyActions)
        if (a.joypadId < 0)
            return QSettings().value(keyKey(a.id), a.defaultKey).toInt();
    return Qt::Key_Space;
}

QHash<int, uint32_t> Settings::joypadKeyMap() const
{
    QSettings s;
    QHash<int, uint32_t> map;
    for (const auto &a : kKeyActions)
        if (a.joypadId >= 0)
            map[s.value(keyKey(a.id), a.defaultKey).toInt()] |= 1u << a.joypadId;
    return map;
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

void Settings::setKeyBinding(const QString &id, int key)
{
    if (isReservedKey(key))
        return;
    QSettings s;
    int previous = 0;
    for (const auto &a : kKeyActions)
        if (id == QLatin1String(a.id))
            previous = s.value(keyKey(a.id), a.defaultKey).toInt();
    for (const auto &a : kKeyActions) {
        if (id == QLatin1String(a.id))
            s.setValue(keyKey(a.id), key);
        else if (s.value(keyKey(a.id), a.defaultKey).toInt() == key)
            s.setValue(keyKey(a.id), previous); // swap
    }
    Q_EMIT keyBindingsChanged();
}

void Settings::resetKeyBindings()
{
    QSettings s;
    s.remove(QStringLiteral("keyboard"));
    Q_EMIT keyBindingsChanged();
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

} // namespace emuji
