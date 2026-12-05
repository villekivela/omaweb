#include "BrowserController.h"

#include "KnownExtensions.h"
#include "LinkRules.h"

#include "AddressWatch.h"
#include "DownloadPolicy.h"
#include "EngineSuggestions.h"
#include "ExtensionPackage.h"
#include "HistoryQuery.h"
#include "HistorySearch.h"
#include "PageScale.h"
#include "PaymentCards.h"
#include "SettingsMigration.h"
#include "SqliteSessionStore.h"
#include "StoredFavicons.h"
#include "ThreadedSessionStore.h"

#include <QCoreApplication>
#include <QRegularExpression>
#include <QDir>
#include <QDateTime>
#include <QDirIterator>
#include <QFileInfo>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>
#include <QQmlEngine>
#include <QStandardPaths>

#include <algorithm>
#include <iterator>
#include <ranges>

namespace omaweb {

using Capability = WindowCapabilities::Capability;

namespace {

    constexpr int persistTabsDelayMilliseconds = 400;
    constexpr qint64 awayPageStatesLongestWaitMilliseconds = 2000;
    // How many closes a Space remembers. Deep enough that a reader who shut a row
    // of tabs can walk all of them back, bounded so the store does not grow into a
    // second history of everywhere they have been.
    constexpr qsizetype retainedClosedTabs = 25;
    // How many entries a Space's Tab jump list keeps, the oldest dropped first.
    constexpr qsizetype tabJumpListLength = 32;
    // How long a Space keeps a tab Omaweb put away: long enough to come back
    // for after a holiday, bounded so the list is not a second history.
    constexpr qint64 putAwayKeptMilliseconds = 30LL * 24 * 60 * 60 * 1000;
    // How long a tab may go unshown before it is put away, in seconds, unless
    // the reader chose otherwise.
    constexpr auto putAwayAfterKey = "put-away-unused-tabs-after";
    constexpr auto knownExtensionsKey = "known-extensions";
    constexpr auto downloadDirectoryKey = "download-directory";
    // Whether this installation has told the reader it puts tabs away.
    constexpr auto putAwayNoticeKey = "put-away-notice-given";
    // How often a window that stays open checks again. The shortest limit is
    // an hour, so a tab is put away at most this long after it qualifies.
    constexpr int putAwayCheckMilliseconds = 5 * 60 * 1000;
    // Zoom factors arrive back from an engine as the doubles it rounded them to, so
    // a rung is recognised by nearness rather than by equality.
    constexpr double zoomTolerance = 0.001;

    // The engines Omaweb ships, keywords and all. Version 2 of the file is
    // the one that has them: a version-1 file was seeded with DuckDuckGo
    // alone, and is given the rest once. Version 3 gives the shipped engines
    // their suggest URLs, once.
    constexpr int searchEnginesWithPresetsVersion = 2;
    constexpr int searchEnginesWithSuggestUrlsVersion = 3;
    constexpr int searchEnginesVersion = searchEnginesWithSuggestUrlsVersion;
    const auto defaultSearchEngineId = QStringLiteral("duckduckgo");

    // How long typing has to pause before the Omnibar's text goes to a search
    // engine: a request per keystroke would send every half-typed word.
    constexpr int engineSuggestionPauseMilliseconds = 150;
    // The most Engine suggestion rows the Omnibar lists, under its own.
    constexpr qsizetype engineSuggestionLimit = 4;
    // The reader's own Space shown most recently, kept on this machine: the Sync
    // projection names the preferences it copies, and this is not one of them.
    constexpr auto readersSpaceKey = "readers-space-shown";
    constexpr auto linkRulesKey = "link-rules";

    // A query or suggest URL: somewhere to put the terms, in an address.
    bool isSearchTemplate(const QString &url)
    {
        return url.contains(QStringLiteral("{query}")) && QUrl(url).isValid();
    }

    // A query or suggest URL with the terms in place of `{query}`.
    QUrl filledTemplate(const QString &url, const QString &terms)
    {
        auto encoded = url.toUtf8();
        encoded.replace("{query}", QUrl::toPercentEncoding(terms));
        return QUrl::fromEncoded(encoded);
    }

    // The engine's own site, which a row that names the engine draws.
    QString engineSite(const QVariantMap &engine)
    {
        const QUrl query(engine.value(QStringLiteral("queryUrl")).toString());
        return query.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment)
                   .toString()
            + QLatin1Char('/');
    }

    QVariantList predefinedSearchEngines()
    {
        return {
            QVariantMap {{QStringLiteral("id"), QStringLiteral("duckduckgo")},
                {QStringLiteral("name"), QStringLiteral("DuckDuckGo")},
                {QStringLiteral("queryUrl"), QStringLiteral("https://duckduckgo.com/?q={query}")},
                {QStringLiteral("keyword"), QStringLiteral("d")},
                {QStringLiteral("suggestUrl"),
                    QStringLiteral("https://duckduckgo.com/ac/?q={query}&type=list")}},
            QVariantMap {{QStringLiteral("id"), QStringLiteral("google")},
                {QStringLiteral("name"), QStringLiteral("Google")},
                {QStringLiteral("queryUrl"),
                    QStringLiteral("https://www.google.com/search?q={query}")},
                {QStringLiteral("keyword"), QStringLiteral("g")},
                {QStringLiteral("suggestUrl"),
                    QStringLiteral(
                        "https://www.google.com/complete/search?client=firefox&q={query}")}},
            QVariantMap {{QStringLiteral("id"), QStringLiteral("bing")},
                {QStringLiteral("name"), QStringLiteral("Bing")},
                {QStringLiteral("queryUrl"),
                    QStringLiteral("https://www.bing.com/search?q={query}")},
                {QStringLiteral("keyword"), QStringLiteral("b")},
                {QStringLiteral("suggestUrl"),
                    QStringLiteral("https://api.bing.com/osjson.aspx?query={query}")}},
            QVariantMap {{QStringLiteral("id"), QStringLiteral("brave")},
                {QStringLiteral("name"), QStringLiteral("Brave Search")},
                {QStringLiteral("queryUrl"),
                    QStringLiteral("https://search.brave.com/search?q={query}")},
                {QStringLiteral("keyword"), QStringLiteral("br")},
                {QStringLiteral("suggestUrl"),
                    QStringLiteral("https://search.brave.com/api/suggest?q={query}")}},
            QVariantMap {{QStringLiteral("id"), QStringLiteral("kagi")},
                {QStringLiteral("name"), QStringLiteral("Kagi")},
                {QStringLiteral("queryUrl"), QStringLiteral("https://kagi.com/search?q={query}")},
                {QStringLiteral("keyword"), QStringLiteral("k")},
                // Kagi answers suggestions only with a subscriber's session
                // token, which Omaweb does not hold.
                {QStringLiteral("suggestUrl"), QString {}}},
            QVariantMap {{QStringLiteral("id"), QStringLiteral("ecosia")},
                {QStringLiteral("name"), QStringLiteral("Ecosia")},
                {QStringLiteral("queryUrl"),
                    QStringLiteral("https://www.ecosia.org/search?q={query}")},
                {QStringLiteral("keyword"), QStringLiteral("e")},
                {QStringLiteral("suggestUrl"),
                    QStringLiteral("https://ac.ecosia.org/autocomplete?q={query}&type=list")}},
            QVariantMap {{QStringLiteral("id"), QStringLiteral("startpage")},
                {QStringLiteral("name"), QStringLiteral("Startpage")},
                {QStringLiteral("queryUrl"),
                    QStringLiteral("https://www.startpage.com/sp/search?query={query}")},
                {QStringLiteral("keyword"), QStringLiteral("sp")},
                {QStringLiteral("suggestUrl"),
                    QStringLiteral("https://www.startpage.com/osuggestions?q={query}")}},
        };
    }

} // namespace

namespace {

    // A window that keeps what it browses writes through a thread of its own, so
    // the visits and tab changes a page reports never hold the interface for the
    // disk. Built here rather than in the constructor's initialiser so the thread
    // can be named beside the store that runs on it.
    std::shared_ptr<ThreadedSessionStore> makeRecordingStore(const SpaceStorage &storage)
    {
        return std::make_shared<ThreadedSessionStore>(
            std::make_unique<SqliteSessionStore>(storage.dataRoot()));
    }

} // namespace

BrowserController::BrowserController(SpaceStorage storage, QString configRoot, QObject *parent)
    : BrowserController(makeRecordingStore(storage), storage, std::move(configRoot), parent)
{
}

BrowserController::BrowserController(std::shared_ptr<ThreadedSessionStore> store,
    SpaceStorage storage, QString configRoot, QObject *parent)
    : BrowserController(store, store->thread(), std::move(storage), false,
          QSharedPointer<QHash<QString, int>>::create(), QSharedPointer<SessionSiteState>::create(),
          std::move(configRoot), parent)
{
}

BrowserController::BrowserController(std::shared_ptr<SessionStore> store, bool privateBrowsing,
    QSharedPointer<QHash<QString, int>> sessionPermissionDecisions,
    QSharedPointer<SessionSiteState> sessionSiteState, QString configRoot, QObject *parent)
    : BrowserController(std::move(store), nullptr, std::nullopt, privateBrowsing,
          std::move(sessionPermissionDecisions), std::move(sessionSiteState), std::move(configRoot),
          parent)
{
}

BrowserController::BrowserController(std::shared_ptr<SessionStore> store, QThread *storeThread,
    std::optional<SpaceStorage> storage, bool privateBrowsing,
    QSharedPointer<QHash<QString, int>> sessionPermissionDecisions,
    QSharedPointer<SessionSiteState> sessionSiteState, QString configRoot, QObject *parent)
    : QObject(parent)
    , m_store(std::move(store))
    , m_storage(std::move(storage))
    , m_configRoot(std::move(configRoot))
    , m_settings(m_configRoot)
    , m_privateBrowsing(privateBrowsing)
    , m_capabilities(
          privateBrowsing ? WindowCapabilities::privateWindow() : WindowCapabilities::mainWindow())
    , m_sessionPermissionDecisions(std::move(sessionPermissionDecisions))
    , m_sessionSiteState(std::move(sessionSiteState))
{
    // The interface loads a stored favicon on a thread of its own and may ask
    // after this window has gone. The question is carried to this window's
    // thread, which is where its store is called, and a question still on
    // its way when the window goes is dropped with it.
    m_faviconSource = storedfavicons::addSource(
        [this](const QString &spaceId, const QUrl &pageUrl, storedfavicons::Answer answer) {
            QMetaObject::invokeMethod(
                this,
                [this, spaceId, pageUrl, answer = std::move(answer)] {
                    m_store->findFavicon(spaceId, pageUrl, answer);
                },
                Qt::QueuedConnection);
        });
    m_pinnedTabs.setSourceModel(&m_tabs);
    m_pinnedTabs.setFilterRole(TabListModel::PinnedRole);
    m_pinnedTabs.setFilterRegularExpression(QRegularExpression(QStringLiteral("^true$")));
    m_unpinnedTabs.setSourceModel(&m_tabs);
    m_unpinnedTabs.setFilterRole(TabListModel::PinnedRole);
    m_unpinnedTabs.setFilterRegularExpression(QRegularExpression(QStringLiteral("^false$")));
    // Whether the Space on show waits for its address changes with the Space.
    connect(this, &BrowserController::activeSpaceChanged, this,
        &BrowserController::addressAwaitChanged);
    m_persistTabsTimer.setSingleShot(true);
    m_persistTabsTimer.setInterval(persistTabsDelayMilliseconds);
    connect(&m_persistTabsTimer, &QTimer::timeout, this, [this] { recordTabs(); });
    m_awayPageStatesTimer.setSingleShot(true);
    m_awayPageStatesTimer.setInterval(persistTabsDelayMilliseconds);
    connect(&m_awayPageStatesTimer, &QTimer::timeout, this, [this] { refreshRetainedTabs(); });
    m_engineSuggestionPause.setSingleShot(true);
    m_engineSuggestionPause.setInterval(engineSuggestionPauseMilliseconds);
    connect(&m_engineSuggestionPause, &QTimer::timeout, this,
        &BrowserController::askEngineForSuggestions);
    connect(&m_putAwayCheck, &QTimer::timeout, this, &BrowserController::putAwayUnusedTabs);
    // Every route to a blank tab changes the tab model: opening the first
    // address, closing the last page, switching Space, restoring a session.
    // Watching the model is what keeps the answer from depending on a caller
    // remembering to announce it.
    connect(&m_tabs, &QAbstractItemModel::rowsInserted, this, [this] { refreshAtRest(); });
    connect(&m_tabs, &QAbstractItemModel::rowsRemoved, this, [this] { refreshAtRest(); });
    connect(&m_tabs, &QAbstractItemModel::dataChanged, this, [this] { refreshAtRest(); });
    connect(&m_tabs, &QAbstractItemModel::modelReset, this, [this] { refreshAtRest(); });
    // A tab that left the Space leaves its Folder, whichever route took it. A
    // reset is a Space's tabs arriving, and its Folders come with them.
    connect(&m_tabs, &QAbstractItemModel::rowsRemoved, this, [this] {
        auto changed = false;
        for (auto &folder : m_folders) {
            changed
                = folder.tabIds.removeIf([this](const QString &id) { return !m_tabs.find(id); }) > 0
                || changed;
        }
        if (changed) {
            m_sidebarRows.refresh();
            emit foldersChanged();
            persistFolders();
        }
    });
    connect(
        this, &BrowserController::activeTabChanged, this, &BrowserController::refreshFolderFields);
    connect(this, &BrowserController::splitChanged, this, &BrowserController::refreshFolderFields);
    connect(this, &BrowserController::activeSpaceChanged, this,
        &BrowserController::foldersAvailableChanged);
    connect(this, &BrowserController::agentSpacesChanged, this,
        &BrowserController::foldersAvailableChanged);
    // The live half of the Tab window list follows the tabs on show.
    connect(&m_tabs, &QAbstractItemModel::rowsRemoved, this, [this] { refreshTabWindows(); });
    connect(&m_tabs, &QAbstractItemModel::dataChanged, this, [this] { refreshTabWindows(); });
    connect(&m_tabs, &QAbstractItemModel::modelReset, this, [this] { refreshTabWindows(); });
    // The neighbours follow the Space on show, which a switch reports as a
    // change of data, and the order of the list. They are named with the
    // change, and their tabs asked for once it is over, so a switch's own
    // calls to the store never wait behind their reads.
    m_neighbourRefresh.setSingleShot(true);
    m_neighbourRefresh.setInterval(0);
    connect(&m_neighbourRefresh, &QTimer::timeout, this, &BrowserController::askForNeighbourTabs);
    connect(&m_spaces, &QAbstractItemModel::modelReset, this, [this] { nameNeighbourSpaces(); });
    connect(&m_spaces, &QAbstractItemModel::dataChanged, this, [this] { nameNeighbourSpaces(); });
    connect(&m_spaces, &QAbstractItemModel::rowsMoved, this, [this] { nameNeighbourSpaces(); });
    connect(&m_spaces, &QAbstractItemModel::rowsInserted, this, [this] { nameNeighbourSpaces(); });
    connect(&m_spaces, &QAbstractItemModel::rowsRemoved, this, [this] { nameNeighbourSpaces(); });
    // A Tab window names its Space and wears its colour.
    connect(&m_spaces, &QAbstractItemModel::modelReset, this, [this] { refreshTabWindows(); });
    connect(&m_spaces, &QAbstractItemModel::dataChanged, this, [this] { refreshTabWindows(); });
    // The split on show is the active tab's, so every route to a new active
    // tab, a tab opened, reopened or duplicated as much as one selected, is a
    // route to a new answer.
    connect(this, &BrowserController::activeTabChanged, this, [this] { refreshSplit(); });
    connect(this, &BrowserController::activeTabChanged, this, &BrowserController::noteTabsOnShow);
    connect(this, &BrowserController::activeTabChanged, this, &BrowserController::noteTabJump);
    connect(this, &BrowserController::splitChanged, this, &BrowserController::noteTabsOnShow);
    connect(this, &BrowserController::activeSpaceChanged, this,
        &BrowserController::rememberReadersSpace);
    // The file says which keys it changed, whether Settings or the reader's
    // editor wrote it, and each reaches the chrome the one way.
    connect(&m_settings, &SettingsFile::changed, this, [this](const QStringList &keys) {
        for (const auto &key : keys) {
            emit preferenceChanged(key);
        }
        if (keys.contains(QLatin1String(putAwayAfterKey))) {
            emit putAwayAfterChanged();
        }
        if (keys.contains(QLatin1String(knownExtensionsKey))) {
            emit knownExtensionsChanged();
            fetchMissingKnownExtensions();
        }
        if (keys.contains(QLatin1String(downloadDirectoryKey))) {
            loadDownloadDirectory();
        }
    });
    initialize();
    loadDownloadDirectory();
    rememberReadersSpace();
    // Built once the store is open, because it reads the Space's Download
    // records to come up with the list it already has.
    m_downloads = new Downloads(m_store.get(), this, this);
    // A window without History search has nothing to search, and neither has
    // one that keeps nothing on disk: the search reads the Space databases a
    // SpaceStorage names. It lives on the store's thread, behind the session's
    // queued writes, so a search sees every visit recorded before it was asked.
    if (m_capabilities.allows(Capability::HistorySearch) && m_storage && storeThread) {
        m_historySearch = new HistorySearch(*m_storage);
        m_historySearch->moveToThread(storeThread);
        connect(storeThread, &QThread::finished, m_historySearch, &QObject::deleteLater);
        connect(this, &BrowserController::historySearchRequested, m_historySearch,
            &HistorySearch::search);
        connect(this, &BrowserController::historySearchSpaceForgotten, m_historySearch,
            &HistorySearch::forgetSpace);
        connect(this, &BrowserController::historySearchDelayRequested, m_historySearch,
            &HistorySearch::setDelayForTests);
        connect(m_historySearch, &HistorySearch::resultsReady, this,
            &BrowserController::historySearchAnswered);
    }
}

// A quit while a coalesced write is still pending would drop the last address
// or title a page reported. The write is queued here and lands when the store
// closes, which it does once this window lets go of it; the search, which
// owns SQLite connections of its own, is deleted on the store's thread as
// that thread ends.
BrowserController::~BrowserController()
{
    storedfavicons::removeSource(m_faviconSource);
    landPendingTabs();
}

QAbstractItemModel *BrowserController::spaces() { return &m_spaces; }

QAbstractItemModel *BrowserController::tabs() { return &m_tabs; }

// The sidebar renders pinned and ordinary tabs as two lists rather than hiding
// rows: a positioner does not reliably re-place children whose visibility
// changes, so filtering belongs in the model.
QAbstractItemModel *BrowserController::pinnedTabs() { return &m_pinnedTabs; }

QAbstractItemModel *BrowserController::unpinnedTabs() { return &m_unpinnedTabs; }

QAbstractItemModel *BrowserController::sidebarRows() { return &m_sidebarRows; }

NeighbourSpace *BrowserController::previousSpace() { return &m_previousSpace; }

NeighbourSpace *BrowserController::nextSpace() { return &m_nextSpace; }

QString BrowserController::activeSpaceId() const { return m_activeSpaceId; }

QString BrowserController::sessionSpaceId() const
{
    return m_privateBrowsing ? QString() : m_activeSpaceId;
}

QString BrowserController::activeSpaceName() const { return m_activeSpaceName; }

QString BrowserController::activeTabId() const { return m_activeTabId; }

QUrl BrowserController::activeUrl() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab ? tab->url : QUrl(QStringLiteral("about:blank"));
}

QString BrowserController::activeTitle() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    // The stored default titles are English, which the session store compares by value, so they
    // are translated here where the reader sees them.
    if (!tab || tab->title.isEmpty() || tab->title == QStringLiteral("New tab")) {
        return tr("New tab");
    }
    if (tab->title == QStringLiteral("Agent activity")) {
        return tr("Agent activity");
    }
    return tab->title;
}

QString BrowserController::activeProfilePath() const
{
    return m_storage ? m_storage->profilePathFor(m_activeSpaceId) : QString {};
}

QString BrowserController::profilePathForSpace(const QString &spaceId) const
{
    if (!m_storage) {
        return {};
    }
    for (const auto &space : m_spaces.items()) {
        if (space.id == spaceId) {
            return m_storage->profilePathFor(spaceId);
        }
    }
    return {};
}

QString BrowserController::prepareProfileForSpace(const QString &spaceId) const
{
    const auto path = profilePathForSpace(spaceId);
    if (path.isEmpty() || !QDir().mkpath(path)) {
        return {};
    }
    return path;
}

bool BrowserController::activeTabPinned() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab && tab->pinned;
}

double BrowserController::activeTabZoom() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab ? tab->zoom : 1.0;
}

bool BrowserController::activeTabBlank() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return !tab || isBlank(tab->url);
}

bool BrowserController::activeTabKeepActive() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab && tab->pinned && tab->keepActive;
}

int BrowserController::closedTabCount() const { return static_cast<int>(m_closedTabs.size()); }

QVariantList BrowserController::putAwayTabs() const
{
    QVariantList tabs;
    tabs.reserve(m_putAwayTabs.size());
    for (const auto &tab : m_putAwayTabs) {
        tabs.append(tab.toVariantMap());
    }
    return tabs;
}

bool BrowserController::reopenPutAwayTab(const QString &id)
{
    const auto entry = std::ranges::find(m_putAwayTabs, id, &PutAwayTab::id);
    if (id.isEmpty() || entry == m_putAwayTabs.end()) {
        return false;
    }
    const auto tab = *entry;
    m_putAwayTabs.erase(entry);
    m_store->recordPutAwayTabs(m_activeSpaceId, m_putAwayTabs);
    emit putAwayTabsChanged();
    reopenTab(TabState {
        .url = tab.url,
        .title = tab.title,
        .muted = tab.muted,
        .zoom = tab.zoom,
    });
    return true;
}

bool BrowserController::forgetPutAwayTabsSince(const QString &spaceId, qint64 since)
{
    auto list = spaceId == m_activeSpaceId ? m_putAwayTabs : m_store->loadPutAwayTabs(spaceId);
    if (list.removeIf([since](const PutAwayTab &tab) { return tab.putAwayAt >= since; }) == 0) {
        return true;
    }
    if (spaceId == m_activeSpaceId) {
        m_putAwayTabs = list;
        emit putAwayTabsChanged();
    }
    return m_store->recordPutAwayTabs(spaceId, list);
}

void BrowserController::setNowForTests(qint64 milliseconds) { m_nowForTests = milliseconds; }

void BrowserController::setExtensionsAskForTests(ExtensionInstaller::Ask ask)
{
    m_extensionsAsk = ask;
    m_extensionInstaller.reset();
}

qint64 BrowserController::putAwayLimit() const { return 1000LL * putAwayAfterSeconds(); }

int BrowserController::putAwayAfterSeconds() const
{
    return m_settings.value(QString::fromLatin1(putAwayAfterKey)).toInt();
}

// Only a limit Settings offers is taken, which is the file's rule for the key.
bool BrowserController::setPutAwayAfterSeconds(int seconds)
{
    return setPreference(QString::fromLatin1(putAwayAfterKey), QString::number(seconds));
}

bool BrowserController::putAwayNotice() const { return m_putAwayNotice; }

void BrowserController::dismissPutAwayNotice()
{
    if (!m_putAwayNotice) {
        return;
    }
    m_putAwayNotice = false;
    emit putAwayNoticeChanged();
}

// Written down as it is raised rather than when it is dismissed, so a window
// closed with the notice up does not raise it again.
void BrowserController::raisePutAwayNotice()
{
    const auto key = QString::fromLatin1(putAwayNoticeKey);
    if (preference(key) == QStringLiteral("true") || !setPreference(key, QStringLiteral("true"))) {
        return;
    }
    m_putAwayNotice = true;
    emit putAwayNoticeChanged();
}

void BrowserController::setPutAwayCheckIntervalForTests(int milliseconds)
{
    m_putAwayCheck.start(milliseconds);
}

void BrowserController::setDraggedTab(const QString &tabId) { m_draggedTabId = tabId; }

void BrowserController::setAgentTabIds(const QStringList &tabIds)
{
    m_agentTabIds = QSet<QString>(tabIds.cbegin(), tabIds.cend());
}

qint64 BrowserController::now() const
{
    return m_nowForTests > 0 ? m_nowForTests : QDateTime::currentMSecsSinceEpoch();
}

void BrowserController::noteTabsOnShow()
{
    QStringList shownNow {m_activeTabId};
    if (const auto beside = tabBesideId(); !beside.isEmpty()) {
        shownNow.append(beside);
    }
    const auto time = now();
    for (const auto &id : m_tabsOnShow + shownNow) {
        if (auto *tab = m_tabs.find(id)) {
            tab->lastShownAt = time;
        }
    }
    m_tabsOnShow = shownNow;
    schedulePersistTabs();
}

void BrowserController::loadPutAwayTabs()
{
    m_putAwayTabs = m_store->loadPutAwayTabs(m_activeSpaceId);
    emit putAwayTabsChanged();
}

// A tab the reader is using in some way other than looking at it, or one
// there is nothing to put away of. Its age is not asked.
bool BrowserController::tabInUse(
    const TabState &tab, const QString &spaceActiveTabId, bool audible) const
{
    return isBlank(tab.url) || tab.pinned || tab.keepActive || tab.poppedOut
        || !tab.splitPartnerId.isEmpty() || tab.id == spaceActiveTabId || audible
        || m_agentTabIds.contains(tab.id) || tab.id == m_draggedTabId
        || tab.id == m_developerToolsTabId;
}

void BrowserController::putAwayUnusedTabs()
{
    if (m_privateBrowsing) {
        return;
    }
    const auto limit = putAwayLimit();
    const auto time = now();
    noteTabsOnShow();
    // The Space on show first, from its live tabs, then every other Space
    // from its store.
    QStringList spaceIds {m_activeSpaceId};
    for (const auto &space : m_spaces.items()) {
        if (space.id != m_activeSpaceId) {
            spaceIds.append(space.id);
        }
    }
    auto putAwayAny = false;
    for (const auto &spaceId : spaceIds) {
        putAwayAny = putAwayUnusedTabsIn(spaceId, limit, time) || putAwayAny;
    }
    if (putAwayAny) {
        raisePutAwayNotice();
    }
}

