#include "EngineVariant.h"
#include "Shell.h"

#include <QGuiApplication>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QTest>

class ShellTest final : public QObject {
    Q_OBJECT

private slots:
    void destroysTheQmlEngineBeforeExecReturns();
};

void ShellTest::destroysTheQmlEngineBeforeExecReturns()
{
    omaweb::ShellConfiguration configuration;
    configuration.variant = omaweb::EngineVariant::Qt;
    configuration.engineId = QStringLiteral("qt");
    configuration.version = QStringLiteral("0");
    configuration.translationsDirectory = QStringLiteral(OMAWEB_TRANSLATIONS_DIRECTORY);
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
    configuration.arguments = {QStringLiteral("omaweb")};

    // What a caller builds after `start()` and what the QML engine reads: the
    // marker stands for an engine's blocker, which outlives nothing it serves.
    QPointer<QObject> marker;
    configuration.execute = [&marker] { return marker.isNull() ? 1 : 0; };

    int exitCode = 0;
    const auto shell
        = omaweb::Shell::start(*qobject_cast<QGuiApplication *>(QCoreApplication::instance()),
            std::move(configuration), exitCode);
    QVERIFY(shell);
    marker = new QObject(&shell->qml());
    QCOMPARE(shell->exec(), 0);

    // The marker is a child of the QML engine, so it is gone when the engine
    // is, and exec has returned by now.
    QVERIFY(marker.isNull());
}

QTEST_MAIN(ShellTest)
#include "tst_shell.moc"
