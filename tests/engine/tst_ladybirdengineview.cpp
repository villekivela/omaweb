#include "EngineCapabilities.h"
#include "EngineViewContract.h"
#include "FakePageBackend.h"
#include "LadybirdPage.h"

#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QSignalSpy>
#include <QTest>

#include <memory>

using omaweb::test::FakePageBackend;

class LadybirdEngineViewTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void theViewKeepsTheSharedContractAndReportsLadybirdsCapabilities();
    void writingTheAddressLoadsItAndThePagesStateReachesTheView();
    void aPageWhoseProcessDiesSaysSoAndReloadsWhenAsked();

private:
    std::unique_ptr<QObject> createView(QQmlEngine &engine);
    FakePageBackend *m_page = nullptr;
};

void LadybirdEngineViewTest::initTestCase()
{
    omaweb::registerEngineCapabilities();
    omaweb::registerLadybirdTypes();
    omaweb::setPageBackendFactory([this](const QString &, QObject *parent) {
        m_page = new FakePageBackend(parent);
        return m_page;
    });
}

std::unique_ptr<QObject> LadybirdEngineViewTest::createView(QQmlEngine &engine)
{
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_LADYBIRD_ENGINE_VIEW_PATH)));
    if (!component.isReady()) {
        qWarning().noquote() << component.errorString();
        return nullptr;
    }
    return std::unique_ptr<QObject>(component.create());
}

void LadybirdEngineViewTest::theViewKeepsTheSharedContractAndReportsLadybirdsCapabilities()
{
    QQmlEngine engine;
    const auto view = createView(engine);
    QVERIFY(view);

    const auto missing = omaweb::validateEngineViewContract(*view);
    QVERIFY2(missing.isEmpty(), qPrintable(missing.join(QStringLiteral("; "))));
    QCOMPARE(view->property("capabilities").toInt(), int(omaweb::ladybirdCapabilities()));
}

void LadybirdEngineViewTest::writingTheAddressLoadsItAndThePagesStateReachesTheView()
{
    QQmlEngine engine;
    const auto view = createView(engine);
    QVERIFY(view);
    QVERIFY(m_page);

    QVERIFY(view->setProperty("currentUrl", QUrl(QStringLiteral("https://example.org/"))));
    QCOMPARE(m_page->commands, QStringList {QStringLiteral("load https://example.org/")});
    QCOMPARE(view->property("currentUrl").toUrl(), QUrl(QStringLiteral("https://example.org/")));

    omaweb::PageState state;
    state.url = QUrl(QStringLiteral("https://example.org/home"));
    state.title = QStringLiteral("Example");
    state.loading = true;
    state.canGoBack = true;
    state.renderProcessPid = 4242;
    m_page->report(state);
    QCOMPARE(view->property("currentUrl").toUrl(), state.url);
    QCOMPARE(view->property("pageTitle").toString(), QStringLiteral("Example"));
    QVERIFY(view->property("loading").toBool());
    QVERIFY(view->property("canGoBack").toBool());
    QVERIFY(!view->property("documentPainted").toBool());
    QCOMPARE(view->property("renderProcessPid").toInt(), 4242);

    QVERIFY(QMetaObject::invokeMethod(view.get(), "goBack"));
    QVERIFY(QMetaObject::invokeMethod(view.get(), "stopLoading"));
    QCOMPARE(
        m_page->commands.mid(1), (QStringList {QStringLiteral("back"), QStringLiteral("stop")}));
}

void LadybirdEngineViewTest::aPageWhoseProcessDiesSaysSoAndReloadsWhenAsked()
{
    QQmlEngine engine;
    const auto view = createView(engine);
    QVERIFY(view);
    QVERIFY(m_page);

    QSignalSpy failed(view.get(), SIGNAL(rendererFailed(QString)));
    m_page->crash(QStringLiteral("killed"));
    QCOMPARE(failed.count(), 1);
    QCOMPARE(failed.first().first().toString(), QStringLiteral("killed"));

    QVERIFY(QMetaObject::invokeMethod(view.get(), "reloadPage"));
    QCOMPARE(m_page->commands, QStringList {QStringLiteral("reload")});
}

QTEST_MAIN(LadybirdEngineViewTest)

#include "tst_ladybirdengineview.moc"
