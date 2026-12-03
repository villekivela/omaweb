#include "Shell.h"

#include "AgentActivityLog.h"
#include "AgentControl.h"
#include "AgentProtocol.h"
#include "AppIcon.h"
#include "BrowserController.h"
#include "BrowserTheme.h"
#include "ContentBlocker.h"
#include "ControlSocket.h"
#include "CssHighlighter.h"
#include "DefaultBrowser.h"
#include "DesktopTextScaling.h"
#include "EngineBuild.h"
#include "EngineCapabilities.h"
#include "EngineSuggestions.h"
#include "ExternalProtocolHandler.h"
#include "FaviconTint.h"
#include "FileChooser.h"
#include "FontSettings.h"
#include "GestureSettings.h"
#include "GlobalPrivacyControl.h"
#include "HttpsOnly.h"
#include "InputMethod.h"
#include "InputOrigin.h"
#include "KeyboardNavigation.h"
#include "KitTheme.h"
#include "LaunchRequest.h"
#include "LocaleReport.h"
#include "MediaAnnouncer.h"
#include "OmarchyTheme.h"
#include "PageDarkening.h"
#include "PageImages.h"
#include "PagePrinter.h"
#include "PageScale.h"
#include "PageSnapshot.h"
#include "PaymentCards.h"
#include "PrimaryHold.h"
#include "ProblemRecording.h"
#include "ProblemReport.h"
#include "ProblemReporter.h"
#include "ProcessResources.h"
#include "Quickshell.h"
#include "ReleaseWatch.h"
#include "RunningBrowser.h"
#include "SavedDownload.h"
#include "Scenes.h"
#include "SecureDns.h"
#include "SettingsFile.h"
#include "SettingsMigration.h"
#include "SidebarOpacity.h"
#include "SiteStyles.h"
#include "SoundingTabs.h"
#include "SpaceStorage.h"
#include "SpaceSwipe.h"
#include "SqliteSessionStore.h"
#include "StartupPhases.h"
#include "StoredFaviconProvider.h"
#include "SyncLauncher.h"
#if defined(Q_OS_LINUX)
#include "ReturnPrefetch.h"
#endif
#include "SystemClipboard.h"
#include "SystemMotion.h"
#include "SystemNotifier.h"
#include "TelemetrySampler.h"
#include "ThemeController.h"
#include "Translations.h"
#include "WebRtcPolicy.h"
#include "WindowActivation.h"
#include "WindowAppId.h"
#include "WindowChrome.h"
#include "WindowExposure.h"
#include "WindowManager.h"
#include "WindowSwipe.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QStyleHints>
#include <QTimer>

#include <optional>

namespace omaweb {

namespace {

    QString dataRoot()
    {
        const auto override = qEnvironmentVariable("OMAWEB_DATA_ROOT");
        if (!override.isEmpty()) {
            return override;
        }
        return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    }

    // The window the shell built for a Private window's controller. Every window
    // the shell opens is a Main.qml, which names its controller.
    QWindow *windowShowing(const QObject *controller)
    {
        for (auto *window : QGuiApplication::topLevelWindows()) {
            if (window->property("windowBrowser").value<QObject *>() == controller) {
                return window;
            }
        }
        return nullptr;
    }

} // namespace

// Declared in the order they are built, so they are destroyed in the reverse.
class Shell::State {
public:
    ShellConfiguration configuration;
    QGuiApplication *application = nullptr;
    QString configRoot;
    QUrl launchUrl;
    bool launchPrivately = false;
    bool validatingQml = false;