bool BrowserController::putAwayUnusedTabsIn(const QString &spaceId, qint64 limit, qint64 time)
{
    const auto onShow = spaceId == m_activeSpaceId;
    auto tabs = onShow ? m_tabs.items() : m_store->loadTabs(spaceId);
    // An away Space's active tab is the page its switch will show, so it
    // stays to be shown.
    const auto active = onShow ? m_activeTabId : [&tabs] {
        const auto found = std::ranges::find_if(tabs, &TabState::active);
        return found == tabs.end() ? QString {} : found->id;
    }();
    // A Folder's tab is kept: past the age its page goes and its row stays.
    QSet<QString> kept;
    for (const auto &folder : onShow ? m_folders : m_store->loadFolders(spaceId)) {
        kept.unite(QSet<QString>(folder.tabIds.cbegin(), folder.tabIds.cend()));
    }
    auto stamped = false;
    QVector<PutAwayTab> putAway;
    QStringList putAwayIds;
    QStringList released;
    for (auto &tab : tabs) {
        if (tab.lastShownAt == 0) {
            tab.lastShownAt = time;
            stamped = true;
            continue;
        }
        const auto audible = onShow ? tab.audible : m_livePageStates.value(tab.id).audible;
        if (limit <= 0 || tabInUse(tab, active, audible) || time - tab.lastShownAt < limit) {
            continue;
        }
        if (kept.contains(tab.id)) {
            released.append(tab.id);
            continue;
        }
        // An entry of its own rather than the tab's id: Sync may bring a tab
        // with the same id back while its entry is still listed.
        putAwayIds.append(tab.id);
        putAway.append(PutAwayTab {
            .id = QUuid::createUuid().toString(QUuid::WithoutBraces),
            .url = tab.url,
            .title = tab.title,
            .zoom = tab.zoom,
            .muted = tab.muted,
            .putAwayAt = time,
        });
    }
    auto list = onShow ? m_putAwayTabs : m_store->loadPutAwayTabs(spaceId);
    const auto expired = list.removeIf(
        [time](const PutAwayTab &tab) { return time - tab.putAwayAt >= putAwayKeptMilliseconds; });
    // Newest first, and among the tabs of one check, in the Space's order.
    for (auto tab = putAway.crbegin(); tab != putAway.crend(); ++tab) {
        list.prepend(*tab);
    }
    const auto listChanged = !putAway.isEmpty() || expired > 0;
    if (!released.isEmpty()) {
        emit tabPagesReleased(released);
    }
    if (!listChanged && !stamped) {
        return false;
    }
    // The list is written before the tabs leave, so a tab is in one or the
    // other whatever a write refuses.
    if (listChanged && !m_store->recordPutAwayTabs(spaceId, list)) {
        return false;
    }
    tabs.removeIf([&putAwayIds](const TabState &tab) { return putAwayIds.contains(tab.id); });
    if (onShow) {
        for (const auto &tab : tabs) {
            m_tabs.find(tab.id)->lastShownAt = tab.lastShownAt;
        }
        for (const auto &id : putAwayIds) {
            m_tabs.remove(id);
        }
        schedulePersistTabs();
        if (listChanged) {
            m_putAwayTabs = list;
            emit putAwayTabsChanged();
        }
    } else if (!saveAwayTabs(spaceId, std::move(tabs))) {
        return false;
    }
    for (const auto &id : putAwayIds) {
        m_livePageStates.remove(id);
        if (!onShow || m_arrivingSpacePagesHeld) {
            emit awayTabDiscarded(id);
        }
    }
    return !putAwayIds.isEmpty();
}

// The one place the retained tabs are spoken of in strings: QML reads a list
// of maps, and everything inside the core reads the type.
QVariantList BrowserController::retainedTabs() const
{
    QVariantList tabs;
    tabs.reserve(m_retainedTabs.size());
    for (const auto &retained : m_retainedTabs) {
        tabs.append(retained.toVariantMap());
    }
    return tabs;
}

bool BrowserController::atRest() const { return m_atRest; }

QString BrowserController::developerToolsTabId() const { return m_developerToolsTabId; }

bool BrowserController::activeTabInspected() const
{
    return !m_developerToolsTabId.isEmpty() && m_developerToolsTabId == m_activeTabId;
}

// Left is the earlier of the two in the list: the pair stands side by side
// there, and the page area lays the panes out in the same order.
std::pair<QString, QString> BrowserController::splitOnShowPair() const
{
    const auto beside = tabBesideId();
    if (beside.isEmpty()) {
        return {};
    }
    return tabRow(beside) < tabRow(m_activeTabId) ? std::pair {beside, m_activeTabId}
                                                  : std::pair {m_activeTabId, beside};
}

QString BrowserController::splitLeftTabId() const { return splitOnShowPair().first; }

QString BrowserController::splitRightTabId() const { return splitOnShowPair().second; }

QString BrowserController::tabBesideId() const
{
    const auto *active = m_tabs.find(m_activeTabId);
    if (!active || active->splitPartnerId.isEmpty() || !m_tabs.find(active->splitPartnerId)) {
        return {};
    }
    return active->splitPartnerId;
}

bool BrowserController::splitOnShow() const { return !tabBesideId().isEmpty(); }

bool BrowserController::tabInSplit(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    return tab && !tab->splitPartnerId.isEmpty();
}

QStringList BrowserController::splittableTabIds() const
{
    QStringList ids;
    for (const auto &tab : m_tabs.items()) {
        if (!tab.pinned && selectable(tab) && tab.splitPartnerId.isEmpty()
            && tab.id != m_activeTabId && tab.url != agentActivityAddress()) {
            ids.append(tab.id);
        }
    }
    return ids;
}

bool BrowserController::activeRendererFailed() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab && !tab->rendererFailureReason.isEmpty();
}

QString BrowserController::activeRendererFailureReason() const
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab ? tab->rendererFailureReason : QString {};
}

bool BrowserController::privateBrowsing() const { return m_privateBrowsing; }

bool BrowserController::ready() const { return m_ready; }

QString BrowserController::errorMessage() const { return m_errorMessage; }

QString BrowserController::downloadDirectory() const { return m_downloadDirectory; }

void BrowserController::loadDownloadDirectory()
{
    auto directory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    const auto configured
        = m_settings.value(QString::fromLatin1(downloadDirectoryKey)).toString().trimmed();
    if (!configured.isEmpty() && QFileInfo(configured).isDir()) {
        directory = configured;
    }
    if (directory != m_downloadDirectory) {
        m_downloadDirectory = directory;
        emit downloadDirectoryChanged();
    }
}

bool BrowserController::setDownloadDirectory(const QString &path)
{
    const auto chosen = path.trimmed();
    if (m_privateBrowsing || m_configRoot.isEmpty() || chosen.isEmpty()
        || !QFileInfo(chosen).isDir() || chosen == m_downloadDirectory) {
        return false;
    }
    // The system's own folder is the default, so choosing it takes the key out.
    const auto systemDirectory = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    return m_settings.set(QString::fromLatin1(downloadDirectoryKey),
        chosen == systemDirectory ? QJsonValue() : QJsonValue(chosen));
}

bool BrowserController::acceptDownloads() const { return true; }

SessionStore *BrowserController::sessionStore() const { return m_store.get(); }

bool BrowserController::startedWithEmptyState() const { return m_startedWithEmptyState; }

Downloads *BrowserController::downloads() const { return m_downloads; }

QString BrowserController::permissionOrigin(const QUrl &url) const { return normalizedOrigin(url); }

// Answered in the Space of the page that asked, which a Tab window's page can
// have away from the one on show.
int BrowserController::automaticDownloadDecision(
    const QString &origin, const QString &spaceId) const
{
    const auto space = spaceId.isEmpty() ? m_activeSpaceId : spaceId;
    const auto key
        = omaweb::sessionPermissionKey(space, origin, QStringLiteral("automatic-downloads"));
    const auto session = m_sessionPermissionDecisions->value(key, Ask);
    return session != Ask
        ? session
        : m_store->permissionDecision(space, origin, QStringLiteral("automatic-downloads"));
}

bool BrowserController::rememberAutomaticDownloadDecision(
    const QString &origin, int decision, const QString &spaceId)
{
    return setPermissionDecision(
        QUrl(origin), QStringLiteral("automatic-downloads"), decision, spaceId);
}

bool BrowserController::agentSpace(const QString &spaceId) const
{
    return m_agentSpaces.contains(spaceId);
}

QStringList BrowserController::agentSpaceIds() const
{
    auto ids = m_agentSpaces.keys();
    ids.sort();
    return ids;
}

QString BrowserController::agentSpaceCreator(const QString &spaceId) const
{
    return m_agentSpaces.value(spaceId);
}

QString BrowserController::createAgentSpace(
    const QString &name, const QString &creator, bool temporary)
{
    const auto spaceId = createSpaceRecord(name, /*agentMade=*/true);
    if (spaceId.isEmpty()) {
        return {};
    }
    // A Space an Agent asked for and cannot be told apart from the reader's own
    // is worse than none, so one the store would not label is taken back.
    if (!m_store->saveAgentSpace(spaceId, creator, temporary)) {
        deleteSpace(spaceId, name.trimmed());
        return {};
    }
    m_agentSpaces.insert(spaceId, creator);
    if (temporary) {
        m_temporarySpaceIds.insert(spaceId);
    }
    emit agentSpacesChanged();
    return spaceId;
}

void BrowserController::loadAgentSpaces()
{
    m_agentSpaces = m_store->agentSpaces();
    const auto temporaryIds = m_store->temporaryAgentSpaceIds();
    m_temporarySpaceIds = QSet<QString>(temporaryIds.cbegin(), temporaryIds.cend());
}

bool BrowserController::takeOverSpace(const QString &spaceId)
{
    const auto index = m_spaces.rowOf(spaceId);
    if (!m_agentSpaces.contains(spaceId) || index < 0) {
        return false;
    }
    // It becomes the last of the reader's Spaces, in the colour fewest of
    // them have. The order is written before the label goes: a store that
    // refuses the label then leaves it the first Agent Space, still on the
    // Agents' side of the list.
    const auto destination = readerSpaceCount();
    auto spaces = m_spaces.items();
    spaces[index].color = nextSpaceColour(spaceId);
    spaces.move(index, destination);
    if (!m_store->saveSpaces(spaces) || !m_store->forgetAgentSpace(spaceId)) {
        return false;
    }
    m_spaces.move(spaceId, destination);
    m_spaces.reset(std::move(spaces));
    m_agentSpaces.remove(spaceId);
    m_temporarySpaceIds.remove(spaceId);
    emit agentSpacesChanged();
    return true;
}

void BrowserController::settleSpaces()
{
    auto spaces = m_spaces.items();
    std::ranges::stable_partition(
        spaces, [this](const SpaceState &space) { return !m_agentSpaces.contains(space.id); });
    // A name from before Omaweb owned the six is renamed first, so it keeps
    // the place it had rather than being counted as no name at all.
    auto changed = false;
    for (auto &space : spaces) {
        if (const auto renamed = renamedSpaceColour(space.color); !renamed.isEmpty()) {
            space.color = renamed;
            changed = true;
        }
    }
    // Each Space without a Space colour takes one in footer order, counted
    // among the reader's Spaces that have one by then.
    for (auto &space : spaces) {
        if (isSpaceColourName(space.color)) {
            continue;
        }
        QVector<SpaceState> named;
        for (const auto &other : spaces) {
            if (!m_agentSpaces.contains(other.id) && isSpaceColourName(other.color)) {
                named.append(other);
            }
        }
        space.color = leastUsedSpaceColour(named);
        changed = true;
    }
    const auto reordered
        = !std::ranges::equal(spaces, m_spaces.items(), {}, &SpaceState::id, &SpaceState::id);
    if (!changed && !reordered) {
        return;
    }
    // A store that refuses keeps what it had, and the next start tries again.
    m_store->saveSpaces(spaces);
    m_spaces.reset(std::move(spaces));
}

QString BrowserController::nextSpaceColour(const QString &excludedId) const
{
    QVector<SpaceState> readers;
    for (const auto &space : m_spaces.items()) {
        if (space.id != excludedId && !m_agentSpaces.contains(space.id)) {
            readers.append(space);
        }
    }
    return leastUsedSpaceColour(readers);
}

bool BrowserController::temporarySpace(const QString &spaceId) const
{
    return m_temporarySpaceIds.contains(spaceId);
}

bool BrowserController::deleteTemporarySpace(const QString &spaceId)
{
    const auto index = m_spaces.rowOf(spaceId);
    if (!m_temporarySpaceIds.contains(spaceId) || index < 0) {
        return false;
    }
    // A window always has a Space. One the reader left with only this to
    // show gets a Space of its own to come back to.
    if (m_spaces.items().size() == 1 && createSpace(QStringLiteral("Personal")).isEmpty()) {
        return false;
    }
    // Asked again: the reader's new Space goes ahead of every Agent Space.
    if (!deleteSpace(spaceId, m_spaces.items().at(m_spaces.rowOf(spaceId)).name)) {
        return false;
    }
    m_downloads->forgetSpace(spaceId);
    return true;
}

void BrowserController::deleteTemporarySpaces()
{
    for (const auto &spaceId :
        QStringList(m_temporarySpaceIds.cbegin(), m_temporarySpaceIds.cend())) {
        deleteTemporarySpace(spaceId);
    }
}

bool BrowserController::deleteAgentSpace(const QString &spaceId)
{
    if (!m_agentSpaces.contains(spaceId)) {
        return false;
    }
    const auto index = m_spaces.rowOf(spaceId);
    if (index < 0) {
        return false;
    }
    return deleteSpace(spaceId, m_spaces.items().at(index).name);
}

bool BrowserController::spaceGranted(const QString &spaceId) const
{
    return m_spaceGrants.contains(spaceId);
}

QStringList BrowserController::grantedSpaceIds() const { return m_spaceGrants; }

bool BrowserController::grantSpace(const QString &spaceId)
{
    if (m_privateBrowsing || m_spaces.rowOf(spaceId) < 0 || m_agentSpaces.contains(spaceId)) {
        return false;
    }
    if (m_spaceGrants.contains(spaceId)) {
        return true;
    }
    if (!m_store->saveSpaceGrant(spaceId)) {
        return false;
    }
    m_spaceGrants.append(spaceId);
    emit spaceGrantsChanged();
    return true;
}

bool BrowserController::revokeSpaceGrant(const QString &spaceId)
{
    if (!m_spaceGrants.contains(spaceId) || !m_store->forgetSpaceGrant(spaceId)) {
        return false;
    }
    m_spaceGrants.removeAll(spaceId);
    emit spaceGrantsChanged();
    return true;
}

std::optional<SpaceProject> BrowserController::spaceProject(const QString &spaceId) const
{
    const auto found = m_spaceProjects.constFind(spaceId);
    if (found == m_spaceProjects.cend()) {
        return std::nullopt;
    }
    return *found;
}

void BrowserController::awaitAddress(const QString &spaceId, const QUrl &url)
{
    if (m_privateBrowsing || m_spaces.rowOf(spaceId) < 0 || !url.isValid()) {
        return;
    }
    if (auto *previous = m_addressWatches.take(spaceId)) {
        previous->deleteLater();
    }
    auto *watch = new AddressWatch(url, m_addressRetryMs, this);
    m_addressWatches.insert(spaceId, watch);
    connect(watch, &AddressWatch::answered, this, [this, spaceId, watch] {
        if (m_addressWatches.value(spaceId) != watch) {
            return;
        }
        // The tab loads before the wait ends, so the window drives on into
        // the page rather than stopping in between.
        const auto tabId = loadAnsweredAddress(spaceId, watch->url());
        m_addressWatches.remove(spaceId);
        watch->deleteLater();
        if (!tabId.isEmpty()) {
            emit awaitedAddressLoaded(spaceId, tabId);
        }
        emit addressAwaitChanged();
    });
    emit addressAwaitChanged();
}

// The Space's blank tab is the one waiting for the app, so the app takes it
// rather than opening beside it.
QString BrowserController::loadAnsweredAddress(const QString &spaceId, const QUrl &url)
{
    const auto tabs = spaceTabs(spaceId);
    const auto active = spaceId == m_activeSpaceId ? m_activeTabId : QString {};
    QString tabId;
    for (const auto &tab : tabs) {
        if (!tab.pinned && isBlank(tab.url) && (tabId.isEmpty() || tab.id == active)) {
            tabId = tab.id;
        }
    }
    if (tabId.isEmpty() || !navigateTab(tabId, url, spaceId)) {
        tabId = openTabInSpace(spaceId, url);
    }
    if (!tabId.isEmpty() && spaceId == m_activeSpaceId) {
        activateTab(tabId);
    }
    return tabId;
}

bool BrowserController::awaitsAddress(const QString &spaceId) const
{
    return m_addressWatches.contains(spaceId);
}

bool BrowserController::activeSpaceAwaitsAddress() const { return awaitsAddress(m_activeSpaceId); }

void BrowserController::stopAwaitingAddress(const QString &spaceId)
{
    auto *watch = m_addressWatches.take(spaceId);
    if (!watch) {
        return;
    }
    // It may be the watch whose answer is being heard.
    watch->deleteLater();
    emit addressAwaitChanged();
}

void BrowserController::setAddressRetryMs(int milliseconds) { m_addressRetryMs = milliseconds; }

QVariantMap BrowserController::spaceProjectRows() const
{
    QVariantMap rows;
    for (auto it = m_spaceProjects.cbegin(); it != m_spaceProjects.cend(); ++it) {
        rows.insert(it.key(),
            QVariantMap {{QStringLiteral("directory"), it->directory},
                {QStringLiteral("address"), it->address},
                {QStringLiteral("agentCommand"), it->agentCommand},
                {QStringLiteral("present"), QFileInfo(it->directory).isDir()}});
    }
    return rows;
}

QString BrowserController::projectSpaceFor(const QString &directory) const
{
    return nearestProjectSpace(directory, m_spaceProjects);
}

QString BrowserController::createProjectSpace(const SpaceProject &project)
{
    if (m_privateBrowsing) {
        return {};
    }
    QStringList names;
    for (const auto &space : m_spaces.items()) {
        names.append(space.name);
    }
    const auto name = projectSpaceName(project.directory, names);
    const auto spaceId = createSpace(name);
    if (spaceId.isEmpty()) {
        return {};
    }
    // A project's Space that forgot its folder would be a Space `omaweb dev`
    // makes again every time, so one the store would not label is taken back.
    if (!setSpaceProject(spaceId, project)) {
        deleteSpace(spaceId, name);
        return {};
    }
    return spaceId;
}

bool BrowserController::setSpaceProject(const QString &spaceId, const SpaceProject &project)
{
    if (m_privateBrowsing || m_spaces.rowOf(spaceId) < 0 || project.directory.isEmpty()) {
        return false;
    }
    if (const auto kept = m_spaceProjects.constFind(spaceId);
        kept != m_spaceProjects.cend() && *kept == project) {
        return true;
    }
    if (!m_store->saveSpaceProject(spaceId, project)) {
        return false;
    }
    m_spaceProjects.insert(spaceId, project);
    emit spaceProjectsChanged();
    return true;
}

bool BrowserController::forgetSpaceProject(const QString &spaceId)
{
    if (!m_spaceProjects.contains(spaceId) || !m_store->forgetSpaceProject(spaceId)) {
        return false;
    }
    m_spaceProjects.remove(spaceId);
    stopAwaitingAddress(spaceId);
    emit spaceProjectsChanged();
    return true;
}

QVector<TabState> BrowserController::spaceTabs(const QString &spaceId) const
{
    if (m_privateBrowsing || m_spaces.rowOf(spaceId) < 0) {
        return {};
    }
    if (spaceId == m_activeSpaceId) {
        return m_tabs.items();
    }
    return m_store->loadTabs(spaceId);
}

std::optional<TabState> BrowserController::findTab(
    const QString &tabId, const QString &spaceHint) const
{
    if (m_privateBrowsing || tabId.isEmpty()) {
        return std::nullopt;
    }
    if (const auto *tab = m_tabs.find(tabId)) {
        return *tab;
    }
    const auto findIn = [this, &tabId](const QString &spaceId) -> std::optional<TabState> {
        for (const auto &tab : m_store->loadTabs(spaceId)) {
            if (tab.id == tabId) {
                return tab;
            }
        }
        return std::nullopt;
    };
    const auto hinted
        = !spaceHint.isEmpty() && spaceHint != m_activeSpaceId && m_spaces.rowOf(spaceHint) >= 0;
    if (hinted) {
        if (auto tab = findIn(spaceHint)) {
            return tab;
        }
    }
    for (const auto &space : m_spaces.items()) {
        if (space.id == m_activeSpaceId || (hinted && space.id == spaceHint)) {
            continue;
        }
        if (auto tab = findIn(space.id)) {
            return tab;
        }
    }
    return std::nullopt;
}

QUrl BrowserController::resolveAddress(const QString &input) const
{
    return resolveConfiguredInput(input);
}

QString BrowserController::readersSpace() const
{
    if (m_privateBrowsing) {
        return {};
    }
    if (!agentSpace(m_activeSpaceId)) {
        return m_activeSpaceId;
    }
    const auto shown = preference(QString::fromLatin1(readersSpaceKey));
    if (m_spaces.rowOf(shown) >= 0 && !agentSpace(shown)) {
        return shown;
    }
    for (const auto &space : m_spaces.items()) {
        if (!agentSpace(space.id)) {
            return space.id;
        }
    }
    return {};
}

void BrowserController::rememberReadersSpace()
{
    // An Agent never switches Space (ADR 0051), so a Space on show was the
    // reader's choice. An Agent Space is passed over all the same: it is the
    // Agent's to fill and, when temporary, to delete with what is in it.
    if (m_privateBrowsing || !m_ready || agentSpace(m_activeSpaceId)) {
        return;
    }
    const auto key = QString::fromLatin1(readersSpaceKey);
    if (preference(key) != m_activeSpaceId) {
        setPreference(key, m_activeSpaceId);
    }
}

QString BrowserController::openTabInSpace(const QString &spaceId, const QUrl &url)
{
    if (m_privateBrowsing || !url.isValid() || url.isEmpty() || m_spaces.rowOf(spaceId) < 0) {
        return {};
    }
    TabState tab;
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = spaceId;
    tab.url = url;
    tab.title = addressTitle(url);
    if (spaceId == m_activeSpaceId) {
        tab.iconUrl = iconToShow(tab, {});
        m_tabs.append(tab);
        refreshSoundSuppression();
        schedulePersistTabs();
        return tab.id;
    }
    auto tabs = m_store->loadTabs(spaceId);
    tabs.append(tab);
    return saveAwayTabs(spaceId, std::move(tabs)) ? tab.id : QString {};
}

bool BrowserController::navigateTab(const QString &tabId, const QUrl &url, const QString &spaceHint)
{
    if (m_privateBrowsing || !url.isValid() || url.isEmpty()) {
        return false;
    }
    if (auto *tab = m_tabs.find(tabId)) {
        if (tab->pinned) {
            return false;
        }
        tab->url = url;
        tab->title = addressTitle(url);
        tab->rendererFailureReason.clear();
        m_tabs.notifyChanged(tab->id, {TabListModel::UrlRole, TabListModel::TitleRole});
        refreshSoundSuppression();
        schedulePersistTabs();
        if (tabId == m_activeTabId) {
            emit activeTabChanged();
        }
        return true;
    }
    const auto found = findTab(tabId, spaceHint);
    if (!found || found->pinned) {
        return false;
    }
    auto tabs = m_store->loadTabs(found->spaceId);
    for (auto &tab : tabs) {
        if (tab.id == tabId) {
            tab.url = url;
            tab.title = addressTitle(url);
        }
    }
    if (!saveAwayTabs(found->spaceId, std::move(tabs))) {
        return false;
    }
    // A Tab window's page is on show and running, so it loads the address
    // where it is rather than being taken down for it.
    if (found->poppedOut) {
        refreshRetainedTabs();
        return true;
    }
    if (tabId == m_developerToolsTabId) {
        closeDeveloperTools();
    }
    refreshRetainedTabs();
    emit awayTabDiscarded(tabId);
    return true;
}

bool BrowserController::closeTabInSpace(const QString &tabId, const QString &spaceHint)
{
    if (m_privateBrowsing) {
        return false;
    }
    if (const auto *tab = m_tabs.find(tabId)) {
        if (tab->pinned) {
            return false;
        }
        closeTab(tabId);
        return true;
    }
    const auto found = findTab(tabId, spaceHint);
    if (!found || found->pinned) {
        return false;
    }
    auto tabs = m_store->loadTabs(found->spaceId);
    const auto index = std::ranges::find(tabs, tabId, &TabState::id) - tabs.begin();
    // The same successor the Space on show would pick: the tab beside it in a
    // split, or the row above. A partner the store no longer holds is no
    // successor.
    if (found->active && tabs.size() > 1) {
        const auto partner = found->splitPartnerId.isEmpty()
            ? tabs.end()
            : std::ranges::find(tabs, found->splitPartnerId, &TabState::id);
        auto &next = partner != tabs.end() ? *partner : tabs[index == 0 ? 1 : index - 1];
        next.active = true;
    }
    for (auto &tab : tabs) {
        if (tab.id == found->splitPartnerId) {
            tab.splitPartnerId.clear();
            tab.splitFocused = false;
        }
    }
    tabs.removeAt(index);
    if (!isBlank(found->url)) {
        auto closedTabs = m_store->loadClosedTabs(found->spaceId);
        auto closed = *found;
        closed.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        closed.active = false;
        closed.splitPartnerId.clear();
        closed.splitFocused = false;
        closedTabs.prepend(closed);
        while (closedTabs.size() > retainedClosedTabs) {
            closedTabs.removeLast();
        }
        m_store->recordClosedTabs(found->spaceId, closedTabs);
    }
    if (!saveAwayTabs(found->spaceId, std::move(tabs))) {
        return false;
    }
    if (tabId == m_developerToolsTabId) {
        closeDeveloperTools();
    }
    refreshRetainedTabs();
    emit awayTabDiscarded(tabId);
    emit tabClosed(tabId);
    return true;
}

// A Space that is not on show keeps its tabs in the store alone. One left with
// none rests on a blank tab, as a Space on show would.
bool BrowserController::saveAwayTabs(const QString &spaceId, QVector<TabState> tabs)
{
    if (tabs.isEmpty()) {
        tabs.append(makeBlankTab(spaceId));
    }
    auto active = std::ranges::find_if(tabs, &TabState::active);
    if (active == tabs.end()) {
        active = tabs.begin();
        active->active = true;
    }
    if (!m_store->saveTabs(spaceId, tabs, active->id)) {
        return false;
    }
    noteAwayTabs(spaceId, std::move(tabs));
    return true;
}

void BrowserController::nameNeighbourSpaces()
{
    QString previousId;
    QString nextId;
    const auto &spaces = m_spaces.items();
    const auto count = spaces.size();
    if (m_capabilities.allows(Capability::Spaces) && count > 1) {
        const auto row = m_spaces.rowOf(m_activeSpaceId);
        if (row >= 0) {
            previousId = spaces.at((row + count - 1) % count).id;
            nextId = spaces.at((row + 1) % count).id;
        }
    }
    m_previousSpace.name(previousId);
    m_nextSpace.name(nextId);
    // A Space no longer beside the one on show has no question worth
    // answering, and one deleted never will again.
    m_neighbourQuestions.removeIf([&previousId, &nextId](const auto &question) {
        return question.key() != previousId && question.key() != nextId;
    });
    m_neighbourRefresh.start();
}

