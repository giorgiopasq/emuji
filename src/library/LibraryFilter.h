// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the games of one system (or all), for the library grid.
#pragma once

#include <QSortFilterProxyModel>
#include <QtQml/qqmlregistration.h>

namespace emuji {

class LibraryFilter : public QSortFilterProxyModel {
    Q_OBJECT
    QML_ELEMENT

    // Empty: every game.
    Q_PROPERTY(QString systemId READ systemId WRITE setSystemId NOTIFY systemIdChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

public:
    explicit LibraryFilter(QObject *parent = nullptr);

    QString systemId() const { return m_systemId; }
    void setSystemId(const QString &id);
    int count() const { return rowCount(); }

Q_SIGNALS:
    void systemIdChanged();
    void countChanged();

protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;

private:
    QString m_systemId;
};

} // namespace emuji
