// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the save states of one game, for the save states window.
//
// A game's States folder holds:
//   auto.state   the resume point, written when the game is closed
//   slot1.state  the quick save (Ctrl+S / Ctrl+L)
//   save-<date>.state  saves made from the save states window
// each with a .png screenshot; user saves may have a .json with a title.
#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QString>
#include <QVector>
#include <QtQml/qqmlregistration.h>

namespace emuji {

class SaveStatesModel : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QString directory READ directory WRITE setDirectory NOTIFY directoryChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    enum Role { NameRole = Qt::UserRole + 1, TitleRole, KindRole, ImageRole, DateRole };
    enum Kind { Resume, Quick, User };
    Q_ENUM(Kind)

    explicit SaveStatesModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString directory() const { return m_dir; }
    void setDirectory(const QString &dir);
    int count() const { return int(m_items.size()); }

    Q_INVOKABLE void refresh();
    // File base name for a new user save.
    Q_INVOKABLE QString newName() const;
    Q_INVOKABLE bool rename(const QString &name, const QString &title);
    Q_INVOKABLE bool remove(const QString &name);

Q_SIGNALS:
    void directoryChanged();
    void countChanged();

private:
    struct Item {
        QString name;
        QString title;
        Kind kind;
        QString image;
        QDateTime date;
    };
    QString m_dir;
    QVector<Item> m_items;
};

} // namespace emuji