    std::unique_ptr<RunningBrowser> runningBrowser;
    std::optional<SpaceStorage> spaceStorage;
    std::unique_ptr<EngineSuggestions> engineSuggestions;
    std::unique_ptr<PaymentCards> paymentCards;
    std::unique_ptr<BrowserController> browser;
    std::unique_ptr<DesktopTextScaling> desktopTextScaling;
    std::unique_ptr<PageScale> pageScale;
    std::unique_ptr<AgentControl> agentControl;
    std::unique_ptr<AgentActivityLog> agentActivity;
    std::unique_ptr<ControlSocket> controlSocket;
    std::unique_ptr<ContentBlocker> contentBlocker;
    std::unique_ptr<KeyboardNavigation> keyboardNavigation;
    std::unique_ptr<GlobalPrivacyControl> globalPrivacyControl;
    std::unique_ptr<PageDarkening> pageDarkening;
    std::unique_ptr<SiteStyles> siteStyles;
    std::unique_ptr<SecureDns> secureDns;
    std::unique_ptr<HttpsOnly> httpsOnly;
    std::unique_ptr<SettingsFile> settingsFile;
    std::unique_ptr<BrowserTheme> browserTheme;
    std::unique_ptr<ThemeController> theme;
    std::unique_ptr<FontSettings> fontSettings;
    std::unique_ptr<SidebarOpacity> sidebarOpacity;
    std::unique_ptr<GestureSettings> gestureSettings;
    std::unique_ptr<WebRtcPolicy> webRtcPolicy;
    std::unique_ptr<InputMethodReport> inputMethod;
    std::unique_ptr<LocaleReport> localeReport;
    std::unique_ptr<AppIconLauncher> appIcon;
#if defined(Q_OS_LINUX)
    std::unique_ptr<ReturnPrefetch> returnPrefetch;
#endif
    std::unique_ptr<WindowManager> windowManager;
    std::unique_ptr<SyncLauncher> syncLauncher;
    std::unique_ptr<ProblemRecording> problemRecording;
    std::unique_ptr<ProblemReporter> problemReporter;
    std::unique_ptr<ReleaseWatch> releaseWatch;
    std::unique_ptr<TelemetrySampler> telemetry;
    std::unique_ptr<QQmlApplicationEngine> qml;
    std::unique_ptr<KitTheme> kitTheme;
    QQuickWindow *mainWindow = nullptr;
    QPointer<QWindow> openedFromOutside;

    QString readerThemePath() const
    {
        return QDir(configRoot).filePath(QStringLiteral("theme.json"));
    }

    // Every place a palette may come from, in the order they outrank each
    // other. The files are not tested for here: the controller reads the first
    // one that is there and watches the rest, so a desktop theme rendered a
    // moment after startup takes over without a restart.
    QStringList themePaths() const
    {
        QString desktopTheme;
#if defined(Q_OS_LINUX)
        desktopTheme = OmarchyThemePaths::fromEnvironment(
            EngineVariant::desktopFileName(configuration.variant))
                           .renderedTheme();
#endif
        return paletteSources(qEnvironmentVariable("OMAWEB_THEME_FILE"), readerThemePath(),
            browserTheme->renderedPath(), desktopTheme, configuration.themePath);
    }

    QString keybindingsPath() const
    {
        const auto override = qEnvironmentVariable("OMAWEB_KEYBINDINGS_FILE");
        if (!override.isEmpty()) {
            return override;
        }
        const auto &defaults = configuration.defaultKeybindingsPath;
        QDir().mkpath(configRoot);
        const auto path = QDir(configRoot).filePath(QStringLiteral("keybindings.json"));
        if (!QFileInfo::exists(path)) {
            // Earlier versions kept the file under the data directory. Carry an
            // existing one over so a user's edited bindings survive the move.
            const auto legacy = QDir(QDir(dataRoot()).filePath(QStringLiteral("settings")))
                                    .filePath(QStringLiteral("keybindings.json"));
            if (QFileInfo::exists(legacy) && QFile::rename(legacy, path)) {
                KeyboardNavigation::restoreOwnerWrite(path);
                KeyboardNavigation::adoptDefaults(path, defaults);
                return path;
            }
            KeyboardNavigation::seedDefaults(path, defaults);
            return path;
        }
        KeyboardNavigation::restoreOwnerWrite(path);
        KeyboardNavigation::adoptDefaults(path, defaults);
        return path;
    }

    // The window a launch that asked for a Private window comes forward in.
    void showPrivately(const QUrl &url, const QString &activationToken)
    {
        QWindow *window = mainWindow;
        if (auto *controller = windowManager->showPrivateWindow(url)) {
            window = windowShowing(controller);
        } else {
            qWarning("This session has no Private windows, so a private launch opens nothing.");
        }
        if (window) {
            bringForward(window, activationToken);
        }
    }

