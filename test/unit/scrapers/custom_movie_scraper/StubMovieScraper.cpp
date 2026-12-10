#include "test/unit/scrapers/custom_movie_scraper/StubMovieScraper.h"

#include "scrapers/movie/MovieMerger.h"

namespace test {

StubMovieScraper::StubMovieScraper(const QString& id, QObject* parent) : MovieScraper(parent)
{
    m_meta.identifier = id;
    m_meta.name = id;
    m_meta.description = "Stub";
    m_meta.supportedDetails = mediaelch::scraper::allMovieScraperInfos();
    m_meta.supportedLanguages = {"en"};
    m_meta.defaultLocale = "en";
    m_meta.isAdult = false;
}

mediaelch::scraper::MovieSearchJob* StubMovieScraper::search(mediaelch::scraper::MovieSearchJob::Config config)
{
    using namespace mediaelch::scraper;
    searchConfigs.append(config);
    return new StubMovieSearchJob(std::move(config), searchResults, searchError, this);
}

mediaelch::scraper::MovieScrapeJob* StubMovieScraper::loadMovie(mediaelch::scraper::MovieScrapeJob::Config config)
{
    using namespace mediaelch::scraper;
    scrapeConfigs.append(config);
    return new StubMovieScrapeJob(std::move(config), stub_movie, scrapeError, partialScrapeDetails, this);
}

StubMovieScrapeJob::StubMovieScrapeJob(
    Config config, Movie& stubMovie, mediaelch::ScraperError error, QSet<MovieScraperInfo> partialDetails, QObject* parent) :
    mediaelch::scraper::MovieScrapeJob(std::move(config), parent),
    m_error{std::move(error)},
    m_partialDetails{std::move(partialDetails)}
{
    mediaelch::scraper::copyDetailsToMovie(
        movie(), stubMovie, mediaelch::scraper::allMovieScraperInfos(), false, false);
    setAutoDelete(false);
}

void StubMovieScrapeJob::doStart()
{
    if (m_error.hasError()) {
        setScraperError(m_error);
    }
    emitFinished();
}

void StubMovieSearchJob::doStart()
{
    if (m_error.hasError()) {
        setScraperError(m_error);
    }
    emitFinished();
}


} // namespace test