void BrowserController::askForNeighbourTabs()
{
    // Between two Spaces both neighbours are the same one, read once.
    QStringList asked;
    for (const auto &spaceId : {m_previousSpace.spaceId(), m_nextSpace.spaceId()}) {
        if (spaceId.isEmpty() || asked.contains(spaceId)) {
            continue;
        }
        asked.append(spaceId);
        const auto question = ++m_neighbourQuestions[spaceId];
        // The answer comes on the store's thread, and a store can outlive the
        // window that asked, so it is carried to the interface thread on the
        // application and finds the window there, if the window is still there.
        const QPointer<BrowserController> window(this);
        m_store->findTabs(spaceId,
            [window, question, spaceId](QVector<TabState> tabs, QVector<FolderState> folders) {
                QMetaObject::invokeMethod(
                    QCoreApplication::instance(),
                    [window, question, spaceId, tabs = std::move(tabs),
                        folders = std::move(folders)]() mutable {
                        if (window && window->m_neighbourQuestions.value(spaceId) == question) {
                            window->showNeighbourTabs(spaceId, std::move(tabs), std::move(folders));
                        }
                    },
                    Qt::QueuedConnection);
            });
    }
}

void BrowserController::noteAwayTabs(const QString &spaceId, QVector<TabState> tabs)
{
    if (!m_neighbourQuestions.contains(spaceId)) {
        return;
    }
    ++m_neighbourQuestions[spaceId];
    showNeighbourTabs(spaceId, std::move(tabs), m_store->loadFolders(spaceId));
}

void BrowserController::showNeighbourTabs(
    const QString &spaceId, QVector<TabState> tabs, QVector<FolderState> folders)
{
    if (spaceId.isEmpty() || spaceId == m_activeSpaceId) {
        return;
    }
    showRestoredPages(tabs);
    if (m_previousSpace.spaceId() == spaceId) {
        m_previousSpace.show(tabs, folders);
    }
    if (m_nextSpace.spaceId() == spaceId) {
        m_nextSpace.show(std::move(tabs), std::move(folders));
    }
}

void BrowserController::activateTab(const QString &tabId)
{
    const auto *tab = m_tabs.find(tabId);
    if (tabId == m_activeTabId || !tab) {
        return;
    }
    // A tab shown in its own window is raised there, and the main window goes
    // on showing what it showed.
    if (!selectable(*tab)) {
        emit tabWindowRaiseRequested(tabId);
        return;
    }
    setActiveTab(tabId);
}

// The list read as rows: a split's two tabs are one stop, counted at the left
// one, and the stop holding the active tab is where the count starts.
void BrowserController::stepTab(int delta)
{
    QStringList stops;
    qsizetype current = 0;
    const auto &items = m_tabs.items();
    for (qsizetype row = 0; row < items.size(); ++row) {
        const auto &tab = items.at(row);
        if (!selectable(tab) || tab.folderHidden
            || (!tab.splitPartnerId.isEmpty() && tabRow(tab.splitPartnerId) < row)) {
            continue;
        }
        if (tab.id == m_activeTabId || tab.splitPartnerId == m_activeTabId) {
            current = stops.size();
        }
        stops.append(tab.id);
    }
    if (stops.isEmpty()) {
        return;
    }
    const auto next = (current + delta % stops.size() + stops.size()) % stops.size();
    activateTab(splitEntryTab(stops.at(next)));
}

bool BrowserController::jumpBack() { return jumpBy(-1); }

bool BrowserController::jumpForward() { return jumpBy(1); }

bool BrowserController::jumpBy(int delta)
{
    auto &list = settledTabJumpList();
    // An entry for a tab shown in its own window is passed over, and kept for
    // when it is back.
    auto next = list.position + delta;
    while (next >= 0 && next < list.entries.size()) {
        const auto *tab = m_tabs.find(list.entries.at(next));
        if (tab && selectable(*tab)) {
            break;
        }
        next += delta;
    }
    if (list.position < 0 || next < 0 || next >= list.entries.size()) {
        return false;
    }
    // The position moves before the tab is selected, so the list finds the
    // tab already at its position and changes nothing.
    list.position = next;
    setActiveTab(list.entries.at(next));
    return true;
}

// The position stays on its entry: when an entry behind it goes, it moves
// back one with it. When the entry at the position goes, it moves back one
// to the entry before, so the tab selected in its place comes after that
// entry and a jump back from it lands there.
BrowserController::TabJumpList &BrowserController::settledTabJumpList()
{
    auto &list = m_tabJumpLists[m_activeSpaceId];
    for (auto index = list.entries.size() - 1; index >= 0; --index) {
        if (m_tabs.find(list.entries.at(index))) {
            continue;
        }
        list.entries.removeAt(index);
        if (index <= list.position) {
            --list.position;
        }
    }
    return list;
}

// Every route to a new active tab announces it, so the list hears of a tab
// opened, reopened, duplicated or split as much as one selected. A tab listed
// earlier moves to the end rather than appearing twice. So does the tab being
// left, as Vim's jump list does: after jumping back, the entries ahead are
// kept, and the next jump back returns to the tab the reader was reading.
void BrowserController::noteTabJump()
{
    if (m_activeTabId.isEmpty()) {
        return;
    }
    auto &list = settledTabJumpList();
    if (list.position >= 0 && list.entries.at(list.position) == m_activeTabId) {
        return;
    }
    if (list.position >= 0) {
        list.entries.move(list.position, list.entries.size() - 1);
    }
    list.entries.removeAll(m_activeTabId);
    list.entries.append(m_activeTabId);
    while (list.entries.size() > tabJumpListLength) {
        list.entries.removeFirst();
    }
    list.position = list.entries.size() - 1;
}

QString BrowserController::splitEntryTab(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    if (!tab || tab->splitPartnerId.isEmpty() || tab->splitFocused) {
        return tabId;
    }
    const auto *partner = m_tabs.find(tab->splitPartnerId);
    return partner && partner->splitFocused ? partner->id : tabId;
}

bool BrowserController::addSplit(const QString &tabId)
{
    // The Agent activity page is drawn over the page area alone, so it has no
    // pane to take in a split.
    const auto *active = m_tabs.find(m_activeTabId);
    if (!active || active->pinned || !active->splitPartnerId.isEmpty()
        || active->url == agentActivityAddress()) {
        return false;
    }
    const auto activeRow = tabRow(m_activeTabId);
    const auto leftTabId = m_activeTabId;
    // A split is one row, so it stands in one Folder: the active tab's, or
    // else the one the tab beside comes from.
    auto folderId = active->folderId;
    QString rightTabId;
    // The tab beside goes to the right of the active tab: the row the split
    // takes is the active tab's, and the partner leaves its own.
    if (tabId.isEmpty() || tabId == m_activeTabId) {
        auto blank = makeBlankTab(m_activeSpaceId);
        rightTabId = blank.id;
        if (auto *current = m_tabs.find(leftTabId)) {
            current->active = false;
            m_tabs.notifyChanged(current->id, {TabListModel::ActiveRole});
        }
        m_tabs.insert(blank, activeRow + 1);
        m_activeTabId = blank.id;
        pairTabs(leftTabId, blank.id);
    } else {
        const auto *partner = m_tabs.find(tabId);
        if (!partner || partner->pinned || !selectable(*partner)
            || !partner->splitPartnerId.isEmpty() || partner->url == agentActivityAddress()) {
            return false;
        }
        if (folderId.isEmpty()) {
            folderId = partner->folderId;
        }
        rightTabId = tabId;
        const auto partnerRow = tabRow(tabId);
        m_tabs.move(tabId, partnerRow < activeRow ? activeRow : activeRow + 1);
        pairTabs(m_activeTabId, tabId);
    }
    if (foldersHeld()) {
        if (auto *folder = findFolder(folderId)) {
            // The row stands where the higher of the two stood, which leaving
            // the Folder does not move.
            const auto left = folder->tabIds.indexOf(leftTabId);
            const auto right = folder->tabIds.indexOf(rightTabId);
            const auto at = left < 0 ? right : right < 0 ? left : std::min(left, right);
            leaveFolders({leftTabId, rightTabId});
            folder->tabIds.insert(at, leftTabId);
            folder->tabIds.insert(at + 1, rightTabId);
        }
        settleFolders();
        persistFolders();
    }
    refreshSoundSuppression();
    persistTabs();
    refreshSplit();
    emit activeTabChanged();
    return true;
}

bool BrowserController::separateSplit(const QString &tabId)
{
    const auto separated = tabId.isEmpty() ? m_activeTabId : tabId;
    const auto *tab = m_tabs.find(separated);
    if (!tab || tab->splitPartnerId.isEmpty()) {
        return false;
    }
    unpairTab(separated);
    persistTabs();
    refreshSplit();
    return true;
}

bool BrowserController::focusSplitPartner()
{
    const auto beside = tabBesideId();
    if (beside.isEmpty()) {
        return false;
    }
    setActiveTab(beside);
    return true;
}

// Focus goes to whichever half is the active tab, and the other half is the
// tab beside: what the interface reads to show one page and answer for the
// other.
void BrowserController::pairTabs(const QString &leftTabId, const QString &rightTabId)
{
    auto *left = m_tabs.find(leftTabId);
    auto *right = m_tabs.find(rightTabId);
    left->splitPartnerId = rightTabId;
    left->splitFocused = leftTabId == m_activeTabId;
    right->splitPartnerId = leftTabId;
    right->splitFocused = rightTabId == m_activeTabId;
    for (const auto &id : {leftTabId, rightTabId}) {
        m_tabs.notifyChanged(id, {TabListModel::SplitPartnerIdRole, TabListModel::TabBesideRole});
    }
}

void BrowserController::unpairTab(const QString &tabId)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab || tab->splitPartnerId.isEmpty()) {
        return;
    }
    const auto partnerId = tab->splitPartnerId;
    tab->splitPartnerId.clear();
    tab->splitFocused = false;
    if (auto *partner = m_tabs.find(partnerId)) {
        partner->splitPartnerId.clear();
        partner->splitFocused = false;
    }
    for (const auto &id : {tabId, partnerId}) {
        m_tabs.notifyChanged(id, {TabListModel::SplitPartnerIdRole, TabListModel::TabBesideRole});
    }
}

void BrowserController::refreshSplit()
{
    const QStringList split {splitLeftTabId(), splitRightTabId(), tabBesideId()};
    if (split == m_announcedSplit) {
        return;
    }
    m_announcedSplit = split;
    emit splitChanged();
}

void BrowserController::repairSplits(QVector<TabState> &tabs, const QString &activeTabId)
{
    const auto rowOf = [&tabs](const QString &id) {
        for (qsizetype row = 0; row < tabs.size(); ++row) {
            if (tabs.at(row).id == id) {
                return row;
            }
        }
        return qsizetype {-1};
    };
    for (qsizetype row = 0; row < tabs.size(); ++row) {
        auto &tab = tabs[row];
        if (tab.splitPartnerId.isEmpty()) {
            tab.splitFocused = false;
            continue;
        }
        const auto partnerRow = rowOf(tab.splitPartnerId);
        const auto paired = partnerRow >= 0 && partnerRow != row
            && tabs.at(partnerRow).splitPartnerId == tab.id && !tab.pinned
            && !tabs.at(partnerRow).pinned;
        if (!paired) {
            tab.splitPartnerId.clear();
            tab.splitFocused = false;
        }
    }
    for (qsizetype row = 0; row < tabs.size(); ++row) {
        const auto partnerRow = tabs.at(row).splitPartnerId.isEmpty()
            ? qsizetype {-1}
            : rowOf(tabs.at(row).splitPartnerId);
        if (partnerRow <= row) {
            continue;
        }
        if (partnerRow != row + 1) {
            tabs.move(partnerRow, row + 1);
        }
        auto &left = tabs[row];
        auto &right = tabs[row + 1];
        // The active tab is the focused half while the split is on show; away
        // from it the record stands, and a record that names neither half or
        // both is read as the left one.
        if (left.id == activeTabId || right.id == activeTabId) {
            left.splitFocused = left.id == activeTabId;
            right.splitFocused = right.id == activeTabId;
        } else if (left.splitFocused == right.splitFocused) {
            left.splitFocused = true;
            right.splitFocused = false;
        }
    }
}

QString BrowserController::createSpace(const QString &name)
{
    return createSpaceRecord(name, /*agentMade=*/false);
}

QString BrowserController::createSpaceRecord(const QString &name, bool agentMade)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return {};
    }
    const auto normalizedName = name.trimmed();
    if (normalizedName.isEmpty()) {
        return {};
    }

    SpaceState space;
    space.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    space.name = normalizedName;
    space.color = nextSpaceColour();
    // An Agent Space joins the end of the list. One of the reader's joins the
    // end of the reader's, ahead of every Agent Space, so the whole order is
    // written again.
    auto spaces = m_spaces.items();
    if (agentMade) {
        if (!m_store->saveSpace(space)) {
            return {};
        }
        spaces.append(space);
    } else {
        spaces.insert(readerSpaceCount(), space);
        if (!m_store->saveSpaces(spaces)) {
            return {};
        }
    }
    m_spaces.reset(std::move(spaces));
    return space.id;
}

qsizetype BrowserController::readerSpaceCount() const
{
    return std::ranges::count_if(m_spaces.items(),
        [this](const SpaceState &space) { return !m_agentSpaces.contains(space.id); });
}

bool BrowserController::switchSpace(const QString &spaceId)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return false;
    }
    if (spaceId == m_activeSpaceId) {
        return true;
    }
    landAwayPageStates();

    const SpaceState *destination = nullptr;
    for (const auto &space : m_spaces.items()) {
        if (space.id == spaceId) {
            destination = &space;
            break;
        }
    }
    if (!destination) {
        return false;
    }

    // The pages on show leave show now, which is when their count starts.
    noteTabsOnShow();
    if (!persistTabs()) {
        return false;
    }
    emit spaceSuspended(m_activeSpaceId, retainedTabIds());
    if (!m_store->setActiveSpace(spaceId)) {
        emit spaceRestored(m_activeSpaceId);
        return false;
    }
    m_holdTabWindows = true;
    for (const auto &tab : m_tabs.items()) {
        m_livePageStates.insert(tab.id, {tab.iconUrl, tab.audible});
    }
    m_activeSpaceId = destination->id;
    m_activeSpaceName = destination->name;
    // A suggestion belongs to the Space it was searched in, so a search still
    // running or waiting is one this Space has no use for.
    cancelHistorySuggestions();
    auto spaces = m_spaces.items();
    for (auto &space : spaces) {
        space.active = space.id == spaceId;
    }
    m_spaces.reset(std::move(spaces));
    ensureActiveTab();
    // Each Space takes back its own closes, and what is being retained changes
    // the moment the Space on show does.
    loadClosedTabs();
    loadPutAwayTabs();
    // Before the Space is restored, so a tab that has gone unused while it
    // was away is never shown on the way out.
    m_arrivingSpacePagesHeld = true;
    putAwayUnusedTabs();
    m_arrivingSpacePagesHeld = false;
    m_holdTabWindows = false;
    refreshRetainedTabs();
    emit spaceRestored(m_activeSpaceId);
    emit activeSpaceChanged();
    emit activeTabChanged();
    return true;
}

// An away Space's pages are frozen or stopped, and the store is what its
// outline shows once it is on show again.
QVariantList BrowserController::awaySpaceTabs() const
{
    QVariantList listed;
    if (!m_capabilities.allows(Capability::Spaces)) {
        return listed;
    }
    for (const auto &space : m_spaces.items()) {
        if (space.id == m_activeSpaceId) {
            continue;
        }
        auto tabs = m_store->loadTabs(space.id);
        showRestoredPages(tabs);
        for (const auto &tab : tabs) {
            if (isBlank(tab.url)) {
                continue;
            }
            listed.append(QVariantMap {
                {QStringLiteral("tabId"), tab.id},
                {QStringLiteral("spaceId"), space.id},
                {QStringLiteral("spaceName"), space.name},
                {QStringLiteral("spaceColor"), space.color},
                {QStringLiteral("title"), tab.title},
                {QStringLiteral("url"), tab.url},
                {QStringLiteral("iconUrl"), tab.iconUrl},
            });
        }
    }
    return listed;
}

bool BrowserController::activateTabInSpace(const QString &spaceId, const QString &tabId)
{
    // A tab shown in its own window is raised there, from any Space, and the
    // main window stays where it is.
    if (const auto window = tabWindowTab(tabId); window && window->spaceId == spaceId) {
        emit tabWindowRaiseRequested(tabId);
        return true;
    }
    if (spaceId != m_activeSpaceId) {
        if (!m_capabilities.allows(Capability::Spaces)) {
            return false;
        }
        auto tabs = m_store->loadTabs(spaceId);
        const auto chosen = std::ranges::find(tabs, tabId, &TabState::id);
        if (chosen == tabs.end()) {
            return false;
        }
        // The Space is recorded as left on the chosen tab, so the switch
        // arrives on it rather than first showing the tab the reader last
        // left there. Entering a split's half is what the split is later
        // re-entered on, as it is for a tab chosen in the Space on show.
        for (auto &tab : tabs) {
            tab.active = tab.id == tabId;
            if (!chosen->splitPartnerId.isEmpty() && tab.id == chosen->splitPartnerId) {
                tab.splitFocused = false;
            }
        }
        if (!chosen->splitPartnerId.isEmpty()) {
            chosen->splitFocused = true;
        }
        if (!saveAwayTabs(spaceId, std::move(tabs)) || !switchSpace(spaceId)) {
            return false;
        }
    }
    if (!m_tabs.find(tabId)) {
        return false;
    }
    activateTab(tabId);
    return true;
}

bool BrowserController::renameSpace(const QString &spaceId, const QString &name)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return false;
    }
    const auto normalizedName = name.trimmed();
    if (normalizedName.isEmpty()) {
        return false;
    }

    auto spaces = m_spaces.items();
    for (auto &space : spaces) {
        if (space.id != spaceId) {
            continue;
        }
        const auto previousName = space.name;
        space.name = normalizedName;
        if (!m_store->saveSpace(space)) {
            return false;
        }
        if (previousName != normalizedName) {
            rewriteLinkRules(spaceId, normalizedName);
        }
        if (space.active) {
            m_activeSpaceName = normalizedName;
        }
        m_spaces.reset(std::move(spaces));
        if (spaceId == m_activeSpaceId) {
            emit activeSpaceChanged();
        }
        return true;
    }
    return false;
}

bool BrowserController::setSpaceColour(const QString &spaceId, const QString &colour)
{
    if (!m_capabilities.allows(Capability::Spaces) || !isSpaceColourName(colour)) {
        return false;
    }
    auto spaces = m_spaces.items();
    const auto space = std::ranges::find(spaces, spaceId, &SpaceState::id);
    if (space == spaces.end()) {
        return false;
    }
    space->color = colour;
    if (!m_store->saveSpace(*space)) {
        return false;
    }
    m_spaces.reset(std::move(spaces));
    return true;
}

bool BrowserController::moveSpaceBy(const QString &spaceId, int offset)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return false;
    }
    if (offset == 0) {
        return false;
    }

    const auto index = m_spaces.rowOf(spaceId);
    if (index < 0) {
        return false;
    }
    const auto destination = index + offset;
    if (destination < 0 || destination >= m_spaces.items().size()) {
        return false;
    }
    // The reader's Spaces come first and the Agent Spaces after them, so a
    // move that would cross from one to the other is refused like one past
    // the end.
    if (m_agentSpaces.contains(spaceId)
        != m_agentSpaces.contains(m_spaces.items().at(destination).id)) {
        return false;
    }

    // The store is written first, so a store that refuses leaves it and the
    // model on the order they both already held. The move that follows cannot
    // refuse: its destination was just measured against the same list.
    auto reordered = m_spaces.items();
    reordered.move(index, destination);
    if (!m_store->saveSpaces(reordered)) {
        return false;
    }
    return m_spaces.move(spaceId, destination);
}

bool BrowserController::deleteSpace(const QString &spaceId, const QString &confirmationName)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return false;
    }
    if (m_spaces.items().size() <= 1) {
        return false;
    }

    const SpaceState *target = nullptr;
    QString replacementId;
    QString replacementName;
    for (const auto &space : m_spaces.items()) {
        if (space.id == spaceId) {
            target = &space;
        } else if (replacementId.isEmpty()) {
            replacementId = space.id;
            replacementName = space.name;
        }
    }
    if (!target) {
        return false;
    }
    if (confirmationName != target->name) {
        return false;
    }

    const auto deletingActiveSpace = spaceId == m_activeSpaceId;
    if (deletingActiveSpace && !persistTabs()) {
        return false;
    }
    if (deletingActiveSpace) {
        // Nothing in a Space that is being deleted is worth keeping running.
        emit spaceSuspended(spaceId, {});
    }
    if (!m_store->deleteSpace(spaceId, deletingActiveSpace ? replacementId : QString {})) {
        if (deletingActiveSpace) {
            emit spaceRestored(spaceId);
        }
        return false;
    }
    rewriteLinkRules(spaceId, std::nullopt);
    m_spaces.reset(m_store->loadSpaces());
    m_temporarySpaceIds.remove(spaceId);
    m_tabJumpLists.remove(spaceId);
    if (m_agentSpaces.remove(spaceId) > 0) {
        emit agentSpacesChanged();
    }
    if (m_spaceGrants.removeAll(spaceId) > 0) {
        emit spaceGrantsChanged();
    }
    if (m_spaceProjects.remove(spaceId)) {
        emit spaceProjectsChanged();
    }
    stopAwaitingAddress(spaceId);
    cancelHistorySuggestions();
    emit historySearchSpaceForgotten(spaceId);
    // Nothing belonging to a deleted Space should outlive it, including the
    // pages a window is still holding open for it and an inspector attached to
    // one of them — which, while another Space is active, is not in the tab
    // model to be noticed missing.
    if (spaceId == m_developerToolsSpaceId) {
        closeDeveloperTools();
    }
    emit spaceDiscarded(spaceId);
    if (deletingActiveSpace) {
        m_activeSpaceId = replacementId;
        m_activeSpaceName = replacementName;
        ensureActiveTab();
        loadClosedTabs();
        loadPutAwayTabs();
        emit spaceRestored(m_activeSpaceId);
        emit activeSpaceChanged();
        emit activeTabChanged();
    }
    // Last, so the Space now on show is the one excluded: a deletion that
    // replaced the active Space must not leave that Space's own Keep active
    // tabs listed as though something were holding them for it.
    refreshRetainedTabs();
    return true;
}

QList<LinkRule> BrowserController::linkRules() const
{
    return linkrules::read(m_settings.value(QString::fromLatin1(linkRulesKey)));
}

// The name the Link rules know the Space by: one of the reader's Spaces, and
// the only one of them called that. Nothing for an Agent Space, or for a name
// another Space would go on answering to.
QString BrowserController::linkRuleName(const QString &spaceId) const
{
    const auto row = m_spaces.rowOf(spaceId);
    if (row < 0 || agentSpace(spaceId)) {
        return {};
    }
    const auto name = m_spaces.items().at(row).name;
    return readersSpaceNames().count(name) == 1 ? name : QString();
}

int BrowserController::linkRulesNaming(const QString &spaceId) const
{
    const auto name = linkRuleName(spaceId);
    if (name.isEmpty()) {
        return 0;
    }
    return static_cast<int>(std::ranges::count_if(
        linkRules(), [&name](const LinkRule &rule) { return rule.space == name; }));
}

// A rule names its Space by name, so what happens to the reader's Space
// happens to its rules: a new name, or none. Called while the Space list
// still holds the Space as it was.
void BrowserController::rewriteLinkRules(
    const QString &spaceId, const std::optional<QString> &renamed)
{
    const auto name = linkRuleName(spaceId);
    if (name.isEmpty()) {
        return;
    }
    QList<LinkRule> rules;
    auto changed = false;
    for (auto rule : linkRules()) {
        if (rule.space == name) {
            changed = true;
            if (!renamed) {
                continue;
            }
            rule.space = *renamed;
        }
        rules.append(rule);
    }
    if (changed) {
        m_settings.set(QString::fromLatin1(linkRulesKey), linkrules::write(rules));
    }
}

bool BrowserController::requestTabMoveToSpace(
    const QString &tabId, const QString &destinationSpaceId, bool hasEditedFormState)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return false;
    }
    const auto *tab = m_tabs.find(tabId);
    if (!tab || tab->poppedOut || destinationSpaceId == m_activeSpaceId) {
        return false;
    }
    for (const auto &space : m_spaces.items()) {
        if (space.id == destinationSpaceId) {
            if (hasEditedFormState) {
                emit tabMoveConfirmationRequested(tabId, destinationSpaceId);
                return true;
            }
            return confirmTabMoveToSpace(tabId, destinationSpaceId);
        }
    }
    return false;
}

