#pragma once

#include "network/NetworkManager.h"
#include "scrapers/image/ImageProvider.h"
#include "scrapers/movie/MovieScraper.h"
#include "scrapers/movie/custom/CustomMovieScraperConfiguration.h"
#include "settings/Settings.h"

#include <QObject>
#include <QPointer>


namespace mediaelch {
namespace scraper {

class CustomMovieSearchJob : public MovieSearchJob
{
public:
    struct Candidate
    {
        MovieScraper* scraper;
        MovieSearchJob::Config config;
    };

    explicit CustomMovieSearchJob(QVector<Candidate> candidates, QObject* parent = nullptr);
    MovieScraper* successfulScraper() const;

protected:
    void doStart() override;
    bool doKill() override;

private:
    void startNext();
    void onSearchFinished(MovieSearchJob* job);

    QVector<Candidate> m_candidates;
    int m_nextCandidate = 0;
    MovieScraper* m_successfulScraper = nullptr;
    QPointer<MovieSearchJob> m_child;
    ScraperError m_lastError;
    QStringList m_errors;
};

class CustomMovieScraper : public MovieScraper
{
    Q_OBJECT
public:
    explicit CustomMovieScraper(CustomMovieScraperConfiguration& config, Settings& settings, QObject* parent = nullptr);
    static constexpr const char* ID = "custom-movie";

    const ScraperMeta& meta() const override;

    void initialize() override;
    bool isInitialized() const override;

    ELCH_NODISCARD MovieSearchJob* search(MovieSearchJob::Config config) override;
    /// \brief   Load a movie using the given configuration. Requires setScraperMovieIds() beforehand.
    /// \details setScraperMovieIds() needs to be called beforehand to set up a
    ///          MovieScraper<->Identifier map.
    /// \see     setScraperMovieIds()
    ELCH_NODISCARD MovieScrapeJob* loadMovie(MovieScrapeJob::Config config) override;
    /// \brief Set up a MovieScraper<->Identifier map to be used by loadMovie().
    void setScraperMovieIds(QHash<MovieScraper*, MovieIdentifier> ids);

public:
    QSet<MovieScraperInfo> scraperNativelySupports() override;

    void changeLanguage(mediaelch::Locale locale) override;

    MovieScraper* titleScraper();
    MovieScraper* scraperForInfo(MovieScraperInfo info);
    QMap<MovieScraperInfo, MovieScraper*> detailsToScrapers();
    // TODO: Maybe use some custom loadMovie() function? This seems hacky.
    QVector<MovieScraper*> scrapersNeedSearch(const QSet<MovieScraperInfo>& infos);
    static QString searchQueryForScraper(
        const QString& scraperId, const QString& title, const ImdbId& imdbId, const TmdbId& tmdbId);
    static MovieIdentifier knownMovieIdForScraper(
        const QString& scraperId, const ImdbId& imdbId, const TmdbId& tmdbId);

private:
    ImageProvider* imageProviderForInfo(int info);
    QVector<ImageProvider*> imageProvidersForInfos(QSet<MovieScraperInfo> infos);
    network::NetworkManager* network();
    void updateSupportedDetails();

private:
    CustomMovieScraperConfiguration& m_settings;
    ScraperMeta m_meta;
    network::NetworkManager m_network;
    QHash<MovieScraper*, MovieIdentifier> m_scraperMovieIds;
};

} // namespace scraper
} // namespace mediaelch
