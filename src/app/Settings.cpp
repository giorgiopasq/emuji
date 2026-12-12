// SPDX-License-Identifier: GPL-3.0-or-later
#include "Settings.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QLibraryInfo>
#include <QLocale>
#include <QQmlEngine>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QVariantMap>

#include "core/SystemCatalog.h"

namespace emuji {

namespace {

const QString kOnboarding = QStringLiteral("onboarding/done");
const QString kLanguage = QStringLiteral("ui/language");
const QString kLibrary = QStringLiteral("folders/library");
const QString kSaves = QStringLiteral("folders/saves");
const QString kSame = QStringLiteral("folders/sameFolder");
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
};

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
    applyPaths();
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
    return QSettings().value(kOnboarding, false).toBool();
}

QString Settings::libraryDir() const
{
    return QSettings().value(kLibrary).toString();
}

bool Settings::sameFolder() const
{
    return QSettings().value(kSame, true).toBool();
}

QString Settings::saveDir() const
{
    QSettings s;
    if (s.value(kSame, true).toBool()) {
        const QString lib = s.value(kLibrary).toString();
        return lib.isEmpty() ? QString() : QDir(lib).filePath(embeddedSaveFolderName());
    }
    return s.value(kSaves).toString();
}

QString Settings::biosDir() const
{
    const QString lib = libraryDir();
    return lib.isEmpty() ? QString() : QDir(lib).filePath(QStringLiteral("BIOS"));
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

QString Settings::defaultLibraryDir() const
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::HomeLocation)).filePath(QStringLiteral("Emuji"));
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
}

bool Settings::completeOnboarding(const QString &libraryDir, bool sameFolder, const QString &saveDir)
{
    if (libraryDir.isEmpty() || (!sameFolder && saveDir.isEmpty()))
        return false;
    if (!QDir().mkpath(libraryDir))
        return false;
    QSettings s;
    s.setValue(kLibrary, QDir::cleanPath(libraryDir));
    s.setValue(kSame, sameFolder);
    if (!sameFolder)
        s.setValue(kSaves, QDir::cleanPath(saveDir));
    s.setValue(kLanguage, m_language); // keep the choice even if the system language changes later
    s.setValue(kOnboarding, true);
    s.sync();
    applyPaths();
    QDir().mkpath(biosDir());
    QDir().mkpath(this->saveDir());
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
