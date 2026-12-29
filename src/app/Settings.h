// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - user settings (QSettings, ~/.config/emuji/emuji.conf) and UI language.
#pragma once

#include "input/PadMap.h"

#include <QFont>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QUrl>
#include <QHash>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <memory>

class QQmlEngine;

namespace emuji {

class Settings : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the application")

    Q_PROPERTY(bool onboardingDone READ onboardingDone NOTIFY changed)
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)
    Q_PROPERTY(QString rootDir READ rootDir NOTIFY changed)
    Q_PROPERTY(QString gamesDir READ gamesDir NOTIFY changed)
    Q_PROPERTY(QString saveDir READ saveDir NOTIFY changed)
    Q_PROPERTY(QString biosDir READ biosDir NOTIFY changed)
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    Q_PROPERTY(QString defaultLocation READ defaultLocation CONSTANT)
    // Accessibility: text size in percent (100, 115, 130), stronger contrast,
    // no animations, the desktop's font instead of Outfit.
    Q_PROPERTY(int textScale READ textScale WRITE setTextScale NOTIFY accessibilityChanged)
    Q_PROPERTY(bool highContrast READ highContrast WRITE setHighContrast NOTIFY accessibilityChanged)
    Q_PROPERTY(bool reduceMotion READ reduceMotion WRITE setReduceMotion NOTIFY accessibilityChanged)
    Q_PROPERTY(bool systemFont READ systemFont WRITE setSystemFont NOTIFY accessibilityChanged)
    // The desktop's font and Emuji's (Outfit), as found at start.
    Q_PROPERTY(QFont desktopFont READ desktopFont CONSTANT)
    Q_PROPERTY(QFont appFont READ appFont CONSTANT)
    Q_PROPERTY(bool updateNotice READ updateNotice WRITE setUpdateNotice NOTIFY updateNoticeChanged)
    Q_PROPERTY(bool autoCovers READ autoCovers WRITE setAutoCovers NOTIFY autoCoversChanged)
    Q_PROPERTY(int coverSize READ coverSize WRITE setCoverSize NOTIFY coverSizeChanged)
    // Opening a game that has a resume point: "ask" (default), "always"
    // resume, "never" (start from the beginning).
    Q_PROPERTY(QString resumeBehavior READ resumeBehavior WRITE setResumeBehavior NOTIFY resumeBehaviorChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    // "dark", "light" or "system"
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY themeChanged)
    Q_PROPERTY(bool systemPrefersDark READ systemPrefersDark CONSTANT)
    // {profile: [{id, label, key, keyName}]} for the keyboard controls page
    Q_PROPERTY(QVariantMap keyBindings READ keyBindings NOTIFY keyBindingsChanged)
    Q_PROPERTY(QVariantMap padBindings READ padBindings NOTIFY padBindingsChanged)
    // [{id, name}]
    Q_PROPERTY(QVariantList keyboardProfiles READ keyboardProfiles NOTIFY languageChanged)
    Q_PROPERTY(int fastForwardKey READ fastForwardKey NOTIFY keyBindingsChanged)

