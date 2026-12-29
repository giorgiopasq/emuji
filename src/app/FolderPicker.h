// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QAbstractListModel>
#include <QFileDialog>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace emuji {

// Choosing a folder. The desktop's window, but on KDE: that one is a tree that
// starts at "/" and looks inside every folder it shows, while the interface
// waits. One that doesn't answer (a network disk, a cloud's folder) stopped
// Emuji for good. (Seen in Plasma 6.6: KDirSelectDialog, KDirModel::hasChildren.
// Whatever is asked of it, a folder is chosen with that.) There it is a window
// of ours (qml/FolderChooser.qml), a tree too: the user's folder, and the other
// disks. This is what it shows, a row for each folder in sight: read on another
// thread, one by one as they are opened or chosen, never those only shown.
class FolderPicker : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString title MEMBER m_title NOTIFY changed)
    Q_PROPERTY(QString folder MEMBER m_folder NOTIFY changed) // where it opens
    Q_PROPERTY(bool ours READ ours CONSTANT)
    Q_PROPERTY(QString current READ current NOTIFY currentChanged) // the one chosen
    Q_PROPERTY(int currentRow READ currentRow NOTIFY currentChanged)
    Q_PROPERTY(bool reading READ reading NOTIFY currentChanged) // the one chosen hasn't answered yet
    Q_PROPERTY(bool failed READ failed NOTIFY currentChanged)

public:
    using QAbstractListModel::QAbstractListModel;
    ~FolderPicker() override;

    enum Role { Name = Qt::UserRole + 1, Depth, Open, Childless };
    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    static bool ours();
    QString current() const { return m_current; }
    int currentRow() const { return rowOf(m_current); }
    bool reading() const { return stateOfCurrent() == Reading; }
    bool failed() const { return stateOfCurrent() == Failed; }

    Q_INVOKABLE void openNative();
    // Ours: opened down to `folder`, or as near as it can.
    Q_INVOKABLE void start();
    Q_INVOKABLE void setCurrent(int row);
    Q_INVOKABLE void toggle(int row); // open, closed

Q_SIGNALS:
    void changed();
    void currentChanged();
    void picked(const QString &path);

private:
    enum State { Unknown, Reading, Known, Failed };
    struct Row {
        QString path, name;
        int depth = 0;
        bool open = false;
        State state = Unknown;
        QStringList inside;
    };
    int rowOf(const QString &path) const;
    State stateOfCurrent() const { const int r = currentRow(); return r < 0 ? Unknown : m_rows.at(r).state; }
    void read(int row);
    void fill(int row);

    QString m_title, m_folder, m_current, m_reveal;
    QList<Row> m_rows;
    QPointer<QFileDialog> m_dialog;
};

} // namespace emuji