bool BrowserController::confirmTabMoveToSpace(
    const QString &tabId, const QString &destinationSpaceId)
{
    if (!m_capabilities.allows(Capability::Spaces)) {
        return false;
    }
    const auto *sourceTab = m_tabs.find(tabId);
    if (!sourceTab || sourceTab->poppedOut || destinationSpaceId == m_activeSpaceId) {
        return false;
    }
    bool destinationExists = false;
    for (const auto &space : m_spaces.items()) {
        destinationExists = destinationExists || space.id == destinationSpaceId;
    }
    if (!destinationExists) {
        return false;
    }

    const auto movingActiveTab = tabId == m_activeTabId;
    // A tab leaving the Space leaves its split too: the pairing is written to
    // neither Space, and the tab that stays is an ordinary row again.
    // Written unpaired to both Spaces before the model is touched, so a write
    // that fails leaves the split standing.
    const auto partnerId = sourceTab->splitPartnerId;
    auto sourceTabs = m_tabs.items();
    TabState movedTab = *sourceTab;
    movedTab.splitPartnerId.clear();
    movedTab.splitFocused = false;
    sourceTabs.removeIf([&tabId](const TabState &tab) { return tab.id == tabId; });
    for (auto &tab : sourceTabs) {
        if (tab.id == partnerId) {
            tab.splitPartnerId.clear();
            tab.splitFocused = false;
        }
    }
    QString sourceActiveTabId = m_activeTabId;
    if (sourceTabs.isEmpty()) {
        auto blankTab = makeBlankTab(m_activeSpaceId);
        sourceActiveTabId = blankTab.id;
        sourceTabs.append(blankTab);
    } else if (movingActiveTab) {
        sourceActiveTabId = partnerId.isEmpty() ? sourceTabs.first().id : partnerId;
        if (partnerId.isEmpty() && foldersHeld()) {
            sourceActiveTabId = tabAfterLeaving({tabId});
            if (sourceActiveTabId.isEmpty()) {
                auto blankTab = makeBlankTab(m_activeSpaceId);
                sourceActiveTabId = blankTab.id;
                sourceTabs.append(blankTab);
            }
        }
    }

    auto destinationTabs = m_store->loadTabs(destinationSpaceId);
    QString destinationActiveTabId;
    for (const auto &tab : destinationTabs) {
        if (tab.active) {
            destinationActiveTabId = tab.id;
            break;
        }
    }
    movedTab.spaceId = destinationSpaceId;
    movedTab.active = destinationTabs.isEmpty();
    movedTab.loading = false;
    movedTab.rendererFailureReason.clear();
    destinationTabs.append(movedTab);
    if (destinationActiveTabId.isEmpty()) {
        destinationActiveTabId = movedTab.id;
    }

    if (!m_store->saveSpaceMove(m_activeSpaceId, sourceTabs, sourceActiveTabId, destinationSpaceId,
            destinationTabs, destinationActiveTabId)) {
        return false;
    }
    noteAwayTabs(destinationSpaceId, destinationTabs);

    // The tab reloads under the destination Space's identity and its engine
    // profile, so nothing the inspector was attached to survives the move.
    if (tabId == m_developerToolsTabId) {
        closeDeveloperTools();
    }
    m_livePageStates.remove(tabId);
    unpairTab(tabId);
    m_activeTabId = sourceActiveTabId;
    m_tabs.remove(tabId);
    emit tabLeftSpace(tabId);
    if (m_tabs.rowCount() == 0) {
        m_tabs.append(sourceTabs.constFirst());
    } else if (movingActiveTab) {
        if (!m_tabs.find(sourceActiveTabId)) {
            m_tabs.append(sourceTabs.constLast());
        }
        auto *replacement = m_tabs.find(sourceActiveTabId);
        replacement->active = true;
        m_tabs.notifyChanged(replacement->id, {TabListModel::ActiveRole});
    }
    refreshRetainedTabs();
    refreshSplit();
    emit activeTabChanged();
    return true;
}

void BrowserController::openLink(const QUrl &url, bool inNewTab)
{
    openInput(QString::fromLatin1(url.toEncoded()), inNewTab);
}

bool BrowserController::openLinkFromOutside(const QUrl &url)
{
    const auto rule = m_privateBrowsing ? std::nullopt : linkrules::route(linkRules(), url);
    if (rule && rule->space == linkrules::privateWindow()) {
        return false;
    }
    if (rule) {
        const auto space
            = std::ranges::find_if(m_spaces.items(), [this, &rule](const SpaceState &space) {
                  return space.name == rule->space && !agentSpace(space.id);
              });
        if (space == m_spaces.items().end()) {
            emit linkRuleSpaceMissing(rule->space);
        } else {
            switchSpace(space->id);
        }
    }
    openLink(url, true);
    return true;
}

// The row is the reader's own Spaces' alone: a Private window keeps no rules
// of its own, and an Agent Space's pages are not the reader's to route.
QString BrowserController::siteLinkPattern(const QUrl &url) const
{
    if (m_privateBrowsing || agentSpace(activeSpaceId())) {
        return {};
    }
    return linkrules::sitePattern(url).value_or(QString());
}

namespace {

    // Kept as a site permission under the pattern in place of an origin, which
    // no origin can spell, so nothing that lists or resets an origin's
    // permissions reaches it.
    const QString darkeningPermission = QStringLiteral("darkening");

} // namespace

QString BrowserController::darkeningSite(const QUrl &url) const
{
    if (const auto site = linkrules::sitePattern(url)) {
        return *site;
    }
    // An address with no registrable domain, such as localhost or an IP
    // address, is a site by its host and port: an app on one port is not the
    // app on another. The default port is the host alone.
    const auto scheme = url.scheme().toLower();
    if ((scheme != QStringLiteral("http") && scheme != QStringLiteral("https"))
        || url.host().isEmpty()) {
        return {};
    }
    const auto host = url.host().contains(QLatin1Char(':')) ? QStringLiteral("[%1]").arg(url.host())
                                                            : url.host();
    const auto port = url.port();
    const auto defaultPort = scheme == QStringLiteral("https") ? 443 : 80;
    return port < 0 || port == defaultPort ? host : QStringLiteral("%1:%2").arg(host).arg(port);
}

bool BrowserController::darkeningOff(const QUrl &url, const QString &spaceId) const
{
    const auto site = darkeningSite(url);
    if (site.isEmpty()) {
        return false;
    }
    const auto space = spaceId.isEmpty() ? m_activeSpaceId : spaceId;
    if (m_privateBrowsing) {
        return m_sessionPermissionDecisions->value(
                   omaweb::sessionPermissionKey(space, site, darkeningPermission), Ask)
            == Block;
    }
    return m_store->permissionDecision(space, site, darkeningPermission) == Block;
}

bool BrowserController::setDarkeningOff(const QUrl &url, bool off)
{
    const auto site = darkeningSite(url);
    if (site.isEmpty()) {
        return false;
    }
    if (darkeningOff(url) == off) {
        return true;
    }
    const auto decision = off ? Block : Ask;
    if (m_privateBrowsing) {
        m_sessionPermissionDecisions->insert(
            omaweb::sessionPermissionKey(m_activeSpaceId, site, darkeningPermission), decision);
    } else if (!m_store->savePermissionDecision(
                   m_activeSpaceId, site, darkeningPermission, decision)) {
        return false;
    }
    emit darkeningOffChanged(m_activeSpaceId);
    return true;
}

BrowserController::SiteLinkRoute BrowserController::siteLinkRouteFor(const QUrl &url) const
{
    SiteLinkRoute route {.site = siteLinkPattern(url), .rules = linkRules(), .taking = -1};
    if (route.site.isEmpty()) {
        return route;
    }
    const auto taking = std::ranges::find_if(route.rules,
        [&url](const LinkRule &rule) { return linkrules::matches(rule.pattern, url); });
    if (taking != route.rules.end()) {
        route.taking = static_cast<qsizetype>(std::distance(route.rules.begin(), taking));
    }
    return route;
}

QVariantMap BrowserController::siteLinkRoute(const QUrl &url) const
{
    const auto route = siteLinkRouteFor(url);
    if (route.site.isEmpty()) {
        return {};
    }
    const auto taking = route.taking >= 0 ? route.rules.at(route.taking) : LinkRule {};
    return {
        {QStringLiteral("site"), route.site},
        {QStringLiteral("domain"), route.site.sliced(2)},
        {QStringLiteral("space"), taking.space},
        {QStringLiteral("pattern"), taking.pattern},
    };
}

bool BrowserController::routeSiteLinks(const QUrl &url, const QString &target)
{
    auto route = siteLinkRouteFor(url);
    if (route.site.isEmpty()) {
        return false;
    }
    auto &rules = route.rules;
    if (route.taking < 0) {
        if (target.isEmpty()) {
            return true;
        }
        rules.append({.pattern = route.site, .space = target});
    } else if (!target.isEmpty()) {
        rules[route.taking].space = target;
    } else {
        // A later copy of the same pattern would take the page straight back,
        // as a hand edit or two machines' Sync can leave one.
        const auto pattern = rules.at(route.taking).pattern;
        rules.removeIf([&pattern](const LinkRule &rule) { return rule.pattern == pattern; });
    }
    return m_settings.set(QString::fromLatin1(linkRulesKey), linkrules::write(rules));
}

QStringList BrowserController::readersSpaceNames() const
{
    QStringList names;
    for (const auto &space : m_spaces.items()) {
        if (!agentSpace(space.id)) {
            names.append(space.name);
        }
    }
    return names;
}

bool BrowserController::linkPatternParses(const QString &pattern)
{
    return linkrules::parses(pattern);
}

void BrowserController::openInput(const QString &input, bool inNewTab)
{
    const auto url = resolveConfiguredInput(input);
    if (!url.isValid()) {
        return;
    }

    if (inNewTab) {
        appendActiveTab(url, url.host().isEmpty() ? QStringLiteral("New tab") : url.host());
    } else if (auto *tab = m_tabs.find(m_activeTabId)) {
        tab->url = url;
        tab->title = addressTitle(url);
        tab->rendererFailureReason.clear();
        m_tabs.notifyChanged(tab->id, {TabListModel::UrlRole, TabListModel::TitleRole});
    }

    refreshSoundSuppression();
    schedulePersistTabs();
    emit activeTabChanged();
}

void BrowserController::searchFor(const QString &text)
{
    const auto terms = text.trimmed();
    const auto engine = searchEngine(m_defaultSearchEngineId);
    if (terms.isEmpty() || engine.isEmpty()) {
        return;
    }
    const auto url = filledTemplate(engine.value(QStringLiteral("queryUrl")).toString(), terms);
    appendActiveTab(url, addressTitle(url));
    refreshSoundSuppression();
    schedulePersistTabs();
    emit activeTabChanged();
}

bool BrowserController::retryActiveUrlInsecurely()
{
    auto url = activeUrl();
    if (url.scheme() != QStringLiteral("https")) {
        return false;
    }
    url.setScheme(QStringLiteral("http"));
    openInput(url.toString(), false);
    return true;
}

void BrowserController::appendActiveTab(const QUrl &url, const QString &title)
{
    if (auto *current = m_tabs.find(m_activeTabId)) {
        current->active = false;
        m_tabs.notifyChanged(current->id, {TabListModel::ActiveRole});
    }
    TabState tab;
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = m_activeSpaceId;
    tab.url = url;
    tab.title = title;
    tab.active = true;
    m_tabs.append(tab);
    m_activeTabId = tab.id;
}

QString BrowserController::addressTitle(const QUrl &url)
{
    return url.host().isEmpty() ? url.toDisplayString() : url.host();
}

QUrl BrowserController::agentActivityAddress()
{
    return QUrl(QStringLiteral("omaweb:agent-activity"));
}

bool BrowserController::openAgentActivity()
{
    if (m_privateBrowsing) {
        return false;
    }
    appendActiveTab(agentActivityAddress(), QStringLiteral("Agent activity"));
    refreshSoundSuppression();
    schedulePersistTabs();
    emit activeTabChanged();
    return true;
}

void BrowserController::openInputInBackground(const QUrl &url)
{
    if (!url.isValid() || url.isEmpty()) {
        return;
    }
    TabState tab;
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = m_activeSpaceId;
    tab.url = url;
    tab.title = addressTitle(url);
    tab.iconUrl = iconToShow(tab, {});
    tab.active = false;
    m_tabs.append(tab);
    refreshSoundSuppression();
    schedulePersistTabs();
}

void BrowserController::closeActiveTab() { closeTab(m_activeTabId); }

void BrowserController::closeTab(const QString &tabId)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab || tab->pinned) {
        return;
    }
    // Past this point the tab goes, is emptied, or takes its Private window
    // with it, and in every case the page the inspector was attached to is no
    // longer there.
    if (tabId == m_developerToolsTabId) {
        closeDeveloperTools();
    }

    if (m_tabs.rowCount() == 1) {
        if (m_privateBrowsing) {
            emit closeWindowRequested();
            return;
        }
        emit tabClosed(tabId);
        // The last tab is emptied rather than removed, but the page in it was
        // still closed and the reader can still ask for it back.
        rememberClosedTab(*tab);
        tab->url = QUrl(QStringLiteral("about:blank"));
        tab->title = QStringLiteral("New tab");
        tab->iconUrl.clear();
        tab->loading = false;
        tab->audible = false;
        tab->muted = false;
        tab->zoom = 1.0;
        tab->rendererFailureReason.clear();
        m_tabs.notifyChanged(tab->id,
            {
                TabListModel::UrlRole,
                TabListModel::TitleRole,
                TabListModel::IconUrlRole,
                TabListModel::LoadingRole,
                TabListModel::AudibleRole,
                TabListModel::MutedRole,
                TabListModel::ZoomRole,
            });
        refreshSoundSuppression();
        schedulePersistTabs();
        if (foldersHeld()) {
            leaveFolders({tabId});
            settleFolders();
            persistFolders();
        }
        emit activeTabChanged();
        return;
    }

    rememberClosedTab(*tab);
    emit tabClosed(tabId);
    // A split ends with either of its tabs, and the survivor is an ordinary
    // row. Closing the active half shows the tab that was beside it, which is
    // the page the reader was already looking at.
    const auto partnerId = tab->splitPartnerId;
    unpairTab(tabId);
    if (tabId != m_activeTabId) {
        m_tabs.remove(tabId);
        schedulePersistTabs();
        refreshSplit();
        return;
    }

    const auto items = m_tabs.items();
    auto nextId = items.first().id;
    for (qsizetype index = 0; index < items.size(); ++index) {
        if (items.at(index).id != m_activeTabId) {
            continue;
        }
        nextId = items.at(index == 0 ? 1 : index - 1).id;
        break;
    }
    if (!partnerId.isEmpty()) {
        nextId = partnerId;
    } else if (foldersHeld()) {
        nextId = tabAfterLeaving({tabId});
        if (nextId.isEmpty()) {
            auto blank = makeBlankTab(m_activeSpaceId);
            blank.active = false;
            nextId = blank.id;
            m_tabs.append(blank);
        }
    }

    m_tabs.remove(tabId);
    setActiveTab(nextId);
}

// Both sweeps are about the other rows, and a split is one row: the tab beside
// the one the command was asked on is spared with it.
void BrowserController::closeOtherTabs(const QString &tabId)
{
    const auto *anchor = m_tabs.find(tabId);
    if (!anchor) {
        return;
    }
    const auto sparedId = anchor->splitPartnerId;
    QStringList doomed;
    for (const auto &tab : m_tabs.items()) {
        if (!tab.pinned && tab.folderId.isEmpty() && tab.id != tabId && tab.id != sparedId) {
            doomed.append(tab.id);
        }
    }
    for (const auto &id : doomed) {
        closeTab(id);
    }
}

void BrowserController::closeTabsBelow(const QString &tabId)
{
    const auto *anchor = m_tabs.find(tabId);
    // A command about the rows below this one is a command about the ordinary
    // list, and a pin is not in it.
    if (!anchor || anchor->pinned) {
        return;
    }
    const auto sparedId = anchor->splitPartnerId;
    QStringList doomed;
    bool below = false;
    for (const auto &tab : m_tabs.items()) {
        if (tab.id == tabId) {
            below = true;
            continue;
        }
        if (below && !tab.pinned && tab.folderId.isEmpty() && tab.id != sparedId) {
            doomed.append(tab.id);
        }
    }
    for (const auto &id : doomed) {
        closeTab(id);
    }
}

// What a Space remembers about a tab it lost is what the session kept about it:
// the address, the title, the pinning, the zoom and the muting. Not the page —
// a reopened tab loads the address again rather than resuming a document.
void BrowserController::rememberClosedTab(const TabState &tab)
{
    if (isBlank(tab.url)) {
        return;
    }
    TabState closed;
    // A record of its own, not the tab's. The last tab in a Space is emptied
    // rather than removed and keeps its id, so a Space whose last page is
    // closed twice would otherwise hold two records under one id — and the
    // store, which keys them, would refuse the whole stack.
    closed.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    closed.spaceId = tab.spaceId;
    closed.url = tab.url;
    closed.title = tab.title;
    closed.pinned = tab.pinned;
    closed.muted = tab.muted;
    closed.zoom = tab.zoom;
    closed.keepActive = tab.keepActive;
    m_closedTabs.prepend(closed);
    while (m_closedTabs.size() > retainedClosedTabs) {
        m_closedTabs.removeLast();
    }
    persistClosedTabs();
    emit closedTabsChanged();
}

void BrowserController::loadClosedTabs()
{
    m_closedTabs = m_store->loadClosedTabs(m_activeSpaceId);
    while (m_closedTabs.size() > retainedClosedTabs) {
        m_closedTabs.removeLast();
    }
    emit closedTabsChanged();
}

// A Private session keeps the same stack for as long as it lasts and leaves
// nothing behind, which is its store's answer rather than a test here.
void BrowserController::persistClosedTabs()
{
    m_store->recordClosedTabs(m_activeSpaceId, m_closedTabs);
}

// Newest first, so repeated asking walks back through the closes in the order
// they happened. A tab comes back as it was left — its address, title, pinning,
// zoom and muting — as a new tab, because the page it held is gone.
void BrowserController::reopenClosedTab()
{
    if (m_closedTabs.isEmpty()) {
        return;
    }
    auto tab = m_closedTabs.takeFirst();
    persistClosedTabs();
    emit closedTabsChanged();
    reopenTab(std::move(tab));
}

void BrowserController::reopenTab(TabState tab)
{
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = m_activeSpaceId;
    tab.active = true;
    // A window without Pinned tabs has no Pinned section to come back into,
    // and Keep active is a Pinned tab's setting. Reopening still happens; what
    // it cannot bring back is dropped.
    if (!m_capabilities.allows(Capability::PinnedTabs)) {
        tab.pinned = false;
        tab.keepActive = false;
    }
    if (!tab.pinned) {
        tab.keepActive = false;
    }

    if (auto *current = m_tabs.find(m_activeTabId)) {
        current->active = false;
        m_tabs.notifyChanged(current->id, {TabListModel::ActiveRole});
    }

    // A tab that was pinned comes back into the Pinned section, at its end,
    // rather than joining the ordinary rows and losing what the reader had
    // arranged about it.
    if (tab.pinned) {
        m_tabs.insert(tab, pinnedTabCount());
    } else {
        m_tabs.append(tab);
    }
    m_activeTabId = tab.id;
    refreshSoundSuppression();
    persistTabs();
    emit activeTabChanged();
}

QString BrowserController::duplicateTab(const QString &tabId)
{
    const auto *source = m_tabs.find(tabId);
    if (!source || isBlank(source->url)) {
        return {};
    }

    TabState tab;
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = m_activeSpaceId;
    tab.url = source->url;
    tab.title = source->title;
    tab.iconUrl = iconToShow(tab, {});
    tab.active = true;
    // A pin is the Space's furniture rather than something a copy inherits, and
    // zoom and muting are decisions about the tab the reader made, not about
    // the address. So the duplicate is an ordinary tab at 100 percent, unmuted.
    // A split's two tabs stay side by side, so a copy of its left half lands
    // after the right one rather than between them.
    auto after = tabId;
    if (!source->splitPartnerId.isEmpty() && tabRow(source->splitPartnerId) > tabRow(tabId)) {
        after = source->splitPartnerId;
    }
    const auto destination = source->pinned ? m_tabs.items().size() : tabRow(after) + 1;

    if (auto *current = m_tabs.find(m_activeTabId)) {
        current->active = false;
        m_tabs.notifyChanged(current->id, {TabListModel::ActiveRole});
    }
    m_tabs.insert(tab, destination);
    m_activeTabId = tab.id;
    if (foldersHeld()) {
        settleFolders();
    }
    refreshSoundSuppression();
    persistTabs();
    emit activeTabChanged();
    return tab.id;
}

qsizetype BrowserController::pinnedTabCount() const
{
    qsizetype count = 0;
    for (const auto &tab : m_tabs.items()) {
        if (tab.pinned) {
            ++count;
        }
    }
    return count;
}

qsizetype BrowserController::tabRow(const QString &tabId) const
{
    const auto &items = m_tabs.items();
    for (qsizetype row = 0; row < items.size(); ++row) {
        if (items.at(row).id == tabId) {
            return row;
        }
    }
    return -1;
}

int BrowserController::tabSectionIndex(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    if (!tab) {
        return -1;
    }
    return static_cast<int>(tabRow(tabId) - (tab->pinned ? 0 : pinnedTabCount()));
}

int BrowserController::tabSectionCount(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    if (!tab) {
        return 0;
    }
    const auto pinned = pinnedTabCount();
    return static_cast<int>(tab->pinned ? pinned : m_tabs.items().size() - pinned);
}

// A split's tabs are one row and stay where they are: moving one would either
// part the pair or move the row, and neither is what a step of one tab means.
bool BrowserController::moveTab(const QString &tabId, int destinationIndex)
{
    const auto *tab = m_tabs.find(tabId);
    if (!tab || !tab->splitPartnerId.isEmpty()) {
        return false;
    }
    const auto pinned = pinnedTabCount();
    const auto sectionStart = tab->pinned ? qsizetype {0} : pinned;
    const auto sectionCount = tabSectionCount(tabId);
    if (destinationIndex < 0 || destinationIndex >= sectionCount) {
        return false;
    }
    if (!m_tabs.move(tabId, sectionStart + destinationIndex)) {
        return false;
    }
    if (foldersHeld()) {
        settleFolders();
    }
    persistTabs();
    return true;
}

bool BrowserController::moveTabBy(const QString &tabId, int offset)
{
    const auto index = tabSectionIndex(tabId);
    if (index < 0 || offset == 0) {
        return false;
    }
    if (foldersHeld() && !tabPinned(tabId)) {
        auto moved = false;
        for (auto step = 0; step < std::abs(offset); ++step) {
            if (!stepRowAcrossFolders(tabId, offset > 0 ? 1 : -1)) {
                break;
            }
            moved = true;
        }
        return moved;
    }
    const auto destination = index + offset;
    if (destination < 0 || destination >= tabSectionCount(tabId)) {
        return false;
    }
    return moveTab(tabId, destination);
}

bool BrowserController::foldersAvailable() const
{
    return m_capabilities.allows(Capability::Folders) && !agentSpace(m_activeSpaceId);
}

int BrowserController::folderCount() const { return static_cast<int>(m_folders.size()); }

bool BrowserController::foldersHeld() const { return !m_folders.isEmpty(); }

FolderState *BrowserController::findFolder(const QString &folderId)
{
    const auto found = std::ranges::find(m_folders, folderId, &FolderState::id);
    return found == m_folders.end() ? nullptr : &*found;
}

const FolderState *BrowserController::findFolder(const QString &folderId) const
{
    const auto found = std::ranges::find(m_folders, folderId, &FolderState::id);
    return found == m_folders.end() ? nullptr : &*found;
}

QString BrowserController::folderName(const QString &folderId) const
{
    const auto *folder = findFolder(folderId);
    return folder ? folder->name : QString {};
}

bool BrowserController::folderCollapsed(const QString &folderId) const
{
    const auto *folder = findFolder(folderId);
    return folder && folder->collapsed;
}

QStringList BrowserController::folderTabIds(const QString &folderId) const
{
    const auto *folder = findFolder(folderId);
    return folder ? folder->tabIds : QStringList {};
}

QString BrowserController::tabFolder(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    return tab ? tab->folderId : QString {};
}

QStringList BrowserController::countedTabIds() const
{
    QStringList ids;
    for (const auto &tab : m_tabs.items()) {
        if (!tab.folderHidden) {
            ids.append(tab.id);
        }
    }
    return ids;
}

QStringList BrowserController::wholeRows(const QStringList &tabIds) const
{
    QStringList rows;
    for (const auto &id : tabIds) {
        const auto *tab = m_tabs.find(id);
        if (!tab || rows.contains(id)) {
            continue;
        }
        const auto &partnerId = tab->splitPartnerId;
        if (partnerId.isEmpty()) {
            rows.append(id);
        } else if (tabRow(partnerId) < tabRow(id)) {
            rows.append({partnerId, id});
        } else {
            rows.append({id, partnerId});
        }
    }
    return rows;
}

void BrowserController::leaveFolders(const QStringList &tabIds)
{
    for (auto &folder : m_folders) {
        folder.tabIds.removeIf([&tabIds](const QString &id) { return tabIds.contains(id); });
    }
}

void BrowserController::refreshFolderFields()
{
    QHash<QString, const FolderState *> holders;
    for (const auto &folder : std::as_const(m_folders)) {
        for (const auto &id : folder.tabIds) {
            holders.insert(id, &folder);
        }
    }
    const auto beside = tabBesideId();
    QStringList ids;
    for (const auto &tab : m_tabs.items()) {
        ids.append(tab.id);
    }
    for (const auto &id : std::as_const(ids)) {
        auto *tab = m_tabs.find(id);
        const auto *holder = holders.value(id);
        const auto folderId = holder ? holder->id : QString {};
        const auto hidden = holder && holder->collapsed && id != m_activeTabId && id != beside;
        if (tab->folderId != folderId || tab->folderHidden != hidden) {
            tab->folderId = folderId;
            tab->folderHidden = hidden;
            m_tabs.notifyChanged(id, {TabListModel::FolderIdRole, TabListModel::FolderHiddenRole});
        }
    }
}

void BrowserController::settleFolders(const QStringList &looseOrder)
{
    QStringList order;
    QSet<QString> held;
    for (const auto &tab : m_tabs.items()) {
        if (tab.pinned) {
            order.append(tab.id);
        }
    }
    for (const auto &folder : std::as_const(m_folders)) {
        order.append(folder.tabIds);
        held.unite(QSet<QString>(folder.tabIds.cbegin(), folder.tabIds.cend()));
    }
    if (looseOrder.isEmpty()) {
        for (const auto &tab : m_tabs.items()) {
            if (!tab.pinned && !held.contains(tab.id)) {
                order.append(tab.id);
            }
        }
    } else {
        order.append(looseOrder);
    }
    for (qsizetype row = 0; row < order.size(); ++row) {
        if (m_tabs.items().at(row).id != order.at(row)) {
            m_tabs.move(order.at(row), row);
        }
    }
    refreshFolderFields();
    m_sidebarRows.refresh();
    emit foldersChanged();
}

void BrowserController::commitFolders()
{
    settleFolders();
    persistFolders();
    persistTabs();
}

void BrowserController::persistFolders()
{
    if (foldersAvailable()) {
        m_store->saveFolders(m_activeSpaceId, m_folders);
    }
}

void BrowserController::loadFolders(QVector<TabState> &tabs, const QString &activeTabId)
{
    m_folders
        = foldersAvailable() ? m_store->loadFolders(m_activeSpaceId) : QVector<FolderState> {};
    arrangeTabsInFolders(tabs, m_folders, activeTabId);
}

QString BrowserController::createFolder(const QString &name, const QStringList &tabIds)
{
    const auto trimmed = name.trimmed();
    if (!foldersAvailable() || trimmed.isEmpty()) {
        return {};
    }
    const auto members = wholeRows(tabIds);
    if (std::ranges::any_of(
            members, [this](const QString &id) { return m_tabs.find(id)->pinned; })) {
        return {};
    }
    leaveFolders(members);
    FolderState folder {
        .id = QUuid::createUuid().toString(QUuid::WithoutBraces),
        .spaceId = m_activeSpaceId,
        .name = trimmed,
        .tabIds = members,
    };
    m_folders.append(folder);
    commitFolders();
    return folder.id;
}

bool BrowserController::renameFolder(const QString &folderId, const QString &name)
{
    auto *folder = findFolder(folderId);
    const auto trimmed = name.trimmed();
    if (!folder || trimmed.isEmpty()) {
        return false;
    }
    folder->name = trimmed;
    m_sidebarRows.refresh();
    emit foldersChanged();
    persistFolders();
    return true;
}

