#include "MovieSearchWidget.h"
#include "ui_MovieSearchWidget.h"

#include "data/Locale.h"
#include "globals/Manager.h"
#include "scrapers/movie/MovieScraper.h"
#include "scrapers/movie/custom/CustomMovieScraper.h"
#include "scrapers/movie/imdb/ImdbMovie.h"
#include "scrapers/movie/omdb/OmdbMovie.h"
#include "scrapers/movie/tmdb/TmdbMovie.h"
#include "settings/Settings.h"
#include "ui/movies/MoviePreviewAdapter.h"
#include "utils/Meta.h"

#include "log/Log.h"

namespace {
bool isTmdbSearchId(const QString& query)
{
    return TmdbId::isValidPrefixedFormat(query)
           || (query.startsWith(QStringLiteral("id")) && TmdbId::isValidFormat(query.mid(2)));
}
} // namespace

MovieSearchWidget::MovieSearchWidget(QWidget* parent) : QWidget(parent), ui(new Ui::MovieSearchWidget)
{
    ui->setupUi(this);
    ui->results->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    ui->searchString->setType(MyLineEdit::TypeLoading);

    // clang-format off
    const auto indexChanged = elchOverload<int>(&QComboBox::currentIndexChanged);
    connect(ui->comboScraper,  indexChanged,                    this, &MovieSearchWidget::onScraperChanged, Qt::QueuedConnection);
    connect(ui->comboLanguage, &LanguageCombo::languageChanged, this, &MovieSearchWidget::onLanguageChanged,Qt::QueuedConnection);

    connect(ui->results,       &QTableWidget::itemDoubleClicked,      this, &MovieSearchWidget::onResultDoubleClicked);
    connect(ui->results,       &QTableWidget::currentItemChanged,     this, &MovieSearchWidget::onSelectedResultChanged);
    connect(ui->searchString,  &MyLineEdit::returnPressed,      this, &MovieSearchWidget::startSearch);
    // clang-format on

    connect(ui->searchString, &QLineEdit::textEdited, this, [this](QString searchString) {
        m_searchString = std::move(searchString);
    });

    initializeCheckBoxes();
}

MovieSearchWidget::~MovieSearchWidget()
{
    abortCurrentJobs();
    delete ui;
}

const mediaelch::Locale& MovieSearchWidget::scraperLocale() const
{
    return m_currentLanguage;
}

void MovieSearchWidget::abortAndClearResults()
{
    abortCurrentJobs();
    const bool wasBlocked = ui->results->blockSignals(true);
    ui->results->clearContents();
    ui->results->setRowCount(0);
    ui->results->blockSignals(wasBlocked);
}

void MovieSearchWidget::abortCurrentJobs()
{
    ++m_searchGeneration;
    m_resolvingImdbId = false;
    if (m_currentSearchJob != nullptr) {
        auto* job = m_currentSearchJob.data();
        m_currentSearchJob = nullptr;
        job->kill();
    }
    ui->preview->clearAndAbortPreview();
}

void MovieSearchWidget::openAndSearch(QString searchString, const ImdbId& imdbId, const TmdbId& tmdbId)
{
    setupScraperDropdown();

    m_searchString = searchString.replace(QStringLiteral("."), QStringLiteral(" "));
    m_imdbId = imdbId;
    m_tmdbId = tmdbId;

    ui->comboScraper->setEnabled(true);
    ui->detailsGroupBox->setEnabled(true);
    m_customScrapersLeft.clear();
    m_customScraperIds.clear();
    m_initialSearchScraper = nullptr;

    setSearchText();

    onScraperChanged(ui->comboScraper->currentIndex()); // calls startSearch()
}

void MovieSearchWidget::onScrapeSelectedMovie()
{
    if (ui->results->currentItem() != nullptr) {
        onResultDoubleClicked(ui->results->currentItem());
    }
}

