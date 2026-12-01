#include "EngineVariant.h"
#include "RunningBrowser.h"
#include "WindowActivation.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMutex>
#include <QMutexLocker>
#include <QSignalSpy>
#include <QTest>
#include <QThread>
#include <QWindow>

#include <chrono>
#include <optional>

using omaweb::EngineVariant;
using omaweb::RunningBrowser;
using HandOver = omaweb::RunningBrowser::HandOver;

namespace {

const auto kBusName = QStringLiteral("dev.omaweb.browser");
const auto kObjectPath = QStringLiteral("/dev/omaweb/browser");
const auto kInterface = QStringLiteral("org.freedesktop.Application");
const auto kActivationToken = QStringLiteral("activation-token");
// Where Omaweb's own platform data asks for a Private window.
const auto kPrivateWindow = QStringLiteral("dev.omaweb.private-window");
// The connection the stand-in for the running browser holds the name on.
const auto kRunningConnection = QStringLiteral("running-browser");

// What a launch handed over, as the browser already running received it.
struct HandedOver {
    QString method;
    QStringList uris;
    QVariantMap platformData;
};

// The browser already running, standing in for a real one so the test can
// read what a later launch sends it.
class RecordingBrowser final : public QObject {
    Q_OBJECT

public:
    std::optional<HandedOver> received() const
    {
        const QMutexLocker lock(&m_mutex);
        return m_received;
    }

    void record(HandedOver handedOver)
    {
        const QMutexLocker answering(&m_answering);
        std::chrono::milliseconds answerDelay;
        bool lettingGo = false;
        {
            const QMutexLocker lock(&m_mutex);
            m_received = std::move(handedOver);
            answerDelay = m_answerDelay;
            lettingGo = m_lettingGo;
        }
        // A browser quitting lets go of the name first and is gone before it
        // gets round to the call.
        if (lettingGo) {
            QDBusConnection(kRunningConnection).unregisterService(kBusName);
        }
        // A browser busy elsewhere, which reads the call and answers once it
        // gets back to it.
        QThread::sleep(answerDelay);
    }

    void answerAfter(std::chrono::milliseconds delay)
    {
        const QMutexLocker lock(&m_mutex);
        m_answerDelay = delay;
    }

    void letGoOfTheName()
    {
        const QMutexLocker lock(&m_mutex);
        m_lettingGo = true;
    }

    // Until a call the last test left it busy with has been answered, so the
    // next test's call does not queue behind it.
    void finishAnswering() { const QMutexLocker answering(&m_answering); }

    void forget()
    {
        const QMutexLocker lock(&m_mutex);
        m_received.reset();
        m_answerDelay = {};
        m_lettingGo = false;
    }

private:
    mutable QMutex m_mutex;
    QMutex m_answering;
    std::optional<HandedOver> m_received;
    std::chrono::milliseconds m_answerDelay {};
    bool m_lettingGo = false;
};

class RecordingAdaptor final : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Application")

public:
    explicit RecordingAdaptor(RecordingBrowser *browser)
        : QDBusAbstractAdaptor(browser)
        , m_browser(browser)
    {
    }

public slots:
    void Activate(const QVariantMap &platformData)
    {
        m_browser->record({QStringLiteral("Activate"), {}, platformData});
    }

    void Open(const QStringList &uris, const QVariantMap &platformData)
    {
        m_browser->record({QStringLiteral("Open"), uris, platformData});
    }

private:
    RecordingBrowser *m_browser;
};

// Sends what a launcher sends the browser that holds the name, from a
// connection of its own, as another process would.
void sendAsLauncher(const QString &method, const QVariantList &arguments)
{
    auto launcher
        = QDBusConnection::connectToBus(QDBusConnection::SessionBus, QStringLiteral("launcher"));
    auto message = QDBusMessage::createMethodCall(kBusName, kObjectPath, kInterface, method);
    message.setArguments(arguments);
    launcher.asyncCall(message);
}

QVariantMap withToken(const QString &token) { return {{kActivationToken, token}}; }

} // namespace

