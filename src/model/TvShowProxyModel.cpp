#include "TvShowProxyModel.h"

#include "globals/Globals.h"
#include "globals/Manager.h"
#include "model/tv_show/EpisodeModelItem.h"
#include "model/tv_show/SeasonModelItem.h"
#include "model/tv_show/TvShowModelItem.h"

TvShowProxyModel::TvShowProxyModel(QObject* parent) : QSortFilterProxyModel(parent)
{
}

/**
 * \brief Checks if a row accepts the filter. Checks the first column of our model (TV Show name)
 */
/*
bool TvShowProxyModel::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    Q_UNUSED(sourceParent);
    QVector<TvShow*> shows = Manager::instance()->tvShowModel()->tvShows();
    if (sourceRow < 0 || sourceRow >= shows.count())
        return true;

    TvShow *show = shows.at(sourceRow);
    for (Filter *filter: m_filters) {
        if (!filter->accepts(show))
            return false;
    }

    return true;
}
*/

bool TvShowProxyModel::filterAcceptsRow(int source_row, const QModelIndex& source_parent) const
{
    if (filterAcceptsRowItself(source_row, source_parent)) {
        return true;
    }

    // accept if any of the parents is accepted on it's own merits
    QModelIndex parent = source_parent;
    while (parent.isValid()) {
        if (filterAcceptsRowItself(parent.row(), parent.parent())) {
            return true;
        }
        parent = parent.parent();
    }

    // accept if any of the children is accepted on it's own merits
    return hasAcceptedChildren(source_row, source_parent);
}

bool TvShowProxyModel::filterAcceptsRowItself(int sourceRow, const QModelIndex& sourceParent) const
{
    if (!QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent)) {
        return false;
    }

    const QModelIndex sourceIndex = sourceModel()->index(sourceRow, 0, sourceParent);
    auto* model = dynamic_cast<TvShowModel*>(sourceModel());
    if (model == nullptr || !sourceIndex.isValid()) {
        return true;
    }

    TvShowBaseModelItem& item = model->getItem(sourceIndex);
    for (Filter* filter : m_filters) {
        bool accepted = true;
        if (item.type() == TvShowType::Episode && !filter->isInfo(TvShowFilters::Scraped)) {
            auto* episode = dynamic_cast<EpisodeModelItem*>(&item);
            accepted = episode != nullptr && filter->accepts(episode->tvShowEpisode());
        } else if (item.tvShow() != nullptr) {
            accepted = filter->accepts(item.tvShow());
        }
        if (!accepted) {
            return false;
        }
    }
    return true;
}

bool TvShowProxyModel::hasAcceptedChildren(int source_row, const QModelIndex& source_parent) const
{
    QModelIndex item = sourceModel()->index(source_row, 0, source_parent);
    if (!item.isValid()) {
        // qCDebug(generic) << "item invalid" << source_parent << source_row;
        return false;
    }

    // check if there are children
    int childCount = item.model()->rowCount(item);
    if (childCount == 0) {
        return false;
    }

    for (int i = 0; i < childCount; ++i) {
        if (filterAcceptsRowItself(i, item)) {
            return true;
        }
        // recursive call -> NOTICE that this is depth-first searching, you're probably better off with breadth first
        // search...
        if (hasAcceptedChildren(i, item)) {
            return true;
        }
    }

    return false;
}

bool TvShowProxyModel::lessThan(const QModelIndex& left, const QModelIndex& right) const
{
    auto* model = dynamic_cast<TvShowModel*>(sourceModel());
    if (model == nullptr) {
        return QSortFilterProxyModel::lessThan(left, right);
    }
    TvShowBaseModelItem& leftItem = model->getItem(left);
    TvShowBaseModelItem& rightItem = model->getItem(right);

    if (leftItem.type() == rightItem.type()) {
        if (leftItem.type() == TvShowType::Season) {
            // todo: remove dynamic cast
            return dynamic_cast<SeasonModelItem*>(&leftItem)->seasonNumber()
                   < dynamic_cast<SeasonModelItem*>(&rightItem)->seasonNumber();
        }

        if (leftItem.type() == TvShowType::Episode) {
            return dynamic_cast<EpisodeModelItem*>(&leftItem)->tvShowEpisode()->episodeNumber()
                   < dynamic_cast<EpisodeModelItem*>(&rightItem)->tvShowEpisode()->episodeNumber();
        }

        if (leftItem.type() == TvShowType::TvShow) {
            if (m_sortMode == SortMode::FirstAired) {
                const QDate leftDate = sourceModel()->data(left, TvShowRoles::FirstAiredRole).toDate();
                const QDate rightDate = sourceModel()->data(right, TvShowRoles::FirstAiredRole).toDate();
                if (leftDate.isValid() != rightDate.isValid()) {
                    return leftDate.isValid();
                }
                if (leftDate != rightDate) {
                    return leftDate < rightDate;
                }
            } else if (m_sortMode == SortMode::EpisodeCount) {
                const int leftCount = leftItem.tvShow()->episodeCount();
                const int rightCount = rightItem.tvShow()->episodeCount();
                if (leftCount != rightCount) {
                    return leftCount < rightCount;
                }
            } else if (m_sortMode == SortMode::ScrapeStatus) {
                const bool leftScraped = sourceModel()->data(left, TvShowRoles::ScrapedRole).toBool();
                const bool rightScraped = sourceModel()->data(right, TvShowRoles::ScrapedRole).toBool();
                if (leftScraped != rightScraped) {
                    return !leftScraped;
                }
            }

            const QString leftTitle = sourceModel()->data(left, TvShowRoles::SortTitleRole).toString();
            const QString rightTitle = sourceModel()->data(right, TvShowRoles::SortTitleRole).toString();
            const int cmp = QString::localeAwareCompare(leftTitle, rightTitle);
            return cmp < 0;
        }
    }

    return (
        QString::localeAwareCompare(sourceModel()->data(left).toString(), sourceModel()->data(right).toString()) < 0);
}

void TvShowProxyModel::setFilter(QVector<Filter*> filters, QString text)
{
    m_filters = std::move(filters);
    m_filterText = std::move(text);
    invalidateFilter();
}

void TvShowProxyModel::setSortMode(SortMode mode)
{
    m_sortMode = mode;
    invalidate();
    sort(0, Qt::AscendingOrder);
}