public:
    explicit Settings(QObject *parent = nullptr);
    ~Settings() override;

    // Must be called once the QML engine exists, so language changes retranslate live.
    void attachEngine(QQmlEngine *engine) { m_engine = engine; }
    // Applies the saved (or system) language. Call before loading QML.
    void applyStartupLanguage();

    bool onboardingDone() const;
    QString language() const { return m_language; }
    // <root>/Bios, <root>/Games, <root>/Saves
    QString rootDir() const;
    QString gamesDir() const;
    QString saveDir() const;
    QString biosDir() const;
    QVariantList languages() const;
    int textScale() const;
    void setTextScale(int percent);
    bool highContrast() const;
    void setHighContrast(bool on);
    bool reduceMotion() const;
    void setReduceMotion(bool on);
    bool systemFont() const;
    void setSystemFont(bool on);
    QFont desktopFont() const { return s_desktopFont; }
    QFont appFont() const { return s_appFont; }
    // Set by main() before the window is made.
    static void setFonts(const QFont &desktop, const QFont &app) { s_desktopFont = desktop; s_appFont = app; }
    bool autoCovers() const;
    bool updateNotice() const; // say when there is a newer Emuji
    void setUpdateNotice(bool on);
    int coverSize() const;
    QString appVersion() const;
    QString resumeBehavior() const;
    void setResumeBehavior(const QString &behavior);
    // The application's palette from the theme's colours (Main.qml calls it
    // whenever they change): every window takes it, dialogs in windows of
    // their own included, so no text ends up in the desktop's colours on
    // Emuji's background.
    Q_INVOKABLE void applyPalette(const QVariantMap &colors);
    QString theme() const;
    void setTheme(const QString &theme);
    bool systemPrefersDark() const { return m_systemDark; }
    // Read the desktop's colours before the app installs its own palette.
    void setSystemPrefersDark(bool dark) { m_systemDark = dark; }
    void setCoverSize(int px);
    QVariantMap keyBindings() const;
    QVariantList keyboardProfiles() const;
    int fastForwardKey() const;
    // Qt key -> RETRO_DEVICE_ID_JOYPAD_* bit for a keyboard profile.
    QHash<int, uint32_t> joypadKeyMap(const QString &profile) const;

    // The controller's buttons for a profile, and what the window shows.
    PadMap padMap(const QString &profile) const;
    QVariantMap padBindings() const;
    Q_INVOKABLE void setPadBinding(const QString &profile, const QString &id, int button);
    Q_INVOKABLE void resetPadBindings(const QString &profile);

    // Assigns a key; if another action of the profile used it, the two swap.
    Q_INVOKABLE void setKeyBinding(const QString &profile, const QString &id, int key);
    Q_INVOKABLE void resetKeyBindings(const QString &profile);
    // Keys that keep their fixed meaning (Esc, F11...).
    Q_INVOKABLE bool isReservedKey(int key) const;
    void setAutoCovers(bool on);
    QString defaultLocation() const;

    // Switches the UI language immediately ("it", "en").
    Q_INVOKABLE void setLanguage(const QString &code);
    // Saves the folder choice and marks onboarding as done.
    // The Emuji folder for a location the user picked: the location itself if
    // it already is an Emuji folder (named "Emuji" or holding Games/Saves),
    // otherwise <location>/Emuji.
    Q_INVOKABLE QString resolveRoot(const QString &location) const;
    // Creates the Emuji folder and uses it, before the onboarding is complete
    // (its BIOS page puts files into it).
    Q_INVOKABLE bool setupFolders(const QString &location);
    // Creates the folder structure there and marks onboarding as done.
    Q_INVOKABLE bool completeOnboarding(const QString &location);
    // Turns a QML folder URL into a local path.
    Q_INVOKABLE QString urlToPath(const QUrl &url) const;
    // Opens a folder in the file manager.
    Q_INVOKABLE void openFolder(const QString &path) const;

    // BIOS subfolders for the emulators that need proprietary firmware.
    static QStringList biosSubfolders();

Q_SIGNALS:
    void changed();
    void languageChanged();
    void accessibilityChanged();
    void autoCoversChanged();
    void updateNoticeChanged();
    void coverSizeChanged();
    void resumeBehaviorChanged();
    void themeChanged();
    void keyBindingsChanged();
    void padBindingsChanged();

private:
    void loadTranslator(const QString &code);
    void applyPaths();
    void migrateBiosFolders();
    void migrateKeyBindings();

    QQmlEngine *m_engine = nullptr;
    std::unique_ptr<QTranslator> m_translator;
    std::unique_ptr<QTranslator> m_qtTranslator; // Qt's own strings (dialogs, buttons)
    QString m_language;
    bool m_systemDark = true;
private:
    static inline QFont s_desktopFont;
    static inline QFont s_appFont;
};

} // namespace emuji
