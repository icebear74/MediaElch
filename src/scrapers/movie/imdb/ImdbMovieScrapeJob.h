#pragma once

#include "scrapers/movie/MovieScrapeJob.h"

#include <QString>

namespace mediaelch {
namespace scraper {

class ImdbApi;

class ImdbMovieScrapeJob : public MovieScrapeJob
{
    Q_OBJECT

public:
    ImdbMovieScrapeJob(ImdbApi& api, Config _config, bool loadAllTags, QObject* parent = nullptr);
    ~ImdbMovieScrapeJob() override = default;
    void doStart() override;
    QSet<MovieScraperInfo> successfulDetails() const override { return m_successfulDetails; }

private:
    void loadTags();
    void loadPlotSummary();

    bool parseAndAssignInfos(const QString& html);
    void parseAndAssignTags(const QString& html);
    void parseAndAssignOverviewFromPlotSummaryPage(const QString& html);

    static QString sanitizeAmazonMediaUrl(QString url);

    void decreaseDownloadCount();

private: // config
    ImdbApi& m_api;
    ImdbId m_imdbId;
    bool m_loadAllTags = false;

private: // initialized during scraping
    int m_itemsLeftToDownloads = 0;
    QSet<MovieScraperInfo> m_successfulDetails;
};

} // namespace scraper
} // namespace mediaelch
