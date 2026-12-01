// The Ladybird variant's entry point: Ladybird's side is started through the
// bridge, and the shell every engine shares is built around it.
#include "AgentClient.h"
#include "EngineVariant.h"
#include "LadybirdBridge.h"
#include "LadybirdPage.h"
#include "RuntimeSecurity.h"
#include "Shell.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QStandardPaths>
#include <QUrl>

#include <vector>

int main(int argc, char **argv)
{
    // The variant names the Agent socket a verb talks to, so it is set before
    // a command line is read. `--version`, help and the Agent verbs are
    // answered here, before Ladybird's Hub or a window exists.
    omaweb::EngineVariant::setCurrent(omaweb::EngineVariant::Ladybird);
    if (const auto answered = omaweb::answerWithoutBrowser(argc, argv,
            QStringLiteral("Omaweb %1\nLadybird %2")
                .arg(QStringLiteral(OMAWEB_VERSION), QStringLiteral(OMAWEB_LADYBIRD_REVISION)),
            QStringLiteral(OMAWEB_VERSION))) {
        return *answered;
    }
    // The Hub's one profile is this variant's own. Left to itself Ladybird
    // uses stock Ladybird's, shares its bookmarks and history, and hands its
    // pages to a stock Ladybird that is running and exits.
    const auto profile = omaweb::EngineVariant::engineProfilePath(omaweb::EngineVariant::Ladybird,
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
                             .toLocal8Bit();
    std::vector<char *> arguments(argv, argv + argc);
    char profileOption[] = "--profile-path";
    arguments.insert(
        arguments.begin() + 1, {profileOption, const_cast<char *>(profile.constData())});
    arguments.push_back(nullptr);
    int count = argc + 2;
    auto *core = omaweb::bridge::start(count, arguments.data());
    auto *application = qobject_cast<QGuiApplication *>(core);
    if (!application) {
        return 1;
    }
    omaweb::registerLadybirdTypes();
    omaweb::setPageBackendFactory(omaweb::bridge::createPage);

    const auto ladybird
        = QStringLiteral("Ladybird %1").arg(QStringLiteral(OMAWEB_LADYBIRD_REVISION));
    omaweb::ShellConfiguration configuration;
    configuration.variant = omaweb::EngineVariant::Ladybird;
    configuration.engineId = QStringLiteral("ladybird");
    configuration.version = QStringLiteral(OMAWEB_VERSION);
    configuration.versionDerived = OMAWEB_VERSION_DERIVED;
    configuration.translationsDirectory = QStringLiteral(OMAWEB_TRANSLATIONS_DIRECTORY);
    configuration.translationsFromExecutable = QStringLiteral(OMAWEB_TRANSLATIONS_FROM_BROWSER);
    configuration.themePath = QStringLiteral(OMAWEB_THEME_PATH);
    configuration.defaultKeybindingsPath = QStringLiteral(OMAWEB_DEFAULT_KEYBINDINGS_PATH);
    configuration.keyboardNavigationScriptPath
        = QStringLiteral(OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH);
    configuration.omarchyTemplatePath = QStringLiteral(OMAWEB_OMARCHY_TEMPLATE_PATH);
    configuration.omarchyIconTemplatePath = QStringLiteral(OMAWEB_OMARCHY_ICON_TEMPLATE_PATH);
    configuration.uiDirectory = QStringLiteral(OMAWEB_UI_DIRECTORY);
    configuration.omarchyImportPath = QStringLiteral(OMAWEB_OMARCHY_IMPORT_PATH);
    configuration.mainQmlUrl = QStringLiteral(OMAWEB_MAIN_QML_URL);
    configuration.engineViewUrl = QStringLiteral(OMAWEB_ENGINE_VIEW_URL);
    configuration.engineProfileUrl = QStringLiteral(OMAWEB_ENGINE_PROFILE_URL);
    configuration.iconFontUrl = QStringLiteral(OMAWEB_ICON_FONT_URL);
    configuration.engineVersions = {
        QStringLiteral("Omaweb %1").arg(QStringLiteral(OMAWEB_VERSION)),
        ladybird,
    };
    // Ladybird's Hub owns one profile, so a Private window has none to use yet.
    configuration.privateWindowsAvailable = false;
    // Its launcher entry is not a handler for links; the Qt browser is.
    configuration.offersDefaultBrowser = false;
    // Marked for translation here and translated by the shell once the
    // catalogue is installed.
    configuration.buildStage = QString::fromUtf8(QT_TRANSLATE_NOOP("BuildStage",
        "Experimental. This build runs pages on Ladybird, which is still in development. "
        "Content blocking, find in page, zoom, printing and Private windows are not available "
        "yet, and all Spaces share one profile."));
    configuration.execute = [] { return omaweb::bridge::run(); };
    for (int i = 0; i < argc; ++i) {
        configuration.arguments << QString::fromLocal8Bit(argv[i]);
    }

    int exitCode = 0;
    const auto shell = omaweb::Shell::start(*application, std::move(configuration), exitCode);
    if (!shell) {
        omaweb::bridge::shutdown();
        return exitCode;
    }
    // What the shell's panels ask of the engine and Ladybird has none of yet.
    auto *context = shell->qml().rootContext();
    for (const auto *name : {"engineContentBlocker", "engineCookiePolicy", "engineHeldDownloads",
             "pageFonts", "engineSecureDns", "engineWebRtcPolicy"}) {
        context->setContextProperty(
            QString::fromLatin1(name), QVariant::fromValue<QObject *>(nullptr));
    }
    omaweb::RuntimeSecurity runtimeSecurity(
        omaweb::SandboxHost::fromEnvironment(), {ladybird, {}, {}});
    omaweb::registerRuntimeSecurity(&runtimeSecurity);
    shell->load();
    exitCode = shell->exec();
    return exitCode;
}