bool BrowserController::setFolderCollapsed(const QString &folderId, bool collapsed)
{
    auto *folder = findFolder(folderId);
    if (!folder) {
        return false;
    }
    if (folder->collapsed != collapsed) {
        folder->collapsed = collapsed;
        refreshFolderFields();
        m_sidebarRows.refresh();
        emit foldersChanged();
        persistFolders();
    }
    return true;
}

bool BrowserController::moveFolder(const QString &folderId, int destinationIndex)
{
    const auto found = std::ranges::find(m_folders, folderId, &FolderState::id);
    if (found == m_folders.end() || destinationIndex < 0 || destinationIndex >= m_folders.size()) {
        return false;
    }
    m_folders.move(found - m_folders.begin(), destinationIndex);
    commitFolders();
    return true;
}

bool BrowserController::moveFolderBy(const QString &folderId, int offset)
{
    const auto found = std::ranges::find(m_folders, folderId, &FolderState::id);
    return found != m_folders.end() && offset != 0
        && moveFolder(folderId, static_cast<int>(found - m_folders.begin()) + offset);
}

bool BrowserController::placeTabs(
    const QStringList &tabIds, const QString &folderId, const QString &beforeTabId)
{
    auto *folder = findFolder(folderId);
    const auto rows = wholeRows(tabIds);
    if (rows.isEmpty() || (!folderId.isEmpty() && !folder)
        || std::ranges::any_of(
            rows, [this](const QString &id) { return m_tabs.find(id)->pinned; })) {
        return false;
    }
    // A split is one row, so nothing lands between its halves.
    auto before = beforeTabId;
    if (const auto whole = wholeRows({beforeTabId}); !whole.isEmpty()) {
        before = whole.constFirst();
    }
    leaveFolders(rows);
    const auto insertRows = [&rows, &before](QStringList &list) {
        const auto at = list.indexOf(before);
        for (qsizetype offset = 0; offset < rows.size(); ++offset) {
            list.insert(at < 0 ? list.size() : at + offset, rows.at(offset));
        }
    };
    if (folder) {
        insertRows(folder->tabIds);
        settleFolders();
    } else {
        QStringList loose;
        for (const auto &tab : m_tabs.items()) {
            const auto held = std::ranges::any_of(m_folders,
                [&tab](const FolderState &each) { return each.tabIds.contains(tab.id); });
            if (!tab.pinned && !held && !rows.contains(tab.id)) {
                loose.append(tab.id);
            }
        }
        insertRows(loose);
        settleFolders(loose);
    }
    persistFolders();
    persistTabs();
    return true;
}

// One step of a row along the sidebar. Inside its own list a row passes its
// neighbour, except that a split stays where it is, as it does in a Space with
// no Folders. At the end of the list it crosses: up into the end of the list
// above, down into the start of the one below, or the end of a collapsed one,
// where it would be out of sight either way.
bool BrowserController::stepRowAcrossFolders(const QString &tabId, int direction)
{
    const auto *tab = m_tabs.find(tabId);
    if (!tab) {
        return false;
    }
    const auto row = wholeRows({tabId});
    const auto *folder = findFolder(tab->folderId);
    const auto rowStarts = [this](const QStringList &ids) {
        QStringList rows;
        for (const auto &id : ids) {
            if (const auto whole = wholeRows({id}); whole.constFirst() == id) {
                rows.append(id);
            }
        }
        return rows;
    };
    QStringList loose;
    for (const auto &item : m_tabs.items()) {
        if (!item.pinned && item.folderId.isEmpty()) {
            loose.append(item.id);
        }
    }
    const auto list = rowStarts(folder ? folder->tabIds : loose);
    const auto at = list.indexOf(row.constFirst());
    const auto neighbour = at + direction;
    const auto folderId = folder ? folder->id : QString {};
    if (neighbour >= 0 && neighbour < list.size()) {
        if (!tab->splitPartnerId.isEmpty()) {
            return false;
        }
        const auto before = direction < 0 ? list.at(neighbour)
            : neighbour + 1 < list.size() ? list.at(neighbour + 1)
                                          : QString {};
        return placeTabs(row, folderId, before);
    }
    const auto place = folder ? folder - m_folders.constData() : m_folders.size();
    if (direction < 0) {
        return place > 0 && placeTabs(row, m_folders.at(place - 1).id);
    }
    if (!folder) {
        return false;
    }
    if (place + 1 == m_folders.size()) {
        const auto rest = rowStarts(loose);
        return placeTabs(row, {}, rest.isEmpty() ? QString {} : rest.constFirst());
    }
    const auto &below = m_folders.at(place + 1);
    return placeTabs(row, below.id,
        below.collapsed || below.tabIds.isEmpty() ? QString {} : below.tabIds.constFirst());
}

bool BrowserController::removeFolder(const QString &folderId)
{
    if (m_folders.removeIf([&folderId](const FolderState &folder) { return folder.id == folderId; })
        == 0) {
        return false;
    }
    commitFolders();
    return true;
}

bool BrowserController::closeFolder(const QString &folderId)
{
    const auto tabIds = folderTabIds(folderId);
    if (!findFolder(folderId)) {
        return false;
    }
    // What is on show moves off the Folder once, so no tab of it comes on show
    // on the way out, and none of its released pages loads to be closed.
    if (tabIds.contains(m_activeTabId)) {
        auto next = tabAfterLeaving(tabIds);
        if (next.isEmpty()) {
            auto blank = makeBlankTab(m_activeSpaceId);
            blank.active = false;
            next = blank.id;
            m_tabs.append(blank);
        }
        setActiveTab(next);
    }
    removeFolder(folderId);
    for (const auto &id : tabIds) {
        closeTab(id);
    }
    return true;
}

void BrowserController::unloadFolder(const QString &folderId)
{
    QStringList released;
    for (const auto &id : folderTabIds(folderId)) {
        const auto *tab = m_tabs.find(id);
        if (tab && !tabInUse(*tab, m_activeTabId, tab->audible)) {
            released.append(id);
        }
    }
    if (!released.isEmpty()) {
        emit tabPagesReleased(released);
    }
}

void BrowserController::unloadSpace(const QString &spaceId)
{
    if (m_privateBrowsing) {
        return;
    }
    const auto onShow = spaceId == m_activeSpaceId;
    // An away Space shows nothing, so its active tab goes with the rest and
    // loads again when the Space is back.
    const QStringList shown = onShow ? QStringList {m_activeTabId, tabBesideId()} : QStringList {};
    // Not `tabInUse`: that keeps every Pinned tab, a split's tab and the
    // Space's active tab, which are what the reader asked to release.
    QStringList released;
    for (const auto &tab : onShow ? m_tabs.items() : m_store->loadTabs(spaceId)) {
        const auto audible = onShow ? tab.audible : m_livePageStates.value(tab.id).audible;
        if (isBlank(tab.url) || shown.contains(tab.id) || tab.keepActive || tab.poppedOut || audible
            || m_agentTabIds.contains(tab.id) || tab.id == m_developerToolsTabId
            || tab.id == m_draggedTabId) {
            continue;
        }
        released.append(tab.id);
    }
    if (!released.isEmpty()) {
        emit tabPagesReleased(released);
    }
}

// The neighbour in the Folder the tab on show is leaving, while that Folder is
// open, or else the nearest tab in no Folder. A pin or a Folder's tab is never
// fallen back on: a Space left with only those comes to rest.
QString BrowserController::tabAfterLeaving(const QStringList &leaving) const
{
    const auto &items = m_tabs.items();
    const auto from = tabRow(m_activeTabId);
    const auto nearest = [&](const QString &folderId) {
        const auto wanted = [&](const TabState &tab) {
            return !tab.pinned && selectable(tab) && tab.folderId == folderId
                && !leaving.contains(tab.id);
        };
        for (auto row = from - 1; row >= 0; --row) {
            if (wanted(items.at(row))) {
                return items.at(row).id;
            }
        }
        for (auto row = from + 1; row < items.size(); ++row) {
            if (wanted(items.at(row))) {
                return items.at(row).id;
            }
        }
        return QString {};
    };
    const auto folderId = tabFolder(m_activeTabId);
    if (!folderId.isEmpty() && !folderCollapsed(folderId)) {
        if (const auto neighbour = nearest(folderId); !neighbour.isEmpty()) {
            return neighbour;
        }
    }
    return nearest({});
}

bool BrowserController::folderCanMoveTo(
    const QString &folderId, const QString &destinationSpaceId) const
{
    return findFolder(folderId) && destinationSpaceId != m_activeSpaceId
        && !agentSpace(destinationSpaceId)
        && std::ranges::any_of(m_spaces.items(), [&destinationSpaceId](const SpaceState &space) {
               return space.id == destinationSpaceId;
           });
}

bool BrowserController::requestFolderMoveToSpace(
    const QString &folderId, const QString &destinationSpaceId, bool hasEditedFormState)
{
    if (!folderCanMoveTo(folderId, destinationSpaceId)) {
        return false;
    }
    if (hasEditedFormState && tabFolder(m_activeTabId) == folderId) {
        emit folderMoveConfirmationRequested(folderId, destinationSpaceId);
        return true;
    }
    return confirmFolderMoveToSpace(folderId, destinationSpaceId);
}

bool BrowserController::confirmFolderMoveToSpace(
    const QString &folderId, const QString &destinationSpaceId)
{
    if (!folderCanMoveTo(folderId, destinationSpaceId)) {
        return false;
    }
    auto moved = *findFolder(folderId);
    // A Tab window is this Space's and stays with it, as it does for a tab.
    moved.tabIds.removeIf([this](const QString &id) { return m_tabs.find(id)->poppedOut; });
    moved.spaceId = destinationSpaceId;

    auto sourceTabs = m_tabs.items();
    sourceTabs.removeIf([&moved](const TabState &tab) { return moved.tabIds.contains(tab.id); });
    auto sourceActiveTabId = m_activeTabId;
    std::optional<TabState> blank;
    if (moved.tabIds.contains(m_activeTabId)) {
        sourceActiveTabId = tabAfterLeaving(moved.tabIds);
        if (sourceActiveTabId.isEmpty()) {
            blank = makeBlankTab(m_activeSpaceId);
            sourceActiveTabId = blank->id;
            sourceTabs.append(*blank);
        }
    }

    auto destinationTabs = m_store->loadTabs(destinationSpaceId);
    const auto destinationActive = std::ranges::find_if(destinationTabs, &TabState::active);
    auto destinationActiveTabId
        = destinationActive == destinationTabs.end() ? QString {} : destinationActive->id;
    for (const auto &id : std::as_const(moved.tabIds)) {
        auto tab = *m_tabs.find(id);
        tab.spaceId = destinationSpaceId;
        tab.active = false;
        tab.loading = false;
        tab.folderId.clear();
        tab.folderHidden = false;
        tab.rendererFailureReason.clear();
        destinationTabs.append(tab);
    }
    if (destinationActiveTabId.isEmpty() && !destinationTabs.isEmpty()) {
        destinationActiveTabId = destinationTabs.constFirst().id;
    }

    // The Folder is written first: a tab landing without its Folder would be
    // one the reader has to sort again, and a Folder naming tabs that never
    // came names nothing.
    const auto destinationFolders = m_store->loadFolders(destinationSpaceId);
    if (!m_store->saveFolders(destinationSpaceId, destinationFolders + QVector {moved})) {
        return false;
    }
    if (!m_store->saveSpaceMove(m_activeSpaceId, sourceTabs, sourceActiveTabId, destinationSpaceId,
            destinationTabs, destinationActiveTabId)) {
        m_store->saveFolders(destinationSpaceId, destinationFolders);
        return false;
    }
    noteAwayTabs(destinationSpaceId, destinationTabs);

    if (moved.tabIds.contains(m_developerToolsTabId)) {
        closeDeveloperTools();
    }
    m_folders.removeIf([&folderId](const FolderState &folder) { return folder.id == folderId; });
    const auto movingActiveTab = sourceActiveTabId != m_activeTabId;
    m_activeTabId = sourceActiveTabId;
    if (blank) {
        m_tabs.append(*blank);
    }
    for (const auto &id : std::as_const(moved.tabIds)) {
        m_livePageStates.remove(id);
        m_tabs.remove(id);
        emit tabLeftSpace(id);
    }
    if (movingActiveTab) {
        auto *replacement = m_tabs.find(sourceActiveTabId);
        replacement->active = true;
        m_tabs.notifyChanged(replacement->id, {TabListModel::ActiveRole});
    }
    settleFolders();
    persistFolders();
    refreshRetainedTabs();
    refreshSplit();
    emit activeTabChanged();
    return true;
}

void BrowserController::toggleActivePinned()
{
    if (const auto *tab = m_tabs.find(m_activeTabId)) {
        setTabPinned(m_activeTabId, !tab->pinned);
    }
}

bool BrowserController::setTabPinned(const QString &tabId, bool pinned)
{
    if (!m_capabilities.allows(Capability::PinnedTabs)) {
        return false;
    }
    auto *tab = m_tabs.find(tabId);
    // A split holds ordinary tabs only, so one of them is separated before it
    // can be pinned.
    if (!tab || !tab->splitPartnerId.isEmpty()) {
        return false;
    }
    if (tab->pinned == pinned) {
        return true;
    }

    qsizetype pinnedCount = 0;
    for (const auto &item : m_tabs.items()) {
        if (item.pinned) {
            ++pinnedCount;
        }
    }
    const auto destinationRow = pinned ? pinnedCount : pinnedCount - 1;
    m_tabs.move(tabId, destinationRow);
    tab = m_tabs.find(tabId);
    tab->pinned = pinned;
    // Keep active is a Pinned tab's setting, so unpinning gives it up rather
    // than keeping it in reserve for the next time the tab is pinned.
    const auto lostKeepActive = !pinned && tab->keepActive;
    if (lostKeepActive) {
        tab->keepActive = false;
    }
    m_tabs.notifyChanged(tab->id,
        lostKeepActive ? QList<int> {TabListModel::PinnedRole, TabListModel::KeepActiveRole}
                       : QList<int> {TabListModel::PinnedRole});
    if (foldersHeld()) {
        leaveFolders({tabId});
        settleFolders();
        persistFolders();
    }
    persistTabs();
    if (tabId == m_activeTabId) {
        emit activeTabChanged();
    }
    return true;
}

bool BrowserController::setTabKeepActive(const QString &tabId, bool keepActive)
{
    if (!m_capabilities.allows(Capability::PinnedTabs)) {
        return false;
    }
    auto *tab = m_tabs.find(tabId);
    if (!tab || !tab->pinned) {
        return false;
    }
    if (tab->keepActive == keepActive) {
        return true;
    }
    tab->keepActive = keepActive;
    m_tabs.notifyChanged(tab->id, {TabListModel::KeepActiveRole});
    persistTabs();
    if (tabId == m_activeTabId) {
        emit activeTabChanged();
    }
    return true;
}

bool BrowserController::releaseRetainedTab(const QString &tabId)
{
    if (!m_capabilities.allows(Capability::PinnedTabs)) {
        return false;
    }
    // A retained tab of the Space on show is simply one of its tabs.
    if (const auto *tab = m_tabs.find(tabId)) {
        return !tab->poppedOut && setTabKeepActive(tabId, false);
    }
    if (const auto *retained = findRetainedTab(tabId); retained && !retained->poppedOut) {
        const auto spaceId = retained->spaceId;
        auto tabs = m_store->loadTabs(spaceId);
        QString activeTabId;
        bool found = false;
        for (auto &tab : tabs) {
            if (tab.active) {
                activeTabId = tab.id;
            }
            if (tab.id != tabId) {
                continue;
            }
            tab.keepActive = false;
            found = true;
        }
        if (!found || !m_store->saveTabs(spaceId, tabs, activeTabId)) {
            return false;
        }
        noteAwayTabs(spaceId, tabs);
        m_livePageStates.remove(tabId);
        refreshRetainedTabs();
        return true;
    }
    return false;
}

bool BrowserController::selectable(const TabState &tab) { return !tab.poppedOut; }

qsizetype BrowserController::successorRow(const QVector<TabState> &tabs, qsizetype row)
{
    if (row < 0 || row >= tabs.size()) {
        return -1;
    }
    const auto &partnerId = tabs.at(row).splitPartnerId;
    const auto partner = std::ranges::find(tabs, partnerId, &TabState::id);
    if (!partnerId.isEmpty() && partner != tabs.end() && selectable(*partner)) {
        return partner - tabs.begin();
    }
    for (auto above = row - 1; above >= 0; --above) {
        if (selectable(tabs.at(above))) {
            return above;
        }
    }
    for (auto below = row + 1; below < tabs.size(); ++below) {
        if (selectable(tabs.at(below))) {
            return below;
        }
    }
    return -1;
}

QString BrowserController::successorOf(const QString &tabId) const
{
    const auto successor = successorRow(m_tabs.items(), tabRow(tabId));
    return successor < 0 ? QString {} : m_tabs.items().at(successor).id;
}

bool BrowserController::canPopOutTab(const QString &tabId) const
{
    if (!m_capabilities.allows(Capability::TabWindows)) {
        return false;
    }
    const auto *live = m_tabs.find(tabId);
    const auto found = live ? std::optional<TabState>(*live) : findTab(tabId);
    return found && !found->poppedOut && poppable(found->url);
}

bool BrowserController::activeTabCanPopOut() const { return canPopOutTab(m_activeTabId); }

bool BrowserController::poppable(const QUrl &url)
{
    return !isBlank(url) && url != agentActivityAddress();
}

bool BrowserController::popOutTab(const QString &tabId)
{
    if (!canPopOutTab(tabId)) {
        return false;
    }
    const auto *found = m_tabs.find(tabId);
    if (!found) {
        return popOutAwayTab(tabId);
    }
    // Closing a split's half would show the half beside it, so that is the
    // tab shown in its place, once the split has ended.
    auto successor = successorOf(tabId);
    if (foldersHeld() && found->splitPartnerId.isEmpty()) {
        successor = tabAfterLeaving({tabId});
    }
    if (!found->splitPartnerId.isEmpty()) {
        unpairTab(tabId);
    }
    auto *tab = m_tabs.find(tabId);
    tab->poppedOut = true;
    m_tabs.notifyChanged(tabId, {TabListModel::PoppedOutRole});
    if (tabId == m_activeTabId) {
        if (successor.isEmpty()) {
            // Nothing else is left to show, so the Space comes to rest, as it
            // does when its last page is closed.
            auto blank = makeBlankTab(m_activeSpaceId);
            blank.active = false;
            successor = blank.id;
            m_tabs.append(blank);
        }
        setActiveTab(successor);
    }
    persistTabs();
    refreshSplit();
    refreshTabWindows();
    return true;
}

QString BrowserController::openTabWindow(const QString &spaceId, const QUrl &url)
{
    if (!m_capabilities.allows(Capability::TabWindows) || !poppable(url) || !url.isValid()
        || m_spaces.rowOf(spaceId) < 0) {
        return {};
    }
    TabState tab;
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = spaceId;
    tab.url = url;
    tab.title = addressTitle(url);
    tab.poppedOut = true;
    if (spaceId == m_activeSpaceId) {
        tab.iconUrl = iconToShow(tab, {});
        m_tabs.append(tab);
        refreshSoundSuppression();
        persistTabs();
        refreshTabWindows();
        return tab.id;
    }
    auto tabs = m_store->loadTabs(spaceId);
    tabs.append(tab);
    if (!saveAwayTabs(spaceId, std::move(tabs))) {
        return {};
    }
    refreshRetainedTabs();
    return tab.id;
}

// The same, for a tab of a Space not on show, in that Space's store: the split
// it was in ends, and a Space left on it is left on the tab closing it would
// show instead, or rests.
bool BrowserController::popOutAwayTab(const QString &tabId)
{
    const auto found = findTab(tabId);
    if (!found || found->poppedOut || !poppable(found->url)) {
        return false;
    }
    auto tabs = m_store->loadTabs(found->spaceId);
    const auto row = std::ranges::find(tabs, tabId, &TabState::id) - tabs.begin();
    if (row >= tabs.size()) {
        return false;
    }
    // Chosen before the split ends, so a half is succeeded by the other.
    const auto successor = successorRow(tabs, row);
    const auto partnerId = tabs[row].splitPartnerId;
    for (auto &tab : tabs) {
        if (tab.id == tabId || tab.id == partnerId) {
            tab.splitPartnerId.clear();
            tab.splitFocused = false;
        }
    }
    tabs[row].poppedOut = true;
    if (tabs[row].active) {
        tabs[row].active = false;
        if (successor < 0) {
            tabs.append(makeBlankTab(found->spaceId));
        } else {
            tabs[successor].active = true;
        }
    }
    if (!saveAwayTabs(found->spaceId, std::move(tabs))) {
        return false;
    }
    refreshRetainedTabs();
    return true;
}

bool BrowserController::putBackTab(const QString &tabId, bool show)
{
    if (!m_capabilities.allows(Capability::TabWindows)) {
        return false;
    }
    if (auto *tab = m_tabs.find(tabId)) {
        if (!tab->poppedOut) {
            return false;
        }
        tab->poppedOut = false;
        m_tabs.notifyChanged(tabId, {TabListModel::PoppedOutRole});
        persistTabs();
        refreshTabWindows();
        if (show) {
            activateTab(tabId);
        }
        return true;
    }
    QString spaceId;
    const auto changed = updateAwayTab(tabId, [&spaceId](TabState &tab) {
        if (!tab.poppedOut) {
            return false;
        }
        tab.poppedOut = false;
        spaceId = tab.spaceId;
        return true;
    });
    if (!changed) {
        return false;
    }
    refreshRetainedTabs();
    if (show) {
        activateTabInSpace(spaceId, tabId);
    }
    return true;
}

bool BrowserController::tabPoppedOut(const QString &tabId) const
{
    for (const auto &entry : m_tabWindows) {
        if (entry.toMap().value(QStringLiteral("tabId")).toString() == tabId) {
            return true;
        }
    }
    return false;
}

std::optional<TabState> BrowserController::tabWindowTab(const QString &tabId) const
{
    if (const auto *tab = m_tabs.find(tabId)) {
        return tab->poppedOut ? std::optional<TabState>(*tab) : std::nullopt;
    }
    for (const auto &tabs : m_awayTabWindows) {
        for (const auto &tab : tabs) {
            if (tab.id == tabId) {
                return tab;
            }
        }
    }
    return std::nullopt;
}

void BrowserController::stepTabZoom(const QString &tabId, int direction, double pageScale)
{
    if (const auto tab = tabWindowTab(tabId)) {
        setTabZoom(tabId, steppedZoom(tab->zoom, direction, pageScale));
    }
}

void BrowserController::resetTabZoom(const QString &tabId)
{
    if (tabWindowTab(tabId)) {
        setTabZoom(tabId, 1.0);
    }
}

void BrowserController::toggleTabDeveloperTools(const QString &tabId)
{
    const auto tab = tabWindowTab(tabId);
    if (!tab || isBlank(tab->url)) {
        return;
    }
    if (m_developerToolsTabId == tabId) {
        closeDeveloperTools();
        return;
    }
    setDeveloperToolsTab(tabId, tab->spaceId);
}

QUrl BrowserController::addressFor(const QString &input) const
{
    return resolveConfiguredInput(input);
}

void BrowserController::raiseTabWindow(const QString &tabId)
{
    if (tabPoppedOut(tabId)) {
        emit tabWindowRaiseRequested(tabId);
    }
}

bool BrowserController::setTabStripHidden(const QString &tabId, bool hidden)
{
    if (auto *tab = m_tabs.find(tabId)) {
        if (!tab->poppedOut) {
            return false;
        }
        if (tab->stripHidden != hidden) {
            tab->stripHidden = hidden;
            persistTabs();
            refreshTabWindows();
        }
        return true;
    }
    const auto changed = updateAwayTab(tabId, [hidden](TabState &tab) {
        if (!tab.poppedOut) {
            return false;
        }
        tab.stripHidden = hidden;
        return true;
    });
    return changed;
}

bool BrowserController::updateAwayTab(
    const QString &tabId, const std::function<bool(TabState &)> &change)
{
    if (m_privateBrowsing || m_tabs.find(tabId)) {
        return false;
    }
    landAwayPageStates();
    const auto found = findTab(tabId);
    if (!found) {
        return false;
    }
    auto tabs = m_store->loadTabs(found->spaceId);
    for (auto &tab : tabs) {
        if (tab.id != tabId) {
            continue;
        }
        tab.spaceId = found->spaceId;
        if (!change(tab)) {
            return false;
        }
        if (!saveAwayTabs(found->spaceId, std::move(tabs))) {
            return false;
        }
        refreshRetainedTabs();
        return true;
    }
    return false;
}

QVariantList BrowserController::tabWindows() const { return m_tabWindows; }

// The Space on show answers from its live tabs, and every other Space from
// what refreshRetainedTabs last read of its store.
void BrowserController::refreshTabWindows()
{
    if (m_holdTabWindows) {
        return;
    }
    QVariantList windows;
    if (m_capabilities.allows(Capability::TabWindows)) {
        for (const auto &space : m_spaces.items()) {
            const auto tabs
                = space.id == m_activeSpaceId ? m_tabs.items() : m_awayTabWindows.value(space.id);
            for (const auto &tab : tabs) {
                if (!tab.poppedOut) {
                    continue;
                }
                windows.append(QVariantMap {
                    {QStringLiteral("tabId"), tab.id},
                    {QStringLiteral("spaceId"), space.id},
                    {QStringLiteral("spaceName"), space.name},
                    {QStringLiteral("spaceColor"), space.color},
                    {QStringLiteral("url"), tab.url},
                    {QStringLiteral("title"), tab.title},
                    {QStringLiteral("pinned"), tab.pinned},
                    {QStringLiteral("stripHidden"), tab.stripHidden},
                    {QStringLiteral("zoom"), tab.zoom},
                    {QStringLiteral("muted"), tab.muted},
                });
            }
        }
    }
    if (windows == m_tabWindows) {
        return;
    }
    m_tabWindows = std::move(windows);
    emit tabWindowsChanged();
}

bool BrowserController::tabPinned(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    return tab && tab->pinned;
}

bool BrowserController::tabKeepActive(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    return tab && tab->pinned && tab->keepActive;
}

bool BrowserController::toggleActiveKeepActive()
{
    const auto *tab = m_tabs.find(m_activeTabId);
    return tab && setTabKeepActive(m_activeTabId, !tab->keepActive);
}

