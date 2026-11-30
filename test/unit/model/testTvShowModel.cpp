#include "test/test_helpers.h"

#include "data/tv_show/TvShow.h"
#include "data/tv_show/TvShowEpisode.h"
#include "model/MediaStatusColumn.h"
#include "model/TvShowModel.h"
#include "model/TvShowProxyModel.h"
#include "scrapers/tv_show/empty/EmptyTvScraper.h"

#include <QAbstractItemModelTester>
#include <QIcon>
#include <QSignalSpy>
#include <memory>

namespace {

class TitleTestScraper : public mediaelch::scraper::EmptyTv
{
public:
    QString title;
    QString originalTitle;

    mediaelch::scraper::ShowScrapeJob* loadShow(mediaelch::scraper::ShowScrapeJob::Config config) override
    {
        auto* job = new mediaelch::scraper::EmptyShowScrapeJob(std::move(config), this);
        job->tvShow().setTitle(title);
        job->tvShow().setOriginalTitle(originalTitle);
        job->tvShow().setOverview("New overview");
        return job;
    }
};

} // namespace

TEST_CASE("TvShowModel", "[model][tv_show]")
{
    SECTION("passes Qt model checker with one item")
    {
        auto model = std::make_unique<TvShowModel>();
        auto show = std::make_unique<TvShow>();
        model->appendShow(show.get());
        auto tester = std::make_unique<QAbstractItemModelTester>(
            model.get(), QAbstractItemModelTester::FailureReportingMode::Fatal);
    }

    SECTION("empty model has zero rows")
    {
        TvShowModel model;
        CHECK(model.rowCount() == 0);
    }

    SECTION("rowCount increases after appending a show")
    {
        TvShowModel model;
        TvShow show;
        model.appendShow(&show);
        CHECK(model.rowCount() == 1);
    }

    SECTION("data() returns valid QVariant for first row")
    {
        TvShowModel model;
        TvShow show;
        model.appendShow(&show);
        const QVariant v = model.data(model.index(0, 0), Qt::DisplayRole);
        CHECK(v.isValid());
    }
}

TEST_CASE("TV show list can be sorted and filtered", "[model][tv_show]")
{
    TvShow alpha;
    alpha.setTitle("Alpha");
    alpha.setFirstAired(QDate(2020, 1, 1));
    TvShow zulu;
    zulu.setTitle("Zulu");
    zulu.setFirstAired(QDate(2010, 1, 1));

    TvShowModel sourceModel;
    sourceModel.appendShow(&alpha);
    sourceModel.appendShow(&zulu);
    TvShowProxyModel proxyModel;
    proxyModel.setSourceModel(&sourceModel);
    proxyModel.sort(0, Qt::AscendingOrder);

    REQUIRE(proxyModel.rowCount() == 2);
    CHECK(sourceModel.getItem(proxyModel.mapToSource(proxyModel.index(0, 0))).tvShow() == &alpha);

    proxyModel.setSortMode(TvShowProxyModel::SortMode::FirstAired);
    CHECK(sourceModel.getItem(proxyModel.mapToSource(proxyModel.index(0, 0))).tvShow() == &zulu);

    Filter notScraped("TV show is not scraped", "Not scraped", {}, TvShowFilters::Scraped, false);
    proxyModel.setFilter({&notScraped}, {});
    CHECK(proxyModel.rowCount() == 2);

    alpha.setImage(ImageType::TvShowPoster, QByteArray("poster"));
    Filter withoutPoster("TV show has no poster", "No poster", {}, TvShowFilters::Poster, false);
    proxyModel.setFilter({&withoutPoster}, {});
    REQUIRE(proxyModel.rowCount() == 1);
    CHECK(sourceModel.getItem(proxyModel.mapToSource(proxyModel.index(0, 0))).tvShow() == &zulu);
}

TEST_CASE("TV show artwork status is yellow when a season image is missing", "[model][tv_show]")
{
    TvShow show;
    TvShowEpisode episode;
    episode.setSeason(SeasonNumber(1));
    episode.setEpisode(EpisodeNumber(1));
    episode.setShow(&show);
    show.addEpisode(&episode);
    show.setImage(ImageType::TvShowPoster, QByteArray("show poster"));
    show.setSeasonImage(SeasonNumber(1), ImageType::TvShowSeasonPoster, QByteArray{});

    TvShowModel model;
    model.appendShow(&show);

    const QIcon actual = model.index(0, 1).data(Qt::DecorationRole).value<QIcon>();
    const QIcon expected = iconWithMediaStatusColor("viewimage", MediaStatusState::YELLOW);
    CHECK(actual.pixmap(16, 16).toImage() == expected.pixmap(16, 16).toImage());
}

TEST_CASE("Scraping a TV show preserves its title when the scraper returns an empty title", "[model][tv_show]")
{
    TvShow show;
    show.setTitle("Existing title");
    show.setOriginalTitle("Existing original title");
    show.setOverview("Old overview");
    TitleTestScraper scraper;
    QString expectedTitle = "Existing title";
    QString expectedOriginalTitle = "Existing original title";

    SECTION("empty scraper title")
    {
        scraper.originalTitle = "Unused original title";
    }
    SECTION("non-empty scraper title")
    {
        scraper.title = "New title";
        scraper.originalTitle = "New original title";
        expectedTitle = scraper.title;
        expectedOriginalTitle = scraper.originalTitle;
    }

    QSignalSpy loaded(&show, &TvShow::sigLoaded);
    show.scrapeData(&scraper,
        mediaelch::scraper::ShowIdentifier{},
        mediaelch::Locale::English,
        SeasonOrder::Aired,
        TvShowUpdateType::Show,
        {ShowScraperInfo::Title, ShowScraperInfo::Overview},
        {});
    REQUIRE(loaded.wait(5000));
    CHECK(show.title() == expectedTitle);
    CHECK(show.originalTitle() == expectedOriginalTitle);
    CHECK(show.overview() == "New overview");
}

TEST_CASE("TV show artwork status updates for shows, seasons and episodes", "[model][tv_show]")
{
    TvShow show;
    TvShowEpisode episode;
    episode.setSeason(SeasonNumber(1));
    episode.setEpisode(EpisodeNumber(1));
    episode.setShow(&show);
    show.addEpisode(&episode);
    TvShowModel model;
    model.appendShow(&show);
    QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Fatal);
    QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);

    const QModelIndex showIndex = model.index(0, 0);
    const QModelIndex seasonIndex = model.index(0, 0, showIndex);
    const QModelIndex episodeIndex = model.index(0, 0, seasonIndex);
    show.setImage(ImageType::TvShowPoster, QByteArray("poster"));
    CHECK(showIndex.data(TvShowRoles::HasPoster).toBool());
    REQUIRE_FALSE(changes.isEmpty());
    CHECK(changes.last().at(1).value<QModelIndex>().column() == model.columnCount() - 1);

    show.setSeasonImage(SeasonNumber(1), ImageType::TvShowSeasonPoster, QByteArray("season"));
    CHECK(seasonIndex.data(TvShowRoles::HasPoster).toBool());
    episode.setThumbnailImage(QByteArray("episode"));
    CHECK(episodeIndex.data(TvShowRoles::HasThumb).toBool());
    CHECK(model.index(0, 1, seasonIndex).data(Qt::DecorationRole).isValid() == false);
    CHECK(model.index(0, 4, seasonIndex).data(Qt::DecorationRole).isValid());
}
