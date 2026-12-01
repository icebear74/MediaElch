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
    for (auto i = config.fallbackMap.begin(); i != config.fallbackMap.end(); ++i) {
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
        startFallbacks();
        return;
    }

    for (auto i = m_customScraperConfig.scraperMap.begin(); i != m_customScraperConfig.scraperMap.end(); ++i) {
        MovieScrapeJob* job = i.key()->loadMovie(i.value());
        connect(job, &MovieScrapeJob::loadFinished, this, &CustomMovieScrapeJob::onScraperFinished);
        m_jobs.push_back(job);
        m_jobNames.insert(job, i.key()->meta().name);
        m_jobScrapers.insert(job, i.key());
        job->start();
    }
}

QMap<MovieScraperInfo, QString> CustomMovieScrapeJob::deferredFallbackErrors() const
{
    QMap<MovieScraperInfo, QString> result = m_deferredErrors;
    for (auto detail : m_customScraperConfig.deferredFallbackErrors) {
        result.insert(detail, m_customScraperConfig.unavailableFallbacks.value(detail));
    }
    return result;
}

void CustomMovieScrapeJob::onScraperFinished(MovieScrapeJob* scrapeJob)
{
    const QString name = m_jobNames.take(scrapeJob);
    MovieScraper* source = m_jobScrapers.take(scrapeJob);
    if (scrapeJob->hasError()) {
        const QString message = QStringLiteral("%1: %2").arg(name, scrapeJob->errorString());
        qCWarning(generic) << "[CustomMovieScrape]" << message << scrapeJob->errorText();
        QSet<MovieScraperInfo> ordinaryDetails = scrapeJob->config().details;
        for (auto it = m_customScraperConfig.fanartFallbacks.cbegin();
             it != m_customScraperConfig.fanartFallbacks.cend();
             ++it) {
            if (it.value() == source && ordinaryDetails.remove(it.key())) {
                m_deferredErrors.insert(it.key(), message);
            }
        }
        if (!ordinaryDetails.isEmpty()) {
            m_errors.append(message);
        }
    }
    auto successfulDetails = scrapeJob->successfulDetails();
    successfulDetails.intersect(scrapeJob->config().details);
    QSet<MovieScraperInfo> fallbackDetails = m_customScraperConfig.fallbackDetails;
    for (auto it = m_customScraperConfig.fallbackMap.cbegin(); it != m_customScraperConfig.fallbackMap.cend(); ++it) {
        fallbackDetails.unite(it.value().details);
    }
    for (auto detail : fallbackDetails) {
        if (successfulDetails.contains(detail)
            && !movieDetailHasValue(scrapeJob->movie(), detail, Settings::instance()->usePlotForOutline())) {
            successfulDetails.remove(detail);
        }
    }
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
        if (!m_loadingFallbacks) {
            startFallbacks();
        } else {
            if (!m_errors.isEmpty()) {
                ScraperError error;
                error.error = ScraperError::Type::ApiError;
                error.message =
                    tr("Some movie details could not be loaded: %1").arg(m_errors.join(QStringLiteral("; ")));
                setScraperError(error);
            }
            emitFinished();
        }
    }
}

void CustomMovieScrapeJob::startFallbacks()
{
    m_loadingFallbacks = true;
    m_errors.append(m_customScraperConfig.errors);
    for (auto it = m_customScraperConfig.unavailableFallbacks.cbegin();
         it != m_customScraperConfig.unavailableFallbacks.cend();
         ++it) {
        if (!m_customScraperConfig.deferredFallbackErrors.contains(it.key())
            && !m_successfulDetails.contains(it.key())) {
            m_errors.append(it.value());
        }
    }
    for (auto it = m_customScraperConfig.fallbackMap.cbegin(); it != m_customScraperConfig.fallbackMap.cend(); ++it) {
        auto config = it.value();
        config.details.subtract(m_successfulDetails);
        if (config.details.isEmpty()) {
            continue;
        }
        MovieScrapeJob* job = it.key()->loadMovie(config);
        connect(job, &MovieScrapeJob::loadFinished, this, &CustomMovieScrapeJob::onScraperFinished);
        m_jobs.push_back(job);
        m_jobNames.insert(job, it.key()->meta().name);
        m_jobScrapers.insert(job, it.key());
        job->start();
    }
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
