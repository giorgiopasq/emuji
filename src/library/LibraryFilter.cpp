// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibraryFilter.h"

#include "LibraryModel.h"
#include "NaturalSort.h"
#include "core/SystemCatalog.h"

namespace emuji {

LibraryFilter::LibraryFilter(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    connect(this, &QAbstractItemModel::modelReset, this, &LibraryFilter::countChanged);
    connect(this, &QAbstractItemModel::rowsInserted, this, &LibraryFilter::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &LibraryFilter::countChanged);
    // Kept in order as titles arrive, games are renamed or given a "Sort as".
    setDynamicSortFilter(true);
    setSortRole(LibraryModel::DisplayTitleRole);
    sort(0, Qt::AscendingOrder);
}

void LibraryFilter::setSystemId(const QString &id)
{
    if (id == m_systemId)
        return;
    m_systemId = id;
    invalidateFilter();
    // Recently played: by date, newest first. Everything else: by system,
    // then by title in natural order (VI, VII, VIII, IX; 1, 2, 3).
    if (m_systemId == QLatin1String("@recent")) {
        setSortRole(LibraryModel::LastPlayedRole);
        sort(0, Qt::DescendingOrder);
    } else {
        setSortRole(LibraryModel::DisplayTitleRole);
        sort(0, Qt::AscendingOrder);
    }
    invalidate();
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
    if (m_systemId == QLatin1String("@recent"))
        return left.data(LibraryModel::LastPlayedRole).toLongLong() < right.data(LibraryModel::LastPlayedRole).toLongLong();
    const auto &systems = SystemCatalog::instance().systems();
    auto systemIndex = [&](const QString &id) {
        for (int i = 0; i < systems.size(); ++i)
            if (systems[i].id == id)
                return i;
        return int(systems.size());
    };
    const int sl = systemIndex(left.data(LibraryModel::SystemIdRole).toString());
    const int sr = systemIndex(right.data(LibraryModel::SystemIdRole).toString());
    if (sl != sr)
        return sl < sr;
    const int c = naturalCompare(left.data(LibraryModel::SortKeyRole).toString(),
                                 right.data(LibraryModel::SortKeyRole).toString());
    if (c != 0)
        return c < 0;
    return left.data(LibraryModel::PathRole).toString() < right.data(LibraryModel::PathRole).toString();
}

} // namespace emuji
