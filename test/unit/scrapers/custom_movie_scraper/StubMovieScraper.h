#pragma once

#include "data/movie/Movie.h"
#include "scrapers/movie/MovieScrapeJob.h"
#include "scrapers/movie/MovieScraper.h"

namespace test {

/// \brief Stub used to test the custom movie scraper's implementation.
class StubMovieScraper : public mediaelch::scraper::MovieScraper
{
    Q_OBJECT

public:
    explicit StubMovieScraper(const QString& id, QObject* parent = nullptr);
    ~StubMovieScraper() override = default;
    const ScraperMeta& meta() const override { return m_meta; }

    void initialize() override {}
    ELCH_NODISCARD bool isInitialized() const override { return true; }
    ELCH_NODISCARD mediaelch::scraper::MovieSearchJob* search(
        mediaelch::scraper::MovieSearchJob::Config config) override;
    ELCH_NODISCARD mediaelch::scraper::MovieScrapeJob* loadMovie(
        mediaelch::scraper::MovieScrapeJob::Config config) override;

public:
    QSet<MovieScraperInfo> scraperNativelySupports() override { return {}; }
    void changeLanguage(mediaelch::Locale locale) override { Q_UNUSED(locale) }

public:
    Movie stub_movie;
    QVector<mediaelch::scraper::MovieSearchJob::Result> searchResults;
    mediaelch::ScraperError searchError;
    mediaelch::ScraperError scrapeError;
    QSet<MovieScraperInfo> partialScrapeDetails;
    QVector<mediaelch::scraper::MovieSearchJob::Config> searchConfigs;
    QVector<mediaelch::scraper::MovieScrapeJob::Config> scrapeConfigs;

private:
    ScraperMeta m_meta;
};

/// \brief Stub used to test the custom movie scraper's implementation.
class StubMovieScrapeJob : public mediaelch::scraper::MovieScrapeJob
{
    Q_OBJECT

public:
    explicit StubMovieScrapeJob(Config config,
        Movie& stubMovie,
        mediaelch::ScraperError error,
        QSet<MovieScraperInfo> partialDetails,
        QObject* parent = nullptr);
    ~StubMovieScrapeJob() override = default;
    void doStart() override;
    QSet<MovieScraperInfo> successfulDetails() const override
    {
        return hasError() ? m_partialDetails : MovieScrapeJob::successfulDetails();
    }

private:
    mediaelch::ScraperError m_error;
    QSet<MovieScraperInfo> m_partialDetails;
};


/// \brief Stub used to test the custom movie scraper's implementation.
class StubMovieSearchJob : public mediaelch::scraper::MovieSearchJob
{
    Q_OBJECT

public:
    explicit StubMovieSearchJob(
        Config config, QVector<Result> results, mediaelch::ScraperError error, QObject* parent = nullptr) :
        MovieSearchJob(std::move(config), parent), m_error{std::move(error)}
    {
        m_results = std::move(results);
    }
    ~StubMovieSearchJob() override = default;
    void doStart() override;

private:
    mediaelch::ScraperError m_error;
};

} // namespace test
