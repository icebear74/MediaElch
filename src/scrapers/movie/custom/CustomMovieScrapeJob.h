#pragma once

#include "scrapers/ScraperInfos.h"
#include "scrapers/movie/MovieScrapeJob.h"

#include <QHash>
#include <QMap>
#include <QVector>

namespace mediaelch {
namespace scraper {

class MovieScraper;

class CustomMovieScrapeJob : public MovieScrapeJob
{
    Q_OBJECT

public:
    struct CustomScraperConfig
    {
        /// \brief Actual custom scraper configuration.
        QHash<MovieScraper*, MovieScrapeJob::Config> scraperMap;
        QHash<MovieScraper*, MovieScrapeJob::Config> fallbackMap;
        QSet<MovieScraperInfo> fallbackDetails;
        QStringList errors;
        QMap<MovieScraperInfo, QString> unavailableFallbacks;
        QSet<MovieScraperInfo> deferredFallbackErrors;
        QMap<MovieScraperInfo, MovieScraper*> fanartFallbacks;
    };

public:
    explicit CustomMovieScrapeJob(CustomScraperConfig _config, QObject* parent = nullptr);
    ~CustomMovieScrapeJob() override = default;

    void doStart() override;
    QSet<MovieScraperInfo> successfulDetails() const override { return m_successfulDetails; }
    QMap<MovieScraperInfo, QString> deferredFallbackErrors() const;

private slots:
    /// \brief   Signal handler when a sub-scraper is finished.
    /// \details The custom movie scraper only dispatches loading to other
    ///          scrapers.  If one of them is finished, this slot is called.
    ///          If all scrapers are finished, loadFinished() is emitted.
    void onScraperFinished(mediaelch::scraper::MovieScrapeJob* scrapeJob);
    void startFallbacks();

private:
    CustomScraperConfig m_customScraperConfig;
    QVector<MovieScrapeJob*> m_jobs;
    QHash<MovieScrapeJob*, QString> m_jobNames;
    QHash<MovieScrapeJob*, MovieScraper*> m_jobScrapers;
    QSet<MovieScraperInfo> m_successfulDetails;
    bool m_loadingFallbacks{false};
    QStringList m_errors;
    QMap<MovieScraperInfo, QString> m_deferredErrors;
};

} // namespace scraper
} // namespace mediaelch
