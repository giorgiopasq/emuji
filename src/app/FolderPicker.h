// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFileDialog>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace emuji {

// Choosing a folder. The desktop's window, but on KDE: that one is a tree that
// starts at "/" and looks inside every folder it shows, while the interface
// waits. One that doesn't answer (a network disk, a cloud's folder) stopped
// Emuji for good. (Seen in Plasma 6.6: KDirSelectDialog, KDirModel::hasChildren.
// Whatever is asked of it, a folder is chosen with that.) There it is a window
// of ours (qml/FolderChooser.qml) and this is what it shows: the names in a
// folder, read on another thread, never what is inside those not opened.
class FolderPicker : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString title MEMBER m_title NOTIFY changed)
    Q_PROPERTY(QString folder MEMBER m_folder NOTIFY changed) // where it opens
    Q_PROPERTY(bool ours READ ours CONSTANT)
    Q_PROPERTY(QString path READ path NOTIFY changed)
    Q_PROPERTY(QStringList folders READ folders NOTIFY changed)
    Q_PROPERTY(bool reading READ reading NOTIFY readingChanged)
    Q_PROPERTY(bool failed READ failed NOTIFY changed)
    Q_PROPERTY(QVariantList places READ places NOTIFY placesChanged) // [{ name, path }]

public:
    using QObject::QObject;
    ~FolderPicker() override;

    static bool ours();
    QString path() const { return m_path; }
    QStringList folders() const { return m_folders; }
    bool reading() const { return m_reading; }
    bool failed() const { return m_failed; }
    QVariantList places() const { return m_places; }

    Q_INVOKABLE void openNative();
    // Ours: from `folder`, or the nearest above it that is there.
    Q_INVOKABLE void start();
    Q_INVOKABLE void go(const QString &path);
    Q_INVOKABLE void enter(const QString &name);
    Q_INVOKABLE void up();

Q_SIGNALS:
    void changed();
    void readingChanged(); // also from one folder to another
    void placesChanged();
    void picked(const QString &path);

private:
    void read(const QString &path, bool nearest);

    QString m_title, m_folder, m_path;
    QStringList m_folders;
    QVariantList m_places;
    bool m_reading = false, m_failed = false;
    int m_request = 0;
    QPointer<QFileDialog> m_dialog;
};

} // namespace emuji
