#include "AgentClient.h"
#include "AgentCommand.h"
#include "AgentMcp.h"
#include "AgentProtocol.h"
#include "DevelopmentLaunch.h"
#include "DiagnosticOverrides.h"
#include "HardwareVideoDecode.h"
#include "LaunchRequest.h"
#include "PageDarkening.h"
#include "ProblemReport.h"
#include "QtAgentInput.h"
#include "QtAgentNetwork.h"
#include "QtCertificates.h"
#include "QtContentBlocker.h"
#include "QtCookiePolicy.h"
#include "QtDiagnosticOverrides.h"
#include "QtDrawnFavicons.h"
#include "QtEnginePaths.h"
#include "QtExtensionWindows.h"
#include "QtHeldDownloads.h"
#include "QtHistorySwipe.h"
#include "QtPageFonts.h"
#include "QtPageGlide.h"
#include "QtPageScripts.h"
#include "QtSecureDns.h"
#include "QtWebRtcPolicy.h"
#include "RuntimeSecurity.h"
#include "Shell.h"
#include "StartupPhases.h"
#include "TouchpadHold.h"
#include "WindowChrome.h"
#ifdef OMAWEB_KEY_EVENT_LOG
#include "KeyEventLog.h"
#endif

#include <QCoreApplication>
#include <QGuiApplication>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWebEngineProfile>
#include <QQuickWindow>
#include <QWebEngineExtensionManager>
#include <QtWebEngineCore/qtwebenginecoreglobal.h>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>

#include <cstdio>

