// The cases every engine adapter is held to in tst_qtenginecontract.cpp (the
// ones whose rows are one per adapter), run on the Ladybird adapter over the
// real Hub and WebContent. The bodies follow the Qt file's, so a case that
// fails here fails for the reason it would fail there; a gap the adapter
// reports as a capability fails at that capability's check.
#include "EngineCapabilities.h"
#include "EngineViewContract.h"
#include "LadybirdBridge.h"
#include "LadybirdPage.h"

#include <QFile>
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using omaweb::EngineCapabilities;

namespace {

class RecordingBlocker final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE void showPage(QObject *, const QString &spaceId, const QUrl &pageAddress, int)
    {
        m_announced.append({spaceId, pageAddress});
    }
    Q_INVOKABLE bool shouldBlockPopup(const QUrl &, const QUrl &, const QString &) const
    {
        return false;
    }
    Q_INVOKABLE QString cosmeticStyleSheet(const QUrl &) const { return {}; }
    Q_INVOKABLE QString scriptletSource(const QUrl &) const { return {}; }
    Q_INVOKABLE bool cosmeticSurveyWanted(const QUrl &, const QUrl &) const { return false; }
    Q_INVOKABLE QString genericCosmeticStyleSheet(
        const QUrl &, const QUrl &, const QStringList &, const QStringList &) const
    {
        return {};
    }
    Q_INVOKABLE QString proceduralActions(const QUrl &, const QUrl &) const
    {
        return QStringLiteral("[]");
    }
    Q_INVOKABLE QString proceduralFilterSource() const { return {}; }

    const QList<QPair<QString, QUrl>> &announced() const { return m_announced; }

signals:
    void rulesChanged();
    void configurationChanged();
    void elementsRefused(QObject *view, const QStringList &addresses);

private:
    QList<QPair<QString, QUrl>> m_announced;
};

class PageServer final : public QTcpServer {
public:
    explicit PageServer(QByteArray body)
        : m_body(std::move(body))
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: "
                    + QByteArray::number(m_body.size()) + "\r\nConnection: close\r\n\r\n" + m_body);
                socket->disconnectFromHost();
            });
        });
    }

private:
    QByteArray m_body;
};

QString keyboardNavigationPageScript()
{
    QFile file(QStringLiteral(OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH));
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

QVariantMap inspectorPalette()
{
    return {{QStringLiteral("windowOpaque"), QStringLiteral("#0b1a0b")},
        {QStringLiteral("text"), QStringLiteral("#e8ffe8")}};
}

} // namespace

class LadybirdConformanceTest final : public QObject {
    Q_OBJECT

private slots:
    void adaptersExposeSharedContract();
    void adaptersAnnounceThePageTheyShow();
    void adaptersRefuseEveryInsecureContentOverride();
    void adaptersExposeKeyboardNavigationCommands();
    void adaptersNameTheColoursTheirInspectorIsDrawnIn();
    void adaptersAnswerForEveryEverydayPageOperation();
    void adaptersReportTheConnectionFromTheirOwnFacts();
};

void LadybirdConformanceTest::adaptersExposeSharedContract()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    const auto missingContract = omaweb::validateEngineViewContract(*adapter);
    QVERIFY2(missingContract.isEmpty(), qPrintable(missingContract.join(QStringLiteral("; "))));
    QCOMPARE(adapter->property("capabilities").toInt(), int(omaweb::ladybirdCapabilities()));
}

void LadybirdConformanceTest::adaptersAnnounceThePageTheyShow()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    RecordingBlocker blocker;
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QUrl page(QStringLiteral("https://site.example/article"));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("spaceId"), QStringLiteral("space-1")},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&blocker)},
        {QStringLiteral("currentUrl"), page},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    QTRY_VERIFY_WITH_TIMEOUT(!blocker.announced().isEmpty(), 5000);
    const auto announced = blocker.announced().constLast();
    QCOMPARE(announced.first, QStringLiteral("space-1"));
    QCOMPARE(announced.second, page);
}

