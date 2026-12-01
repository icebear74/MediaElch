#include "scrapers/movie/custom/CustomMovieScrapeJob.h"

#include "data/movie/Movie.h"
#include "log/Log.h"
#include "scrapers/movie/MovieMerger.h"
#include "scrapers/movie/MovieScraper.h"
#include "settings/Settings.h"

namespace {

QSet<MovieScraperInfo> combineScraperDetails(
    const mediaelch::scraper::CustomMovieScrapeJob::CustomScraperConfig& config)
{
    // Ensure that config.details is actually a superset of all scraper details.
    QSet<MovieScraperInfo> superset;
    for (auto i = config.scraperMap.begin(); i != config.scraperMap.end(); ++i) {
        superset.unite(i.value().details);
    }
    return superset;
}

} // namespace

namespace mediaelch {
namespace scraper {

CustomMovieScrapeJob::CustomMovieScrapeJob(CustomScraperConfig _config, QObject* parent) :
    MovieScrapeJob(MovieScrapeJob::Config{MovieIdentifier{""}, Locale::NoLocale, combineScraperDetails(_config)},
        parent),
    m_customScraperConfig{std::move(_config)}
{
}

void CustomMovieScrapeJob::doStart()
{
    if (m_customScraperConfig.scraperMap.isEmpty()) {
        emitFinished();
        return;
    }

    for (auto i = m_customScraperConfig.scraperMap.begin(); i != m_customScraperConfig.scraperMap.end(); ++i) {
        MovieScrapeJob* job = i.key()->loadMovie(i.value());
        connect(job, &MovieScrapeJob::loadFinished, this, &CustomMovieScrapeJob::onScraperFinished);
        m_jobs.push_back(job);
        m_jobNames.insert(job, i.key()->meta().name);
        job->start();
    }
}

void CustomMovieScrapeJob::onScraperFinished(MovieScrapeJob* scrapeJob)
{
    const QString name = m_jobNames.take(scrapeJob);
    if (scrapeJob->hasError()) {
        const QString message = QStringLiteral("%1: %2").arg(name, scrapeJob->errorString());
        qCWarning(generic) << "[CustomMovieScrape]" << message << scrapeJob->errorText();
        m_errors.append(message);
    }
    const auto successfulDetails = scrapeJob->successfulDetails();
    if (!successfulDetails.isEmpty()) {
        copyDetailsToMovie(*m_movie,
            scrapeJob->movie(),
            successfulDetails,
            Settings::instance()->usePlotForOutline(),
            Settings::instance()->ignoreDuplicateOriginalTitle());
        m_successfulDetails.unite(successfulDetails);
    }
    scrapeJob->deleteLater();

    const bool isRemoved = m_jobs.removeOne(scrapeJob);
    // If it does not exist, we have either multiple signals for the same job or other bugs.
    MediaElch_Assert(isRemoved);

    if (m_jobs.isEmpty()) {
        if (!m_errors.isEmpty()) {
            ScraperError error;
            error.error = ScraperError::Type::ApiError;
            error.message = tr("Some movie details could not be loaded: %1").arg(m_errors.join(QStringLiteral("; ")));
            setScraperError(error);
        }
        emitFinished();
    }
}

} // namespace scraper
} // namespace mediaelch