    // A link from another app opens where its Link rule says, which may be a
    // Private window. The window that shows it is the one to come forward.
    QWindow *openFromOutside(const QUrl &url)
    {
        auto *shown = windowManager->openFromOutside(browser.get(), url);
        if (!shown) {
            qWarning("This session has no Private windows, so a link a Link rule sends to one "
                     "opens nothing.");
            return nullptr;
        }
        return shown == browser.get() ? static_cast<QWindow *>(mainWindow) : windowShowing(shown);
    }
};

Shell::Shell(std::unique_ptr<State> state)
    : m_state(std::move(state))
{
}

Shell::~Shell() = default;

std::unique_ptr<Shell> Shell::start(
    QGuiApplication &application, ShellConfiguration configuration, int &exitCode)
{
    auto state = std::make_unique<State>();
    auto &s = *state;
    s.application = &application;
    s.configuration = std::move(configuration);
    const auto &config = s.configuration;
    const auto &arguments = config.arguments;

    // Before anything claims a name or a path that the two browsers could share.
    EngineVariant::setCurrent(config.variant);
    omaweb::installWindowChrome(&application);
    const auto catalogueDirectories = omaweb::catalogueDirectories(
        config.translationsDirectory, config.translationsFromExecutable);
    const auto localeChoice = omaweb::localeChoice();
    omaweb::installCatalogue(&application, localeChoice.locale, catalogueDirectories);
    s.localeReport = std::make_unique<LocaleReport>(
        localeChoice, omaweb::shippedLanguages(catalogueDirectories));
    QCoreApplication::setOrganizationName(QStringLiteral("Omaweb"));
    QCoreApplication::setApplicationName(EngineVariant::applicationName(config.variant));
    QCoreApplication::setApplicationVersion(config.version);
    // The Wayland app id and the X11 window class, which is what a desktop's
    // window rules key on. Left unset, Qt derives one from the executable or
    // the application name, and which of those it picks is Qt's business
    // rather than a name a reader can write a rule against.
    QGuiApplication::setDesktopFileName(EngineVariant::desktopFileName(config.variant));
    s.configRoot = omaweb::configRootFromEnvironment(config.variant);
    const auto &configRoot = s.configRoot;

    s.launchUrl = omaweb::readLaunchUrl(arguments);
    s.launchPrivately = omaweb::readPrivateRequest(arguments);
    // Claimed before anything expensive is built, so a launch that only carries
    // a link for the browser already running costs a D-Bus call rather than a
    // second session store, a second filter set and a second engine.
    //
    // `--validate-qml` loads the shell and leaves; it is not a reader opening
    // the browser, and handing it to another process would check nothing.
    s.runningBrowser = std::make_unique<RunningBrowser>(RunningBrowser::Names {
        EngineVariant::busName(config.variant), EngineVariant::busObjectPath(config.variant)});
    auto &runningBrowser = *s.runningBrowser;
    s.validatingQml = arguments.contains(QStringLiteral("--validate-qml"));
    if (!runningBrowser.isPrimary() && !s.validatingQml) {
        // The overrides are set on a profile as it is built, and the running
        // browser built its own at its start, so it is not handed a run it
        // cannot give. Quitting it for the reader would close their windows
        // on a command line's say-so.
        if (!config.diagnosticOverrides.empty()) {
            qCritical("Omaweb refuses to start: a browser is already running. Quit it, then "
                      "start again with --diagnose.");
            exitCode = 2;
            return nullptr;
        }
        switch (runningBrowser.handOver(s.launchUrl, s.launchPrivately)) {
        case RunningBrowser::HandOver::Taken:
            exitCode = 0;
            return nullptr;
        case RunningBrowser::HandOver::Unanswered:
            // The running browser may still open the request, and a second
            // browser here would be a second process on its profiles.
            if (s.launchUrl.isValid()) {
                qCritical("Omaweb is running but did not take %s. Try again once it "
                          "responds.",
                    qPrintable(s.launchUrl.toDisplayString()));
            } else {
                qCritical("Omaweb is running but did not respond. Try again once it does.");
            }
            exitCode = 1;
            return nullptr;
        case RunningBrowser::HandOver::NoBrowser:
            // Nothing took it. Opening the page here is worse than one browser
            // and better than none, so this carries on as an ordinary launch.
            break;
        }
    }

    s.spaceStorage.emplace(dataRoot(), config.engineId);

    // Before anything reads settings.json: the first start of this version
    // moves the reader's settings into it from where an earlier one kept them,
    // through the store the browser is about to open.
    {
        SqliteSessionStore store(s.spaceStorage->dataRoot());
        if (store.open()) {
            omaweb::migrateSettings(configRoot, store);
        }
    }
    // Before the browser that asks through it, so it is still there while the
    // browser lets go of a request it has in flight.
    s.engineSuggestions = std::make_unique<EngineSuggestions>(configRoot);
    // The reader's payment cards, in the desktop's keyring. Only the main
    // browser is given them; a Private window never is.
    s.paymentCards = std::make_unique<PaymentCards>(omaweb::makeDesktopKeyring());
    s.browser = std::make_unique<BrowserController>(*s.spaceStorage, configRoot);
    auto &browser = *s.browser;
    omaweb::markStartupPhase("session-read");
    browser.setEngineSuggestions(s.engineSuggestions.get());
    browser.setPaymentCards(s.paymentCards.get());
    // The size every page is drawn at beneath its tab's zoom: the desktop's
    // text scaling, followed live, until the reader sets one (ADR 0067).
    s.desktopTextScaling = std::make_unique<DesktopTextScaling>();
    auto *desktopTextScaling = s.desktopTextScaling.get();
    s.pageScale = std::make_unique<PageScale>(configRoot);
    auto *pageScale = s.pageScale.get();
    pageScale->setDesktopFactor(desktopTextScaling->factor());
    QObject::connect(desktopTextScaling, &DesktopTextScaling::factorChanged, pageScale,
        [desktopTextScaling, pageScale] {
            pageScale->setDesktopFactor(desktopTextScaling->factor());
        });
    // The Agent socket is always open for browser commands, and Allow agents
    // decides what else it answers. It opens before the shell loads, so a
    // temporary Agent Space a crash left behind is gone before anything shows
    // it. A check of the QML is not a browser anything should reach.
    s.agentControl = std::make_unique<AgentControl>(&browser, configRoot);
    auto &agentControl = *s.agentControl;
    agentControl.setPageScale(pageScale);
    agentControl.setNetworkInspection(config.networkInspection);
    if (!s.validatingQml && !config.agentSkillFromBrowser.isEmpty()) {
        const auto skill = QDir::cleanPath(
            QDir(QCoreApplication::applicationDirPath()).filePath(config.agentSkillFromBrowser));
        if (QFileInfo(skill).isDir()) {
            agentControl.setAgentSetup(AgentSetup(QDir::homePath(), skill));
        }
    }
    agentControl.setShotDirectory(
        QFileInfo(omaweb::agentSocketPath()).dir().filePath(QStringLiteral("shots")));
    // Opened before the socket, so the week-old lines are gone before the
    // first verb adds one.
    s.agentActivity = std::make_unique<AgentActivityLog>(dataRoot());
    agentControl.setActivityLog(s.agentActivity.get());
    s.controlSocket = std::make_unique<ControlSocket>(&agentControl);
    const auto answeringAgents = !s.validatingQml
        && omaweb::openAgentSocket(*s.controlSocket, browser, omaweb::agentSocketPath());
    // A temporary Agent Space outlives neither its connection nor the browser.
    // Deleted while the shell is still here to let go of its pages. A browser
    // that is not answering on the socket is not the one those Spaces belong
    // to, and leaves them alone.
    if (answeringAgents) {
        QObject::connect(&application, &QCoreApplication::aboutToQuit, &browser,
            [&browser] { browser.deleteTemporarySpaces(); });
    }
    s.contentBlocker = std::make_unique<ContentBlocker>(dataRoot());
    auto &contentBlocker = *s.contentBlocker;
    omaweb::markStartupPhase("content-blocker-started");
    QObject::connect(
        &contentBlocker, &ContentBlocker::rulesChanged, &contentBlocker,
        [] { omaweb::markStartupPhase("rules-compiled"); }, Qt::SingleShotConnection);
    s.keyboardNavigation = std::make_unique<KeyboardNavigation>(
        s.keybindingsPath(), config.keyboardNavigationScriptPath);
    // One answer for the whole browser: every Space's profile and the Private
    // windows' shared one tell sites the same thing about the reader.
    s.globalPrivacyControl = std::make_unique<GlobalPrivacyControl>(configRoot);
    s.pageDarkening = std::make_unique<PageDarkening>(configRoot);
    s.siteStyles = std::make_unique<SiteStyles>(configRoot);
    // Before any page asks for a name: the engine resolves names once for the
    // whole process, and the first lookup has to go where the reader chose.
    s.secureDns = std::make_unique<SecureDns>(configRoot);
    // A page's own address goes over HTTPS unless the reader let its site
    // through, which the ordinary windows' store remembers per Space. A
    // Private window's Space is the empty name, which remembers nothing.
    // Declared before the interceptor that holds it, so it outlives it.
    s.httpsOnly = std::make_unique<HttpsOnly>(configRoot);
    s.httpsOnly->setRemembered([&browser](const QString &spaceId, const QString &origin) {
        return browser.plainHttpRemembered(spaceId, origin);
    });
#if defined(Q_OS_LINUX)
    // Omarchy is the desktop Omaweb is built for, so following its theme is
    // the default rather than a template the reader has to install by hand.
    omaweb::followOmarchyTheme(
        OmarchyThemePaths::fromEnvironment(EngineVariant::desktopFileName(config.variant)),
        config.omarchyTemplatePath);
#endif
    // The reader's settings file as Settings shows it: where it is and what
    // went wrong reading it. The browser theme is read from it before the
    // first palette is.
    s.settingsFile = std::make_unique<SettingsFile>(configRoot);
    auto *settingsFile = s.settingsFile.get();
    // The installed Omarchy theme the browser draws, the desktop's unless the
    // reader picked another (ADR 0066). A pick is rendered before the theme
    // controller first reads, so the first frame is drawn in it.
    s.browserTheme = std::make_unique<BrowserTheme>(
        BrowserThemePaths::fromEnvironment(
            dataRoot(), config.omarchyTemplatePath, EngineVariant::desktopFileName(config.variant)),
        omaweb::readOmarchyColours, s.readerThemePath(), qEnvironmentVariable("OMAWEB_THEME_FILE"));
    auto *browserTheme = s.browserTheme.get();
    const auto followBrowserTheme = [browserTheme, settingsFile] {
        browserTheme->setChoice(settingsFile->value(QStringLiteral("browser-theme")).toString());
    };
    QObject::connect(settingsFile, &SettingsFile::changed, browserTheme,
        [followBrowserTheme](const QStringList &keys) {
            if (keys.contains(QStringLiteral("browser-theme"))) {
                followBrowserTheme();
            }
        });
    followBrowserTheme();
    s.theme = std::make_unique<ThemeController>(s.themePaths());
    auto *theme = s.theme.get();
    // A page asks what colour scheme it is being read in, and Qt answers for
    // the whole application. Nothing was answering, so the engine fell back to
    // the desktop's idea, which on a plain Linux session is light however dark
    // the browser around the page is: an extension's popup drawn in Omaweb's
    // chrome came up white. The browser's own theme is the honest answer, so
    // the window colour decides it, and a theme that changes changes it.
    const auto followThemeColorScheme = [theme] {
        if (const auto scheme = omaweb::colorSchemeOf(theme->palette())) {
            QGuiApplication::styleHints()->setColorScheme(*scheme);
        }
    };
    QObject::connect(theme, &ThemeController::paletteChanged, theme, followThemeColorScheme);
    followThemeColorScheme();
    // The reader's type: an interface size over the theme's, and a page's
    // fonts over the engine's. One answer for every window, Private ones
    // included, which is why it lives beside the theme and not in a store.
    s.fontSettings = std::make_unique<FontSettings>(configRoot, QFontDatabase::families());
    auto *fontSettings = s.fontSettings.get();
    // The interface's type grows with the desktop's while no size is set.
    fontSettings->setDesktopTextScaling(desktopTextScaling->factor());
    QObject::connect(desktopTextScaling, &DesktopTextScaling::factorChanged, fontSettings,
        [desktopTextScaling, fontSettings] {
            fontSettings->setDesktopTextScaling(desktopTextScaling->factor());
        });
    // The reader's sidebar opacity, over the theme's and for every window.
    s.sidebarOpacity = std::make_unique<SidebarOpacity>(configRoot);
    s.gestureSettings = std::make_unique<GestureSettings>(configRoot);
    theme->followSidebarOpacity(s.sidebarOpacity.get());
    // What a page's call may learn about the reader's network, one answer for
    // every profile and set on each as it is built, the way the fonts are.
    s.webRtcPolicy = std::make_unique<WebRtcPolicy>(configRoot);
    if (!config.diagnosticOverrides.empty()) {
        qWarning("Omaweb is running with Diagnostic overrides for this run: %s",
            qPrintable(config.diagnosticOverrides.named.join(QStringLiteral(", "))));
    }
    // The plugin an input method needs is the desktop's to install, and a
    // desktop that names one it has not installed leaves Qt with no input
    // context and Omaweb with no text-input protocol bound. Nothing about that
    // is printed by Qt, so the browser says it once here and again in Settings,
    // because a browser that drops every composed character without a word is
    // worse than one that names what is missing.
    const auto inputMethodHost = InputMethodHost::fromEnvironment();
    s.inputMethod = std::make_unique<InputMethodReport>(inputMethodHost);
    if (!s.inputMethod->available()) {
        qWarning("%s", qPrintable(omaweb::inputMethodDiagnostic(inputMethodHost, false)));
    }
#if defined(Q_OS_LINUX)
    // The launcher's icon, applied on every start, which is when a choice
    // Sync brought from another machine first reaches this one, and again
    // whenever it changes.
    s.appIcon = std::make_unique<AppIconLauncher>(
        AppIconPaths::fromEnvironment(dataRoot(), EngineVariant::desktopFileName(config.variant)),
        config.omarchyIconTemplatePath);
    auto *appIcon = s.appIcon.get();
    const auto followAppIcon = [appIcon, settingsFile] {
        appIcon->setChoice(
            settingsFile->value(QStringLiteral("app-icon")).toString() == QLatin1String("theme")
                ? AppIcon::Theme
                : AppIcon::BlackAndWhite);
    };
    QObject::connect(
        settingsFile, &SettingsFile::changed, appIcon, [followAppIcon](const QStringList &keys) {
            if (keys.contains(QStringLiteral("app-icon"))) {
                followAppIcon();
            }
        });
    followAppIcon();
    // A return to the window after a long time away brings the browser's own
    // memory back from swap at once rather than a page at a time (#968).
    s.returnPrefetch = std::make_unique<ReturnPrefetch>(QProcessEnvironment::systemEnvironment(),
        QCoreApplication::applicationPid(), thisProcessPrefetchSources());
#endif
    s.windowManager = std::make_unique<WindowManager>(configRoot, config.privateWindowsAvailable);
    const auto syncModulePath = QFileInfo::exists(config.syncModulePath)
        ? config.syncModulePath
        : config.syncInstalledModulePath;
    s.syncLauncher = std::make_unique<SyncLauncher>(&browser, &contentBlocker,
        s.keyboardNavigation.get(), dataRoot(), configRoot, syncModulePath);
    auto *syncLauncher = s.syncLauncher.get();
    // The Problem recording lives in memory for this run alone, and the report
    // reads the browser's state rather than any page's (ADR 0068).
    s.problemRecording = std::make_unique<ProblemRecording>();
    s.problemReporter = std::make_unique<ProblemReporter>(&browser, configRoot);
    auto *problemReporter = s.problemReporter.get();
    problemReporter->setRecording(s.problemRecording.get());
    problemReporter->setPageScale(pageScale);
    problemReporter->setDiagnosticOverrides(config.diagnosticOverrides.named);
    problemReporter->setEngineVersions(config.engineVersions);
    problemReporter->setSync(syncLauncher->controller());
    QObject::connect(syncLauncher, &SyncLauncher::controllerChanged, problemReporter,
        [problemReporter, syncLauncher] { problemReporter->setSync(syncLauncher->controller()); });
    agentControl.setProblemReporter(problemReporter);
    // Omaweb is alpha and releases often, and a reader who installed one has no
    // other way to learn that another exists. The version it compares against
    // is the one the tag gave this build (ADR 0028).
    //
    // A build whose version did not come from a tag asks nothing. The fallback
    // reads as an ordinary version number, so it would compare as one and leave
    // its reader told to upgrade to a release they may already be running, with
    // no way to be right about it.
    s.releaseWatch = std::make_unique<ReleaseWatch>(config.version,
        config.versionDerived ? ReleaseWatch::Ask::GitHub : ReleaseWatch::Ask::Never);
    s.releaseWatch->follow(&browser);

    omaweb::registerBrowserController();
    omaweb::registerDownloads();
    omaweb::registerCssHighlighter();
    omaweb::registerFaviconTint();
    omaweb::registerFontSettings();
    omaweb::registerEngineCapabilities();
    omaweb::registerEngineBuild();
    omaweb::registerPageImages();
    omaweb::registerDefaultBrowser();
    omaweb::registerSystemClipboard();
    omaweb::registerInputOrigin();
    omaweb::registerPrimaryHold();
    omaweb::registerSpaceSwipe();
    omaweb::registerWindowSwipe();
    omaweb::registerScenes();
    omaweb::registerExternalProtocolHandler();
    omaweb::registerPagePrinter();
    omaweb::registerFileChooser();
    omaweb::registerSystemMotion();
    omaweb::registerSystemNotifier();
    omaweb::registerSoundingTabs();
    omaweb::registerMediaAnnouncer();
    omaweb::registerProcessResources();
    // The Telemetry Scene's readings, one sampler for every window. Pages
    // today are read from History once a day and counted as they load.
    s.telemetry = std::make_unique<TelemetrySampler>();
    auto *telemetry = s.telemetry.get();
    telemetry->setVisitTimes([&browser](qint64 since) { return browser.visitTimesSince(since); });
    QObject::connect(
        &browser, &BrowserController::visitRecorded, telemetry, &TelemetrySampler::countVisit);
    QObject::connect(
        &browser, &BrowserController::historyDeleted, telemetry, &TelemetrySampler::forgetVisits);
    QObject::connect(&contentBlocker, &ContentBlocker::requestsRefused, telemetry,
        &TelemetrySampler::countRefusals);
    omaweb::registerTelemetrySampler(telemetry);
    omaweb::registerSavedDownload();
    omaweb::registerInputMethodReport(s.inputMethod.get());
    omaweb::registerLocaleReport(s.localeReport.get());
    omaweb::registerWindowExposure();
    omaweb::registerPageSnapshot();
    omaweb::registerWindowAppId();

    s.qml = std::make_unique<QQmlApplicationEngine>();
    auto &engine = *s.qml;
    omaweb::quickshell::installShim(engine);
    omaweb::installStoredFavicons(engine);
    auto *context = engine.rootContext();
    context->setContextProperty(QStringLiteral("buildStage"),
        config.buildStage.isEmpty()
            ? QString()
            : QCoreApplication::translate("BuildStage", config.buildStage.toUtf8().constData()));
    context->setContextProperty(
        QStringLiteral("defaultBrowserOffered"), config.offersDefaultBrowser);
    context->setContextProperty(QStringLiteral("browser"), &browser);
    context->setContextProperty(QStringLiteral("agentControl"), &agentControl);
    context->setContextProperty(QStringLiteral("agentActivity"), s.agentActivity.get());
    context->setContextProperty(QStringLiteral("contentBlocker"), &contentBlocker);
    context->setContextProperty(QStringLiteral("keyboardNavigation"), s.keyboardNavigation.get());
    context->setContextProperty(QStringLiteral("theme"), theme);
    context->setContextProperty(QStringLiteral("browserTheme"), browserTheme);
    context->setContextProperty(QStringLiteral("fontSettings"), fontSettings);
    context->setContextProperty(QStringLiteral("sidebarOpacity"), s.sidebarOpacity.get());
    context->setContextProperty(QStringLiteral("gestureSettings"), s.gestureSettings.get());
    context->setContextProperty(QStringLiteral("pageScale"), pageScale);
    context->setContextProperty(QStringLiteral("settingsFile"), settingsFile);
    context->setContextProperty(QStringLiteral("windowManager"), s.windowManager.get());
    context->setContextProperty(QStringLiteral("syncLauncher"), syncLauncher);
    context->setContextProperty(QStringLiteral("problemRecording"), s.problemRecording.get());
    context->setContextProperty(QStringLiteral("problemReporter"), problemReporter);
    context->setContextProperty(
        QStringLiteral("diagnosticOverrides"), config.diagnosticOverrides.named);
    context->setContextProperty(QStringLiteral("releaseWatch"), s.releaseWatch.get());
    context->setContextProperty(
        QStringLiteral("globalPrivacyControl"), s.globalPrivacyControl.get());
    context->setContextProperty(QStringLiteral("httpsOnly"), s.httpsOnly.get());
    context->setContextProperty(QStringLiteral("pageDarkening"), s.pageDarkening.get());
    context->setContextProperty(QStringLiteral("siteStyles"), s.siteStyles.get());
    context->setContextProperty(QStringLiteral("engineSuggestions"), s.engineSuggestions.get());
    context->setContextProperty(QStringLiteral("webRtcPolicy"), s.webRtcPolicy.get());
    context->setContextProperty(QStringLiteral("secureDns"), s.secureDns.get());
    context->setContextProperty(QStringLiteral("engineViewSource"), QUrl(config.engineViewUrl));
    context->setContextProperty(
        QStringLiteral("engineProfileSource"), QUrl(config.engineProfileUrl));
    context->setContextProperty(QStringLiteral("iconFontSource"), QUrl(config.iconFontUrl));
    engine.addImportPath(config.uiDirectory);
    // The vendored Omarchy component kit: qs.Ui and qs.Commons.
    engine.addImportPath(config.omarchyImportPath);
    // Ahead of Qt's own directory, so `import QtWebEngine` is the module built
    // with the engine library this process loaded, not the distribution's.
    if (!config.engineQmlDirectory.isEmpty()) {
        engine.addImportPath(config.engineQmlDirectory);
    }
    // The kit's own colour and type come from an Omarchy theme on disk. Omaweb's
    // palette is the source of truth, so it is pushed into the kit's singletons
    // once the engine can resolve them.
    s.kitTheme = std::make_unique<KitTheme>(&engine, theme, fontSettings);
    auto *kitTheme = s.kitTheme.get();
    const auto followBrowserThemeInKit
        = [kitTheme, browserTheme] { kitTheme->setDrivesSurfaces(browserTheme->drawn()); };
    QObject::connect(browserTheme, &BrowserTheme::changed, kitTheme, followBrowserThemeInKit);
    followBrowserThemeInKit();

    return std::unique_ptr<Shell>(new Shell(std::move(state)));
}

bool Shell::isPrimary() const { return m_state->runningBrowser->isPrimary(); }
bool Shell::validatingQml() const { return m_state->validatingQml; }
const SpaceStorage &Shell::spaceStorage() const { return *m_state->spaceStorage; }
BrowserController &Shell::browser() { return *m_state->browser; }
ContentBlocker &Shell::contentBlocker() { return *m_state->contentBlocker; }
EngineSuggestions &Shell::engineSuggestions() { return *m_state->engineSuggestions; }
FontSettings &Shell::fontSettings() { return *m_state->fontSettings; }
GlobalPrivacyControl &Shell::globalPrivacyControl() { return *m_state->globalPrivacyControl; }
HttpsOnly &Shell::httpsOnly() { return *m_state->httpsOnly; }
SecureDns &Shell::secureDns() { return *m_state->secureDns; }
WebRtcPolicy &Shell::webRtcPolicy() { return *m_state->webRtcPolicy; }
QQmlApplicationEngine &Shell::qml() { return *m_state->qml; }

QQuickWindow *Shell::load()
{
    auto &s = *m_state;
    auto &engine = *s.qml;
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, s.application,
        [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    omaweb::markStartupPhase("qml-load-started");
    engine.load(QUrl(s.configuration.mainQmlUrl));
    omaweb::markStartupPhase("qml-loaded");
    s.mainWindow = engine.rootObjects().isEmpty()
        ? nullptr
        : qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    if (s.mainWindow) {
        QObject::connect(
            s.mainWindow, &QQuickWindow::frameSwapped, s.mainWindow,
            [] { omaweb::markStartupPhase("first-frame"); }, Qt::SingleShotConnection);
    }
    return s.mainWindow;
}

int Shell::exec()
{
    auto &s = *m_state;
    auto &engine = *s.qml;
    auto *state = &s;
    auto *mainWindow = s.mainWindow;
    auto &browser = *s.browser;
    auto &runningBrowser = *s.runningBrowser;

    // The desktop asked for an address, so it goes on screen once the shell
    // exists to put it on. Queued rather than called here: the shell restores
    // the session while it loads, and an address opened before that would be
    // buried under the tabs coming back.
    //
    // A launch that asked for a Private window gets the one shown most
    // recently, or a new one, and that window comes forward. A session with no
    // Private windows leaves the address unopened: in the main window it would
    // go into the history and the session the reader asked to keep it out of.
    const auto launchUrl = s.launchUrl;
    if (s.launchPrivately && !engine.rootObjects().isEmpty()) {
        QTimer::singleShot(
            0, &browser, [state, launchUrl] { state->showPrivately(launchUrl, QString()); });
    } else if (launchUrl.isValid() && !engine.rootObjects().isEmpty()) {
        QTimer::singleShot(0, &browser, [state, mainWindow, launchUrl] {
            if (auto *window = state->openFromOutside(launchUrl); window && window != mainWindow) {
                omaweb::bringForward(window, QString());
            }
        });
    }

    // Every later launch arrives here instead, as the address it was asked to
    // open rather than as a browser of its own. The activation that follows
    // the address brings forward the window it opened in.
    QObject::connect(&runningBrowser, &RunningBrowser::openRequested, &browser,
        [state](const QUrl &url) { state->openedFromOutside = state->openFromOutside(url); });
    QObject::connect(&runningBrowser, &RunningBrowser::privateWindowRequested, &browser,
        [state](const QUrl &url, const QString &activationToken) {
            state->showPrivately(url, activationToken);
        });
    // The reader opened a link from another app, or started Omaweb again, and
    // is looking for the browser rather than at the app still in front of it.
    if (mainWindow) {
        QObject::connect(&runningBrowser, &RunningBrowser::activationRequested, mainWindow,
            [state, mainWindow](const QString &activationToken) {
                QWindow *window = state->openedFromOutside ? state->openedFromOutside.data()
                                                           : static_cast<QWindow *>(mainWindow);
                state->openedFromOutside.clear();
                omaweb::bringForward(window, activationToken);
            });
    }

    if (s.validatingQml) {
        if (engine.rootObjects().isEmpty()) {
            return 1;
        }
        QTimer::singleShot(0, s.application, &QCoreApplication::quit);
    }

    const auto code = s.configuration.execute ? s.configuration.execute() : s.application->exec();
    // The engine's windows hold its profiles, and what the caller built after
    // `start()` (an engine's blocker, fonts, windows) goes first when the
    // caller returns. The QML engine goes before any of it, as it did when the
    // caller owned it.
    s.qml.reset();
    return code;
}

} // namespace omaweb