// The exceptions to suspension: the reader's standing request, a Tab window
// showing the page, and the inspector. An inspected tab that stopped would
// leave the frontend attached to a page that cannot answer.
bool BrowserController::retains(const TabState &tab, const QString &developerToolsTabId)
{
    // A page with no address is not running, so there is nothing about it to
    // keep running.
    if (isBlank(tab.url)) {
        return false;
    }
    return (tab.pinned && tab.keepActive) || tab.poppedOut || tab.id == developerToolsTabId;
}

QStringList BrowserController::retainedTabIds() const
{
    QStringList ids;
    for (const auto &tab : m_tabs.items()) {
        if (retains(tab, m_developerToolsTabId)) {
            ids.append(tab.id);
        }
    }
    return ids;
}

// Read from the stores of the Spaces that are not on show, because that is the
// only place their tabs are: the tab model holds one Space at a time. The
// active Space contributes nothing — its pages are live because the reader is
// looking at them, not because anything is being retained for them.
void BrowserController::refreshRetainedTabs()
{
    landAwayPageStates();
    QVector<RetainedTab> retained;
    m_awayTabWindows.clear();
    for (const auto &space : m_spaces.items()) {
        if (space.id == m_activeSpaceId) {
            continue;
        }
        for (const auto &tab : m_store->loadTabs(space.id)) {
            if (tab.poppedOut && m_capabilities.allows(Capability::TabWindows)) {
                m_awayTabWindows[space.id].append(tab);
            }
            if (!retains(tab, m_developerToolsTabId)) {
                continue;
            }
            retained.append(RetainedTab {
                .tabId = tab.id,
                .spaceId = space.id,
                .spaceName = space.name,
                .title = tab.title,
                .url = tab.url,
                .zoom = tab.zoom,
                .muted = tab.muted,
                .inspected = tab.id == m_developerToolsTabId,
                .poppedOut = tab.poppedOut,
            });
        }
    }
    refreshTabWindows();
    if (retained == m_retainedTabs) {
        return;
    }
    m_retainedTabs = std::move(retained);
    emit retainedTabsChanged();
}

const RetainedTab *BrowserController::findRetainedTab(const QString &tabId) const
{
    for (const auto &retained : m_retainedTabs) {
        if (retained.tabId == tabId) {
            return &retained;
        }
    }
    return nullptr;
}

QVariantMap BrowserController::notificationTarget(const QString &spaceId, const QUrl &origin) const
{
    QString spaceName;
    for (const auto &space : m_spaces.items()) {
        if (space.id == spaceId) {
            spaceName = space.name;
            break;
        }
    }

    const auto answer = [&](const QString &tabId, const QString &sender, const QString &title) {
        return QVariantMap {
            {QStringLiteral("tabId"), tabId},
            {QStringLiteral("spaceId"), spaceId},
            {QStringLiteral("spaceName"),
                m_privateBrowsing ? QStringLiteral("Private") : spaceName},
            {QStringLiteral("origin"), sender},
            {QStringLiteral("sender"), sender},
            {QStringLiteral("title"), title},
        };
    };

    // An extension speaks for itself rather than for a page. Its worker belongs
    // to the Space's profile and outlives any tab, so there is no tab to find
    // and none to take the reader to; what the reader needs is the name of the
    // extension that interrupted them. An id Omaweb does not name is refused,
    // because a notification Omaweb cannot attribute is one the reader cannot
    // judge.
    if (origin.scheme() == QStringLiteral("chrome-extension")) {
        const auto extension = knownExtensionByStoreId(origin.host());
        if (extension.key.isEmpty()) {
            return {};
        }
        auto target = answer(QString {}, extension.name, extension.name);
        target.insert(QStringLiteral("extensionKey"), extension.key);
        return target;
    }

    const auto wanted = normalizedOrigin(origin);
    if (wanted.isEmpty()) {
        return {};
    }

    // The Space the reader is looking at: any of its pages may say something.
    if (spaceId == m_activeSpaceId) {
        for (const auto &tab : m_tabs.items()) {
            if (normalizedOrigin(tab.url) == wanted) {
                return answer(tab.id, wanted, tab.title);
            }
        }
        return {};
    }

    // Any other Space is put away, and only a tab that was kept running has a
    // page left to speak for.
    for (const auto &retained : m_retainedTabs) {
        if (retained.spaceId == spaceId && normalizedOrigin(retained.url) == wanted) {
            return answer(retained.tabId, wanted, retained.title);
        }
    }
    return {};
}

// Activating a notification is asking to be taken to the page that sent it,
// which may mean changing Space first.
bool BrowserController::activateNotificationTarget(const QString &spaceId, const QString &tabId)
{
    return activateTabInSpace(spaceId.isEmpty() ? m_activeSpaceId : spaceId, tabId);
}

QString BrowserController::originInteractionKey(const QUrl &url) const
{
    const auto origin = normalizedOrigin(url);
    return origin.isEmpty() ? QString {} : m_activeSpaceId + QLatin1Char('|') + origin;
}

void BrowserController::recordOriginInteraction(const QUrl &url)
{
    const auto key = originInteractionKey(url);
    if (key.isEmpty() || m_interactedOrigins.contains(key)) {
        return;
    }
    m_interactedOrigins.insert(key);
    // An origin the reader has dealt with has earned its sound in every tab
    // showing it, not only in the one they touched.
    refreshSoundSuppression();
}

// Playback itself is allowed: a page that starts a silent video interrupts
// nobody, and refusing it costs the reader pages that work everywhere else.
// What waits is the sound. A tab whose origin the reader has not dealt with is
// held silent, so a page that starts making noise on its own is not heard until
// they have answered for the site — by touching the page, or by asking the row
// for the sound.
bool BrowserController::suppressesSound(const TabState &tab) const
{
    return !isBlank(tab.url) && !originInteracted(tab.url);
}

void BrowserController::refreshSoundSuppression()
{
    for (const auto &item : m_tabs.items()) {
        auto *tab = m_tabs.find(item.id);
        const auto suppressed = suppressesSound(*tab);
        if (tab->soundSuppressed == suppressed) {
            continue;
        }
        tab->soundSuppressed = suppressed;
        m_tabs.notifyChanged(tab->id, {TabListModel::SoundSuppressedRole});
    }
}

bool BrowserController::tabSoundSuppressed(const QString &tabId) const
{
    const auto *tab = m_tabs.find(tabId);
    return tab && tab->soundSuppressed;
}

void BrowserController::grantTabSound(const QString &tabId)
{
    const auto *tab = m_tabs.find(tabId);
    if (!tab || !tab->soundSuppressed) {
        return;
    }
    recordOriginInteraction(tab->url);
}

bool BrowserController::originInteracted(const QUrl &url) const
{
    const auto key = originInteractionKey(url);
    return !key.isEmpty() && m_interactedOrigins.contains(key);
}

void BrowserController::reportTabPageState(const QString &tabId, const QUrl &url,
    const QString &title, const QUrl &iconUrl, bool loading, bool audible)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab) {
        reportAwayTabWindowPageState(tabId, url, title, loading);
        return;
    }

    const auto loadFinished = tab->loading && !loading && !isBlank(url);
    const auto reportsAddress = !url.isEmpty();
    const auto addressChanged = reportsAddress && tab->url != url;
    const auto normalizedTitle
        = title.isEmpty() ? (url.host().isEmpty() ? QStringLiteral("New tab") : url.host()) : title;
    const auto addressOrTitleChanged
        = reportsAddress && (tab->url != url || tab->title != normalizedTitle);
    const auto changedHost = reportsAddress && tab->url.host() != url.host();
    QList<int> changedRoles;

    if (addressOrTitleChanged) {
        tab->url = url;
        tab->title = normalizedTitle;
        changedRoles.append({TabListModel::UrlRole, TabListModel::TitleRole});
    }
    // Artwork from the previous site would mislabel the tab until the new page
    // reports its own, so the first report from another host sets it aside. A
    // later report on that host may apply its replacement. Until the page
    // has an icon, the tab shows the one its Space stored for the address.
    const auto pageIcon = changedHost ? QUrl {} : iconUrl;
    const auto shownIcon = iconToShow(*tab, pageIcon);
    const auto iconChanged = tab->iconUrl != shownIcon;
    if (iconChanged) {
        tab->iconUrl = shownIcon;
        changedRoles.append(TabListModel::IconUrlRole);
    }
    if (!pageIcon.isEmpty() && (iconChanged || addressChanged)) {
        keepFavicon(tab->spaceId, tab->url, pageIcon);
    }
    if (tab->loading != loading) {
        tab->loading = loading;
        changedRoles.append(TabListModel::LoadingRole);
    }
    if (tab->audible != audible) {
        tab->audible = audible;
        changedRoles.append(TabListModel::AudibleRole);
    }
    if (!changedRoles.isEmpty()) {
        m_tabs.notifyChanged(tab->id, changedRoles);
    }
    // A tab that has lost its address has lost its page, and the engine that
    // drew it goes with it.
    if (addressOrTitleChanged && isBlank(url) && tabId == m_developerToolsTabId) {
        closeDeveloperTools();
    }
    if (addressOrTitleChanged) {
        refreshSoundSuppression();
        schedulePersistTabs();
        if (tabId == m_activeTabId) {
            emit activeTabChanged();
        }
    }
    if (loadFinished) {
        recordVisit(url, title);
    }
}

// Only a page shown in a Tab window goes on browsing while its Space is away,
// and its tab keeps what a tab in the sidebar would: the address, the title,
// and a visit in its own Space's History once a load finishes.
void BrowserController::reportAwayTabWindowPageState(
    const QString &tabId, const QUrl &url, const QString &title, bool loading)
{
    const auto window = tabWindowTab(tabId);
    if (!window) {
        return;
    }
    const auto spaceId = window->spaceId;
    const auto wasLoading = m_awayTabWindowLoads.contains(tabId);
    if (loading) {
        m_awayTabWindowLoads.insert(tabId);
    } else {
        m_awayTabWindowLoads.remove(tabId);
    }
    if (!url.isEmpty()) {
        const auto normalizedTitle = title.isEmpty()
            ? (url.host().isEmpty() ? QStringLiteral("New tab") : url.host())
            : title;
        // A page can rewrite its title many times a second. The Tab window
        // shows each one at once, and the Space's store takes where the page
        // settled, in one write for all of them. A page that never settles,
        // as a ticking clock does not, is written at least every two seconds.
        if (window->url != url || window->title != normalizedTitle) {
            for (auto &tab : m_awayTabWindows[spaceId]) {
                if (tab.id == tabId) {
                    tab.url = url;
                    tab.title = normalizedTitle;
                }
            }
            refreshTabWindows();
            if (m_awayPageStates.isEmpty()) {
                m_awayPageStatesWaiting.start();
            }
            m_awayPageStates.insert(tabId);
            const auto waited = m_awayPageStatesWaiting.elapsed();
            if (waited >= awayPageStatesLongestWaitMilliseconds) {
                refreshRetainedTabs();
            } else {
                m_awayPageStatesTimer.start(std::min<qint64>(
                    persistTabsDelayMilliseconds, awayPageStatesLongestWaitMilliseconds - waited));
            }
        }
    }
    if (wasLoading && !loading && !isBlank(url) && url.scheme() != QStringLiteral("about")
        && !normalizedOrigin(url).isEmpty()) {
        m_store->recordVisit(spaceId, url, title.isEmpty() ? url.host() : title);
    }
}

void BrowserController::landAwayPageStates()
{
    m_awayPageStatesTimer.stop();
    if (m_awayPageStates.isEmpty()) {
        return;
    }
    const auto pending = std::exchange(m_awayPageStates, {});
    for (auto windows = m_awayTabWindows.cbegin(); windows != m_awayTabWindows.cend(); ++windows) {
        QHash<QString, const TabState *> reported;
        for (const auto &window : windows.value()) {
            if (pending.contains(window.id)) {
                reported.insert(window.id, &window);
            }
        }
        if (reported.isEmpty()) {
            continue;
        }
        auto tabs = m_store->loadTabs(windows.key());
        for (auto &tab : tabs) {
            if (const auto *window = reported.value(tab.id)) {
                tab.url = window->url;
                tab.title = window->title;
            }
        }
        saveAwayTabs(windows.key(), std::move(tabs));
    }
}

// Site artwork belongs to the loaded page. What the Space stored of it stands
// in until the page hands one back, and a page's icon is stored for the next
// time.
void BrowserController::setTabIcon(const QString &tabId, const QUrl &iconUrl)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab) {
        return;
    }
    const auto shownIcon = iconToShow(*tab, iconUrl);
    if (tab->iconUrl == shownIcon) {
        return;
    }
    tab->iconUrl = shownIcon;
    m_tabs.notifyChanged(tab->id, {TabListModel::IconUrlRole});
    if (!iconUrl.isEmpty()) {
        keepFavicon(tab->spaceId, tab->url, iconUrl);
    }
}

QUrl BrowserController::storedFavicon(const QUrl &pageUrl) const
{
    return storedFaviconIn(m_activeSpaceId, pageUrl);
}

QUrl BrowserController::storedFaviconIn(const QString &spaceId, const QUrl &pageUrl) const
{
    return storedfavicons::address(m_faviconSource, spaceId, pageUrl);
}

QUrl BrowserController::iconToShow(const TabState &tab, const QUrl &pageIcon) const
{
    return pageIcon.isEmpty() ? storedFaviconIn(tab.spaceId, tab.url) : pageIcon;
}

// A tab whose page is still running keeps what that page showed. Any other
// tab shows the favicon the Space stored for its address, before and without
// its page loading.
void BrowserController::showRestoredPages(QVector<TabState> &tabs) const
{
    for (auto &tab : tabs) {
        const auto livePage = m_livePageStates.constFind(tab.id);
        if (livePage != m_livePageStates.cend()) {
            tab.iconUrl = livePage->iconUrl;
            tab.audible = livePage->audible;
        }
        tab.iconUrl = iconToShow(tab, tab.iconUrl);
    }
}

// The icon is read from where the engine already put it and kept in the page's
// Space, or in this window alone for a Private one. A Space deleted while the
// read was under way is not given a database back.
void BrowserController::keepFavicon(
    const QString &spaceId, const QUrl &pageUrl, const QUrl &iconUrl)
{
    if (history::origin(pageUrl).isEmpty()) {
        return;
    }
    storedfavicons::read(iconUrl, this, [this, spaceId, pageUrl](const QByteArray &image) {
        const auto &spaces = m_spaces.items();
        const auto spaceStands = m_privateBrowsing
            || std::any_of(spaces.cbegin(), spaces.cend(),
                [&spaceId](const SpaceState &space) { return space.id == spaceId; });
        if (!image.isEmpty() && spaceStands) {
            m_store->recordFavicon(spaceId, pageUrl, image);
        }
    });
}

void BrowserController::setTabLoading(const QString &tabId, bool loading)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab || tab->loading == loading) {
        return;
    }
    tab->loading = loading;
    m_tabs.notifyChanged(tab->id, {TabListModel::LoadingRole});
}

// Whether a page is making sound is the page's to say. This setter stays public
// for native callers; engine adapters report the complete page state instead.
void BrowserController::setTabAudible(const QString &tabId, bool audible)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab || tab->audible == audible) {
        return;
    }
    tab->audible = audible;
    m_tabs.notifyChanged(tab->id, {TabListModel::AudibleRole});
}

// Muting is a standing decision about the tab rather than about the page in
// it: it survives navigation within the tab, because the reader silenced this
// tab and not one particular document.
void BrowserController::setTabMuted(const QString &tabId, bool muted)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab || tab->muted == muted) {
        return;
    }
    tab->muted = muted;
    m_tabs.notifyChanged(tab->id, {TabListModel::MutedRole});
}

void BrowserController::toggleTabMuted(const QString &tabId)
{
    if (auto *tab = m_tabs.find(tabId)) {
        setTabMuted(tabId, !tab->muted);
    }
}

// Zoom is the reader's decision about this tab, so it survives navigation
// within the tab and is written to the session with the rest of the tab.
void BrowserController::setTabZoom(const QString &tabId, double zoom)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab) {
        // A Tab window's page is zoomed while its Space is away.
        updateAwayTab(tabId, [zoom](TabState &away) {
            if (!away.poppedOut || qFuzzyCompare(away.zoom, zoom)) {
                return false;
            }
            away.zoom = zoom;
            return true;
        });
        return;
    }
    if (qFuzzyCompare(tab->zoom, zoom)) {
        return;
    }
    tab->zoom = zoom;
    m_tabs.notifyChanged(tab->id, {TabListModel::ZoomRole});
    schedulePersistTabs();
    if (tabId == m_activeTabId) {
        emit activeTabChanged();
    }
}

// The ladder every browser zooms along. Stepping rather than multiplying keeps
// the sizes the same in both directions and keeps the ends where they are: no
// amount of asking for less makes a page smaller than a quarter.
//
// A page is drawn at the Page scale times its zoom, and the engine draws only
// so much (ADR 0067), so a rung whose product leaves that range is not one to
// step to. A step starts from the zoom as drawn, which for a zoom the scale
// pushed past the engine's range is the limit, so the first step out is one
// the reader sees. A step with nowhere to go keeps the zoom the tab has.
double BrowserController::steppedZoom(double zoom, int direction, double pageScale)
{
    static constexpr double ladder[] = {
        0.25,
        0.33,
        0.5,
        0.67,
        0.75,
        0.8,
        0.9,
        1.0,
        1.1,
        1.25,
        1.5,
        1.75,
        2.0,
        2.5,
        3.0,
    };
    if (direction == 0 || !(pageScale > 0)) {
        return zoom;
    }
    const auto lowest = PageScale::minimumDrawn() / pageScale;
    const auto highest = PageScale::maximumDrawn() / pageScale;
    const auto fits = [lowest, highest](double rung) {
        return rung >= lowest - zoomTolerance && rung <= highest + zoomTolerance;
    };
    const auto drawn = std::clamp(zoom, lowest, highest);
    if (direction > 0) {
        for (const auto rung : ladder) {
            if (rung > drawn + zoomTolerance && fits(rung)) {
                return rung;
            }
        }
        return zoom;
    }
    for (const auto rung : ladder | std::views::reverse) {
        if (rung < drawn - zoomTolerance && fits(rung)) {
            return rung;
        }
    }
    return zoom;
}

void BrowserController::stepActiveZoom(int direction, double pageScale)
{
    setTabZoom(m_activeTabId, steppedZoom(activeTabZoom(), direction, pageScale));
}

void BrowserController::resetActiveZoom() { setTabZoom(m_activeTabId, 1.0); }

void BrowserController::reportTabRendererFailure(const QString &tabId, const QString &reason)
{
    auto *tab = m_tabs.find(tabId);
    if (!tab) {
        return;
    }
    tab->loading = false;
    tab->rendererFailureReason = reason.isEmpty() ? QCoreApplication::translate("BrowserController",
                                                        "The page renderer stopped unexpectedly.")
                                                  : reason;
    m_tabs.notifyChanged(tab->id, {TabListModel::LoadingRole});
    if (tabId == m_activeTabId) {
        emit activeTabChanged();
    }
}

void BrowserController::recoverActiveTab()
{
    auto *tab = m_tabs.find(m_activeTabId);
    if (!tab || tab->rendererFailureReason.isEmpty()) {
        return;
    }
    tab->rendererFailureReason.clear();
    emit activeTabChanged();
    emit rendererRecoveryReloadRequested();
}

// A blank tab has no page and no engine to inspect, so there is nothing for an
// inspector to attach to.
void BrowserController::openDeveloperTools()
{
    if (m_activeTabId.isEmpty() || activeTabBlank()) {
        return;
    }
    setDeveloperToolsTab(m_activeTabId, m_activeSpaceId);
}

void BrowserController::toggleDeveloperTools()
{
    if (activeTabInspected()) {
        closeDeveloperTools();
        return;
    }
    openDeveloperTools();
}

void BrowserController::closeDeveloperTools() { setDeveloperToolsTab({}, {}); }

void BrowserController::setDeveloperToolsTab(const QString &tabId, const QString &spaceId)
{
    const auto movedTabs = m_developerToolsTabId != tabId;
    m_developerToolsTabId = tabId;
    m_developerToolsSpaceId = spaceId;
    if (!movedTabs) {
        return;
    }
    // An inspected tab keeps running while another Space is active, so the
    // retained set moves with the attachment.
    refreshRetainedTabs();
    emit developerToolsChanged();
    // Which tab is inspected is also a fact about the tab on show, and the
    // interface reads it there to decide whether to dock the inspector.
    emit activeTabChanged();
}

void BrowserController::recordVisit(const QUrl &url, const QString &title)
{
    if (url.scheme() == QStringLiteral("about") || normalizedOrigin(url).isEmpty()) {
        return;
    }
    m_store->recordVisit(m_activeSpaceId, url, title.isEmpty() ? url.host() : title);
    emit visitRecorded(QDateTime::currentMSecsSinceEpoch());
}

void BrowserController::requestHistorySuggestions(const QString &query, int limit)
{
    if (!m_capabilities.allows(Capability::HistorySearch) || limit <= 0 || !m_historySearch) {
        emit historySuggestionsReady({});
        return;
    }
    ++m_historyGeneration;
    if (m_historySearchRunning) {
        // The waiting request is a single slot rather than a queue: input that
        // arrives while a search runs replaces what the last input asked for,
        // because that is the answer the reader is now waiting for.
        m_historySearchPending = true;
        m_pendingHistoryQuery = query.trimmed();
        m_pendingHistoryLimit = limit;
        return;
    }
    startHistorySearch(query.trimmed(), limit);
}

void BrowserController::cancelHistorySuggestions()
{
    // The running search is left to finish. Its answer carries the generation
    // it was asked with, which is now behind, so nothing reaches the interface.
    ++m_historyGeneration;
    m_historySearchPending = false;
    m_pendingHistoryQuery.clear();
    m_pendingHistoryLimit = 0;
}

void BrowserController::setHistorySearchDelayForTests(int milliseconds)
{
    emit historySearchDelayRequested(milliseconds);
}

void BrowserController::startHistorySearch(const QString &text, int limit)
{
    m_historySearchRunning = true;
    m_historySearchPending = false;
    emit historySearchRequested(m_activeSpaceId, text, limit, m_historyGeneration);
}

void BrowserController::historySearchAnswered(
    const QString &spaceId, const QVariantList &suggestions, quint64 generation)
{
    m_historySearchRunning = false;
    if (generation == m_historyGeneration && spaceId == m_activeSpaceId
        && m_capabilities.allows(Capability::HistorySearch)) {
        emit historySuggestionsReady(suggestions);
    }
    if (m_historySearchPending) {
        startHistorySearch(m_pendingHistoryQuery, m_pendingHistoryLimit);
    }
}

void BrowserController::setEngineSuggestions(EngineSuggestions *suggestions)
{
    m_engineSuggestions = suggestions;
}

void BrowserController::requestEngineSuggestions(const QString &text)
{
    cancelEngineSuggestions();
    const auto intent = searchIntent(text);
    const EngineSuggestionRequest request {
        .engine = searchEngine(intent.value(QStringLiteral("engineId")).toString()),
        .terms = intent.value(QStringLiteral("terms")).toString()};
    // An address, blank text and a keyword alone have no search intent or no
    // terms, so they are never sent, and nor is anything from a window that
    // may not ask.
    if (!m_capabilities.allows(Capability::EngineSuggestions) || !m_engineSuggestions
        || !m_engineSuggestions->enabled() || request.terms.isEmpty()
        || request.engine.value(QStringLiteral("suggestUrl")).toString().isEmpty()) {
        answerEngineSuggestions(request, {});
        return;
    }
    m_engineSuggestionRequest = request;
    m_engineSuggestionPause.start();
}

void BrowserController::cancelEngineSuggestions()
{
    // Moved on first, so the reply an abort finishes answers nobody.
    ++m_engineSuggestionGeneration;
    m_engineSuggestionPause.stop();
    if (m_engineSuggestionReply) {
        m_engineSuggestionReply->abort();
    }
}

void BrowserController::askEngineForSuggestions()
{
    const auto request = m_engineSuggestionRequest;
    if (!m_engineSuggestions) {
        answerEngineSuggestions(request, {});
        return;
    }
    const auto generation = m_engineSuggestionGeneration;
    auto *reply = m_engineSuggestions->ask(filledTemplate(
        request.engine.value(QStringLiteral("suggestUrl")).toString(), request.terms));
    m_engineSuggestionReply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, request, generation] {
        reply->deleteLater();
        if (generation != m_engineSuggestionGeneration) {
            return;
        }
        // A failure, a timeout and an answer in another shape all list
        // nothing: the reader typed a search, not a request for an error.
        QStringList suggestions;
        if (reply->error() == QNetworkReply::NoError) {
            for (const auto &suggestion : EngineSuggestions::parse(reply->readAll())) {
                if (suggestion.compare(request.terms, Qt::CaseInsensitive) == 0) {
                    continue;
                }
                suggestions.append(suggestion);
                if (suggestions.size() == engineSuggestionLimit) {
                    break;
                }
            }
        }
        answerEngineSuggestions(request, suggestions);
    });
}

void BrowserController::answerEngineSuggestions(
    const EngineSuggestionRequest &request, const QStringList &suggestions)
{
    const auto &engine = request.engine;
    emit engineSuggestionsReady({{QStringLiteral("engineId"), engine.value(QStringLiteral("id"))},
        {QStringLiteral("engineName"), engine.value(QStringLiteral("name"))},
        {QStringLiteral("siteUrl"), engine.isEmpty() ? QString {} : engineSite(engine)},
        {QStringLiteral("terms"), request.terms}, {QStringLiteral("suggestions"), suggestions}});
}

QVariantList BrowserController::history(const QString &query, int limit) const
{
    if (limit <= 0) {
        return {};
    }
    return m_store->history(m_activeSpaceId, query.trimmed(), limit);
}

QList<qint64> BrowserController::visitTimesSince(qint64 since) const
{
    QList<qint64> times;
    for (const auto &space : m_spaces.items()) {
        times.append(m_store->visitTimesSince(space.id, since));
    }
    return times;
}

// A deletion keeps the stored favicon a sidebar tab shows, and reads the
// sidebar from the store, so a tab write still waiting lands first.
void BrowserController::landPendingTabs()
{
    if (m_persistTabsTimer.isActive()) {
        recordTabs();
    }
    landAwayPageStates();
}

bool BrowserController::deleteHistoryVisit(qint64 id)
{
    landPendingTabs();
    if (id <= 0 || !m_store->deleteHistoryVisit(m_activeSpaceId, id)) {
        return false;
    }
    cancelHistorySuggestions();
    emit historyDeleted();
    return true;
}

bool BrowserController::deleteHistoryOrigin(const QUrl &url)
{
    const auto origin = normalizedOrigin(url);
    landPendingTabs();
    if (origin.isEmpty() || !m_store->deleteHistoryOrigin(m_activeSpaceId, origin)) {
        return false;
    }
    cancelHistorySuggestions();
    emit historyDeleted();
    return true;
}