void MovieSearchWidget::startSearch()
{
    using namespace mediaelch::scraper;

    emit sigMovieSelectionChanged(false);

    abortAndClearResults();
    // Only disable the scraper combobox during custom scraper workflows.
    // For normal searches, keep it enabled so users can switch scrapers
    // even while a search is in progress (e.g. if the current scraper is broken).
    ui->comboScraper->setEnabled(!isCustomScrapingInProgress());
    ui->comboLanguage->setEnabled(false);
    ui->searchString->setLoading(true);

    MovieSearchJob::Config config;
    config.locale = m_currentLanguage;
    const QString enteredQuery = ui->searchString->text().trimmed();
    const auto parsedQuery = MovieSearchJob::parseSearchQuery(enteredQuery);
    m_searchYear = parsedQuery.year;
    if (ImdbId::isValidFormat(enteredQuery) || isTmdbSearchId(enteredQuery)) {
        m_searchYear = MovieSearchJob::parseSearchQuery(m_searchString).year;
    }
    config.query = parsedQuery.title;
    config.includeAdult = Settings::instance()->showAdultScrapers();
    config.parseYear = false;

    MovieSearchJob* searchJob = nullptr;
    if (!isCustomScrapingInProgress()) {
        m_initialSearchScraper = nullptr;
    }
    m_incompatibleSearchSources.clear();
    if (!isCustomScrapingInProgress() && m_currentScraper->meta().identifier == CustomMovieScraper::ID) {
        auto& custom = Manager::instance()->scrapers().customMovieScraper();
        QVector<CustomMovieSearchJob::Candidate> candidates;
        QStringList ids;
        if (custom.titleScraper() != nullptr) {
            ids.append(custom.titleScraper()->meta().identifier);
        }
        ids.append(Settings::instance()->customMovieSearchFallbacks());
        const QString titleFallback = Settings::instance()->customMovieScraperFallback().value(MovieScraperInfo::Title);
        if (!titleFallback.isEmpty()) {
            ids.append(titleFallback);
        }
        ids.removeDuplicates();
        for (const QString& id : ids) {
            MovieScraper* scraper = Manager::instance()->scrapers().movieScraper(id);
            if (scraper == nullptr || scraper->meta().identifier == CustomMovieScraper::ID) {
                qCWarning(generic) << "[MovieSearch] Invalid custom search scraper:" << id;
                continue;
            }
            if (scraper->meta().isAdult && !config.includeAdult) {
                qCWarning(generic) << "[MovieSearch] Adult search scraper is disabled:" << id;
                continue;
            }
            auto candidateConfig = config;
            const bool imdbQuery = ImdbId::isValidFormat(config.query);
            const bool tmdbQuery = isTmdbSearchId(config.query);
            const bool supportsImdb = id == ImdbMovie::ID || id == OmdbMovie::ID || id == TmdbMovie::ID;
            const bool supportsTmdb = id == TmdbMovie::ID;
            if ((imdbQuery && !supportsImdb) || (tmdbQuery && !supportsTmdb)) {
                const bool matchesMovie = (imdbQuery && m_imdbId.isValid() && config.query == m_imdbId.toString())
                                          || (tmdbQuery && m_tmdbId.isValid()
                                              && (config.query == m_tmdbId.withPrefix()
                                                  || config.query == QStringLiteral("tmdb") + m_tmdbId.toString()));
                if (!matchesMovie || ImdbId::isValidFormat(m_searchString)
                    || isTmdbSearchId(m_searchString) || m_searchString.trimmed().isEmpty()) {
                    qCWarning(generic) << "[MovieSearch] Cannot use this ID with search scraper:" << id;
                    m_incompatibleSearchSources.append(scraper->meta().name);
                    continue;
                }
                candidateConfig.query = CustomMovieScraper::searchQueryForScraper(
                    id, m_searchString, m_imdbId, m_tmdbId);
                candidateConfig.query = MovieSearchJob::parseSearchQuery(candidateConfig.query).title;
            }
            auto* scraperSettings = Manager::instance()->scrapers().movieScraperConfig(id);
            candidateConfig.locale =
                scraperSettings != nullptr ? scraperSettings->language() : scraper->meta().defaultLocale;
            candidates.append({scraper, candidateConfig});
        }
        if (candidates.isEmpty()) {
            if (!m_incompatibleSearchSources.isEmpty()) {
                showError(tr("These sources cannot search the supplied ID: %1")
                              .arg(m_incompatibleSearchSources.join(QStringLiteral(", "))));
            } else {
                showError(tr("No movie search scraper is configured."));
            }
            return;
        }
        searchJob = new CustomMovieSearchJob(std::move(candidates), this);
    } else {
        searchJob = m_currentScraper->search(config);
    }
    connect(searchJob, &MovieSearchJob::searchFinished, this, &MovieSearchWidget::onShowResults);
    m_currentSearchJob = searchJob;
    m_currentSearchJob->start();
}

