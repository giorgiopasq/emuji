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
    // Recently played is sorted by date; everything else keeps the library order.
    if (m_systemId == QLatin1String("@recent")) {
        setDynamicSortFilter(true);
        sort(0, Qt::DescendingOrder);
    } else {
        sort(-1);
    }
    Q_EMIT systemIdChanged();
    Q_EMIT countChanged();
}

void LibraryFilter::setSearchText(const QString &text)
{
    if (text == m_search)
        return;
    m_search = text;
    invalidateFilter();
    Q_EMIT searchTextChanged();
    Q_EMIT countChanged();
}

bool LibraryFilter::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const QModelIndex i = sourceModel()->index(row, 0, parent);
    if (m_systemId == QLatin1String("@recent")) {
        if (sourceModel()->data(i, LibraryModel::LastPlayedRole).toLongLong() <= 0)
            return false;
    } else if (!m_systemId.isEmpty()
               && sourceModel()->data(i, LibraryModel::SystemIdRole).toString() != m_systemId) {
        return false;
    }
    if (m_search.isEmpty())
        return true;
    const QString title = sourceModel()->data(i, LibraryModel::DisplayTitleRole).toString();
    const QString file = sourceModel()->data(i, LibraryModel::TitleRole).toString();
    return title.contains(m_search, Qt::CaseInsensitive) || file.contains(m_search, Qt::CaseInsensitive);
}

bool LibraryFilter::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    return left.data(LibraryModel::LastPlayedRole).toLongLong() < right.data(LibraryModel::LastPlayedRole).toLongLong();
}

} // namespace emuji
