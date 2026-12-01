#include "test/test_helpers.h"

#include "scrapers/movie/custom/CustomMovieScrapeJob.h"
#include "scrapers/movie/custom/CustomMovieScraper.h"
#include "scrapers/movie/MovieMerger.h"
#include "scrapers/movie/imdb/ImdbMovie.h"
#include "scrapers/movie/omdb/OmdbMovie.h"
#include "scrapers/movie/tmdb/TmdbMovie.h"
#include "settings/Settings.h"

#include "test/helpers/scraper_helpers.h"
#include "test/unit/scrapers/custom_movie_scraper/StubMovieScraper.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <memory>
#include <vector>

using namespace std::chrono_literals;
using namespace mediaelch::scraper;

static auto makeScrapeJob(const CustomMovieScrapeJob::CustomScraperConfig& config)
{
    return std::make_unique<CustomMovieScrapeJob>(config);
}

struct CustomMovieScraperTestSetup
{
    std::vector<std::unique_ptr<test::StubMovieScraper>> scrapers;
    CustomMovieScrapeJob::CustomScraperConfig mainConfig;
};

// Setup stub scrapers; we want to test whether the custom movie scraper
// correctly dispatches details.
auto setupCustomMovieScraperStubs(std::size_t N) -> CustomMovieScraperTestSetup
{
    auto setup = CustomMovieScraperTestSetup{};
    setup.scrapers.reserve(N);
    setup.mainConfig.scraperMap.reserve(safe_int_cast<int>(N));

    for (std::size_t i = 0; i < N; ++i) {
        setup.scrapers.emplace_back(std::make_unique<test::StubMovieScraper>( //
            QStringLiteral("stub-scraper-%1").arg(i),
            nullptr));
        setup.scrapers[i]->stub_movie.setTitle(QStringLiteral("name-%1").arg(i));
        setup.scrapers[i]->stub_movie.setOverview(QStringLiteral("overview-%1").arg(i));
        setup.scrapers[i]->stub_movie.setDirector(QStringLiteral("director-%1").arg(i));
        setup.scrapers[i]->stub_movie.addGenre(QStringLiteral("first-genre-%1").arg(i));
        setup.scrapers[i]->stub_movie.addGenre(QStringLiteral("second-genre-%1").arg(i));

        MovieSet movieSet;
        movieSet.name = QStringLiteral("movie-set-name-%1").arg(i);
        movieSet.overview = QStringLiteral("movie-set-overview-%1").arg(i);
        setup.scrapers[i]->stub_movie.setSet(movieSet);

        MovieScrapeJob::Config subConfig;
        subConfig.details = mediaelch::scraper::allMovieScraperInfos();
        setup.mainConfig.scraperMap.insert(setup.scrapers[i].get(), std::move(subConfig));
    }

    return setup;
}