void MovieSearchWidget::setupScraperDropdown()
{
    ui->comboScraper->blockSignals(true);
    ui->comboScraper->clear();

    // Setup new scraper dropdown
    // TODO(Andre): Add common scraper combo box; use it in MovieMultiScrapeDialog.cpp as well
    const bool noAdultScrapers = !Settings::instance()->showAdultScrapers();
    for (const auto* scraper : Manager::instance()->scrapers().movieScrapers()) {
        if (noAdultScrapers && scraper->meta().isAdult) {
            continue;
        }
        if (scraper->meta().isAdult) {
            ui->comboScraper->addItem(
                QIcon(":/img/heart_red_open.png"), scraper->meta().name, scraper->meta().identifier);
        } else {
            ui->comboScraper->addItem(scraper->meta().name, scraper->meta().identifier);
        }
    }

    const int index = storedScraperIndex();
    ui->comboScraper->setCurrentIndex(index);

    // We must set m_currentScraper for setSearchText() to have effect.
    // Loading settings is not necessary, yet, at this point.
    const QString scraperId = ui->comboScraper->itemData(index, Qt::UserRole).toString();
    auto* scraper = Manager::instance()->scrapers().movieScraper(scraperId);
    m_currentScraper = scraper;
    MediaElch_Ensures(m_currentScraper != nullptr);

    ui->comboScraper->blockSignals(false);
}

int MovieSearchWidget::storedScraperIndex()
{
    // TODO: Also make it use identifiers, not index
    int index = Settings::instance()->currentMovieScraper();
    return (index > 0 && index < ui->comboScraper->count()) ? index : 0;
}

bool MovieSearchWidget::changeScraperTo(const QString& scraperId)
{
    for (int i = 0, count = ui->comboScraper->count(); i < count; ++i) {
        if (ui->comboScraper->itemData(i, Qt::UserRole).toString() == scraperId) {
            // Changing the scraper will trigger a new search.
            ui->comboScraper->setCurrentIndex(i);
            return true;
        }
    }
    qCCritical(generic) << "[Movie Search] Tried to change scraper to non-existing:" << scraperId;
    MediaElch_Unreachable();
}

void MovieSearchWidget::showError(const QString& message)
{
    ui->lblSuccessMessage->hide();
    ui->lblErrorMessage->setText(message);
    ui->lblErrorMessage->show();
    enableSearch();
}

void MovieSearchWidget::showSuccess(const QString& message)
{
    ui->lblErrorMessage->hide();
    ui->lblSuccessMessage->setText(message);
    ui->lblSuccessMessage->show();
    enableSearch();
}

void MovieSearchWidget::enableSearch()
{
    ui->comboScraper->setEnabled(m_customScraperIds.isEmpty());
    ui->comboLanguage->setEnabled(m_customScraperIds.isEmpty() && m_currentScraper != nullptr
                                  && m_currentScraper->meta().supportedLanguages.size() > 1);
    ui->searchString->setLoading(false);
    ui->searchString->setFocus();
}

void MovieSearchWidget::setupLanguageDropdown()
{
    using namespace mediaelch::scraper;

    if (m_currentScraper == nullptr) {
        ui->comboLanguage->setInvalid();
        qCCritical(generic) << "[MovieSearchWidget] Cannot set language dropdown in movie search widget";
        showError(tr("Internal inconsistency: Cannot set language dropdown in movie search widget!"));
        // In debug mode, be strict!
        MediaElch_Debug_Assert(m_currentScraper != nullptr);
        return;
    }

    const auto& meta = m_currentScraper->meta();
    if (meta.identifier != CustomMovieScraper::ID) {
        mediaelch::ScraperConfiguration* scraperSettings =
            Manager::instance()->scrapers().movieScraperConfig(meta.identifier);
        MediaElch_Assert(scraperSettings != nullptr);
        m_currentLanguage = scraperSettings->language();
        ui->comboLanguage->setupLanguages(meta.supportedLanguages, m_currentLanguage);

    } else {
        ui->comboLanguage->setInvalid();
        MovieScraper* titleScraper = Manager::instance()->scrapers().customMovieScraper().titleScraper();
        if (titleScraper != nullptr) {
            auto* scraperSettings =
                Manager::instance()->scrapers().movieScraperConfig(titleScraper->meta().identifier);
            m_currentLanguage =
                scraperSettings != nullptr ? scraperSettings->language() : titleScraper->meta().defaultLocale;
        }
    }
}

