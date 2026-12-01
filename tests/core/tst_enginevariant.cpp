#include "EngineVariant.h"

#include "AgentProtocol.h"

#include <QTemporaryDir>
#include <QTest>

using omaweb::EngineVariant;

class EngineVariantTest final : public QObject {
    Q_OBJECT

private slots:
    void keepsTheQtBuildWhereItAlwaysWas();
    void givesLadybirdItsOwnConfigRoot();
    void givesLadybirdItsOwnApplicationDataDirectory();
    void keepsLadybirdsProfileApartFromStockLadybirds();
    void keepsTheQtBrowsersDesktopNames();
    void givesLadybirdDesktopNamesThatShareNothingWithQt();
    void aLaunchReachesTheBrowserOfItsOwnVariant();
};

// A reader's settings and Spaces already sit at these paths; the variant must
// not move them.
void EngineVariantTest::keepsTheQtBuildWhereItAlwaysWas()
{
    QCOMPARE(EngineVariant::configRoot(EngineVariant::Qt, QStringLiteral("/home/r/.config")),
        QStringLiteral("/home/r/.config/omaweb"));
    QCOMPARE(EngineVariant::applicationName(EngineVariant::Qt), QStringLiteral("Omaweb"));
}

// The two browsers never write the same file, and neither root sits inside the
// other, so a recursive delete or a scan of one cannot reach the other.
void EngineVariantTest::givesLadybirdItsOwnConfigRoot()
{
    const auto home = QStringLiteral("/home/r/.config");
    const auto qt = EngineVariant::configRoot(EngineVariant::Qt, home);
    const auto ladybird = EngineVariant::configRoot(EngineVariant::Ladybird, home);

    QCOMPARE(ladybird, QStringLiteral("/home/r/.config/omaweb-ladybird"));
    QVERIFY(!ladybird.startsWith(qt + u'/'));
    QVERIFY(!qt.startsWith(ladybird + u'/'));
    QVERIFY(qt != ladybird);
}

// Qt derives the application data directory from the application name.
void EngineVariantTest::givesLadybirdItsOwnApplicationDataDirectory()
{
    QCOMPARE(
        EngineVariant::applicationName(EngineVariant::Ladybird), QStringLiteral("Omaweb-Ladybird"));
}

// Ladybird's own default is Ladybird/Profiles/developer under the data home,
// which stock Ladybird writes and holds open. A second browser on it hands its
// pages to the first and exits, and shares its bookmarks and history.
void EngineVariantTest::keepsLadybirdsProfileApartFromStockLadybirds()
{
    const auto path
        = EngineVariant::engineProfilePath(EngineVariant::Ladybird, "/home/a/.local/share");
    QCOMPARE(path, QStringLiteral("/home/a/.local/share/Omaweb/Omaweb-Ladybird/engine-profile"));
    QVERIFY(!path.contains(QStringLiteral("/Ladybird/Profiles")));
    // Inside the directory Qt gives the variant's own data, with the Spaces.
    QVERIFY(path.startsWith(QStringLiteral("/home/a/.local/share/Omaweb/")
        + EngineVariant::applicationName(EngineVariant::Ladybird)));
}

// A desktop's window rules, a launcher entry and a second launch's hand-over
// are written against these, so the Qt browser's do not move.
void EngineVariantTest::keepsTheQtBrowsersDesktopNames()
{
    QCOMPARE(EngineVariant::desktopFileName(EngineVariant::Qt), QStringLiteral("omaweb"));
    QCOMPARE(EngineVariant::busName(EngineVariant::Qt), QStringLiteral("dev.omaweb.browser"));
    QCOMPARE(
        EngineVariant::busObjectPath(EngineVariant::Qt), QStringLiteral("/dev/omaweb/browser"));
    QCOMPARE(EngineVariant::controlSocketRelativePath(EngineVariant::Qt),
        QStringLiteral("omaweb/control.sock"));
}

// Both browsers run at once. A shared bus name would hand one's links to the
// other, a shared socket would let an Agent drive the wrong browser, and a
// shared desktop file would give both one window class.
void EngineVariantTest::givesLadybirdDesktopNamesThatShareNothingWithQt()
{
    const auto qt = EngineVariant::Qt;
    const auto ladybird = EngineVariant::Ladybird;
    QCOMPARE(EngineVariant::desktopFileName(ladybird), QStringLiteral("omaweb-ladybird"));
    QCOMPARE(EngineVariant::busName(ladybird), QStringLiteral("dev.omaweb.ladybird"));
    QCOMPARE(EngineVariant::busObjectPath(ladybird), QStringLiteral("/dev/omaweb/ladybird"));
    QCOMPARE(EngineVariant::controlSocketRelativePath(ladybird),
        QStringLiteral("omaweb-ladybird/control.sock"));
    QVERIFY(EngineVariant::busName(qt) != EngineVariant::busName(ladybird));
    QVERIFY(EngineVariant::busObjectPath(qt) != EngineVariant::busObjectPath(ladybird));
}

// The Agent socket follows the variant the process is, so the Qt browser keeps
// its path and Ladybird's lives beside it.
void EngineVariantTest::aLaunchReachesTheBrowserOfItsOwnVariant()
{
    QTemporaryDir runtime;
    QVERIFY(runtime.isValid());
    QFile::setPermissions(
        runtime.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    qunsetenv("OMAWEB_CONTROL_SOCKET");
    qputenv("XDG_RUNTIME_DIR", runtime.path().toLocal8Bit());

    QCOMPARE(EngineVariant::current(), EngineVariant::Qt);
    QCOMPARE(omaweb::agentSocketPath(), runtime.path() + QStringLiteral("/omaweb/control.sock"));
    EngineVariant::setCurrent(EngineVariant::Ladybird);
    const auto ladybirdSocket = omaweb::agentSocketPath();
    EngineVariant::setCurrent(EngineVariant::Qt);
    QCOMPARE(ladybirdSocket, runtime.path() + QStringLiteral("/omaweb-ladybird/control.sock"));
}

QTEST_APPLESS_MAIN(EngineVariantTest)

#include "tst_enginevariant.moc"
