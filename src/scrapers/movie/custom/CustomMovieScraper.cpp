#include "CustomMovieScraper.h"

#include "globals/Manager.h"
#include "log/Log.h"
#include "scrapers/movie/custom/CustomMovieScrapeJob.h"
#include "scrapers/movie/imdb/ImdbMovie.h"
#include "scrapers/movie/omdb/OmdbMovie.h"
#include "scrapers/movie/tmdb/TmdbMovie.h"
#include "settings/Settings.h"
#include "ui/scrapers/ScraperManager.h"
#include "utils/Containers.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace mediaelch {
namespace scraper {

CustomMovieSearchJob::CustomMovieSearchJob(QVector<Candidate> candidates, QObject* parent) :
    MovieSearchJob(candidates.isEmpty() ? MovieSearchJob::Config{} : candidates.first().config, parent),
    m_candidates{std::move(candidates)}
{
}

MovieScraper* CustomMovieSearchJob::successfulScraper() const
{
    return m_successfulScraper;
}

void CustomMovieSearchJob::doStart()
{
    if (!isFinished()) {
        startNext();
    }
}

bool CustomMovieSearchJob::doKill()
{
    if (m_child != nullptr) {
        disconnect(m_child.data(), nullptr, this, nullptr);
        m_child = nullptr;
    }
    return true;
}

void CustomMovieSearchJob::startNext()
{
    if (m_nextCandidate >= m_candidates.size()) {
        if (!m_errors.isEmpty()) {
            m_lastError.message = tr("Movie search failed: %1").arg(m_errors.join(QStringLiteral("; ")));
            setScraperError(m_lastError);
        }
        emitFinished();
        return;
    }

    const Candidate& candidate = m_candidates.at(m_nextCandidate++);
    m_child = candidate.scraper->search(candidate.config);
    connect(m_child.data(), &MovieSearchJob::searchFinished, this, &CustomMovieSearchJob::onSearchFinished);
    connect(m_child.data(), &MovieSearchJob::searchFinished, m_child.data(), &QObject::deleteLater);
    m_child->start();
}

void CustomMovieSearchJob::onSearchFinished(MovieSearchJob* job)
{
    const Candidate& candidate = m_candidates.at(m_nextCandidate - 1);
    m_child = nullptr;
    if (job->hasError()) {
        m_lastError = job->scraperError();
        m_errors.append(QStringLiteral("%1: %2").arg(candidate.scraper->meta().name, job->errorString()));
        qCWarning(generic) << "[CustomMovieSearch]" << m_errors.last();
    } else if (!job->results().isEmpty()) {
        m_results = job->results();
        m_successfulScraper = candidate.scraper;
        emitFinished();
        return;
    }
    startNext();
}

CustomMovieScraper::CustomMovieScraper(CustomMovieScraperConfiguration& config, Settings& settings, QObject* parent) :
    MovieScraper(parent), m_settings{config}
{
    m_meta.identifier = ID;
    m_meta.name = tr("Custom Movie Scraper");
    m_meta.description = tr("This scraper uses a set of other scrapers to load data from different sources. Refer to "
                            "each scraper for more details.");
    m_meta.website = "https://mediaelch.github.io/mediaelch-doc/";
    m_meta.termsOfService = "";
    m_meta.privacyPolicy = "";
    m_meta.help = "https://mediaelch.github.io/mediaelch-doc/movie/index.html";
    m_meta.supportedDetails = allMovieScraperInfos();
    // Note: This scraper is handled in a special way.
    // Default languages of all sub-scrapers are used, or rather:
    // The scraper's language setting is used.
    m_meta.supportedLanguages = {mediaelch::Locale::NoLocale};
    m_meta.defaultLocale = mediaelch::Locale::NoLocale;
    m_meta.isAdult = false;
    connect(&settings, &Settings::sigSettingsSaved, this, &CustomMovieScraper::updateSupportedDetails);
}

mediaelch::network::NetworkManager* CustomMovieScraper::network()
{
    return &m_network;
}

const MovieScraper::ScraperMeta& CustomMovieScraper::meta() const
{
    return m_meta;
}

void CustomMovieScraper::initialize()
{
    // TODO
}

bool CustomMovieScraper::isInitialized() const
{
    // TODO
    return true;
}

MovieSearchJob* CustomMovieScraper::search(MovieSearchJob::Config config)
{
    MovieScraper* scraper = titleScraper();
    MediaElch_Assert(scraper != nullptr);
    return scraper->search(std::move(config));
}

MovieScrapeJob* CustomMovieScraper::loadMovie(MovieScrapeJob::Config config)
{
    QHash<MovieScraper*, MovieScrapeJob::Config> scraperMap;
    QHash<MovieScraper*, MovieScrapeJob::Config> fallbackMap;
    QSet<MovieScraperInfo> fallbackDetails;
    QSet<QString> missingSources;
    QMap<MovieScraperInfo, QString> unavailableFallbacks;
    QSet<MovieScraperInfo> deferredFallbackErrors;
    QMap<MovieScraperInfo, MovieScraper*> fanartFallbacks;

    // TODO: Could we invert allDetails to QMap<Scraper*, QSet<Details>>?
    //       Would that make the loop below easier/faster?  We would need an intersection of both sets.
    const QMap<MovieScraperInfo, MovieScraper*> allDetails = detailsToScrapers();
    const auto& primaryIds = Settings::instance()->customMovieScraper();
    const auto& fallbackIds = Settings::instance()->customMovieScraperFallback();

    for (MovieScraperInfo detail : asConst(config.details)) {
        const QString primaryId = primaryIds.value(detail);
        const QString fallbackId = fallbackIds.value(detail);
        if (primaryId.isEmpty()) {
            continue;
        }
        if (!fallbackId.isEmpty() && fallbackId != primaryId) {
            fallbackDetails.insert(detail);
        }
        auto addDetail = [&](QHash<MovieScraper*, MovieScrapeJob::Config>& map,
                             MovieScraper* scraper,
                             bool isFallback) {
            if (scraper == nullptr || !m_scraperMovieIds.contains(scraper)
                || m_scraperMovieIds.value(scraper).str().isEmpty()) {
                if (scraper != nullptr) {
                    if (isFallback) {
                        unavailableFallbacks.insert(
                            detail, tr("%1: no movie identifier was selected").arg(scraper->meta().name));
                        if (primaryId == QStringLiteral("images.fanarttv")) {
                            deferredFallbackErrors.insert(detail);
                        }
                    } else {
                        missingSources.insert(scraper->meta().name);
                    }
                }
                return;
            }
            if (!map.contains(scraper)) {
                MovieScrapeJob::Config subConfig;
                subConfig.identifier = m_scraperMovieIds.value(scraper);
                auto* settings = Manager::instance()->scrapers().movieScraperConfig(scraper->meta().identifier);
                subConfig.locale = settings != nullptr ? settings->language() : scraper->meta().defaultLocale;
                map.insert(scraper, subConfig);
            }
            map[scraper].details.insert(detail);
            if (isFallback && primaryId == QStringLiteral("images.fanarttv")) {
                fanartFallbacks.insert(detail, scraper);
            }
        };
        addDetail(scraperMap, allDetails.value(detail, nullptr), false);
        if (!fallbackId.isEmpty() && fallbackId != primaryId) {
            auto* fallback = Manager::instance()->scrapers().movieScraper(fallbackId);
            // Fanart.tv is handled by MovieController; collect its movie-scraper
            // fallback now and choose between the fresh candidates in the controller.
            addDetail(primaryId == QStringLiteral("images.fanarttv") ? scraperMap : fallbackMap, fallback, true);
        }
    }

    // Always collect ratings from every sub-scraper that supports them.
    // The merge logic in MovieMerger uses the rating source as key, so
    // IMDb and TMDb ratings coexist without overwriting each other.
    if (config.details.contains(MovieScraperInfo::Rating)
        && fallbackIds.value(MovieScraperInfo::Rating).isEmpty()) {
        for (auto it = scraperMap.begin(); it != scraperMap.end(); ++it) {
            if (it.key()->meta().supportedDetails.contains(MovieScraperInfo::Rating)) {
                it.value().details.insert(MovieScraperInfo::Rating);
            }
        }
    }

    CustomMovieScrapeJob::CustomScraperConfig scraperConfig;
    scraperConfig.scraperMap = std::move(scraperMap);
    scraperConfig.fallbackMap = std::move(fallbackMap);
    scraperConfig.fallbackDetails = std::move(fallbackDetails);
    scraperConfig.unavailableFallbacks = std::move(unavailableFallbacks);
    scraperConfig.deferredFallbackErrors = std::move(deferredFallbackErrors);
    scraperConfig.fanartFallbacks = std::move(fanartFallbacks);
    for (const auto& source : missingSources) {
        scraperConfig.errors.append(tr("%1: no movie identifier was selected").arg(source));
    }

    return new CustomMovieScrapeJob(scraperConfig, this);
}

void CustomMovieScraper::setScraperMovieIds(QHash<MovieScraper*, MovieIdentifier> ids)
{
    m_scraperMovieIds = std::move(ids);
}

QSet<MovieScraperInfo> CustomMovieScraper::scraperNativelySupports()
{
    return m_meta.supportedDetails;
}

void CustomMovieScraper::changeLanguage(mediaelch::Locale locale)
{
    Q_UNUSED(locale)
    // no-op
}

MovieScraper* CustomMovieScraper::titleScraper()
{
    MovieScraper* scraper = scraperForInfo(MovieScraperInfo::Title);
    return scraper != nullptr ? scraper : Manager::instance()->scrapers().movieScraper(TmdbMovie::ID);
}

QString CustomMovieScraper::searchQueryForScraper(
    const QString& scraperId, const QString& title, const ImdbId& imdbId, const TmdbId& tmdbId)
{
    if (scraperId == TmdbMovie::ID && tmdbId.isValid()) {
        return tmdbId.withPrefix();
    }
    if ((scraperId == ImdbMovie::ID || scraperId == TmdbMovie::ID || scraperId == OmdbMovie::ID)
        && imdbId.isValid()) {
        return imdbId.toString();
    }
    return title;
}

MovieIdentifier CustomMovieScraper::knownMovieIdForScraper(
    const QString& scraperId, const ImdbId& imdbId, const TmdbId& tmdbId)
{
    if (scraperId == TmdbMovie::ID && tmdbId.isValid()) {
        return MovieIdentifier(tmdbId);
    }
    if ((scraperId == ImdbMovie::ID || scraperId == OmdbMovie::ID || scraperId == TmdbMovie::ID)
        && imdbId.isValid()) {
        return MovieIdentifier(imdbId);
    }
    return MovieIdentifier{};
}

QMap<MovieScraperInfo, MovieScraper*> CustomMovieScraper::detailsToScrapers()
{
    QMap<MovieScraperInfo, MovieScraper*> detailMap;

    const QMap<MovieScraperInfo, QString>& details = Settings::instance()->customMovieScraper();
    QMap<MovieScraperInfo, QString>::const_iterator i = details.constBegin();
    for (; i != details.constEnd(); ++i) {
        // User may have set detail to "do not use".
        if (!i.value().isEmpty()) {
            // In case scraper is a nullptr, we ignore it at this point.
            // The custom movie scrape job will simply not scrape anything for this detail.
            MovieScraper* scraper = Manager::instance()->scrapers().movieScraper(i.value());
            if (scraper != nullptr) {
                detailMap.insert(i.key(), scraper);
            }
        }
    }

    return detailMap;
}

void CustomMovieScraper::updateSupportedDetails()
{
    // Title must always be available!
    m_meta.supportedDetails = {MovieScraperInfo::Title};

    const QMap<MovieScraperInfo, QString>& details = Settings::instance()->customMovieScraper();
    QMap<MovieScraperInfo, QString>::const_iterator i = details.constBegin();
    for (; i != details.constEnd(); ++i) {
        if (!i.value().isEmpty()) {
            m_meta.supportedDetails << i.key();
        }
    }
}

QVector<MovieScraper*> CustomMovieScraper::scrapersNeedSearch(const QSet<MovieScraperInfo>& infos)
{
    QSet<MovieScraper*> scrapeNeeded;
    const auto details = detailsToScrapers();

    for (const MovieScraperInfo detail : infos) {
        const QString primary = Settings::instance()->customMovieScraper().value(detail);
        const QString fallback = Settings::instance()->customMovieScraperFallback().value(detail);
        if (!primary.isEmpty() && !fallback.isEmpty() && fallback != primary) {
            if (auto* scraper = Manager::instance()->scrapers().movieScraper(fallback)) {
                scrapeNeeded.insert(scraper);
            }
        }
        if (details.contains(detail)) {
            scrapeNeeded << details[detail];
        } else if (detail != MovieScraperInfo::Thumb && detail != MovieScraperInfo::Banner
                   && detail != MovieScraperInfo::Logo && detail != MovieScraperInfo::ClearArt
                   && detail != MovieScraperInfo::CdArt) {
            // Some details such as images aren't loaded from movie scrapers directly, hence
            // the list above.  But if it's missing for some other detail, we should log it.
            // The UI shouldn't allow scraping details that don't have a scraper set in the UI.
            qCDebug(generic) << "[CustomerMovieScraper] Missing scraper for detail:"
                             << movieScraperDetailToString(detail);
        }
    }

    return mediaelch::setToVector(scrapeNeeded);
}

MovieScraper* CustomMovieScraper::scraperForInfo(MovieScraperInfo info)
{
    QString identifier = Settings::instance()->customMovieScraper().value(info, "");
    MovieScraper* scraper = Manager::instance()->scrapers().movieScraper(identifier);
    return scraper;
}


} // namespace scraper
} // namespace mediaelch
