// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the games of one system (or all), for the library grid.
#pragma once

#include <QSortFilterProxyModel>
#include <QtQml/qqmlregistration.h>

namespace emuji {

class LibraryFilter : public QSortFilterProxyModel {
    Q_OBJECT
    QML_ELEMENT

    // Empty: every game. "@recent": games played, most recent first.
    Q_PROPERTY(QString systemId READ systemId WRITE setSystemId NOTIFY systemIdChanged)
    // Case-insensitive match on the title (and file name).
    Q_PROPERTY(QString searchText READ searchText WRITE setSearchText NOTIFY searchTextChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit LibraryFilter(QObject *parent = nullptr);

    QString systemId() const { return m_systemId; }
    void setSystemId(const QString &id);
    QString searchText() const { return m_search; }
    void setSearchText(const QString &text);
    int count() const { return rowCount(); }

Q_SIGNALS:
    void systemIdChanged();
    void searchTextChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QString m_systemId;
    QString m_search;
};

} // namespace emuji
