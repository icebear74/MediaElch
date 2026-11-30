#pragma once

#include "data/Filter.h"

#include <QSortFilterProxyModel>

class TvShowProxyModel : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    enum class SortMode
    {
        Title,
        FirstAired,
        EpisodeCount,
        ScrapeStatus
    };

    explicit TvShowProxyModel(QObject* parent = nullptr);
    void setFilter(QVector<Filter*> filters, QString text);
    void setSortMode(SortMode mode);

protected:
    bool filterAcceptsRow(int source_row, const QModelIndex& source_parent) const override;
    bool filterAcceptsRowItself(int sourceRow, const QModelIndex& sourceParent) const;
    bool hasAcceptedChildren(int source_row, const QModelIndex& source_parent) const;
    /// \brief Sort function for the TV show model. Sorts TV shows by title (/sort title).
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;

private:
    QVector<Filter*> m_filters;
    QString m_filterText;
    SortMode m_sortMode = SortMode::Title;
};
