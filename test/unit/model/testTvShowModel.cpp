#include "test/test_helpers.h"

#include "data/tv_show/TvShow.h"
#include "data/tv_show/TvShowEpisode.h"
#include "model/MediaStatusColumn.h"
#include "model/TvShowModel.h"
#include "model/TvShowProxyModel.h"
#include "scrapers/tv_show/empty/EmptyTvScraper.h"
#include "ui/small_widgets/TvShowTreeView.h"

#include <QAbstractItemModelTester>
#include <QIcon>
#include <QHeaderView>
#include <QImage>
#include <QSignalSpy>
#include <QStandardItemModel>
#include <QStyleOptionViewItem>
#include <memory>

namespace {

class TitleTestScraper : public mediaelch::scraper::EmptyTv
{
public:
    QString title;
    QString originalTitle;
    bool fail = false;

    mediaelch::scraper::ShowScrapeJob* loadShow(mediaelch::scraper::ShowScrapeJob::Config config) override
    {
        class Job : public mediaelch::scraper::EmptyShowScrapeJob
        {
        public:
            Job(Config config, bool fail, QObject* parent) : EmptyShowScrapeJob(std::move(config), parent)
            {
                if (fail) {
                    setScraperError({mediaelch::ScraperError::Type::NetworkError, "Test failure", {}});
                }
            }
        };
        auto* job = new Job(std::move(config), fail, this);
        job->tvShow().setTitle(title);
        job->tvShow().setOriginalTitle(originalTitle);
        job->tvShow().setOverview("New overview");
        return job;
    }
};

class EpisodeTestScraper : public mediaelch::scraper::EmptyTv
{
public:
    bool fail = false;
    QString title;