void LadybirdConformanceTest::adaptersRefuseEveryInsecureContentOverride()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QVERIFY(adapter->property("insecureContentBlocked").toBool());

    QFile source(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH));
    QVERIFY(source.open(QIODevice::ReadOnly));
    const auto text = QString::fromUtf8(source.readAll());
    QVERIFY(!text.contains(QStringLiteral("allowRunningInsecureContent: true")));
}

void LadybirdConformanceTest::adaptersExposeKeyboardNavigationCommands()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"),
            QVariantMap {
                {QStringLiteral("j"), QStringLiteral("scroll-down")},
                {QStringLiteral("f"), QStringLiteral("open-link")},
            }},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "configureKeyboardNavigation", Q_ARG(QVariant, configuration)));
    QCOMPARE(adapter->property("keyboardNavigationConfiguration").toMap(), configuration);
    QVERIFY(adapter->setProperty("keyboardNavigationScriptSource", keyboardNavigationPageScript()));
    QVERIFY(adapter->property("capabilities").toInt() & EngineCapabilities::KeyboardPageCommands);
}

void LadybirdConformanceTest::adaptersNameTheColoursTheirInspectorIsDrawnIn()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QVERIFY(adapter->property("capabilities").toInt() & EngineCapabilities::DeveloperTools);

    QVERIFY(adapter->setProperty("developerToolsColors", inspectorPalette()));
    QVERIFY(!adapter->property("developerToolsAttached").toBool());
    QVERIFY(adapter->property("developerToolsView").value<QObject *>() == nullptr);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    QVERIFY(adapter->property("developerToolsAttached").toBool());
    auto *first = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(first);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    QCOMPARE(adapter->property("developerToolsView").value<QObject *>(), first);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
    QVERIFY(!adapter->property("developerToolsAttached").toBool());
    QVERIFY(adapter->property("developerToolsView").value<QObject *>() == nullptr);
}

void LadybirdConformanceTest::adaptersAnswerForEveryEverydayPageOperation()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const auto capabilities = adapter->property("capabilities").toInt();
    QVERIFY(capabilities & EngineCapabilities::PageFind);
    QVERIFY(capabilities & EngineCapabilities::PageZoom);
    QVERIFY(capabilities & EngineCapabilities::Printing);
    QVERIFY(capabilities & EngineCapabilities::SiteFullscreen);
    QVERIFY(capabilities & EngineCapabilities::InlinePdfViewing);

    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.0);
    QCOMPARE(adapter->property("findQuery").toString(), QString {});
    QCOMPARE(adapter->property("findMatchCount").toInt(), 0);
    QVERIFY(!adapter->property("siteFullscreenActive").toBool());
}

void LadybirdConformanceTest::adaptersReportTheConnectionFromTheirOwnFacts()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    PageServer server(R"HTML(<!doctype html><title>reached</title>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("internal"));

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("connectionState").toString(), QStringLiteral("insecure"), 20000);

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("https://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QVERIFY(adapter->setProperty("lastLoadFailed", true));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("connectionState").toString(), QStringLiteral("internal"), 20000);

    QVERIFY(adapter->setProperty("lastLoadFailed", false));
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("secure"));

    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("about:blank"))));
    QTRY_COMPARE(adapter->property("connectionState").toString(), QStringLiteral("internal"));
}

int main(int argc, char **argv)
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QTemporaryDir profile;
    const auto directory = profile.path().toStdString();
    std::vector<char *> arguments {argv[0]};
    std::string profileOption = "--profile-path=" + directory;
    arguments.push_back(profileOption.data());
    int count = int(arguments.size());
    if (!omaweb::bridge::start(count, arguments.data())) {
        return 1;
    }
    omaweb::registerLadybirdTypes();
    omaweb::setPageBackendFactory(omaweb::bridge::createPage);
    LadybirdConformanceTest test;
    const auto status = QTest::qExec(&test, argc, argv);
    omaweb::bridge::shutdown();
    return status;
}

#include "tst_ladybirdconformance.moc"