int main(int argc, char *argv[])
{
    omaweb::markStartupPhase("main");
    QStringList arguments;
    for (int index = 0; index < argc; ++index) {
        arguments.append(QString::fromLocal8Bit(argv[index]));
    }
    // First, and before anything that can refuse to start or hand over to a
    // browser already running. A build has to be able to say what it is
    // exactly when it will not run, because that refusal is what a bug report
    // is about, and asking a running browser would answer for that one instead.
    if (omaweb::readVersionRequest(arguments)) {
        const auto report = omaweb::versionReport(QStringLiteral(OMAWEB_VERSION),
            QString::fromLatin1(qWebEngineVersion()),
            QString::fromLatin1(qWebEngineChromiumVersion()));
        std::fprintf(stdout, "%s\n", qPrintable(report));
        return 0;
    }
    // Help is answered before anything is built or opened: it must never
    // start a browser on the reader's profile.
    if (omaweb::isAgentHelpCommand(arguments)) {
        return omaweb::printAgentHelp(arguments);
    }
    // An Agent verb is a client of the browser already running, so it starts
    // nothing of its own: no engine, no desktop claim, no session. The MCP
    // server is one too, and starts a browser as a separate process.
    if (omaweb::isAgentMcpCommand(arguments)) {
        QCoreApplication client(argc, argv);
        QCoreApplication::setApplicationVersion(QStringLiteral(OMAWEB_VERSION));
        return omaweb::runAgentMcp(arguments, omaweb::agentSocketPath(),
            [] { return omaweb::startAgentBrowser(QCoreApplication::applicationFilePath()); });
    }
    if (omaweb::isAgentCommand(arguments)) {
        QCoreApplication client(argc, argv);
        QCoreApplication::setApplicationVersion(QStringLiteral(OMAWEB_VERSION));
        return omaweb::runAgentCommand(arguments, omaweb::agentSocketPath());
    }
    if (const auto option = omaweb::misplacedAgentOption(arguments); !option.isEmpty()) {
        std::fprintf(stderr, "%s\n", qPrintable(omaweb::misplacedAgentOptionMessage(option)));
        return 2;
    }
    if (qEnvironmentVariableIsSet("QTWEBENGINE_DISABLE_SANDBOX")) {
        qCritical("Omaweb refuses to start with QTWEBENGINE_DISABLE_SANDBOX set. There is no "
                  "Omaweb that runs page code outside a sandbox.");
        return 2;
    }

    const auto environmentCommandLine = qEnvironmentVariable("QTWEBENGINE_CHROMIUM_FLAGS");
    const auto environmentFlags = QProcess::splitCommand(environmentCommandLine);
#if defined(Q_OS_LINUX)
    // VA-API is the Linux interface. macOS decodes on the GPU without being
    // asked, and no other platform is distributed for.
    auto addedFlags = omaweb::hardwareVideoDecodeFlags(environmentFlags);
#else
    QStringList addedFlags;
#endif
    // A darkened page is drawn by colour role, toward the theme's colours.
    addedFlags += omaweb::pageDarkeningEngineFlags(environmentFlags);
    // What Omaweb adds goes after what the reader set, because Chromium reads
    // the last occurrence of a switch: an added feature list carries the
    // reader's own features forward, so nothing they asked for is dropped by
    // Omaweb asking for one more. Their value is carried over as they wrote it
    // rather than as it split, so a flag that quotes a space survives being
    // added to.
    const auto engineCommandLine
        = (environmentCommandLine + u' ' + addedFlags.join(u' ')).trimmed();
    // Audited as the engine will read it, so the rule about what a launch may
    // carry has one statement rather than one per route in.
    const auto launch
        = omaweb::readDevelopmentLaunch(arguments, QProcess::splitCommand(engineCommandLine));
    if (!launch.refusal.isEmpty()) {
        qCritical("Omaweb refuses to start: %s", qPrintable(launch.refusal));
        return 2;
    }
    // What this run changes about what sites see, for this run alone: held
    // here and in the engine's profiles, never in a store, the settings or
    // Sync (ADR 0068).
    const auto diagnosticOverrides = omaweb::readDiagnosticOverrides(arguments);
    if (!diagnosticOverrides.refusal.isEmpty()) {
        qCritical("Omaweb refuses to start: %s", qPrintable(diagnosticOverrides.refusal));
        return 2;
    }

    omaweb::RuntimeSecurity runtimeSecurity(omaweb::SandboxHost::fromEnvironment(),
        {QString::fromLatin1(qWebEngineVersion()), QString::fromLatin1(qWebEngineChromiumVersion()),
            QString::fromLatin1(qWebEngineChromiumSecurityPatchVersion())});
    if (!runtimeSecurity.rendererIsolated()) {
        qCritical("Omaweb refuses to start: %s",
            qPrintable(omaweb::sandboxDiagnostic(omaweb::SandboxHost::fromEnvironment(), false)));
        return 2;
    }
    if (!runtimeSecurity.meetsSecurityBaseline()) {
        qWarning("%s", qPrintable(runtimeSecurity.securityBaseline()));
    }
    if (launch.remoteDebugging) {
        qputenv("QTWEBENGINE_REMOTE_DEBUGGING", launch.listenAddress.toLocal8Bit());
        qWarning("Omaweb is listening for remote debugging on %s. Anything running as this "
                 "user can read and drive every page in this session, and Private windows "
                 "are unavailable for it.",
            qPrintable(launch.listenAddress));
    } else {
        qunsetenv("QTWEBENGINE_REMOTE_DEBUGGING");
    }

    if (!addedFlags.isEmpty()) {
        qputenv("QTWEBENGINE_CHROMIUM_FLAGS", engineCommandLine.toLocal8Bit());
    }

    // Where a private engine keeps its QtWebEngine QML module, for the shell's
    // QML engine once there is one. Empty for an engine that is part of Qt.
    const QString engineQmlDirectory = omaweb::announceQtEnginePaths();

    // Chromium learns its schemes before it starts, and content blocking
    // serves its substitute resources under one of Omaweb's own.
    omaweb::QtContentBlocker::registerSubstituteScheme();
    QtWebEngineQuick::initialize();
    QGuiApplication application(argc, argv);
    omaweb::markStartupPhase("qt-started");
#ifdef OMAWEB_KEY_EVENT_LOG
    omaweb::installKeyEventLog(&application);
#endif

    omaweb::ShellConfiguration configuration;
    configuration.variant = omaweb::EngineVariant::Qt;
    configuration.engineId = QStringLiteral("qt");
    configuration.version = QStringLiteral(OMAWEB_VERSION);
    configuration.versionDerived = OMAWEB_VERSION_DERIVED;
    configuration.desktopFileName = QStringLiteral("omaweb");
    configuration.translationsDirectory = QStringLiteral(OMAWEB_TRANSLATIONS_DIRECTORY);
    configuration.themePath = QStringLiteral(OMAWEB_THEME_PATH);
    configuration.defaultKeybindingsPath = QStringLiteral(OMAWEB_DEFAULT_KEYBINDINGS_PATH);
    configuration.keyboardNavigationScriptPath
        = QStringLiteral(OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH);
    configuration.omarchyTemplatePath = QStringLiteral(OMAWEB_OMARCHY_TEMPLATE_PATH);
    configuration.omarchyIconTemplatePath = QStringLiteral(OMAWEB_OMARCHY_ICON_TEMPLATE_PATH);
    configuration.syncModulePath = QStringLiteral(OMAWEB_SYNC_MODULE_PATH);
    configuration.syncInstalledModulePath = QStringLiteral(OMAWEB_SYNC_INSTALLED_MODULE_PATH);
#ifdef OMAWEB_AGENT_SKILL_FROM_BROWSER
    configuration.agentSkillFromBrowser = QStringLiteral(OMAWEB_AGENT_SKILL_FROM_BROWSER);
#endif
    configuration.uiDirectory = QStringLiteral(OMAWEB_UI_DIRECTORY);
    configuration.omarchyImportPath = QStringLiteral(OMAWEB_OMARCHY_IMPORT_PATH);
    configuration.mainQmlUrl = QStringLiteral(OMAWEB_MAIN_QML_URL);
    configuration.engineViewUrl = QStringLiteral(OMAWEB_ENGINE_VIEW_URL);
    configuration.engineProfileUrl = QStringLiteral(OMAWEB_ENGINE_PROFILE_URL);
    configuration.iconFontUrl = QStringLiteral(OMAWEB_ICON_FONT_URL);
    configuration.engineQmlDirectory = engineQmlDirectory;
    configuration.engineVersions = {
        QStringLiteral("Omaweb %1").arg(QStringLiteral(OMAWEB_VERSION)),
        QStringLiteral("QtWebEngine %1").arg(QString::fromLatin1(qWebEngineVersion())),
        QStringLiteral("Chromium %1").arg(QString::fromLatin1(qWebEngineChromiumVersion())),
        QStringLiteral("Chromium security patch %1")
            .arg(QString::fromLatin1(qWebEngineChromiumSecurityPatchVersion())),
    };
    configuration.networkInspection = omaweb::QtAgentNetwork::sessionAvailable();
    configuration.privateWindowsAvailable = launch.privateWindowsAvailable;
    configuration.diagnosticOverrides = diagnosticOverrides;
    configuration.arguments = arguments;

    int exitCode = 0;
    const auto shell = omaweb::Shell::start(application, std::move(configuration), exitCode);
    if (!shell) {
        return exitCode;
    }
    // Before any Space's Engine profile is built, the one moment no engine in
    // this process has the files open. A browser that could not hand over to
    // the one that owns the name leaves them alone, since that one may be
    // running on the same profiles.
    if (shell->isPrimary() && !shell->validatingQml()) {
        omaweb::forgetDrawnFavicons(shell->spaceStorage());
    }

    omaweb::SecureDns &secureDns = shell->secureDns();
    omaweb::QtSecureDns engineSecureDns(&secureDns);
    omaweb::QtContentBlocker engineContentBlocker(
        &shell->contentBlocker(), &shell->globalPrivacyControl());
    engineContentBlocker.setHttpsOnly(&shell->httpsOnly());
    // The first Space's profile is what starts Chromium, and the first
    // extension it loads is the one a held page waits for.
    QObject::connect(
        &engineContentBlocker, &omaweb::QtContentBlocker::profileAttached, &engineContentBlocker,
        [](QObject *profile) {
            omaweb::markStartupPhase("engine-started");
            auto *quickProfile = qobject_cast<QQuickWebEngineProfile *>(profile);
            auto *extensions = quickProfile ? quickProfile->extensionManager() : nullptr;
            if (extensions != nullptr) {
                QObject::connect(
                    extensions, &QWebEngineExtensionManager::loadFinished, extensions,
                    [] { omaweb::markStartupPhase("extension-loaded"); }, Qt::SingleShotConnection);
            }
        },
        Qt::SingleShotConnection);
    // One filter for the process, attached to every Space's profile as it is
    // built. Third-party cookies are blocked by it; whether an origin has been
    // given an allowance is the core's answer, read per Space.
    omaweb::QtCookiePolicy engineCookiePolicy;
    omaweb::QtHeldDownloads engineHeldDownloads;
    omaweb::QtPageFonts pageFonts(&shell->fontSettings());
    QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached, &pageFonts,
        &omaweb::QtPageFonts::attachToProfile);
    omaweb::QtWebRtcPolicy engineWebRtcPolicy(&shell->webRtcPolicy());
    QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached,
        &engineWebRtcPolicy, &omaweb::QtWebRtcPolicy::attachToProfile);
    // Every profile presents the run's Diagnostic overrides, set after
    // Content blocking has set the reader's language.
    omaweb::QtDiagnosticOverrides engineDiagnosticOverrides(diagnosticOverrides);
    QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached,
        &engineDiagnosticOverrides, &omaweb::QtDiagnosticOverrides::attachToProfile);
    // Where an extension's window is, which it places windows of its own
    // from: the main window or the Tab window holding the page (#684).
    omaweb::QtExtensionWindows extensionWindows;
    QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached,
        &extensionWindows, &omaweb::QtExtensionWindows::attachToProfile);

    omaweb::registerRuntimeSecurity(&runtimeSecurity);
    omaweb::registerQtCertificates();
    omaweb::registerQtHistorySwipe();
    omaweb::registerQtAgentInput();
    omaweb::registerQtAgentNetwork();
    omaweb::registerQtPageScripts();
    // Fingers resting on the touchpad stop a page's glide, as in GTK 4 (#808).
    omaweb::QtPageGlide pageGlide;
    omaweb::QtHistorySwipeDispatcher historySwipeDispatcher;
    omaweb::TouchpadHold touchpadHold;
    QObject::connect(
        &touchpadHold, &omaweb::TouchpadHold::held, &pageGlide, &omaweb::QtPageGlide::stop);
    omaweb::registerQtPageGlide(&pageGlide);

    auto *context = shell->qml().rootContext();
    context->setContextProperty(QStringLiteral("engineContentBlocker"), &engineContentBlocker);
    context->setContextProperty(QStringLiteral("engineCookiePolicy"), &engineCookiePolicy);
    context->setContextProperty(QStringLiteral("engineHeldDownloads"), &engineHeldDownloads);
    context->setContextProperty(QStringLiteral("pageFonts"), &pageFonts);
    context->setContextProperty(QStringLiteral("engineSecureDns"), &engineSecureDns);
    context->setContextProperty(QStringLiteral("engineWebRtcPolicy"), &engineWebRtcPolicy);

    if (auto *mainWindow = shell->load()) {
        extensionWindows.setMainWindow(mainWindow);
    }
    return shell->exec();
}
