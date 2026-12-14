// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - user settings (QSettings, ~/.config/emuji/emuji.conf) and UI language.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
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
    Q_PROPERTY(bool smoothPixels READ smoothPixels WRITE setSmoothPixels NOTIFY videoChanged)
    Q_PROPERTY(bool integerScaling READ integerScaling WRITE setIntegerScaling NOTIFY videoChanged)
    Q_PROPERTY(bool autoCovers READ autoCovers WRITE setAutoCovers NOTIFY autoCoversChanged)
    Q_PROPERTY(int coverSize READ coverSize WRITE setCoverSize NOTIFY coverSizeChanged)
    // PSP rendering scale, 1 (480x272, like the console) to 5 (2400x1360); default 4.
    Q_PROPERTY(int pspScale READ pspScale WRITE setPspScale NOTIFY pspScaleChanged)
    // PS2 internal resolution multiplier: 1, 2 (default), 4 or 8.
    Q_PROPERTY(int ps2Scale READ ps2Scale WRITE setPs2Scale NOTIFY ps2ScaleChanged)
    // PSP texture upscaling (xBRZ) for text and 2D art: 1 = off, 2..4.
    Q_PROPERTY(int pspTextureScale READ pspTextureScale WRITE setPspTextureScale NOTIFY pspTextureScaleChanged)
    // Sharpening of the final PSP picture (mostly for videos): 0 off .. 3 strong.
    Q_PROPERTY(int pspSharpen READ pspSharpen WRITE setPspSharpen NOTIFY pspSharpenChanged)
    // Force smooth (linear) texture filtering in PSP games, also where a game
    // asks for blocky pixels (menus whose text xBRZ can't reach).
    Q_PROPERTY(bool pspSmoothTextures READ pspSmoothTextures WRITE setPspSmoothTextures NOTIFY pspSmoothTexturesChanged)
    // Round the staircases of blocky PSP text and 2D art (shader on the frame).
    Q_PROPERTY(bool pspRoundBlocky READ pspRoundBlocky WRITE setPspRoundBlocky NOTIFY pspRoundBlockyChanged)
    // Opening a game that has a resume point: "ask" (default), "always"
    // resume, "never" (start from the beginning).
    Q_PROPERTY(QString resumeBehavior READ resumeBehavior WRITE setResumeBehavior NOTIFY resumeBehaviorChanged)
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    // "dark", "light" or "system"
    Q_PROPERTY(QString theme READ theme WRITE setTheme NOTIFY themeChanged)
    Q_PROPERTY(bool systemPrefersDark READ systemPrefersDark CONSTANT)
    // {profile: [{id, label, key, keyName}]} for the keyboard controls page
    Q_PROPERTY(QVariantMap keyBindings READ keyBindings NOTIFY keyBindingsChanged)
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
    bool smoothPixels() const;
    void setSmoothPixels(bool on);
    bool integerScaling() const;
    void setIntegerScaling(bool on);
    bool autoCovers() const;
    int coverSize() const;
    int pspScale() const;
    int ps2Scale() const;
    void setPs2Scale(int scale);
    static QString ps2ResolutionValue(int scale); // LRPS2's option value
    void setPspScale(int scale);
    // Core option value for the scale ("1440x816").
    static QString pspResolutionValue(int scale);
    QString appVersion() const;
    int pspTextureScale() const;
    int pspSharpen() const;
    bool pspSmoothTextures() const;
    bool pspRoundBlocky() const;
    QString resumeBehavior() const;
    void setResumeBehavior(const QString &behavior);
    void setPspRoundBlocky(bool on);
    void setPspSmoothTextures(bool on);
    void setPspSharpen(int level);
    void setPspTextureScale(int scale);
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
    void videoChanged();
    void autoCoversChanged();
    void coverSizeChanged();
    void pspScaleChanged();
    void ps2ScaleChanged();
    void pspTextureScaleChanged();
    void pspSharpenChanged();
    void pspSmoothTexturesChanged();
    void pspRoundBlockyChanged();
    void resumeBehaviorChanged();
    void themeChanged();
    void keyBindingsChanged();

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
};

} // namespace emuji
