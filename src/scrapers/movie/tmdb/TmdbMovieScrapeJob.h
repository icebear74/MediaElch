#pragma once

#include "globals/Helper.h"
#include "scrapers/movie/MovieScrapeJob.h"

#include <QJsonDocument>
#include <initializer_list>

namespace mediaelch {
namespace scraper {

class TmdbApi;

class TmdbMovieScrapeJob : public MovieScrapeJob
{
    Q_OBJECT

public:
    TmdbMovieScrapeJob(TmdbApi& api, Config _config, QObject* parent = nullptr);
    ~TmdbMovieScrapeJob() override = default;
    void doStart() override;
    QSet<MovieScraperInfo> successfulDetails() const override { return m_successfulDetails; }

private:
    void parseAndAssignInfos(const QJsonDocument& json);
    void markSuccessfulDetails(std::initializer_list<MovieScraperInfo> details);
    /// \brief Load the collection (TMDB id) and store the content in the movie.
    void loadCollection(const TmdbId& collectionTmdbId);

private:
    void onDownloadDone(ScraperData data);

private:
    TmdbApi& m_api;
    QVector<ScraperData> m_loadsLeft;
    QSet<MovieScraperInfo> m_successfulDetails;
};

} // namespace scraper
} // namespace mediaelch