TEST_CASE("CustomMovieScraper scrapes correct movie details", "[CustomMovieScraper][load_data]")
{
    SECTION("uses correct details if there is no overlap")
    {
        auto setup = setupCustomMovieScraperStubs(5);

        setup.mainConfig.scraperMap[setup.scrapers[0].get()].details = {MovieScraperInfo::Overview};
        setup.mainConfig.scraperMap[setup.scrapers[1].get()].details = {MovieScraperInfo::Director};
        setup.mainConfig.scraperMap[setup.scrapers[2].get()].details = {MovieScraperInfo::Title};
        setup.mainConfig.scraperMap[setup.scrapers[3].get()].details = {MovieScraperInfo::Set};
        setup.mainConfig.scraperMap[setup.scrapers[4].get()].details = {MovieScraperInfo::Genres};

        auto scrapeJob = makeScrapeJob(setup.mainConfig);
        test::scrapeMovieScraperSync(scrapeJob.get(), false);
        auto& movie = scrapeJob->movie();

        CHECK(movie.title() == "name-2");
        CHECK(movie.director() == "director-1");
        CHECK(movie.set().name == "movie-set-name-3");
        CHECK(movie.set().overview == "movie-set-overview-3");
        CHECK(movie.overview() == "overview-0");
        CHECK(movie.genres().size() == 2);
        CHECK_THAT(movie.genres(), Contains("first-genre-4"));
    }

    SECTION("succeeds if all scrapers have no details")
    {
        auto setup = setupCustomMovieScraperStubs(2);

        setup.mainConfig.scraperMap[setup.scrapers[0].get()].details = {};
        setup.mainConfig.scraperMap[setup.scrapers[1].get()].details = {};

        auto scrapeJob = makeScrapeJob(setup.mainConfig);
        test::scrapeMovieScraperSync(scrapeJob.get(), false);
        auto& movie = scrapeJob->movie();

        CHECK(movie.title().isEmpty());
        CHECK(movie.overview().isEmpty());
    }

    SECTION("reports failed sources while keeping successful details")
    {
        auto setup = setupCustomMovieScraperStubs(2);
        setup.mainConfig.scraperMap[setup.scrapers[0].get()].details = {MovieScraperInfo::Title};
        setup.mainConfig.scraperMap[setup.scrapers[1].get()].details = {MovieScraperInfo::Overview};
        setup.scrapers[0]->scrapeError = {mediaelch::ScraperError::Type::NetworkError, "connection failed", {}};

        auto job = makeScrapeJob(setup.mainConfig);
        test::scrapeMovieScraperSync(job.get(), true);
        CHECK(job->hasError());
        CHECK(job->errorString().contains("stub-scraper-0"));
        CHECK(job->errorString().contains("connection failed"));
        CHECK(job->movie().title().isEmpty());
        CHECK(job->movie().overview() == "overview-1");
        CHECK_FALSE(job->successfulDetails().contains(MovieScraperInfo::Title));
        CHECK(job->successfulDetails().contains(MovieScraperInfo::Overview));

        Movie existing;
        existing.setTitle("Existing title");
        mediaelch::scraper::copyDetailsToMovie(existing, job->movie(), job->successfulDetails(), false, false);
        CHECK(existing.title() == "Existing title");
        CHECK(existing.overview() == "overview-1");
    }

    SECTION("preserves successful fields when a source partially fails")
    {
        auto setup = setupCustomMovieScraperStubs(1);
        setup.mainConfig.scraperMap[setup.scrapers[0].get()].details = {
            MovieScraperInfo::Title, MovieScraperInfo::Overview};
        setup.scrapers[0]->scrapeError = {mediaelch::ScraperError::Type::NetworkError, "plot failed", {}};
        setup.scrapers[0]->partialScrapeDetails = {MovieScraperInfo::Title};

        auto job = makeScrapeJob(setup.mainConfig);
        test::scrapeMovieScraperSync(job.get(), true);
        CHECK(job->hasError());
        CHECK(job->movie().title() == "name-0");
        CHECK(job->successfulDetails().contains(MovieScraperInfo::Title));
        CHECK_FALSE(job->successfulDetails().contains(MovieScraperInfo::Overview));
    }
}

TEST_CASE("Custom movie searches use IDs only with compatible scrapers", "[CustomMovieScraper][search]")
{
    const ImdbId imdb("tt0322259");
    const TmdbId tmdb("584");
    const QString title = "2 Fast 2 Furious";

    CHECK(CustomMovieScraper::searchQueryForScraper(ImdbMovie::ID, title, imdb, tmdb) == imdb.toString());
    CHECK(CustomMovieScraper::searchQueryForScraper(OmdbMovie::ID, title, imdb, tmdb) == imdb.toString());
    CHECK(CustomMovieScraper::searchQueryForScraper(TmdbMovie::ID, title, imdb, tmdb) == tmdb.withPrefix());
    CHECK(CustomMovieScraper::searchQueryForScraper(TmdbMovie::ID, title, imdb, TmdbId::NoId) == imdb.toString());
    CHECK(CustomMovieScraper::searchQueryForScraper("videobuster", title, imdb, tmdb) == title);
    CHECK(CustomMovieScraper::searchQueryForScraper(ImdbMovie::ID, title, ImdbId::NoId, tmdb) == title);
}