class RunningBrowserTest final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void cleanup();
    void handsOverTheLaunchersActivationToken();
    void aLadybirdBrowserDoesNotAnswerForTheQtOne();
    void asksForTheBrowserWithTheLaunchersActivationToken();
    void handsAnEncodedLinkOverWhole();
    void comesForwardWithTheTokenALinkArrivesWith();
    void comesForwardWithTheTokenALaunchWithoutAnAddressArrivesWith();
    void asksForTheWindowBehindAnotherApp();
    void spendsTheTokenOnOneActivation();
    void handsAPrivateRequestOverWithItsAddress();
    void asksForAPrivateWindowWithoutAnAddress();
    void opensAPrivateRequestInAPrivateWindow();
    void bringsAPrivateWindowForwardWithoutAnAddress();
    void waitsForABrowserThatAnswersLate();
    void givesUpOnABrowserThatDoesNotAnswer();
    void launchesWhenTheBrowserLetsGoOfTheName();
    void launchesWhenNoBrowserIsRunning();

private:
    // The running browser holds the name on a connection of its own, on a
    // thread of its own: a hand-over blocks the thread it is made from until
    // the answer comes, so the answer has to come from somewhere else.
    QThread m_runningThread;
    RecordingBrowser *m_running = nullptr;
};

void RunningBrowserTest::initTestCase()
{
    auto bus = QDBusConnection::connectToBus(QDBusConnection::SessionBus, kRunningConnection);
    QVERIFY(bus.isConnected());
    m_running = new RecordingBrowser;
    new RecordingAdaptor(m_running);
    m_running->moveToThread(&m_runningThread);
    m_runningThread.start();
    QVERIFY(bus.registerObject(kObjectPath, m_running));
    QVERIFY(bus.registerService(kBusName));
}

void RunningBrowserTest::cleanupTestCase()
{
    QDBusConnection::disconnectFromBus(kRunningConnection);
    // Deleted on its own thread, as it finishes.
    m_running->deleteLater();
    m_runningThread.quit();
    m_runningThread.wait();
}

void RunningBrowserTest::cleanup()
{
    m_running->finishAnswering();
    m_running->forget();
    qunsetenv("XDG_ACTIVATION_TOKEN");
    // A test that let the browser hold the name has destroyed it by now, and
    // the stand-in takes the name back for the next.
    QVERIFY(QDBusConnection(kRunningConnection).registerService(kBusName));
}

// A terminal or a launcher that hands the browser an address gives the new
// process the token the compositor issued for it. The process exits once it
// has handed the address over, so the token goes with the address or not at
// all, and without it the running browser cannot come forward.
void RunningBrowserTest::handsOverTheLaunchersActivationToken()
{
    qputenv("XDG_ACTIVATION_TOKEN", "token-from-the-launcher");
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl(QStringLiteral("https://example.org/"))), HandOver::Taken);

    const auto received = m_running->received();
    QVERIFY(received.has_value());
    QCOMPARE(received->method, QStringLiteral("Open"));
    QCOMPARE(received->uris, QStringList {QStringLiteral("https://example.org/")});
    QCOMPARE(received->platformData.value(kActivationToken).toString(),
        QStringLiteral("token-from-the-launcher"));
    QVERIFY(!received->platformData.contains(kPrivateWindow));
}

// Both browsers run at once. The Qt browser already holds its name, and a
// Ladybird browser started beside it is a browser of its own: it claims its own
// name and hands its links to no one.
void RunningBrowserTest::aLadybirdBrowserDoesNotAnswerForTheQtOne()
{
    RunningBrowser ladybird({EngineVariant::busName(EngineVariant::Ladybird),
        EngineVariant::busObjectPath(EngineVariant::Ladybird)});

    QVERIFY(ladybird.isPrimary());
    QCOMPARE(ladybird.handOver(QUrl(QStringLiteral("https://example.org/"))), HandOver::NoBrowser);
    QVERIFY(!m_running->received().has_value());
}

void RunningBrowserTest::asksForTheBrowserWithTheLaunchersActivationToken()
{
    qputenv("XDG_ACTIVATION_TOKEN", "token-from-the-launcher");
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl()), HandOver::Taken);

    const auto received = m_running->received();
    QVERIFY(received.has_value());
    QCOMPARE(received->method, QStringLiteral("Activate"));
    QCOMPARE(received->platformData.value(kActivationToken).toString(),
        QStringLiteral("token-from-the-launcher"));
}

// A link carries its spaces, newlines, `&` and `+` as escapes. The running
// browser reads what it is sent strictly, so an address sent decoded is not an
// address to it and the link is dropped without a tab.
const auto kEncodedLink = QByteArray("https://github.com/villekivela/omaweb/issues/new"
                                     "?template=bug.yml&report=Versions%0A-%20Omaweb%20test"
                                     "%26more+and%2Bmore");