bool BrowserController::deleteHistorySince(qint64 since)
{
    landPendingTabs();
    if (!m_store->deleteHistorySince(m_activeSpaceId, since)) {
        return false;
    }
    cancelHistorySuggestions();
    emit historyDeleted();
    return true;
}

QVariantMap BrowserController::searchEngine(const QString &id) const
{
    for (const auto &candidate : m_searchEngines) {
        if (candidate.toMap().value(QStringLiteral("id")).toString() == id) {
            return candidate.toMap();
        }
    }
    return {};
}

QVariantList BrowserController::searchEngines() const
{
    QVariantList engines;
    for (const auto &value : m_searchEngines) {
        auto engine = value.toMap();
        engine.insert(QStringLiteral("default"),
            engine.value(QStringLiteral("id")).toString() == m_defaultSearchEngineId);
        engines.append(engine);
    }
    return engines;
}

QVariantList BrowserController::searchEnginePresets() const { return predefinedSearchEngines(); }

bool BrowserController::addSearchEnginePreset(const QString &id)
{
    if (!searchEngine(id).isEmpty()) {
        return false;
    }
    for (const auto &preset : predefinedSearchEngines()) {
        if (preset.toMap().value(QStringLiteral("id")).toString() != id) {
            continue;
        }
        auto engines = m_searchEngines;
        engines.append(preset);
        return saveSearchEngines(engines, m_defaultSearchEngineId);
    }
    return false;
}

bool BrowserController::addSearchEngine(
    const QString &name, const QString &queryUrl, const QString &keyword, const QString &suggestUrl)
{
    const auto normalizedName = name.trimmed();
    auto id = normalizedName.toLower();
    id.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    id.remove(QRegularExpression(QStringLiteral("^-|-$")));
    if (id.isEmpty()) {
        id = QStringLiteral("search");
    }
    const auto baseId = id;
    int suffix = 2;
    QSet<QString> ids;
    for (const auto &value : m_searchEngines) {
        ids.insert(value.toMap().value(QStringLiteral("id")).toString());
    }
    while (ids.contains(id)) {
        id = QStringLiteral("%1-%2").arg(baseId).arg(suffix++);
    }
    auto engines = m_searchEngines;
    engines.append(QVariantMap {{QStringLiteral("id"), id},
        {QStringLiteral("name"), normalizedName}, {QStringLiteral("queryUrl"), queryUrl.trimmed()},
        {QStringLiteral("keyword"), keyword.trimmed()},
        {QStringLiteral("suggestUrl"), suggestUrl.trimmed()}});
    return saveSearchEngines(engines, id);
}

QString BrowserController::searchAddress(const QString &engineId, const QString &terms) const
{
    const auto engine = searchEngine(engineId);
    if (engine.isEmpty()) {
        return {};
    }
    return filledTemplate(engine.value(QStringLiteral("queryUrl")).toString(), terms)
        .toString(QUrl::FullyEncoded);
}

bool BrowserController::deleteSearchEngine(const QString &id)
{
    if (m_privateBrowsing || m_searchEngines.size() <= 1) {
        return false;
    }
    QVariantList engines;
    for (const auto &value : m_searchEngines) {
        if (value.toMap().value(QStringLiteral("id")).toString() != id) {
            engines.append(value);
        }
    }
    if (engines.size() == m_searchEngines.size()) {
        return false;
    }
    const auto defaultId = id == m_defaultSearchEngineId
        ? engines.first().toMap().value(QStringLiteral("id")).toString()
        : m_defaultSearchEngineId;
    return saveSearchEngines(engines, defaultId);
}

bool BrowserController::setDefaultSearchEngine(const QString &id)
{
    return saveSearchEngines(m_searchEngines, id);
}

bool BrowserController::saveSearchEngines(
    const QVariantList &engines, const QString &defaultEngineId)
{
    if (m_privateBrowsing || engines.isEmpty()) {
        return false;
    }
    QJsonArray jsonEngines;
    QVariantList normalized;
    QSet<QString> ids;
    QSet<QString> keywords;
    bool foundDefault = false;
    for (const auto &value : engines) {
        const auto engine = value.toMap();
        const auto id = engine.value(QStringLiteral("id")).toString().trimmed();
        const auto name = engine.value(QStringLiteral("name")).toString().trimmed();
        const auto queryUrl = engine.value(QStringLiteral("queryUrl")).toString().trimmed();
        const auto keyword = engine.value(QStringLiteral("keyword")).toString().trimmed().toLower();
        const auto suggestUrl = engine.value(QStringLiteral("suggestUrl")).toString().trimmed();
        if (id.isEmpty() || name.isEmpty() || !isSearchTemplate(queryUrl) || ids.contains(id)
            || (!keyword.isEmpty() && keywords.contains(keyword))
            || (!suggestUrl.isEmpty() && !isSearchTemplate(suggestUrl))) {
            return false;
        }
        ids.insert(id);
        if (!keyword.isEmpty()) {
            keywords.insert(keyword);
        }
        foundDefault = foundDefault || id == defaultEngineId;
        const QJsonObject normalizedEngine {{QStringLiteral("id"), id},
            {QStringLiteral("name"), name}, {QStringLiteral("queryUrl"), queryUrl},
            {QStringLiteral("keyword"), keyword}, {QStringLiteral("suggestUrl"), suggestUrl}};
        jsonEngines.append(normalizedEngine);
        normalized.append(normalizedEngine.toVariantMap());
    }
    if (!foundDefault || !QDir().mkpath(m_configRoot)) {
        return false;
    }
    QSaveFile file(QDir(m_configRoot).filePath(QStringLiteral("search-engines.json")));
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.write(QJsonDocument(
        QJsonObject {{QStringLiteral("version"), searchEnginesVersion},
            {QStringLiteral("default"), defaultEngineId}, {QStringLiteral("engines"), jsonEngines}})
            .toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        return false;
    }
    // What is kept is what was written: trimmed, and keywords lowercased.
    m_searchEngines = normalized;
    m_defaultSearchEngineId = defaultEngineId;
    return true;
}

namespace {

    // Thirteen to nineteen digits, spaced or hyphenated as they are printed on a
    // card, that pass the Luhn check. The page decides which fields are card
    // fields; this catches a card number typed into a field it did not mark, as
    // ADR 0053 asks.
    bool shapedLikeACardNumber(const QString &value)
    {
        QList<int> digits;
        for (const auto character : value) {
            if (character.isDigit()) {
                digits.append(character.digitValue());
            } else if (character != QLatin1Char(' ') && character != QLatin1Char('-')) {
                return false;
            }
        }
        if (digits.size() < 13 || digits.size() > 19) {
            return false;
        }
        int sum = 0;
        for (qsizetype index = 0; index < digits.size(); ++index) {
            int digit = digits.at(digits.size() - 1 - index);
            if (index % 2 == 1) {
                digit *= 2;
                if (digit > 9) {
                    digit -= 9;
                }
            }
            sum += digit;
        }
        return sum % 10 == 0;
    }

} // namespace

// A Space deleted while its page was submitting, or while its list asked, is
// not given a database back. A Private window's store keeps nothing, and is
// the one that says so.
void BrowserController::rememberFormFields(const QString &spaceId, const QVariantList &fields)
{
    if (m_spaces.rowOf(spaceId) < 0) {
        return;
    }
    for (const auto &field : fields) {
        const auto map = field.toMap();
        const auto name = map.value(QStringLiteral("name")).toString();
        const auto value = map.value(QStringLiteral("value")).toString();
        if (name.isEmpty() || value.trimmed().isEmpty() || shapedLikeACardNumber(value)) {
            continue;
        }
        m_store->recordFormEntry(spaceId, name, value);
    }
}

QStringList BrowserController::formHistory(const QString &spaceId, const QString &field) const
{
    if (field.isEmpty() || m_spaces.rowOf(spaceId) < 0) {
        return {};
    }
    return m_store->formEntries(spaceId, field);
}

bool BrowserController::forgetFormEntry(
    const QString &spaceId, const QString &field, const QString &value)
{
    return m_spaces.rowOf(spaceId) >= 0 && m_store->forgetFormEntry(spaceId, field, value);
}

QVariantList BrowserController::addresses() const { return m_store->addresses(); }

// Only the fields an address has, trimmed. An id is Omaweb's to give: one the
// store does not hold is not a way to add an address under a name of the
// caller's choosing.
QString BrowserController::saveAddress(const QVariantMap &address)
{
    static const QStringList fields {QStringLiteral("name"), QStringLiteral("street"),
        QStringLiteral("postalCode"), QStringLiteral("city"), QStringLiteral("country"),
        QStringLiteral("phone"), QStringLiteral("email")};
    QVariantMap kept;
    for (const auto &field : fields) {
        kept.insert(field, address.value(field).toString().trimmed());
    }
    if (kept.value(QStringLiteral("name")).toString().isEmpty()) {
        return {};
    }
    auto id = address.value(QStringLiteral("id")).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    } else {
        const auto saved = m_store->addresses();
        const bool known = std::any_of(saved.cbegin(), saved.cend(), [&id](const QVariant &value) {
            return value.toMap().value(QStringLiteral("id")).toString() == id;
        });
        if (!known) {
            return {};
        }
    }
    kept.insert(QStringLiteral("id"), id);
    return m_store->saveAddress(kept) ? id : QString();
}

bool BrowserController::removeAddress(const QString &id)
{
    return !id.isEmpty() && m_store->deleteAddress(id);
}

void BrowserController::setPaymentCards(PaymentCards *cards)
{
    if (m_paymentCards) {
        disconnect(m_paymentCards, nullptr, this, nullptr);
    }
    m_paymentCards = m_privateBrowsing ? nullptr : cards;
    if (m_paymentCards) {
        connect(
            m_paymentCards, &PaymentCards::changed, this, &BrowserController::paymentCardsChanged);
    }
    emit paymentCardsChanged();
}

QString BrowserController::paymentCardsState() const
{
    if (!m_paymentCards) {
        return QStringLiteral("unavailable");
    }
    switch (m_paymentCards->state()) {
    case PaymentCards::State::Unread:
        return QStringLiteral("unread");
    case PaymentCards::State::Reading:
        return QStringLiteral("reading");
    case PaymentCards::State::Ready:
        return QStringLiteral("ready");
    case PaymentCards::State::Unavailable:
        return QStringLiteral("unavailable");
    case PaymentCards::State::Unreachable:
        return QStringLiteral("unreachable");
    case PaymentCards::State::Locked:
        return QStringLiteral("locked");
    case PaymentCards::State::Failed:
        return QStringLiteral("failed");
    }
    return QStringLiteral("unavailable");
}

QVariantList BrowserController::paymentCards()
{
    if (!m_paymentCards) {
        return {};
    }
    m_paymentCards->read();
    return m_paymentCards->cards();
}

void BrowserController::readPaymentCardsAgain()
{
    if (m_paymentCards) {
        m_paymentCards->readAgain();
    }
}

QString BrowserController::savePaymentCard(const QVariantMap &card)
{
    return m_paymentCards ? m_paymentCards->save(card) : QString();
}

bool BrowserController::removePaymentCard(const QString &id)
{
    return m_paymentCards && m_paymentCards->remove(id);
}

QVariantMap BrowserController::paymentCardForFill(const QString &id) const
{
    return m_paymentCards ? m_paymentCards->fill(id) : QVariantMap();
}

bool BrowserController::paymentCardSaved(const QString &number) const
{
    return m_paymentCards && m_paymentCards->holds(number);
}

bool BrowserController::isPaymentCardNumber(const QString &number) const
{
    return !PaymentCards::cardNumber(number).isEmpty();
}

bool BrowserController::clearBrowsingData(
    const QStringList &dataTypes, qint64 since, bool everySpace, const QString &confirmation)
{
    static const QSet<QString> allowedTypes {QStringLiteral("cookies"), QStringLiteral("storage"),
        QStringLiteral("cache"), QStringLiteral("permissions"), QStringLiteral("history"),
        QStringLiteral("forms"), QStringLiteral("cards")};
    if (!m_capabilities.allows(Capability::ClearBrowsingData) || dataTypes.isEmpty() || since < 0
        || (everySpace && confirmation != QStringLiteral("CLEAR ALL"))) {
        return false;
    }
    for (const auto &dataType : dataTypes) {
        if (!allowedTypes.contains(dataType)) {
            return false;
        }
    }
    QStringList spaceIds {m_activeSpaceId};
    if (everySpace) {
        spaceIds.clear();
        for (const auto &space : m_store->loadSpaces()) {
            spaceIds.append(space.id);
        }
    }
    bool cleared = true;
    landPendingTabs();
    for (const auto &spaceId : spaceIds) {
        if (dataTypes.contains(QStringLiteral("history"))) {
            cleared = m_store->deleteHistorySince(spaceId, since) && cleared;
            cleared = forgetPutAwayTabsSince(spaceId, since) && cleared;
        }
        if (dataTypes.contains(QStringLiteral("forms"))) {
            cleared = m_store->clearFormHistorySince(spaceId, since) && cleared;
        }
        if (dataTypes.contains(QStringLiteral("permissions"))) {
            cleared = m_store->clearPermissionsSince(spaceId, since) && cleared;
            const auto prefix = spaceId + QChar(0x1f);
            m_sessionPermissionDecisions->removeIf(
                [&prefix](auto it) { return it.key().startsWith(prefix); });
        }
    }
    if (!cleared) {
        return false;
    }
    // Cards are the reader's rather than a Space's, and have no time to clear
    // since: asking for them deletes every one.
    if (dataTypes.contains(QStringLiteral("cards")) && m_paymentCards) {
        m_paymentCards->removeAll();
    }
    if (dataTypes.contains(QStringLiteral("history"))) {
        cancelHistorySuggestions();
        emit historyDeleted();
    }
    emit engineDataClearRequested(spaceIds, dataTypes, since);
    return true;
}

int BrowserController::permissionPolicy(const QString &permission) const
{
    const auto normalizedPermission = permission.trimmed().toLower();
    // The capabilities whose answer belongs to the origin rather than to the
    // moment: the reader can see afterwards that a site holds one, and take it
    // back where Site information lists it. Clipboard read is one, as Chrome
    // keeps its answer for the site (ADR 0069).
    static const QSet<QString> rememberable {
        QStringLiteral("camera"),
        QStringLiteral("microphone"),
        QStringLiteral("camera-and-microphone"),
        QStringLiteral("geolocation"),
        QStringLiteral("notifications"),
        QStringLiteral("automatic-downloads"),
        QStringLiteral("clipboard-read"),
    };
    // Answered for the request and never for the origin. Sharing a screen
    // hands over whatever happens to be there at that instant, which no
    // earlier answer could have covered, so no answer is written down.
    static const QSet<QString> eachTime {
        QStringLiteral("screen-sharing"),
        QStringLiteral("pointer-lock"),
        QStringLiteral("local-fonts"),
    };
    if (rememberable.contains(normalizedPermission)) {
        return Rememberable;
    }
    if (eachTime.contains(normalizedPermission)) {
        return AskedEachTime;
    }
    // Everything else, named or not: outside the daily-driver contract, or a
    // capability this build does not know. Neither is a question worth asking.
    return Refused;
}

int BrowserController::permissionDecision(
    const QUrl &url, const QString &permission, const QString &spaceId)
{
    const auto space = spaceId.isEmpty() ? m_activeSpaceId : spaceId;
    const auto origin = normalizedOrigin(url);
    const auto normalizedPermission = permission.trimmed().toLower();
    // A capability Omaweb has no policy for is refused before anything else is
    // considered, including whether the address named an origin at all.
    const auto policy = permissionPolicy(normalizedPermission);
    if (policy == Refused) {
        return Block;
    }
    if (origin.isEmpty() || policy == AskedEachTime) {
        return Ask;
    }
    const auto key = omaweb::sessionPermissionKey(space, origin, normalizedPermission);
    const auto sessionDecision = m_sessionPermissionDecisions->take(key);
    if (sessionDecision != Ask) {
        return sessionDecision;
    }
    return m_store->permissionDecision(space, origin, normalizedPermission);
}

bool BrowserController::setPermissionDecision(
    const QUrl &url, const QString &permission, int decision, const QString &spaceId)
{
    const auto space = spaceId.isEmpty() ? m_activeSpaceId : spaceId;
    const auto origin = normalizedOrigin(url);
    const auto normalizedPermission = permission.trimmed().toLower();
    if (origin.isEmpty() || normalizedPermission.isEmpty() || decision < AllowOnce
        || decision > Block) {
        return false;
    }
    const auto policy = permissionPolicy(normalizedPermission);
    if (policy == Refused) {
        return false;
    }
    // The answer reaches the page that asked; what it does not do is outlive
    // the request. Persisting one would be the reader agreeing to a use they
    // will not be shown again.
    if (policy == AskedEachTime) {
        return decision != AllowPersistently;
    }
    if (decision == AllowOnce) {
        m_sessionPermissionDecisions->insert(
            omaweb::sessionPermissionKey(space, origin, normalizedPermission), decision);
        return true;
    }
    return m_store->savePermissionDecision(space, origin, normalizedPermission, decision);
}

QVariantList BrowserController::sitePermissions(const QUrl &url) const
{
    const auto origin = normalizedOrigin(url);
    if (origin.isEmpty()) {
        return {};
    }
    QVariantList permissions = m_store->permissionsForOrigin(m_activeSpaceId, origin);
    QSet<QString> listed;
    for (const auto &entry : permissions) {
        listed.insert(entry.toMap().value(QStringLiteral("permission")).toString());
    }
    // The session's own answers count too, and are the only ones a Private
    // window has. Read without being spent: listing what a site holds is not
    // the site asking to use it.
    const auto prefix = m_activeSpaceId + QChar(0x1f) + origin + QChar(0x1f);
    for (auto it = m_sessionPermissionDecisions->cbegin();
        it != m_sessionPermissionDecisions->cend(); ++it) {
        if (!it.key().startsWith(prefix)) {
            continue;
        }
        const auto permission = it.key().mid(prefix.size());
        if (listed.contains(permission)) {
            continue;
        }
        permissions.append(QVariantMap {
            {QStringLiteral("permission"), permission},
            {QStringLiteral("decision"), it.value()},
        });
    }
    std::sort(permissions.begin(), permissions.end(), [](const auto &left, const auto &right) {
        return left.toMap().value(QStringLiteral("permission")).toString()
            < right.toMap().value(QStringLiteral("permission")).toString();
    });
    return permissions;
}

bool BrowserController::decideSitePermission(
    const QUrl &url, const QString &permission, int decision)
{
    const auto origin = normalizedOrigin(url);
    const auto normalizedPermission = permission.trimmed().toLower();
    if (origin.isEmpty() || permissionPolicy(normalizedPermission) != Rememberable
        || (decision != Ask && decision != AllowPersistently && decision != Block)) {
        return false;
    }
    // A standing answer replaces whatever the session held for one request.
    // Ask is stored like the others: the reader decided it, and the row stays.
    m_sessionPermissionDecisions->remove(sessionPermissionKey(origin, normalizedPermission));
    if (!m_store->savePermissionDecision(m_activeSpaceId, origin, normalizedPermission, decision)) {
        return false;
    }
    // The engine answers a persistent type from its own record before it asks
    // again, so that record goes and the next request reaches the core.
    emit engineOriginPermissionsResetRequested(m_activeSpaceId, url);
    return true;
}

bool BrowserController::resetSitePermissions(const QUrl &url)
{
    const auto origin = normalizedOrigin(url);
    if (origin.isEmpty()) {
        return false;
    }
    const auto prefix = m_activeSpaceId + QChar(0x1f) + origin + QChar(0x1f);
    m_sessionPermissionDecisions->removeIf(
        [&prefix](auto it) { return it.key().startsWith(prefix); });
    m_sessionSiteState->forgetThirdParty(m_activeSpaceId, origin);
    emit thirdPartyCookieAllowancesChanged();
    emit engineOriginPermissionsResetRequested(m_activeSpaceId, url);
    if (m_privateBrowsing) {
        return true;
    }
    return m_store->clearPermissionsForOrigin(m_activeSpaceId, origin);
}

bool BrowserController::localDevelopmentSite(const QUrl &url) const
{
    return localDevelopmentHost(url.host());
}

bool BrowserController::localDevelopmentHost(const QString &host)
{
    const auto name = host.trimmed().toLower();
    if (name.isEmpty()) {
        return false;
    }
    QHostAddress literal;
    // An address the reader typed as a literal is a machine they can point at:
    // their own, or one on the network in front of them.
    if (literal.setAddress(name)
        || (name.startsWith(u'[') && name.endsWith(u']')
            && literal.setAddress(name.mid(1, name.size() - 2)))) {
        return true;
    }
    return name == QStringLiteral("localhost") || name.endsWith(QStringLiteral(".localhost"))
        || name.endsWith(QStringLiteral(".test"));
}

bool BrowserController::mayOfferCertificateException(
    const QUrl &url, bool overridable, bool mainFrame, bool fatal) const
{
    // Fatal and non-overridable are the engine's own refusals, and Omaweb does
    // not reach past them. A subresource leaves the reader nothing to decide
    // about: the page in front of them is not the request that failed.
    if (!overridable || fatal || !mainFrame) {
        return false;
    }
    if (url.scheme().toLower() != QStringLiteral("https")) {
        return false;
    }
    return localDevelopmentSite(url);
}

bool BrowserController::thirdPartyCookiesAllowed(const QString &spaceId, const QUrl &origin) const
{
    // A Private window has no Space of its own, so its allowances key on the
    // empty name its shared session already uses for Site permissions.
    return m_sessionSiteState->thirdPartyCookiesAllowed(spaceId, normalizedOrigin(origin));
}

bool BrowserController::allowThirdPartyCookies(const QUrl &origin, const QString &purpose)
{
    if (!m_sessionSiteState->allowThirdPartyCookies(
            m_activeSpaceId, normalizedOrigin(origin), purpose.trimmed().toLower())) {
        return false;
    }
    emit thirdPartyCookieAllowancesChanged();
    return true;
}

bool BrowserController::revokeThirdPartyCookieAllowance(const QUrl &origin)
{
    if (!m_sessionSiteState->revokeThirdPartyCookies(m_activeSpaceId, normalizedOrigin(origin))) {
        return false;
    }
    emit thirdPartyCookieAllowancesChanged();
    return true;
}

QVariantList BrowserController::thirdPartyCookieAllowances() const
{
    return m_sessionSiteState->thirdPartyCookieAllowances(m_activeSpaceId);
}

bool BrowserController::recordCertificateException(const QUrl &url)
{
    const auto origin = normalizedOrigin(url);
    if (origin.isEmpty()) {
        return false;
    }
    m_sessionSiteState->allowCertificate(m_activeSpaceId, origin);
    emit certificateExceptionsChanged();
    return true;
}

bool BrowserController::certificateExceptionInEffect(const QUrl &url) const
{
    return m_sessionSiteState->certificateAllowed(m_activeSpaceId, normalizedOrigin(url));
}

QStringList BrowserController::certificateExceptionOrigins() const
{
    return m_sessionSiteState->allowedCertificateOrigins(m_activeSpaceId);
}

QStringList BrowserController::allowedThirdPartyCookieOrigins(const QString &spaceId) const
{
    return m_sessionSiteState->allowedThirdPartyCookieOrigins(spaceId);
}

