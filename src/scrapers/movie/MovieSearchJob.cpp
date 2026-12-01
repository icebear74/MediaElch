#include "scrapers/movie/MovieSearchJob.h"

#include <QRegularExpression>

namespace mediaelch {
namespace scraper {

MovieSearchJob::ParsedQuery MovieSearchJob::parseSearchQuery(const QString& query)
{
    ParsedQuery parsed{query.trimmed(), 0};
    static const QRegularExpression suffix(R"(\s*(?:\(([^()]*)\)|\[([^\[\]]*)\])\s*$)");
    static const QRegularExpression yearPattern(R"(^\d{4}$)");
    while (true) {
        const auto match = suffix.match(parsed.title);
        if (!match.hasMatch()) {
            break;
        }
        const QString remaining = parsed.title.left(match.capturedStart()).trimmed();
        if (remaining.isEmpty()) {
            break;
        }
        const QString content = (match.captured(1).isNull() ? match.captured(2) : match.captured(1)).trimmed();
        if (yearPattern.match(content).hasMatch()) {
            const int year = content.toInt();
            if (year >= 1888 && year <= 2100) {
                parsed.year = year;
            }
        }
        parsed.title = remaining;
    }
    return parsed;
}

bool MovieSearchJob::matchesReleaseYear(const Result& result, int year)
{
    return year > 0 && result.released.isValid() && qAbs(result.released.year() - year) <= 2;
}

int MovieSearchJob::preferredResultIndex(const QVector<Result>& results, int year)
{
    for (int i = 0; i < results.size(); ++i) {
        if (matchesReleaseYear(results.at(i), year)) {
            return i;
        }
    }
    return results.isEmpty() ? -1 : 0;
}

QPair<QString, QString> MovieSearchJob::extractTitleAndYear(const QString& query)
{
    QVector<QRegularExpression> yearRegEx;
    yearRegEx << QRegularExpression(R"(^(.+) \((\d{4})\)$)") //
              << QRegularExpression(R"(^(.+) (\d{4})$)")     //
              << QRegularExpression(R"(^(.+) - (\d{4})$)");

    for (QRegularExpression& rxYear : yearRegEx) {
        // minimal matching
        rxYear.setPatternOptions(QRegularExpression::InvertedGreedinessOption);
        auto match = rxYear.match(query);
        if (match.hasMatch()) {
            QString searchTitle = match.captured(1);
            QString searchYear = match.captured(2);
            return {searchTitle, searchYear};
        }
    }
    return {};
}

MovieSearchJob::MovieSearchJob(MovieSearchJob::Config config, QObject* parent) :
    worker::Job(parent), m_config{std::move(config)}
{
    // Wrapper to avoid static_assert calls.
    connect(this, &Job::finished, this, [this]() { emit searchFinished(this, QPrivateSignal{}); });

    // TODO: Change to true / remove once all usages of ShowSearchJob are updated.
    setAutoDelete(false);
}

const MovieSearchJob::Config& MovieSearchJob::config() const
{
    return m_config;
}

const ScraperError& MovieSearchJob::scraperError() const
{
    return m_scraperError;
}

const QVector<MovieSearchJob::Result>& MovieSearchJob::results() const
{
    return m_results;
}

void MovieSearchJob::setScraperError(ScraperError error)
{
    m_scraperError = std::move(error);
    setError(static_cast<int>(m_scraperError.error));
    setErrorString(m_scraperError.message);
    setErrorText(m_scraperError.technical);
}

QVector<ScraperSearchResult> toOldScraperSearchResult(const QVector<MovieSearchJob::Result>& searchResults)
{
    QVector<ScraperSearchResult> results;
    for (const auto& searchResult : searchResults) {
        ScraperSearchResult result;
        result.id = searchResult.identifier.str();
        result.name = searchResult.title;
        result.released = searchResult.released;
        results.push_back(result);
    }
    return results;
}

} // namespace scraper
} // namespace mediaelch
