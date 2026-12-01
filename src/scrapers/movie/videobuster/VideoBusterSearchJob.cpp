#include "scrapers/movie/videobuster/VideoBusterSearchJob.h"

#include "scrapers/movie/videobuster/VideoBusterApi.h"

#include "log/Log.h"

#include <QRegularExpression>
#include <QTextDocument>

namespace mediaelch {
namespace scraper {

VideoBusterSearchJob::VideoBusterSearchJob(VideoBusterApi& api, MovieSearchJob::Config _config, QObject* parent) :
    MovieSearchJob(_config, parent), m_api{api}
{
}

void VideoBusterSearchJob::doStart()
{
    QString query = config().parseYear ? MovieSearchJob::extractTitleAndYear(config().query).first : config().query;
    if (query.isEmpty()) {
        query = config().query;
    }
    m_api.searchForMovie(query, [this](QString data, ScraperError error) {
        if (error.hasError()) {
            setScraperError(error);

        } else {
            data = m_api.replaceEntities(data);
            m_results = parseSearchResults(data);
            if (m_results.isEmpty()) {
                qCWarning(generic) << "[VideoBuster] Search returned no parseable movie results for query:"
                                   << config().query;
            }
        }
        emitFinished();
    });
}

QVector<MovieSearchJob::Result> VideoBusterSearchJob::parseSearchResults(const QString& html)
{
    static const QRegularExpression headingPattern(
        R"re(<h3\b(?=[^>]*\bclass\s*=\s*["'][^"']*\bname\b[^"']*["'])[^>]*>(.*?)</h3\s*>)re",
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression anchorPattern(
        R"re(<a\b[^>]*\bhref\s*=\s*["']([^"']+)["'][^>]*>(.*?)</a\s*>)re",
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression yearPattern(R"(\s*\((\d{4})\)\s*$)");
    QVector<MovieSearchJob::Result> results;

    QRegularExpressionMatchIterator headings = headingPattern.globalMatch(html);
    while (headings.hasNext()) {
        const QRegularExpressionMatch heading = headings.next();
        const QRegularExpressionMatch anchor = anchorPattern.match(heading.captured(1));
        if (!anchor.hasMatch()) {
            continue;
        }

        QTextDocument document;
        document.setHtml(anchor.captured(2));
        QString title = document.toPlainText().trimmed();
        QDate released;
        const QRegularExpressionMatch year = yearPattern.match(title);
        if (year.hasMatch()) {
            released = QDate::fromString(year.captured(1), "yyyy");
            title = title.left(year.capturedStart()).trimmed();
        }
        if (title.isEmpty()) {
            continue;
        }

        MovieSearchJob::Result result;
        result.title = std::move(title);
        result.released = released;
        result.identifier = MovieIdentifier(anchor.captured(1));
        results.append(std::move(result));
    }
    return results;
}

} // namespace scraper
} // namespace mediaelch