double BrowserController::siteDataBytes(const QString &spaceId, const QStringList &entries) const
{
    const auto path = profilePathForSpace(spaceId);
    if (path.isEmpty() || entries.isEmpty()) {
        return -1;
    }
    // A Space whose engine has never run has no Engine profile yet, which is a
    // Space holding no site data rather than a Space nothing can be said about.
    if (!QFileInfo::exists(path)) {
        return 0;
    }
    const QDir profile(path);
    double bytes = 0;
    for (const auto &entry : entries) {
        const QFileInfo named(profile.filePath(entry));
        if (!named.exists()) {
            continue;
        }
        // Chromium keeps cookies in one file and storage in a tree, so an
        // engine may name either.
        if (named.isFile()) {
            bytes += double(named.size());
            continue;
        }
        QDirIterator files(named.absoluteFilePath(),
            QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (files.hasNext()) {
            files.next();
            bytes += double(files.fileInfo().size());
        }
    }
    return bytes;
}

bool BrowserController::externalProtocolAllowed(const QUrl &url, const QString &scheme) const
{
    const auto origin = normalizedOrigin(url);
    const auto normalizedScheme = scheme.trimmed().toLower();
    if (origin.isEmpty() || normalizedScheme.isEmpty()) {
        return false;
    }
    const auto permission = QStringLiteral("external-protocol/%1").arg(normalizedScheme);
    const auto sessionDecision
        = m_sessionPermissionDecisions->value(sessionPermissionKey(origin, permission), Ask);
    if (sessionDecision == AllowPersistently) {
        return true;
    }
    return m_store->permissionDecision(m_activeSpaceId, origin, permission) == AllowPersistently;
}

bool BrowserController::rememberPlainHttp(const QUrl &url)
{
    const auto origin = normalizedOrigin(url);
    if (m_privateBrowsing || origin.isEmpty() || url.scheme() != QStringLiteral("http")) {
        return false;
    }
    return m_store->savePermissionDecision(
        m_activeSpaceId, origin, QStringLiteral("plain-http"), AllowPersistently);
}

bool BrowserController::plainHttpRemembered(const QString &spaceId, const QString &origin) const
{
    if (m_privateBrowsing || !m_ready || spaceId.isEmpty() || origin.isEmpty()) {
        return false;
    }
    return m_store->permissionDecision(spaceId, origin, QStringLiteral("plain-http"))
        == AllowPersistently;
}

bool BrowserController::rememberExternalProtocolDecision(const QUrl &url, const QString &scheme)
{
    const auto origin = normalizedOrigin(url);
    const auto normalizedScheme = scheme.trimmed().toLower();
    if (origin.isEmpty() || normalizedScheme.isEmpty()) {
        return false;
    }
    const auto permission = QStringLiteral("external-protocol/%1").arg(normalizedScheme);
    return m_store->savePermissionDecision(m_activeSpaceId, origin, permission, AllowPersistently);
}

// A setting is read from settings.json in every window, as text for the
// chrome that asks this way. What else the store keeps is the machine's, and
// a Private window has no store to read or write, so it browses on the
// defaults and leaves nothing of itself behind.
QString BrowserController::preference(const QString &name, const QString &fallback) const
{
    if (SettingsFile::keys().contains(name)) {
        const auto value = m_settings.value(name);
        return value.isUndefined() ? fallback : SettingsFile::text(value);
    }
    if (!m_ready) {
        return fallback;
    }
    return m_store->preference(name, fallback);
}

// Empty text takes a setting back to its default. preferenceChanged comes
// from the file for a setting, so it says only what changed.
bool BrowserController::setPreference(const QString &name, const QString &value)
{
    if (SettingsFile::keys().contains(name)) {
        const auto typed = SettingsFile::fromText(name, value);
        return !typed.isUndefined() && m_settings.set(name, typed);
    }
    if (!m_ready) {
        return false;
    }
    if (!m_store->savePreference(name, value)) {
        return false;
    }
    emit preferenceChanged(name);
    return true;
}

namespace {

    // The publisher's own mark for the extension, so a list of them is read the
    // way the reader recognises them rather than as a row of identical glyphs.
    // The package's own icons first, which is the mark the publisher draws at
    // the sizes a list uses; the action's icon otherwise, which is drawn small
    // and flat for a browser's own chrome. Smallest that is still big enough
    // for a sharp 26 point mark on a doubled display, and the largest there is
    // when none of them is.
    QUrl extensionIconUrl(const QString &path)
    {
        QFile manifest(QDir(path).filePath(QStringLiteral("manifest.json")));
        if (!manifest.open(QIODevice::ReadOnly)) {
            return {};
        }
        const QJsonObject root = QJsonDocument::fromJson(manifest.readAll()).object();
        QJsonObject icons = root.value(QStringLiteral("icons")).toObject();
        if (icons.isEmpty()) {
            icons = root.value(QStringLiteral("action"))
                        .toObject()
                        .value(QStringLiteral("default_icon"))
                        .toObject();
        }
        QString chosen;
        int chosenSize = 0;
        for (auto it = icons.constBegin(); it != icons.constEnd(); ++it) {
            const int size = it.key().toInt();
            const bool better = chosen.isEmpty() || (chosenSize < 52 && size > chosenSize)
                || (size >= 52 && size < chosenSize);
            if (size > 0 && better) {
                chosen = it.value().toString();
                chosenSize = size;
            }
        }
        if (chosen.isEmpty()) {
            return {};
        }
        const QString file = QDir(path).filePath(chosen);
        return QFileInfo::exists(file) ? QUrl::fromLocalFile(file) : QUrl {};
    }

} // namespace

bool BrowserController::knownExtensionEnabled(const QString &key) const
{
    return m_settings.value(QString::fromLatin1(knownExtensionsKey))
        .toObject()
        .value(key)
        .toBool(false);
}

QVariantList BrowserController::knownExtensions() const
{
    QVariantList entries;
    for (const KnownExtension &extension : omaweb::knownExtensions()) {
        const QString path = m_storage ? m_storage->extensionPathFor(extension.key) : QString {};
        // A package is a directory with a manifest in it. Anything else is not
        // one, however much of it has been written so far.
        const bool installed = !path.isEmpty()
            && QFileInfo::exists(QDir(path).filePath(QStringLiteral("manifest.json")));
        entries.append(QVariantMap {
            {QStringLiteral("key"), extension.key},
            {QStringLiteral("name"), extension.name},
            {QStringLiteral("publisher"), extension.publisher},
            {QStringLiteral("licence"), extension.licence},
            {QStringLiteral("homepage"), extension.homepage},
            {QStringLiteral("storeId"), extension.storeId},
            {QStringLiteral("summary"), extension.summary},
            {QStringLiteral("path"), path},
            {QStringLiteral("installed"), installed},
            {QStringLiteral("iconUrl"), installed ? extensionIconUrl(path) : QUrl {}},
            {QStringLiteral("fetching"),
                m_extensionInstaller && m_extensionInstaller->fetching(extension.key)},
            {QStringLiteral("enabled"), knownExtensionEnabled(extension.key)},
        });
    }
    return entries;
}

namespace {

    // When this extension was last asked about, so the daily check is daily.
    QString extensionCheckName(const QString &key)
    {
        return QStringLiteral("known-extension-%1-checked").arg(key);
    }

} // namespace

ExtensionInstaller *BrowserController::extensionInstaller()
{
    if (!m_extensionInstaller) {
        m_extensionInstaller = std::make_unique<ExtensionInstaller>(m_extensionsAsk);
        connect(m_extensionInstaller.get(), &ExtensionInstaller::installed, this,
            [this](const QString &) { emit knownExtensionsChanged(); });
        connect(m_extensionInstaller.get(), &ExtensionInstaller::fetchingChanged, this,
            [this](const QString &, bool) { emit knownExtensionsChanged(); });
        connect(m_extensionInstaller.get(), &ExtensionInstaller::failed, this,
            [this](const QString &key, const QString &reason) {
                emit knownExtensionFailed(key, reason);
                emit knownExtensionsChanged();
            });
    }
    return m_extensionInstaller.get();
}

void BrowserController::downloadKnownExtension(const QString &key)
{
    const KnownExtension extension = omaweb::knownExtension(key);
    if (extension.key.isEmpty() || !m_storage) {
        return;
    }
    setPreference(extensionCheckName(key), QDate::currentDate().toString(Qt::ISODate));
    extensionInstaller()->fetch(extension, m_storage->extensionPathFor(key));
}

void BrowserController::refreshKnownExtensionsIfDue()
{
    if (!m_storage) {
        return;
    }
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    for (const KnownExtension &extension : omaweb::knownExtensions()) {
        if (!knownExtensionEnabled(extension.key)) {
            continue;
        }
        if (preference(extensionCheckName(extension.key)) == today) {
            continue;
        }
        setPreference(extensionCheckName(extension.key), today);
        extensionInstaller()->refresh(extension, m_storage->extensionPathFor(extension.key));
    }
}

bool BrowserController::setKnownExtensionEnabled(const QString &key, bool enabled)
{
    // A key Omaweb does not name is refused rather than stored: a preference
    // for an extension that does not exist would outlive the build that named
    // it and be handed to an engine as a package that is not there.
    if (omaweb::knownExtension(key).key.isEmpty()) {
        return false;
    }
    // Only an extension the reader turned on is written down: off is the
    // default for every one.
    return m_settings.setMember(
        QString::fromLatin1(knownExtensionsKey), key, enabled ? QJsonValue(true) : QJsonValue());
}

// Turning one on is asking for it, whether in Settings or in the file. A reader
// who enabled an extension and found nothing there would have to go looking
// for a second control that fetches it, and there is no reason for that
// control to exist.
void BrowserController::fetchMissingKnownExtensions()
{
    if (!m_storage) {
        return;
    }
    for (const KnownExtension &extension : omaweb::knownExtensions()) {
        if (knownExtensionEnabled(extension.key)
            && ExtensionPackage::versionInstalled(m_storage->extensionPathFor(extension.key))
                .isEmpty()
            && !(m_extensionInstaller && m_extensionInstaller->fetching(extension.key))) {
            downloadKnownExtension(extension.key);
        }
    }
}

void BrowserController::reloadSyncedState()
{
    if (m_privateBrowsing || !m_ready) {
        return;
    }
    const auto previousSpace = m_activeSpaceId;
    const auto previousTab = m_activeTabId;
    auto spaces = m_store->loadSpaces();
    if (spaces.isEmpty()) {
        return;
    }
    auto selected = std::ranges::find(spaces, previousSpace, &SpaceState::id);
    if (selected == spaces.end()) {
        selected = spaces.begin();
    }
    m_activeSpaceId = selected->id;
    m_activeSpaceName = selected->name;
    for (auto &space : spaces) {
        space.active = space.id == m_activeSpaceId;
    }
    m_spaces.reset(std::move(spaces));
    // Sync may have deleted an Agent Space, a granted one or a project's, and
    // the store took its label, its grant or its project too.
    loadAgentSpaces();
    settleSpaces();
    m_spaceGrants = m_store->spaceGrants();
    m_spaceProjects = m_store->spaceProjects();
    emit agentSpacesChanged();
    emit spaceGrantsChanged();
    emit spaceProjectsChanged();
    auto tabs = m_store->loadTabs(m_activeSpaceId);
    auto active = std::ranges::find(tabs, previousTab, &TabState::id);
    if (active == tabs.end() && !tabs.isEmpty()) {
        active = tabs.begin();
    }
    m_activeTabId = active == tabs.end() ? QString {} : active->id;
    for (auto &tab : tabs) {
        tab.active = tab.id == m_activeTabId;
    }
    showRestoredPages(tabs);
    repairSplits(tabs, m_activeTabId);
    // Another machine's changes are not the reader asking for anything, so
    // the Space on show keeps its pages (#763). Only a Space Sync took away
    // is put away.
    const auto sameSpace = m_activeSpaceId == previousSpace;
    if (sameSpace) {
        QStringList keptTabIds;
        for (const auto &tab : m_tabs.items()) {
            const auto incoming = std::ranges::find(tabs, tab.id, &TabState::id);
            if (incoming != tabs.end() && incoming->url == tab.url) {
                keptTabIds.append(tab.id);
            }
        }
        emit tabsReplacing(keptTabIds);
    }
    loadFolders(tabs, m_activeTabId);
    m_tabs.reset(std::move(tabs));
    emit foldersChanged();
    loadClosedTabs();
    loadPutAwayTabs();
    refreshRetainedTabs();
    refreshSplit();
    if (sameSpace) {
        emit tabsReplaced();
    } else {
        emit spaceSuspended(previousSpace, {});
        emit spaceRestored(m_activeSpaceId);
    }
    emit activeSpaceChanged();
    emit activeTabChanged();
    // Sync's restore wrote its settings into settings.json, and reading the
    // file now rather than when its watch fires says so before this returns.
    m_settings.reload();
}

void BrowserController::initialize()
{
    if (!m_store->open(&m_errorMessage)) {
        return;
    }
    // Before this window reads a setting, so the first start of this version
    // reads the reader's settings where they now are. The browser's own start
    // has migrated already, before anything else read the file; this is the
    // same move for a window built without it, and finds the file there.
    if (!m_privateBrowsing && !m_configRoot.isEmpty()) {
        migrateSettings(m_configRoot, *m_store);
        m_settings.reload();
    }
    // A Private window has no Spaces and nothing saved to restore them from,
    // so its one ordinary tab starts blank.
    if (m_privateBrowsing) {
        auto tab = makeBlankTab({});
        m_activeTabId = tab.id;
        m_tabs.reset({tab});
        noteTabJump();
        loadSearchEngines();
        m_ready = true;
        return;
    }
    m_startedWithEmptyState = m_store->loadSpaces().isEmpty();
    ensureDefaultSpace();
    // Temporary ones are loaded rather than deleted here: whether one is this
    // run's to delete is not known until the browser knows it is the only one
    // running.
    loadAgentSpaces();
    settleSpaces();
    m_spaceGrants = m_store->spaceGrants();
    m_spaceProjects = m_store->spaceProjects();
    ensureActiveTab();
    loadClosedTabs();
    loadPutAwayTabs();
    // A Pinned tab marked Keep active is running before its Space is ever
    // selected, so what the session restores is known from the first moment.
    // So is a Tab window, which comes back with its tab.
    refreshRetainedTabs();
    loadSearchEngines();
    m_ready = true;
    // Once ready, because the check reads the reader's limit and writes down
    // that the notice was given, and preferences answer only from then.
    putAwayUnusedTabs();
    m_putAwayCheck.start(putAwayCheckMilliseconds);
}

void BrowserController::ensureDefaultSpace()
{
    auto spaces = m_store->loadSpaces();
    if (spaces.isEmpty()) {
        SpaceState personal;
        personal.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        personal.name = QStringLiteral("Personal");
        personal.color = leastUsedSpaceColour({});
        personal.active = true;
        m_store->saveSpace(personal);
        spaces.append(personal);
    }

    auto active = spaces.cbegin();
    for (auto it = spaces.cbegin(); it != spaces.cend(); ++it) {
        if (it->active) {
            active = it;
            break;
        }
    }
    m_activeSpaceId = active->id;
    m_activeSpaceName = active->name;
    m_spaces.reset(std::move(spaces));
}

void BrowserController::ensureActiveTab()
{
    auto tabs = m_store->loadTabs(m_activeSpaceId);
    if (tabs.isEmpty()) {
        auto tab = makeBlankTab(m_activeSpaceId);
        tabs.append(tab);
        m_store->saveTab(tab, 0);
    }
    showRestoredPages(tabs);

    auto active = tabs.cbegin();
    for (auto it = tabs.cbegin(); it != tabs.cend(); ++it) {
        if (it->active) {
            active = it;
            break;
        }
    }
    // A store is only trusted to hand back what it was given, and a writer
    // that knows nothing of Tab windows can leave a Space on a popped-out tab.
    // The main window shows the nearest tab it can, or rests.
    if (!selectable(*active)) {
        const auto successor = successorRow(tabs, active - tabs.cbegin());
        if (successor < 0) {
            auto blank = makeBlankTab(m_activeSpaceId);
            m_store->saveTab(blank, static_cast<int>(tabs.size()));
            tabs.append(blank);
        }
        active = tabs.cbegin() + (successor < 0 ? tabs.size() - 1 : successor);
    }
    m_activeTabId = active->id;
    for (auto &tab : tabs) {
        tab.active = tab.id == m_activeTabId;
    }
    repairSplits(tabs, m_activeTabId);
    loadFolders(tabs, m_activeTabId);
    m_tabs.reset(std::move(tabs));
    emit foldersChanged();
    refreshSoundSuppression();
    persistTabs();
    refreshSplit();
    // A session restored at launch announces no active tab, so its tab is
    // recorded here as the first entry of the Space's list. A Space switch
    // announces its tab after this, which then changes nothing.
    noteTabJump();
}

bool BrowserController::persistTabs()
{
    m_persistTabsTimer.stop();
    return m_store->saveTabs(m_activeSpaceId, m_tabs.items(), m_activeTabId);
}

// The coalesced write itself, which the store may land later: nothing here
// waits for its answer.
void BrowserController::recordTabs()
{
    m_persistTabsTimer.stop();
    m_store->recordTabs(m_activeSpaceId, m_tabs.items(), m_activeTabId);
}

// A loading page reports a new address and then several titles in quick
// succession, and each report used to rewrite the whole Space's tab table.
// The session only has to survive a quit, so the writes are coalesced; the
// paths that must know the write succeeded still call persistTabs directly.
void BrowserController::schedulePersistTabs()
{
    if (m_privateBrowsing) {
        return;
    }
    m_persistTabsTimer.start();
}

// The tab becoming active is announced before the one it replaces: a half of a
// split losing focus to the other half is still on show, and the interface
// hears that it is the tab beside before it hears that it is no longer active,
// so its page is never hidden on the way.
void BrowserController::setActiveTab(const QString &tabId)
{
    if (auto *tab = m_tabs.find(tabId); tab && !tab->active) {
        tab->active = true;
        m_tabs.notifyChanged(tab->id, {TabListModel::ActiveRole});
    }
    for (const auto &item : m_tabs.items()) {
        if (auto *tab = m_tabs.find(item.id); tab && tab->active && tab->id != tabId) {
            tab->active = false;
            m_tabs.notifyChanged(tab->id, {TabListModel::ActiveRole});
        }
    }
    m_activeTabId = tabId;
    // Entering a split's half is what the split is later re-entered on.
    if (auto *tab = m_tabs.find(tabId); tab && !tab->splitPartnerId.isEmpty()) {
        tab->splitFocused = true;
        if (auto *partner = m_tabs.find(tab->splitPartnerId)) {
            partner->splitFocused = false;
        }
    }
    schedulePersistTabs();
    refreshSplit();
    emit activeTabChanged();
}

bool BrowserController::loadSearchEngines()
{
    const auto shipped = predefinedSearchEngines();
    const auto path = QDir(m_configRoot).filePath(QStringLiteral("search-engines.json"));
    if (m_configRoot.isEmpty()) {
        m_searchEngines = shipped;
        m_defaultSearchEngineId = defaultSearchEngineId;
        return true;
    }
    QFile file(path);
    if (!file.exists()) {
        if (m_privateBrowsing) {
            m_searchEngines = shipped;
            m_defaultSearchEngineId = defaultSearchEngineId;
            return true;
        }
        return saveSearchEngines(shipped, defaultSearchEngineId);
    }
    if (!file.open(QIODevice::ReadOnly)) {
        m_searchEngines = shipped;
        m_defaultSearchEngineId = defaultSearchEngineId;
        return false;
    }
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    const auto object = document.object();
    QVariantList engines;
    QSet<QString> ids;
    QSet<QString> keywords;
    bool valid = error.error == QJsonParseError::NoError;
    for (const auto value : object.value(QStringLiteral("engines")).toArray()) {
        const auto engine = value.toObject().toVariantMap();
        const auto id = engine.value(QStringLiteral("id")).toString().trimmed();
        const auto name = engine.value(QStringLiteral("name")).toString().trimmed();
        const auto queryUrl = engine.value(QStringLiteral("queryUrl")).toString().trimmed();
        auto keyword = engine.value(QStringLiteral("keyword")).toString().trimmed().toLower();
        auto suggestUrl = engine.value(QStringLiteral("suggestUrl")).toString().trimmed();
        valid = valid && !id.isEmpty() && !name.isEmpty() && isSearchTemplate(queryUrl)
            && !ids.contains(id);
        // A suggest URL that could not be asked is an engine without one,
        // rather than a list the reader loses.
        if (!suggestUrl.isEmpty() && !isSearchTemplate(suggestUrl)) {
            suggestUrl.clear();
        }
        ids.insert(id);
        // A file written before keywords were one namespace whatever their
        // case may hold `g` and `G`. The first keeps its keyword; the second
        // loses it, rather than the reader losing every engine.
        if (keywords.contains(keyword)) {
            keyword.clear();
        }
        if (!keyword.isEmpty()) {
            keywords.insert(keyword);
        }
        auto lowered = engine;
        lowered.insert(QStringLiteral("keyword"), keyword);
        lowered.insert(QStringLiteral("suggestUrl"), suggestUrl);
        engines.append(lowered);
    }
    const auto defaultId = object.value(QStringLiteral("default")).toString();
    if (!valid || engines.isEmpty() || !ids.contains(defaultId)) {
        m_searchEngines = shipped;
        m_defaultSearchEngineId = defaultSearchEngineId;
        return false;
    }
    const auto version = object.value(QStringLiteral("version")).toInt();
    if (version < searchEnginesWithPresetsVersion) {
        // The shipped engines the file does not have yet, once: a reader who
        // deletes one afterwards is not given it again. An engine of the
        // reader's own keeps a keyword a shipped one would have used.
        for (const auto &value : shipped) {
            auto engine = value.toMap();
            if (ids.contains(engine.value(QStringLiteral("id")).toString())) {
                continue;
            }
            const auto keyword = engine.value(QStringLiteral("keyword")).toString();
            if (keywords.contains(keyword)) {
                engine.insert(QStringLiteral("keyword"), QString {});
            } else {
                keywords.insert(keyword);
            }
            engines.append(engine);
        }
    }
    if (version < searchEnginesWithSuggestUrlsVersion) {
        // A shipped engine whose query URL is still the shipped one is given
        // the suggest URL it now ships with. One whose query URL the reader
        // changed is the reader's own, and is left as it is.
        for (auto &value : engines) {
            auto engine = value.toMap();
            if (!engine.value(QStringLiteral("suggestUrl")).toString().isEmpty()) {
                continue;
            }
            for (const auto &shippedValue : shipped) {
                const auto preset = shippedValue.toMap();
                if (preset.value(QStringLiteral("id")) == engine.value(QStringLiteral("id"))
                    && preset.value(QStringLiteral("queryUrl"))
                        == engine.value(QStringLiteral("queryUrl"))) {
                    engine.insert(
                        QStringLiteral("suggestUrl"), preset.value(QStringLiteral("suggestUrl")));
                    value = engine;
                }
            }
        }
    }
    m_searchEngines = engines;
    m_defaultSearchEngineId = defaultId;
    if (version != searchEnginesVersion) {
        return saveSearchEngines(engines, defaultId);
    }
    return true;
}

QUrl BrowserController::resolveConfiguredInput(const QString &input) const
{
    const auto value = input.trimmed();
    if (value.isEmpty()) {
        return {};
    }
    if (const auto address = resolveTypedAddress(value)) {
        return *address;
    }
    const auto intent = searchIntent(value);
    if (intent.isEmpty()) {
        return resolveInput(value);
    }
    const auto selected = searchEngine(intent.value(QStringLiteral("engineId")).toString());
    const auto terms = intent.value(QStringLiteral("terms")).toString();
    if (terms.isEmpty()) {
        // The keyword alone is the engine itself: its origin, not a search for
        // nothing.
        return QUrl(engineSite(selected));
    }
    return filledTemplate(selected.value(QStringLiteral("queryUrl")).toString(), terms);
}

QVariantMap BrowserController::searchIntent(const QString &text) const
{
    const auto value = text.trimmed();
    if (value.isEmpty() || resolveTypedAddress(value)) {
        return {};
    }
    auto terms = value;
    QVariantMap selected;
    const auto firstSpace = value.indexOf(' ');
    const auto keyword = (firstSpace > 0 ? value.left(firstSpace) : value).toLower();
    for (const auto &candidate : m_searchEngines) {
        if (candidate.toMap().value(QStringLiteral("keyword")).toString() == keyword) {
            selected = candidate.toMap();
            terms = firstSpace > 0 ? value.mid(firstSpace + 1).trimmed() : QString {};
            break;
        }
    }
    const auto matched = selected.isEmpty() ? QString {} : keyword;
    if (selected.isEmpty()) {
        selected = searchEngine(m_defaultSearchEngineId);
    }
    if (selected.isEmpty()) {
        return {};
    }
    return {{QStringLiteral("engineId"), selected.value(QStringLiteral("id"))},
        {QStringLiteral("engineName"), selected.value(QStringLiteral("name"))},
        {QStringLiteral("terms"), terms}, {QStringLiteral("keyword"), matched}};
}

QVariantList BrowserController::searchKeywordOffers(const QString &text) const
{
    const auto prefix = text.toLower();
    if (prefix.isEmpty() || prefix.contains(' ')) {
        return {};
    }
    QVariantList offers;
    for (const auto &candidate : m_searchEngines) {
        const auto engine = candidate.toMap();
        const auto keyword = engine.value(QStringLiteral("keyword")).toString();
        if (engine.value(QStringLiteral("id")).toString() == m_defaultSearchEngineId
            || !keyword.startsWith(prefix)) {
            continue;
        }
        offers.append(QVariantMap {{QStringLiteral("engineId"), engine.value(QStringLiteral("id"))},
            {QStringLiteral("engineName"), engine.value(QStringLiteral("name"))},
            {QStringLiteral("keyword"), keyword}, {QStringLiteral("siteUrl"), engineSite(engine)}});
    }
    return offers;
}

// The address `value` names, or nothing when it is a search.
std::optional<QUrl> BrowserController::resolveTypedAddress(const QString &value) const
{
    static const QRegularExpression explicitScheme(QStringLiteral("^[A-Za-z][A-Za-z0-9+.-]*:"));
    static const QRegularExpression hostWithPort(QStringLiteral("^[^/\\s:]+:[0-9]+(?:/|$)"));
    if (explicitScheme.match(value).hasMatch() && !hostWithPort.match(value).hasMatch()) {
        return QUrl(value);
    }

    const auto authority = value.split(QRegularExpression(QStringLiteral("[/?#]"))).first();
    auto host = authority;
    if (host.startsWith('[') && host.contains(']')) {
        host = host.mid(1, host.indexOf(']') - 1);
    } else if (host.count(':') == 1) {
        host = host.section(':', 0, 0);
    }
    QHostAddress literal;
    const auto explicitPort
        = authority.contains(QRegularExpression(QStringLiteral("(?:\\]|[^:]):[0-9]+$")));
    literal.setAddress(host);
    // The same hosts a Local-development site is recognised by, so an address
    // that resolves as local is the one a certificate exception may be offered
    // for.
    const auto localAddress = localDevelopmentHost(host);
    const auto publicAddress = !value.contains(QRegularExpression(QStringLiteral("\\s")))
        && host.contains('.') && !host.startsWith('.') && !host.endsWith('.');
    if (localAddress || publicAddress || explicitPort) {
        const auto insecureLocal = localAddress || (explicitPort && !publicAddress);
        auto address = value;
        if (literal.protocol() == QAbstractSocket::IPv6Protocol && !authority.startsWith('[')) {
            address = QStringLiteral("[%1]%2").arg(authority, value.mid(authority.size()));
        }
        return QUrl(
            (insecureLocal ? QStringLiteral("http://") : QStringLiteral("https://")) + address);
    }

    return std::nullopt;
}

QUrl BrowserController::resolveInput(const QString &input)
{
    QUrl search(QStringLiteral("https://duckduckgo.com/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), input.trimmed());
    search.setQuery(query);
    return search;
}

QString BrowserController::normalizedOrigin(const QUrl &url)
{
    const auto scheme = url.scheme().toLower();
    if ((scheme != QStringLiteral("http") && scheme != QStringLiteral("https"))
        || url.host().isEmpty()) {
        return {};
    }
    QUrl origin;
    origin.setScheme(scheme);
    origin.setHost(url.host().toLower());
    const auto port = url.port(-1);
    const auto defaultPort = scheme == QStringLiteral("https") ? 443 : 80;
    if (port != -1 && port != defaultPort) {
        origin.setPort(port);
    }
    return origin.toString(QUrl::FullyEncoded);
}

QString BrowserController::sessionPermissionKey(
    const QString &origin, const QString &permission) const
{
    return omaweb::sessionPermissionKey(m_activeSpaceId, origin, permission);
}

bool BrowserController::isBlank(const QUrl &url)
{
    return url.isEmpty() || url == QUrl(QStringLiteral("about:blank"));
}

// Pinned tabs are the Space's own furniture and say nothing about whether the
// reader has opened anything, so rest is decided on the ordinary tabs alone. A
// Folder's tabs are kept rather than open, and say no more than a pin does. A
// tab shown in its own window leaves nothing in the main window to show.
bool BrowserController::restingOnBlankTab() const
{
    const TabState *ordinary = nullptr;
    for (const auto &tab : m_tabs.items()) {
        if (tab.pinned || tab.poppedOut || !tab.folderId.isEmpty()) {
            continue;
        }
        if (ordinary) {
            return false;
        }
        ordinary = &tab;
    }
    return ordinary && isBlank(ordinary->url);
}

void BrowserController::refreshAtRest()
{
    const auto resting = restingOnBlankTab();
    if (resting == m_atRest) {
        return;
    }
    m_atRest = resting;
    m_sidebarRows.setAtRest(resting);
    emit atRestChanged();
}

TabState BrowserController::makeBlankTab(const QString &spaceId)
{
    TabState tab;
    tab.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    tab.spaceId = spaceId;
    tab.url = QUrl(QStringLiteral("about:blank"));
    tab.title = QStringLiteral("New tab");
    tab.active = true;
    return tab;
}

void registerBrowserController()
{
    qmlRegisterUncreatableType<BrowserController>("Omaweb", 1, 0, "BrowserController",
        QStringLiteral("A window's controller is handed to QML, not built there."));
}

} // namespace omaweb