void MovieSearchWidget::onShowResults(mediaelch::scraper::MovieSearchJob* searchJob)
{
    using namespace mediaelch::scraper;
    auto dls = makeDeleteLaterScope(searchJob);

    if (searchJob != m_currentSearchJob) {
        // A newer search has been started; discard these stale results.
        return;
    }
    m_currentSearchJob = nullptr;

    m_currentSearchJob = nullptr;
    if (searchJob->wasKilled()) {
        // If it was killed, don't report anything, but reset the search bar.
        enableSearch();
        return;

    } else if (searchJob->hasError()) {
        qCDebug(generic) << "[MovieSearch] Got error while searching for movie" << searchJob->scraperError().message;
        showError(searchJob->scraperError().message);
        return;
    }

    qCDebug(generic) << "[MovieSearch] Count: " << searchJob->results().size();
    QString message = tr("Found %n results", "", qsizetype_to_int(searchJob->results().size()));
    auto* customSearch = dynamic_cast<CustomMovieSearchJob*>(searchJob);
    if (customSearch != nullptr && customSearch->successfulScraper() != nullptr) {
        m_initialSearchScraper = customSearch->successfulScraper();
        auto* scraperSettings =
            Manager::instance()->scrapers().movieScraperConfig(m_initialSearchScraper->meta().identifier);
        m_currentLanguage = scraperSettings != nullptr ? scraperSettings->language()
                                                      : m_initialSearchScraper->meta().defaultLocale;
        message += tr(" (source: %1)").arg(m_initialSearchScraper->meta().name);
        createCustomScraperListLabel();
    }
    if (customSearch != nullptr && searchJob->results().isEmpty() && !m_incompatibleSearchSources.isEmpty()) {
        showError(tr("No results. These sources cannot search the supplied ID: %1")
                      .arg(m_incompatibleSearchSources.join(QStringLiteral(", "))));
        return;
    }
    if (m_searchYear > 0) {
        message += tr(" (green: release year %1 +/- 2)").arg(m_searchYear);
    }
    showSuccess(message);


    for (const MovieSearchJob::Result& result : asConst(searchJob->results())) {
        const QString resultName = !result.released.isValid()
                                       ? tr("%1 (year unknown)").arg(result.title)
                                       : QStringLiteral("%1 (%2)").arg(result.title, result.released.toString("yyyy"));

        auto* item = new QTableWidgetItem(resultName);
        item->setData(Qt::UserRole, result.identifier.str());
        item->setData(Qt::UserRole + 1, result.title);
        item->setData(Qt::UserRole + 2, result.released.isValid() ? result.released.year() : 0);
        if (MovieSearchJob::matchesReleaseYear(result, m_searchYear)) {
            item->setBackground(QColor(210, 235, 210));
            item->setForeground(QColor(0, 0, 0));
            item->setToolTip(tr("Release year matches %1 +/- 2 years").arg(m_searchYear));
        }

        const int row = ui->results->rowCount();
        ui->results->insertRow(row);
        ui->results->setItem(row, 0, item);
    }
    ui->results->setCurrentCell(0, 0);
}

void MovieSearchWidget::onSelectedResultChanged(QTableWidgetItem* current, QTableWidgetItem* previous)
{
    using namespace mediaelch::scraper;

    Q_UNUSED(previous);
    if (current == nullptr) {
        // e.g. if table was cleared
        emit sigMovieSelectionChanged(false);
        return;
    }

    MediaElch_Expects(m_currentScraper != nullptr);
    MovieScraper* scraper = m_currentScraper;
    if (isCustomScrapingInProgress()) {
        scraper = Manager::instance()->scrapers().movieScraper(m_customScrapersLeft.first());
    } else if (m_currentScraper->meta().identifier == CustomMovieScraper::ID) {
        // Keep in sync with onResultDoubleClicked()
        scraper = m_initialSearchScraper;
    }
    MediaElch_Ensures(scraper != nullptr);

    m_scraperMovieId = current->data(Qt::UserRole).toString();
    ui->preview->load(mediaelch::MoviePreviewAdapter::createFor( //
        scraper,
        mediaelch::scraper::MovieIdentifier(m_scraperMovieId),
        m_currentLanguage));

    emit sigMovieSelectionChanged(true);
}

