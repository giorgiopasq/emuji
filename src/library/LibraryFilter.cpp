// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryFilter.h"

#include "LibraryModel.h"

namespace emuji {

LibraryFilter::LibraryFilter(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    connect(this, &QAbstractItemModel::modelReset, this, &LibraryFilter::countChanged);
    connect(this, &QAbstractItemModel::rowsInserted, this, &LibraryFilter::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &LibraryFilter::countChanged);
}

void LibraryFilter::setSystemId(const QString &id)
{
    if (id == m_systemId)
        return;
    m_systemId = id;
    invalidateFilter();
    Q_EMIT systemIdChanged();
    Q_EMIT countChanged();
}

bool LibraryFilter::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    if (m_systemId.isEmpty())
        return true;
    const QModelIndex i = sourceModel()->index(row, 0, parent);
    return sourceModel()->data(i, LibraryModel::SystemIdRole).toString() == m_systemId;
}

} // namespace emuji