void RunningBrowserTest::handsAnEncodedLinkOverWhole()
{
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl::fromEncoded(kEncodedLink, QUrl::StrictMode)), HandOver::Taken);

    const auto received = m_running->received();
    QVERIFY(received.has_value());
    QCOMPARE(received->uris, QStringList {QString::fromLatin1(kEncodedLink)});
}

// The running browser is the one on show once a link reaches it, so the
// launcher's token is what it comes forward with.
void RunningBrowserTest::comesForwardWithTheTokenALinkArrivesWith()
{
    auto running = QDBusConnection(kRunningConnection);
    QVERIFY(running.unregisterService(kBusName));
    RunningBrowser browser;
    QVERIFY(browser.isPrimary());
    QSignalSpy opened(&browser, &RunningBrowser::openRequested);
    QSignalSpy activated(&browser, &RunningBrowser::activationRequested);

    sendAsLauncher(QStringLiteral("Open"),
        {QStringList {QStringLiteral("https://example.org/")},
            withToken(QStringLiteral("token-from-the-launcher"))});

    QVERIFY(activated.wait());
    QCOMPARE(opened.count(), 1);
    QCOMPARE(opened.at(0).value(0).toUrl(), QUrl(QStringLiteral("https://example.org/")));
    QCOMPARE(activated.count(), 1);
    QCOMPARE(activated.at(0).value(0).toString(), QStringLiteral("token-from-the-launcher"));
}

void RunningBrowserTest::comesForwardWithTheTokenALaunchWithoutAnAddressArrivesWith()
{
    auto running = QDBusConnection(kRunningConnection);
    QVERIFY(running.unregisterService(kBusName));
    RunningBrowser browser;
    QVERIFY(browser.isPrimary());
    QSignalSpy opened(&browser, &RunningBrowser::openRequested);
    QSignalSpy activated(&browser, &RunningBrowser::activationRequested);

    sendAsLauncher(
        QStringLiteral("Activate"), {withToken(QStringLiteral("token-from-the-launcher"))});

    QVERIFY(activated.wait());
    QCOMPARE(opened.count(), 0);
    QCOMPARE(activated.at(0).value(0).toString(), QStringLiteral("token-from-the-launcher"));
}

// The browser's window is behind the app a link came from. Offscreen has no
// compositor to refuse it, so the window asking is the window on show.
void RunningBrowserTest::asksForTheWindowBehindAnotherApp()
{
    QWindow browser;
    browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));
    QWindow otherApp;
    otherApp.show();
    otherApp.requestActivate();
    QTRY_COMPARE(QGuiApplication::focusWindow(), &otherApp);

    omaweb::bringForward(&browser, QStringLiteral("token-from-the-launcher"));

    QTRY_COMPARE(QGuiApplication::focusWindow(), &browser);
}

// A token is good for one activation. One left where Qt looks for it would be
// offered again for a later request it was never issued for.
void RunningBrowserTest::spendsTheTokenOnOneActivation()
{
    QWindow browser;
    browser.show();
    QVERIFY(QTest::qWaitForWindowExposed(&browser));

    omaweb::bringForward(&browser, QStringLiteral("token-from-the-launcher"));

    QVERIFY(!qEnvironmentVariableIsSet("XDG_ACTIVATION_TOKEN"));
}

// Omarchy's private browser key runs a second Omaweb with `--incognito`. The
// address still goes as an ordinary `Open`, so the browser on the other end
// opens the page even when it is an older one that knows nothing of the flag.
void RunningBrowserTest::handsAPrivateRequestOverWithItsAddress()
{
    qputenv("XDG_ACTIVATION_TOKEN", "token-from-the-launcher");
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl(QStringLiteral("https://example.org/")), true), HandOver::Taken);

    const auto received = m_running->received();
    QVERIFY(received.has_value());
    QCOMPARE(received->method, QStringLiteral("Open"));
    QCOMPARE(received->uris, QStringList {QStringLiteral("https://example.org/")});
    QCOMPARE(received->platformData.value(kPrivateWindow), QVariant(true));
    QCOMPARE(received->platformData.value(kActivationToken).toString(),
        QStringLiteral("token-from-the-launcher"));
}

void RunningBrowserTest::asksForAPrivateWindowWithoutAnAddress()
{
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl(), true), HandOver::Taken);

    const auto received = m_running->received();
    QVERIFY(received.has_value());
    QCOMPARE(received->method, QStringLiteral("Activate"));
    QCOMPARE(received->platformData.value(kPrivateWindow), QVariant(true));
}