void MovieSearchWidget::onResultDoubleClicked(QTableWidgetItem* item)
{
    using namespace mediaelch::scraper;

    if (m_resolvingImdbId) {
        return;
    }

    MovieIdentifier currentIdentifier(item->data(Qt::UserRole).toString());

    // For all scrapers except the CustomMovieScraper, we simply emit
    // a signal.  The CustomMovieScraper may need to search on multiple sites.
    if (!isCustomScrapingInProgress() && m_currentScraper->meta().identifier != CustomMovieScraper::ID) {
        m_scraperMovieId = currentIdentifier.str();
        m_customScraperIds.clear();
        emit sigResultClicked();
        return;
    }

    CustomMovieScraper& custom = Manager::instance()->scrapers().customMovieScraper();

    const bool isTitleSearch = !isCustomScrapingInProgress();
    MovieScraper* selectedScraper = isTitleSearch ? m_initialSearchScraper : m_currentScraper;
    if (selectedScraper == nullptr) {
        showError(tr("No title scraper is configured."));
        return;
    }
    m_searchString = item->data(Qt::UserRole + 1).toString();
    const int selectedYear = item->data(Qt::UserRole + 2).toInt();
    if (selectedYear > 0) {
        m_searchYear = selectedYear;
    }
    if (m_searchYear > 0) {
        m_searchString += QStringLiteral(" (%1)").arg(m_searchYear);
    }
    if (selectedScraper->meta().identifier == TmdbMovie::ID) {
        const TmdbId selectedId(currentIdentifier.str());
        if (selectedId != m_tmdbId) {
            m_imdbId = ImdbId::NoId;
        }
        m_tmdbId = selectedId;
    } else if (selectedScraper->meta().identifier == ImdbMovie::ID
               || selectedScraper->meta().identifier == OmdbMovie::ID) {
        const ImdbId selectedId(currentIdentifier.str());
        if (selectedId != m_imdbId) {
            m_tmdbId = TmdbId::NoId;
        }
        m_imdbId = selectedId;
    } else {
        m_imdbId = ImdbId::NoId;
        m_tmdbId = TmdbId::NoId;
    }
    if (isTitleSearch) {
        // Current scraper is custom movie scraper (title scraper)

        MovieScraper* titleScraper = selectedScraper;
        ui->comboScraper->setEnabled(false);
        ui->comboLanguage->setEnabled(false);
        ui->detailsGroupBox->setEnabled(false);

        m_customScraperIds.insert(titleScraper, currentIdentifier);

        const auto scrapers = custom.scrapersNeedSearch(infosToLoad());
        for (const MovieScraper* scraper : scrapers) {
            if (scraper != titleScraper) {
                m_customScrapersLeft << scraper->meta().identifier;
            }
        }
    } else {
        // some other active scraper is used for "custom movie scraper".
        m_customScrapersLeft.removeOne(m_currentScraper->meta().identifier);
        m_customScraperIds.insert(m_currentScraper, currentIdentifier);
    }

    if (isTitleSearch && selectedScraper->meta().identifier == TmdbMovie::ID && !m_imdbId.isValid()
        && (m_customScrapersLeft.contains(ImdbMovie::ID) || m_customScrapersLeft.contains(OmdbMovie::ID))) {
        m_resolvingImdbId = true;
        emit sigScraperChanged(false);
        resolveImdbIdFromTmdb(currentIdentifier.str(), [this]() {
            m_resolvingImdbId = false;
            continueCustomScraping();
        });
    } else {
        continueCustomScraping();
    }
}

void MovieSearchWidget::continueCustomScraping()
{
    using namespace mediaelch::scraper;

    for (auto it = m_customScrapersLeft.begin(); it != m_customScrapersLeft.end();) {
        const MovieIdentifier id = CustomMovieScraper::knownMovieIdForScraper(*it, m_imdbId, m_tmdbId);
        if (id.str().isEmpty()) {
            ++it;
            continue;
        }
        auto* scraper = Manager::instance()->scrapers().movieScraper(*it);
        MediaElch_Assert(scraper != nullptr);
        m_customScraperIds.insert(scraper, id);
        it = m_customScrapersLeft.erase(it);
    }

    if (m_customScrapersLeft.isEmpty()) {
        m_currentScraper = &Manager::instance()->scrapers().customMovieScraper();
        emit sigScraperChanged(false);
        emit sigResultClicked();
    } else {
        emit sigScraperChanged(true);
        createCustomScraperListLabel();
        setSearchTextForScraper(m_customScrapersLeft.first());
        changeScraperTo(m_customScrapersLeft.first());
    }
}

