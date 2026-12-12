// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - user settings (QSettings, ~/.config/emuji/emuji.conf) and UI language.
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTranslator>
#include <QHash>
#include <QVariantList>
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
    Q_PROPERTY(QString libraryDir READ libraryDir NOTIFY changed)
    Q_PROPERTY(QString saveDir READ saveDir NOTIFY changed)
    Q_PROPERTY(bool sameFolder READ sameFolder NOTIFY changed)
    Q_PROPERTY(QString biosDir READ biosDir NOTIFY changed)
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    Q_PROPERTY(QString defaultLibraryDir READ defaultLibraryDir CONSTANT)
    Q_PROPERTY(QString embeddedSaveFolder READ embeddedSaveFolderName CONSTANT)
    Q_PROPERTY(bool smoothPixels READ smoothPixels WRITE setSmoothPixels NOTIFY videoChanged)
    Q_PROPERTY(bool integerScaling READ integerScaling WRITE setIntegerScaling NOTIFY videoChanged)
    Q_PROPERTY(bool autoCovers READ autoCovers WRITE setAutoCovers NOTIFY autoCoversChanged)
    // [{id, label, key, keyName}] for the keyboard controls page
    Q_PROPERTY(QVariantList keyBindings READ keyBindings NOTIFY keyBindingsChanged)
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
    QString libraryDir() const;
    QString saveDir() const;
    bool sameFolder() const;
    QString biosDir() const;
    QVariantList languages() const;
    bool smoothPixels() const;
    void setSmoothPixels(bool on);
    bool integerScaling() const;
    void setIntegerScaling(bool on);
    bool autoCovers() const;
    QVariantList keyBindings() const;
    int fastForwardKey() const;
    // Qt key -> RETRO_DEVICE_ID_JOYPAD_* bit, for the input manager.
    QHash<int, uint32_t> joypadKeyMap() const;

    // Assigns a key; if another action used it, the two swap keys.
    Q_INVOKABLE void setKeyBinding(const QString &id, int key);
    Q_INVOKABLE void resetKeyBindings();
    // Keys that keep their fixed meaning (Esc, F11...).
    Q_INVOKABLE bool isReservedKey(int key) const;
    void setAutoCovers(bool on);
    QString defaultLibraryDir() const;

    // Switches the UI language immediately ("it", "en").
    Q_INVOKABLE void setLanguage(const QString &code);
    // Saves the folder choice and marks onboarding as done.
    // sameFolder: saves go to <library>/Emuji, otherwise to saveDir.
    Q_INVOKABLE bool completeOnboarding(const QString &libraryDir, bool sameFolder, const QString &saveDir);
    // Turns a QML folder URL into a local path.
    Q_INVOKABLE QString urlToPath(const QUrl &url) const;
    // Opens a folder in the file manager.
    Q_INVOKABLE void openFolder(const QString &path) const;

    // Folder name used for saves when they live inside the library.
    static QString embeddedSaveFolderName() { return QStringLiteral("Saves"); }

Q_SIGNALS:
    void changed();
    void languageChanged();
    void videoChanged();
    void autoCoversChanged();
    void keyBindingsChanged();

private:
    void loadTranslator(const QString &code);
    void applyPaths();

    QQmlEngine *m_engine = nullptr;
    std::unique_ptr<QTranslator> m_translator;
    std::unique_ptr<QTranslator> m_qtTranslator; // Qt's own strings (dialogs, buttons)
    QString m_language;
};

} // namespace emuji
