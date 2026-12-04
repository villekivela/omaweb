#include "EngineVariant.h"
#include "FontSettings.h"
#include "Shell.h"

#include <QGuiApplication>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

#include <chrono>

namespace {

omaweb::ShellConfiguration testConfiguration()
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
    return configuration;
}

} // namespace

class ShellTest final : public QObject {
    Q_OBJECT

private slots:
    void destroysTheQmlEngineBeforeExecReturns();
    void exitsWithAnErrorWhenTheKitFailsToLoad();
    void exitsWithAnErrorWhenTheMainQmlFailsToLoad();
};

void ShellTest::destroysTheQmlEngineBeforeExecReturns()
{
    auto configuration = testConfiguration();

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

// A half-upgraded install, or a stale build, whose kit is not where the browser looks (#982).
void ShellTest::exitsWithAnErrorWhenTheKitFailsToLoad()
{
    auto configuration = testConfiguration();
    configuration.omarchyImportPath = QStringLiteral("/nonexistent/omarchy-kit");

    int exitCode = 0;
    const auto shell
        = omaweb::Shell::start(*qobject_cast<QGuiApplication *>(QCoreApplication::instance()),
            std::move(configuration), exitCode);
    QVERIFY(shell);
    QTest::ignoreMessage(
        QtWarningMsg, QRegularExpression(QStringLiteral("module \"qs\\.\\w+\" is not installed")));
    QVERIFY(!shell->load());

    // The desktop's text scaling arrives from the portal while the failed load's exit is still
    // queued, which is what reached the kit's missing singletons.
    shell->fontSettings().setDesktopTextScaling(2.0);
    // 99 is a failed load that never ended the browser.
    QTimer::singleShot(
        std::chrono::seconds(10), QCoreApplication::instance(), [] { QCoreApplication::exit(99); });
    QCOMPARE(shell->exec(), 1);
}

void ShellTest::exitsWithAnErrorWhenTheMainQmlFailsToLoad()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QFile main(directory.filePath(QStringLiteral("Main.qml")));
    QVERIFY(main.open(QIODevice::WriteOnly));
    main.write("import QtQuick\n\nItem {\n");
    main.close();
    auto configuration = testConfiguration();
    configuration.mainQmlUrl = QUrl::fromLocalFile(main.fileName()).toString();

    int exitCode = 0;
    const auto shell
        = omaweb::Shell::start(*qobject_cast<QGuiApplication *>(QCoreApplication::instance()),
            std::move(configuration), exitCode);
    QVERIFY(shell);
    QTest::ignoreMessage(QtWarningMsg,
        QRegularExpression(QRegularExpression::escape(main.fileName()) + QStringLiteral(":\\d+")));
    QVERIFY(!shell->load());

    QTimer::singleShot(
        std::chrono::seconds(10), QCoreApplication::instance(), [] { QCoreApplication::exit(99); });
    QCOMPARE(shell->exec(), 1);
}

QTEST_MAIN(ShellTest)
#include "tst_shell.moc"