void MovieSearchWidget::updateInfoToLoad()
{
    m_infosToLoad.clear();
    int enabledBoxCount = 0;
    const auto checkBoxes = ui->detailsGroupBox->findChildren<MyCheckBox*>();

    // Rebuild list of information to load
    for (const MyCheckBox* box : checkBoxes) {
        if (!box->isEnabled()) {
            continue;
        }
        ++enabledBoxCount;
        const int info = box->myData().toInt();
        if (info > 0 && box->isChecked()) {
            m_infosToLoad.insert(MovieScraperInfo(info));
        }
    }

    // Outline is loaded alongside Overview — no separate checkbox needed.
    if (m_infosToLoad.contains(MovieScraperInfo::Overview)) {
        m_infosToLoad.insert(MovieScraperInfo::Outline);
    }

    bool allToggled = (m_infosToLoad.size() == enabledBoxCount);
    ui->chkUnCheckAll->setChecked(allToggled);

    Settings::instance()->setScraperInfos(m_currentScraper->meta().identifier, m_infosToLoad);
}

void MovieSearchWidget::toggleAllInfo(bool checked)
{
    const auto& boxes = ui->detailsGroupBox->findChildren<MyCheckBox*>();
    for (MyCheckBox* box : boxes) {
        if (box->myData().toInt() > 0 && box->isEnabled()) {
            box->setChecked(checked);
        } else {
            box->setChecked(false);
        }
    }
    updateInfoToLoad();
}

QString MovieSearchWidget::scraperId()
{
    return m_currentScraper->meta().identifier;
}

QString MovieSearchWidget::scraperMovieId()
{
    return m_scraperMovieId;
}

QSet<MovieScraperInfo> MovieSearchWidget::infosToLoad()
{
    return m_infosToLoad;
}

void MovieSearchWidget::setCheckBoxesForCurrentScraper()
{
    const QSet<MovieScraperInfo>& scraperSupports = m_currentScraper->meta().supportedDetails;
    auto enabledInfos = Settings::instance()->scraperInfos<MovieScraperInfo>(m_currentScraper->meta().identifier);
    if (enabledInfos.isEmpty()) {
        // It's always never wanted by users to not scrape anything; so in case of invalid
        // settings, enable all checkboxes.
        enabledInfos = mediaelch::scraper::allMovieScraperInfos();
    }

    const auto boxes = ui->detailsGroupBox->findChildren<MyCheckBox*>();
    for (auto* box : boxes) {
        const MovieScraperInfo info = MovieScraperInfo(box->myData().toInt());
        const bool supportsInfo = scraperSupports.contains(info);
        const bool infoActive = supportsInfo && (enabledInfos.contains(info) || enabledInfos.isEmpty());
        box->setEnabled(supportsInfo);
        box->setChecked(infoActive);
    }
    updateInfoToLoad();
}

QHash<mediaelch::scraper::MovieScraper*, mediaelch::scraper::MovieIdentifier> MovieSearchWidget::customScraperIds()
{
    return m_customScraperIds;
}

void MovieSearchWidget::onScraperChanged(int index)
{
    if (index < 0 || index >= Manager::instance()->scrapers().movieScrapers().size()) {
        qCCritical(generic) << "[Movie Search] Selected invalid scraper:" << index;
        showError(tr("Internal inconsistency: Selected an invalid scraper!"));
        return;
    }

    const QString scraperId = ui->comboScraper->itemData(index, Qt::UserRole).toString();
    auto* scraper = Manager::instance()->scrapers().movieScraper(scraperId);
    MediaElch_Assert(scraper != nullptr);

    qCDebug(generic) << "[Movie Search] Changed scraper to:" << scraper->meta().identifier;

    m_currentScraper = scraper;
    MediaElch_Assert(m_currentScraper != nullptr);

    if (!isCustomScrapingInProgress()) {
        m_initialSearchScraper = nullptr;
        setCheckBoxesForCurrentScraper();
        // Save currently used scraper.  If the custom movie scraper is in process, don't save it.
        Settings::instance()->setCurrentMovieScraper(index);
    }

    if (m_currentScraper->meta().identifier == mediaelch::scraper::CustomMovieScraper::ID) {
        onCustomMovieScraperSelected();
        emit sigScraperChanged(true);
    } else if (!isCustomScrapingInProgress()) {
        ui->lblCustomScraperInfo->hide();
        emit sigScraperChanged(false);
    }

    setupLanguageDropdown();

    startSearch();
}

void MovieSearchWidget::onLanguageChanged()
{
    const auto& meta = m_currentScraper->meta();
    m_currentLanguage = ui->comboLanguage->currentLocale();

    // Save immediately.
    mediaelch::ScraperConfiguration* scraperSettings =
        Manager::instance()->scrapers().movieScraperConfig(meta.identifier);
    MediaElch_Assert(scraperSettings != nullptr);
    scraperSettings->setLanguage(m_currentLanguage);

    startSearch();
}