// The address goes to a Private window, and the window that comes forward is
// that one, so the main window neither opens it nor takes the token.
void RunningBrowserTest::opensAPrivateRequestInAPrivateWindow()
{
    auto running = QDBusConnection(kRunningConnection);
    QVERIFY(running.unregisterService(kBusName));
    RunningBrowser browser;
    QVERIFY(browser.isPrimary());
    QSignalSpy opened(&browser, &RunningBrowser::openRequested);
    QSignalSpy activated(&browser, &RunningBrowser::activationRequested);
    QSignalSpy privateRequested(&browser, &RunningBrowser::privateWindowRequested);

    auto platformData = withToken(QStringLiteral("token-from-the-launcher"));
    platformData.insert(kPrivateWindow, true);
    sendAsLauncher(QStringLiteral("Open"),
        {QStringList {QStringLiteral("https://example.org/")}, platformData});

    QVERIFY(privateRequested.wait());
    QCOMPARE(privateRequested.at(0).value(0).toUrl(), QUrl(QStringLiteral("https://example.org/")));
    QCOMPARE(privateRequested.at(0).value(1).toString(), QStringLiteral("token-from-the-launcher"));
    QCOMPARE(opened.count(), 0);
    QCOMPARE(activated.count(), 0);
}

void RunningBrowserTest::bringsAPrivateWindowForwardWithoutAnAddress()
{
    auto running = QDBusConnection(kRunningConnection);
    QVERIFY(running.unregisterService(kBusName));
    RunningBrowser browser;
    QVERIFY(browser.isPrimary());
    QSignalSpy activated(&browser, &RunningBrowser::activationRequested);
    QSignalSpy privateRequested(&browser, &RunningBrowser::privateWindowRequested);

    auto platformData = withToken(QStringLiteral("token-from-the-launcher"));
    platformData.insert(kPrivateWindow, true);
    sendAsLauncher(QStringLiteral("Activate"), {platformData});

    QVERIFY(privateRequested.wait());
    QVERIFY(!privateRequested.at(0).value(0).toUrl().isValid());
    QCOMPARE(privateRequested.at(0).value(1).toString(), QStringLiteral("token-from-the-launcher"));
    QCOMPARE(activated.count(), 0);
}

// A browser frozen for a while, on a machine short of memory, still holds the
// name and opens the link once it catches up, which can be well past the few
// seconds a browser busy with a page takes.
void RunningBrowserTest::waitsForABrowserThatAnswersLate()
{
    m_running->answerAfter(std::chrono::seconds(6));
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl(QStringLiteral("https://example.org/"))), HandOver::Taken);

    const auto received = m_running->received();
    QVERIFY(received.has_value());
    QCOMPARE(received->uris, QStringList {QStringLiteral("https://example.org/")});
}

// The name still has an owner when the wait ends, so the link may yet reach
// it, and a second browser on the same profiles is not the answer.
void RunningBrowserTest::givesUpOnABrowserThatDoesNotAnswer()
{
    m_running->answerAfter(std::chrono::seconds(2));
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());

    QCOMPARE(browser.handOver(QUrl(QStringLiteral("https://example.org/")), false,
                 std::chrono::milliseconds(500)),
        HandOver::Unanswered);
}

// The wait ends when the name goes, rather than when the browser that had it
// gets round to an answer it may never send.
void RunningBrowserTest::launchesWhenTheBrowserLetsGoOfTheName()
{
    m_running->letGoOfTheName();
    m_running->answerAfter(std::chrono::seconds(2));
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());
    QElapsedTimer waited;
    waited.start();

    QCOMPARE(browser.handOver(QUrl(QStringLiteral("https://example.org/"))), HandOver::NoBrowser);
    QCOMPARE_LT(waited.elapsed(), 1000);
}

// The browser that had the name quit between this launch's claim and its
// hand-over, and nothing is left to take the link.
void RunningBrowserTest::launchesWhenNoBrowserIsRunning()
{
    RunningBrowser browser;
    QVERIFY(!browser.isPrimary());
    QVERIFY(QDBusConnection(kRunningConnection).unregisterService(kBusName));

    QCOMPARE(browser.handOver(QUrl(QStringLiteral("https://example.org/"))), HandOver::NoBrowser);
    QVERIFY(!m_running->received().has_value());
}

QTEST_MAIN(RunningBrowserTest)

#include "tst_runningbrowser.moc"