    mediaelch::scraper::EpisodeScrapeJob* loadEpisode(mediaelch::scraper::EpisodeScrapeJob::Config config) override
    {
        class Job : public mediaelch::scraper::EmptyEpisodeScrapeJob
        {
        public:
            Job(Config config, bool failed, QObject* parent) : EmptyEpisodeScrapeJob(std::move(config), parent)
            {
                if (failed) {
                    setScraperError({mediaelch::ScraperError::Type::NetworkError, "Test failure", {}});
                }
            }
        };
        auto* job = new Job(std::move(config), fail, this);
        job->episode().setTitle(title);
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
    proxyModel.setSortMode(TvShowProxyModel::SortMode::Title);
    CHECK(sourceModel.getItem(proxyModel.mapToSource(proxyModel.index(0, 0))).tvShow() == &alpha);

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

TEST_CASE("TV show scrape-status filters use the show rather than episode status", "[model][tv_show]")
{
    TvShow show;
    TvShowEpisode episode;
    episode.setSeason(SeasonNumber(1));
    episode.setEpisode(EpisodeNumber(1));
    episode.setShow(&show);
    episode.setInfosLoaded(true);
    show.addEpisode(&episode);
    REQUIRE_FALSE(show.infoLoaded());
    TvShowModel source;
    source.appendShow(&show);
    TvShowProxyModel proxy;
    proxy.setSourceModel(&source);
    Filter scraped("TV show is scraped", "Scraped", {}, TvShowFilters::Scraped, true);
    proxy.setFilter({&scraped}, {});
    CHECK(proxy.rowCount() == 0);
    Filter notScraped("TV show is not scraped", "Not scraped", {}, TvShowFilters::Scraped, false);
    proxy.setFilter({&notScraped}, {});
    REQUIRE(proxy.rowCount() == 1);
    const auto season = proxy.index(0, 0, proxy.index(0, 0));
    CHECK(proxy.rowCount(season) == 1);
}

TEST_CASE("Extra TV artwork icons use consistent present and missing colors", "[model][tv_show][artwork]")
{
    const struct
    {
        int column;
        ImageType type;
        const char* glyph;
    } cases[] = {{3, ImageType::TvShowExtraFanart, "media-album-cover"},
        {5, ImageType::TvShowLogos, "filmgrain"},
        {6, ImageType::TvShowClearArt, "tools-media-optical-burn-image"},
        {7, ImageType::TvShowCharacterArt, "edit-image-face-show"}};
    for (const auto& test : cases) {
        CAPTURE(test.column);
        TvShow show;
        TvShowModel model;
        model.appendShow(&show);
        const auto image = [&]() {
            return model.index(0, test.column).data(Qt::DecorationRole).value<QIcon>().pixmap(16, 16).toImage();
        };
        CHECK(image() == iconWithMediaStatusColor(test.glyph, MediaStatusState::RED).pixmap(16, 16).toImage());
        show.setImage(test.type, "artwork");
        CHECK(image() == iconWithMediaStatusColor(test.glyph, MediaStatusState::GREEN).pixmap(16, 16).toImage());
    }
}
    TEST_CASE("Failed show scraping preserves metadata and completes loading", "[model][tv_show][scrape_failure]")
    {
        TvShow show;
        show.setTitle("Existing title");
        show.setOverview("Existing overview");
        show.setGenres({"Drama"});
        Rating rating;
        rating.source = "imdb";
        rating.rating = 8.0;
        show.ratings().setOrAddRating(rating);
        show.setChanged(false);
        TitleTestScraper scraper;
        scraper.fail = true;
        QSignalSpy loaded(&show, &TvShow::sigLoaded);
        show.scrapeData(&scraper,
            mediaelch::scraper::ShowIdentifier{},
            mediaelch::Locale::English,
            SeasonOrder::Aired,
            TvShowUpdateType::Show,
            {ShowScraperInfo::Title, ShowScraperInfo::Overview, ShowScraperInfo::Genres, ShowScraperInfo::Rating},
            {});
        REQUIRE(loaded.wait(5000));
        CHECK_FALSE(loaded.first().at(3).toBool());
        CHECK(show.title() == "Existing title");
        CHECK(show.overview() == "Existing overview");
        CHECK(show.genres() == QStringList{"Drama"});
        REQUIRE(show.ratings().size() == 1);
        CHECK(show.ratings().first().rating == 8.0);
        CHECK_FALSE(show.hasChanged());
    }

TEST_CASE("Episode scrape completion preserves failed and empty edits", "[model][tv_show][scrape_failure]")
{
    TvShowEpisode episode;
    episode.setTitle("Original");
    episode.setThumbnail(QUrl("https://example.test/old.jpg"));
    episode.setThumbnailImage("unsaved replacement");
    EpisodeTestScraper scraper;
    QSet<EpisodeScraperInfo> details{EpisodeScraperInfo::Title};
    bool success = true;
    SECTION("failed scraping retains pending thumbnail and reports failure")
    {
        scraper.fail = true;
        success = false;
        details.insert(EpisodeScraperInfo::Thumbnail);
    }
    SECTION("empty title leaves dirty state intact")
    {
    }
    QSignalSpy loaded(&episode, &TvShowEpisode::sigLoaded);
    episode.scrapeData(&scraper,
        mediaelch::Locale::English,
        mediaelch::scraper::ShowIdentifier{},
        SeasonOrder::Aired,
        details);
    REQUIRE(loaded.wait(5000));
    CHECK(loaded.first().at(1).toBool() == success);
    CHECK(episode.hasChanged());
    CHECK(episode.title() == "Original");
    CHECK(episode.thumbnailImage() == "unsaved replacement");
    CHECK(episode.thumbnailImageChanged());
}

    TEST_CASE("Removing replacement episode artwork retains the disk deletion request", "[model][tv_show][artwork]")
    {
        TvShowEpisode episode;
        episode.removeImage(ImageType::TvShowEpisodeThumb);
        episode.setThumbnailImage("replacement");
        CHECK_FALSE(episode.imagesToRemove().contains(ImageType::TvShowEpisodeThumb));
        episode.removeImage(ImageType::TvShowEpisodeThumb);
        CHECK(episode.imagesToRemove().contains(ImageType::TvShowEpisodeThumb));
        CHECK(episode.thumbnailImage().isEmpty());
        CHECK_FALSE(episode.thumbnailImageChanged());
    }

    TEST_CASE("Long episode titles cannot overwrite artwork columns", "[model][tv_show][artwork]")
    {
        class View : public TvShowTreeView
        {
        public:
            using TvShowTreeView::drawRow;
        } view;
        QStandardItemModel model(1, 2);
        model.setData(model.index(0, 0), static_cast<int>(TvShowType::Episode), TvShowRoles::Type);
        QPixmap icon(14, 14);
        icon.fill(Qt::green);
        model.setData(model.index(0, 1), QIcon(icon), Qt::DecorationRole);
        view.setModel(&model);
        view.setIconSize(QSize(14, 14));
        view.header()->setSectionResizeMode(QHeaderView::Fixed);
        view.header()->setStretchLastSection(false);
        view.header()->resizeSection(0, 140);
        view.header()->resizeSection(1, 100);
        QStyleOptionViewItem option;
        option.rect = QRect(0, 0, 240, 36);
        option.palette = view.palette();
        const auto render = [&](const QString& title) {
            model.setData(model.index(0, 0), title);
            QImage image(240, 36, QImage::Format_RGB32);
            image.fill(Qt::white);
            QPainter painter(&image);
            view.drawRow(&painter, option, model.index(0, 0));
            return image.copy(140, 0, 100, 36);
        };
        const QImage shortTitle = render("Short");
        const QImage longTitle = render(QString(200, 'W'));
        CHECK(shortTitle == longTitle);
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