void MovieSearchWidget::onCustomMovieScraperSelected()
{
    using namespace mediaelch::scraper;
    auto* scraper = dynamic_cast<CustomMovieScraper*>(m_currentScraper);
    MediaElch_Assert(scraper != nullptr);

    m_customScraperIds.clear();

    createCustomScraperListLabel();
}

void MovieSearchWidget::createCustomScraperListLabel()
{
    using namespace mediaelch::scraper;

    CustomMovieScraper& custom = Manager::instance()->scrapers().customMovieScraper();

    MovieScraper* titleScraper = m_initialSearchScraper != nullptr ? m_initialSearchScraper : custom.titleScraper();
    if (titleScraper == nullptr) {
        ui->lblCustomScraperInfo->hide();
        return;
    }
    QString currentScraper = m_customScrapersLeft.isEmpty() //
                                 ? titleScraper->meta().identifier
                                 : m_customScrapersLeft.first();

    QString label = tr("The following scrapers need a search result before MediaElch can load all details:");
    label += QStringLiteral("<br/>");

    const auto formatScraperName = [&currentScraper](const MovieScraper* scraper) -> QString {
        if (scraper->meta().identifier == currentScraper) {
            return QStringLiteral("<b>%1</b>").arg(scraper->meta().name);
        } else {
            return scraper->meta().name;
        }
    };

    // Get all scrapers that need searching
    QStringList scraperNames;
    const auto scrapers = custom.scrapersNeedSearch(infosToLoad());
    if (!scrapers.contains(titleScraper)) {
        scraperNames << formatScraperName(titleScraper);
    }
    for (const MovieScraper* movieScraper : scrapers) {
        QString name = formatScraperName(movieScraper);
        if (movieScraper == titleScraper) {
            // title scraper is the first to be scraped: it is not selected in the
            // dropdown menu, so indicate that it's the first
            scraperNames.push_front(name);
        } else {
            scraperNames << name;
        }
    }
    label += scraperNames.join(QStringLiteral(", "));

    ui->lblCustomScraperInfo->setText(label);
    ui->lblCustomScraperInfo->setTextFormat(Qt::RichText);
    ui->lblCustomScraperInfo->show();
}

void MovieSearchWidget::setSearchText()
{
    MediaElch_Expects(m_currentScraper != nullptr);
    auto* scraper = m_currentScraper;
    if (scraper->meta().identifier == mediaelch::scraper::CustomMovieScraper::ID) {
        scraper = Manager::instance()->scrapers().customMovieScraper().titleScraper();
    }
    if (scraper != nullptr) {
        setSearchTextForScraper(scraper->meta().identifier);
    }
}

void MovieSearchWidget::initializeCheckBoxes()
{
    ui->chkActors->setMyData(static_cast<int>(MovieScraperInfo::Actors));
    ui->chkBackdrop->setMyData(static_cast<int>(MovieScraperInfo::Backdrop));
    ui->chkCertification->setMyData(static_cast<int>(MovieScraperInfo::Certification));
    ui->chkCountries->setMyData(static_cast<int>(MovieScraperInfo::Countries));
    ui->chkDirector->setMyData(static_cast<int>(MovieScraperInfo::Director));
    ui->chkGenres->setMyData(static_cast<int>(MovieScraperInfo::Genres));
    ui->chkOverview->setMyData(static_cast<int>(MovieScraperInfo::Overview));
    ui->chkPoster->setMyData(static_cast<int>(MovieScraperInfo::Poster));
    ui->chkRating->setMyData(static_cast<int>(MovieScraperInfo::Rating));
    ui->chkReleased->setMyData(static_cast<int>(MovieScraperInfo::Released));
    ui->chkRuntime->setMyData(static_cast<int>(MovieScraperInfo::Runtime));
    ui->chkSet->setMyData(static_cast<int>(MovieScraperInfo::Set));
    ui->chkStudios->setMyData(static_cast<int>(MovieScraperInfo::Studios));
    ui->chkTagline->setMyData(static_cast<int>(MovieScraperInfo::Tagline));
    ui->chkTitle->setMyData(static_cast<int>(MovieScraperInfo::Title));
    ui->chkTrailer->setMyData(static_cast<int>(MovieScraperInfo::Trailer));
    ui->chkWriter->setMyData(static_cast<int>(MovieScraperInfo::Writer));
    ui->chkLogo->setMyData(static_cast<int>(MovieScraperInfo::Logo));
    ui->chkClearArt->setMyData(static_cast<int>(MovieScraperInfo::ClearArt));
    ui->chkCdArt->setMyData(static_cast<int>(MovieScraperInfo::CdArt));
    ui->chkBanner->setMyData(static_cast<int>(MovieScraperInfo::Banner));
    ui->chkThumb->setMyData(static_cast<int>(MovieScraperInfo::Thumb));
    ui->chkTags->setMyData(static_cast<int>(MovieScraperInfo::Tags));

    const auto children = ui->detailsGroupBox->findChildren<MyCheckBox*>();
    for (const MyCheckBox* box : children) {
        MediaElch_Debug_Assert(box->myData().toInt() > 0);
        connect(box, &QAbstractButton::clicked, this, &MovieSearchWidget::updateInfoToLoad);
    }
    connect(ui->chkUnCheckAll, &QAbstractButton::clicked, this, &MovieSearchWidget::toggleAllInfo);
}