TEST_CASE("Custom movie details reuse compatible IDs without another search", "[CustomMovieScraper][load_data]")
{
    const ImdbId imdb("tt0322259");
    const TmdbId tmdb("584");

    CHECK(CustomMovieScraper::knownMovieIdForScraper(ImdbMovie::ID, imdb, tmdb).str() == imdb.toString());
    CHECK(CustomMovieScraper::knownMovieIdForScraper(OmdbMovie::ID, imdb, tmdb).str() == imdb.toString());
    CHECK(CustomMovieScraper::knownMovieIdForScraper(TmdbMovie::ID, imdb, tmdb).str() == tmdb.toString());
    CHECK(CustomMovieScraper::knownMovieIdForScraper(TmdbMovie::ID, imdb, TmdbId::NoId).str() == imdb.toString());
    CHECK(CustomMovieScraper::knownMovieIdForScraper(ImdbMovie::ID, ImdbId::NoId, tmdb).str().isEmpty());
    CHECK(CustomMovieScraper::knownMovieIdForScraper(OmdbMovie::ID, ImdbId::NoId, tmdb).str().isEmpty());
    CHECK(CustomMovieScraper::knownMovieIdForScraper("videobuster", imdb, tmdb).str().isEmpty());
    CHECK(CustomMovieScraper::knownMovieIdForScraper(TmdbMovie::ID, ImdbId::NoId, TmdbId::NoId).str().isEmpty());
}

TEST_CASE("Custom movie search tries fallback sources in order", "[CustomMovieScraper][search]")
{
    auto setup = setupCustomMovieScraperStubs(3);
    auto* first = setup.scrapers[0].get();
    auto* second = setup.scrapers[1].get();
    auto* third = setup.scrapers[2].get();

    MovieSearchJob::Config firstConfig;
    firstConfig.query = "first query";
    MovieSearchJob::Config secondConfig;
    secondConfig.query = "second query";
    MovieSearchJob::Config thirdConfig;
    thirdConfig.query = "third query";

    SECTION("continues after errors and empty results")
    {
        first->searchError = {mediaelch::ScraperError::Type::NetworkError, "network failure", {}};
        third->searchResults.append({"Found movie", {}, MovieIdentifier("third-id")});
        CustomMovieSearchJob job({{first, firstConfig}, {second, secondConfig}, {third, thirdConfig}});
        QEventLoop loop;
        QObject::connect(&job, &MovieSearchJob::searchFinished, &loop, &QEventLoop::quit);
        job.start();
        loop.exec();

        REQUIRE_FALSE(job.hasError());
        REQUIRE(job.results().size() == 1);
        CHECK(job.results().first().identifier.str() == "third-id");
        CHECK(job.successfulScraper() == third);
        REQUIRE(first->searchConfigs.size() == 1);
        REQUIRE(second->searchConfigs.size() == 1);
        REQUIRE(third->searchConfigs.size() == 1);
        CHECK(second->searchConfigs.first().query == "second query");
    }

    SECTION("stops at the first successful result")
    {
        second->searchResults.append({"Found movie", {}, MovieIdentifier("second-id")});
        CustomMovieSearchJob job({{first, firstConfig}, {second, secondConfig}, {third, thirdConfig}});
        QEventLoop loop;
        QObject::connect(&job, &MovieSearchJob::searchFinished, &loop, &QEventLoop::quit);
        job.start();
        loop.exec();

        CHECK(job.successfulScraper() == second);
        CHECK(third->searchConfigs.isEmpty());
    }

    SECTION("reports errors if no source succeeds")
    {
        first->searchError = {mediaelch::ScraperError::Type::NetworkError, "network failure", {}};
        CustomMovieSearchJob job({{first, firstConfig}, {second, secondConfig}});
        QEventLoop loop;
        QObject::connect(&job, &MovieSearchJob::searchFinished, &loop, &QEventLoop::quit);
        job.start();
        loop.exec();

        CHECK(job.hasError());
        CHECK(job.scraperError().message.contains("network failure"));
        CHECK(job.successfulScraper() == nullptr);
    }

    SECTION("reports no results when all sources return empty")
    {
        CustomMovieSearchJob job({{first, firstConfig}, {second, secondConfig}});
        QEventLoop loop;
        QObject::connect(&job, &MovieSearchJob::searchFinished, &loop, &QEventLoop::quit);
        job.start();
        loop.exec();

        CHECK_FALSE(job.hasError());
        CHECK(job.results().isEmpty());
        CHECK(job.successfulScraper() == nullptr);
    }

    SECTION("cancelled searches do not start a source")
    {
        CustomMovieSearchJob job({{first, firstConfig}});
        job.start();
        REQUIRE(job.kill());
        QCoreApplication::processEvents();
        CHECK(job.wasKilled());
        CHECK(first->searchConfigs.isEmpty());
    }
}
