#include "LadybirdBridge.h"

#include <QDir>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>
#include <memory>

using omaweb::PageBackend;

namespace {

QUrl pageUrl(const QString &name)
{
    return QUrl::fromLocalFile(QDir(QStringLiteral(OMAWEB_PAGES_DIRECTORY)).filePath(name));
}

QTemporaryDir &profile()
{
    static QTemporaryDir directory;
    return directory;
}

} // namespace

// Drives the real bridge: Ladybird's Hub and WebContent processes, over the
// profile of a throwaway Space.
class LadybirdBridgeTest final : public QObject {
    Q_OBJECT

private slots:
    void cleanup() { m_page.reset(); }

    void aPageBrowsesAndReportsWhatItShows();
    void aPageDrawsFramesTheViewCanTake();
    void historyWalksBackToThePreviousPage();
    void aKilledWebContentIsReportedAndThePageComesBack();

private:
    PageBackend &page()
    {
        if (!m_page) {
            m_page.reset(omaweb::bridge::createPage(profile().path(), nullptr));
        }
        return *m_page;
    }

    std::unique_ptr<PageBackend> m_page;
};

void LadybirdBridgeTest::aPageBrowsesAndReportsWhatItShows()
{
    auto &p = page();
    p.load(pageUrl(QStringLiteral("first.html")));
    QTRY_VERIFY_WITH_TIMEOUT(p.state().title == QStringLiteral("First page") && !p.state().loading
            && p.state().documentPainted,
        30000);
    QCOMPARE(p.state().url, pageUrl(QStringLiteral("first.html")));
    QVERIFY(p.state().renderProcessPid > 0);
    QVERIFY(!p.state().canGoBack);
}

void LadybirdBridgeTest::aPageDrawsFramesTheViewCanTake()
{
    auto &p = page();
    QSignalSpy frames(&p, &PageBackend::frameReady);
    p.load(pageUrl(QStringLiteral("first.html")));
    QTRY_VERIFY_WITH_TIMEOUT(frames.count() > 0, 30000);

    // The GPU path hands over a buffer and the CPU path an image. Whichever
    // this machine has, the page is not blank.
    omaweb::DmaBufFrame buffer;
    const auto image = p.displayedImage();
    if (p.displayedFrame(&buffer)) {
        QVERIFY(buffer.fd >= 0);
        QVERIFY(!buffer.size.isEmpty());
        QVERIFY(buffer.drmFormat != 0);
    } else {
        QVERIFY(!image.isNull());
    }
}

void LadybirdBridgeTest::historyWalksBackToThePreviousPage()
{
    auto &p = page();
    p.load(pageUrl(QStringLiteral("first.html")));
    QTRY_VERIFY_WITH_TIMEOUT(p.state().title == QStringLiteral("First page"), 30000);
    p.load(pageUrl(QStringLiteral("second.html")));
    QTRY_VERIFY_WITH_TIMEOUT(
        p.state().title == QStringLiteral("Second page") && p.state().canGoBack, 30000);

    p.goBack();
    QTRY_COMPARE_WITH_TIMEOUT(p.state().title, QStringLiteral("First page"), 30000);
    QVERIFY(p.state().canGoForward);
}

void LadybirdBridgeTest::aKilledWebContentIsReportedAndThePageComesBack()
{
    auto &p = page();
    p.load(pageUrl(QStringLiteral("first.html")));
    QTRY_VERIFY_WITH_TIMEOUT(
        p.state().title == QStringLiteral("First page") && p.state().renderProcessPid > 0, 30000);
    const auto before = p.state().renderProcessPid;

    QSignalSpy crashed(&p, &PageBackend::crashed);
    QCOMPARE(kill(before, SIGKILL), 0);
    QTRY_COMPARE_WITH_TIMEOUT(crashed.count(), 1, 30000);

    // The Space's profile and this process are still here, and Ladybird's
    // Hub draws the page again in a new process of its own accord.
    QVERIFY(QFileInfo(profile().path()).isDir());
    QTRY_VERIFY_WITH_TIMEOUT(p.state().renderProcessPid > 0 && p.state().renderProcessPid != before
            && p.state().title == QStringLiteral("First page") && !p.state().loading,
        30000);
}

int main(int argc, char **argv)
{
    // Ladybird takes the command line first, and Qt Test the rest.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    const auto directory = profile().path().toUtf8();
    std::vector<char *> arguments {argv[0]};
    std::string profileOption = "--profile-path=" + directory.toStdString();
    arguments.push_back(profileOption.data());
    int count = int(arguments.size());
    if (!omaweb::bridge::start(count, arguments.data())) {
        return 1;
    }
    LadybirdBridgeTest test;
    const auto status = QTest::qExec(&test, argc, argv);
    omaweb::bridge::shutdown();
    return status;
}

#include "tst_ladybirdbridge.moc"