void MovieSearchWidget::setSearchTextForScraper(const QString& scraperId)
{
    ui->searchString->setText(mediaelch::scraper::CustomMovieScraper::searchQueryForScraper(
                                 scraperId, m_searchString, m_imdbId, m_tmdbId)
                                 .trimmed());
}

void MovieSearchWidget::resolveImdbIdFromTmdb(const QString& tmdbId, std::function<void()> onResolved)
{
    using namespace mediaelch::scraper;

    MovieScraper* titleScraper = m_initialSearchScraper;
    if (titleScraper == nullptr) {
        qCWarning(generic) << "[MovieSearch] No title scraper set, cannot resolve IMDB ID";
        onResolved();
        return;
    }

    MovieScrapeJob::Config config;
    config.identifier = MovieIdentifier(tmdbId);
    config.locale = m_currentLanguage;
    config.details = {MovieScraperInfo::Title};

    auto* scrapeJob = titleScraper->loadMovie(std::move(config));
    const unsigned int generation = m_searchGeneration;
    connect(scrapeJob, &MovieScrapeJob::loadFinished, this, [this, onResolved, generation](MovieScrapeJob* job) {
        if (generation != m_searchGeneration) {
            return;
        }
        if (!job->hasError() && job->movie().imdbId().isValid()) {
            m_imdbId = job->movie().imdbId();
            qCDebug(generic) << "[MovieSearch] Resolved IMDB ID from TMDb:" << m_imdbId.toString();
        } else if (job->hasError()) {
            qCWarning(generic) << "[MovieSearch] Could not resolve IMDb ID:" << job->errorString();
        }
        onResolved();
    });
    connect(scrapeJob, &MovieScrapeJob::loadFinished, scrapeJob, &QObject::deleteLater);
    scrapeJob->start();
}

void MovieSearchWidget::onSkipCurrentScraper()
{
    using namespace mediaelch::scraper;

    if (m_resolvingImdbId) {
        return;
    }

    if (isCustomScrapingInProgress()) {
        if (m_customScrapersLeft.size() == 1 && m_customScraperIds.isEmpty()) {
            showError(tr("Select a search result before loading movie information."));
            return;
        }
        // Skip a sub-scraper during multi-step workflow
        m_customScrapersLeft.removeOne(m_currentScraper->meta().identifier);

        continueCustomScraping();
    } else if (m_currentScraper->meta().identifier == CustomMovieScraper::ID) {
        // Skip the title scraper — start multi-step with remaining scrapers
        CustomMovieScraper& custom = Manager::instance()->scrapers().customMovieScraper();
        MovieScraper* titleScraper = m_initialSearchScraper != nullptr ? m_initialSearchScraper : custom.titleScraper();
        const auto scrapers = custom.scrapersNeedSearch(infosToLoad());

        ui->comboScraper->setEnabled(false);
        ui->comboLanguage->setEnabled(false);
        ui->detailsGroupBox->setEnabled(false);

        for (const MovieScraper* scraper : scrapers) {
            if (scraper != titleScraper) {
                m_customScrapersLeft << scraper->meta().identifier;
            }
        }

        if (m_customScrapersLeft.isEmpty()) {
            m_currentScraper = &custom;
            ui->detailsGroupBox->setEnabled(true);
            showError(tr("Select a search result before loading movie information."));
        } else {
            createCustomScraperListLabel();
            setSearchTextForScraper(m_customScrapersLeft.first());
            changeScraperTo(m_customScrapersLeft.first());
        }
    }
}
