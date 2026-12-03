#include "ReturnPrefetch.h"

#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMutex>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <atomic>
#include <QWindow>

using namespace omaweb;

namespace {

// Passes as a test sees them: how many ranges were asked for, and on which
// threads.
struct Recorded {
    QMutex mutex;
    int advised = 0;
    QList<QThread *> threads;
};

PrefetchSources recordingSources(Recorded &recorded)
{
    return {
        .status = [] { return QByteArray("VmSwap:\t  167000 kB\n"); },
        .maps
        = [] { return QByteArray("55d0c2000000-55d0c8000000 rw-p 00000000 00:00 0 [heap]\n"); },
        .advise =
            [&recorded](AddressRange) {
                QMutexLocker locker(&recorded.mutex);
                ++recorded.advised;
                recorded.threads.append(QThread::currentThread());
            },
    };
}

int advisedSoFar(Recorded &recorded)
{
    QMutexLocker locker(&recorded.mutex);
    return recorded.advised;
}

bool showAndWait(QWindow &window)
{
    window.show();
    return QTest::qWaitForWindowExposed(&window);
}

// A Hyprland of the test's own: its event socket, on which the test announces
// workspaces, and its request socket, which answers `j/clients` with one
// window of `pid` on `workspace` and counts how often it was asked.
class FakeHyprland final {
public:
    FakeHyprland(qint64 pid, int workspace)
    {
        const auto instance = QDir(m_runtime.path()).filePath(QStringLiteral("hypr/test"));
        QDir().mkpath(instance);
        m_events.listen(instance + QStringLiteral("/.socket2.sock"));
        m_requests.listen(instance + QStringLiteral("/.socket.sock"));
        QObject::connect(&m_events, &QLocalServer::newConnection, &m_events, [this] {
            while (auto *socket = m_events.nextPendingConnection()) {
                m_listeners.append(socket);
            }
        });
        QObject::connect(
            &m_requests, &QLocalServer::newConnection, &m_requests, [this, pid, workspace] {
                while (auto *socket = m_requests.nextPendingConnection()) {
                    QObject::connect(
                        socket, &QLocalSocket::readyRead, socket, [this, socket, pid, workspace] {
                            if (socket->readAll() != "j/clients") {
                                return;
                            }
                            ++asked;
                            socket->write(QStringLiteral(
                                "[{\"address\": \"0x1\", \"workspace\": {\"id\": %1, "
                                "\"name\": \"%1\"}, \"pid\": %2}]")
                                    .arg(workspace)
                                    .arg(pid)
                                    .toUtf8());
                            socket->disconnectFromServer();
                        });
                }
            });
    }

    QProcessEnvironment environment() const
    {
        QProcessEnvironment environment;
        environment.insert(QStringLiteral("XDG_RUNTIME_DIR"), m_runtime.path());
        environment.insert(QStringLiteral("HYPRLAND_INSTANCE_SIGNATURE"), QStringLiteral("test"));
        return environment;
    }

    bool listened() const { return !m_listeners.isEmpty(); }

    // Closes every listener's connection, as a compositor does that drops it.
    void drop()
    {
        for (auto *socket : std::as_const(m_listeners)) {
            socket->disconnectFromServer();
        }
        m_listeners.clear();
    }

    void announce(const QByteArray &events)
    {
        for (auto *socket : std::as_const(m_listeners)) {
            socket->write(events);
            socket->flush();
        }
    }

    int asked = 0;

private:
    QTemporaryDir m_runtime;
    QLocalServer m_events;
    QLocalServer m_requests;
    QList<QLocalSocket *> m_listeners;
};

} // namespace

class ReturnPrefetchTest final : public QObject {
    Q_OBJECT

private slots:
    void takesThePrivateAnonymousMappingsAndTheHeap();
    void doesNothingWhileNothingIsInSwap();
    void doesNothingWhileLessThanFourMebibytesAreInSwap();
    void asksForEveryRangeWhileSomethingIsInSwap();
    void bringsMemoryBackOffTheInterfaceThreadWhenAWindowReturns();
    void bringsMemoryBackAsHyprlandShowsTheWorkspaceOfItsWindow();
    void leavesMemoryAloneForAWorkspaceWithoutItsWindow();
    void doesNotAskHyprlandWhileNothingIsInSwap();
    void doesNotAskHyprlandWhileLessThanFourMebibytesAreInSwap();
    void bringsMemoryBackOncePerReturnHeardTwice();
    void leavesMemoryAloneWhenAnotherWindowCloses();
    void bringsMemoryBackSoonAfterAReturnThatHadNothingToBring();
    void listensAgainAfterHyprlandDropsItsSocket();
    void bringsMemoryBackAsHyprlandFocusesItsWindow();
    void bringsMemoryBackAsHyprlandShowsTheSpecialWorkspaceOfItsWindow();
    void doesNotHoldUpTheInterfaceThreadOnItsWayOut();
};

// What can be in swap of the process's own: its heap and its private anonymous
// mappings. A file's pages are read back from the file, shared memory is not
// the process's alone, and a mapping it cannot read is address space held in
// reserve, with nothing in it. One it can read but not write still holds what
// the process put there before it was made read-only.
void ReturnPrefetchTest::takesThePrivateAnonymousMappingsAndTheHeap()
{
    const QByteArray maps
        = "55d0c0a00000-55d0c0a40000 r--p 00000000 00:1f 123456     /usr/bin/omaweb-browser\n"
          "55d0c2000000-55d0c8000000 rw-p 00000000 00:00 0          [heap]\n"
          "7f0000000000-7f0004000000 rw-p 00000000 00:00 0 \n"
          "7f0004000000-7f0008000000 ---p 00000000 00:00 0 \n"
          "7f1000000000-7f1000100000 rw-s 00000000 00:01 77         /memfd:wayland-shm (deleted)\n"
          "7f2000000000-7f2000010000 rw-p 00010000 00:1f 654321     /usr/lib/libQt6Core.so.6.12.0\n"
          "7f3000000000-7f3000200000 rw-p 00000000 00:00 0\n"
          "7f4000000000-7f4000001000 r--p 00000000 00:00 0\n"
          "7ffc00000000-7ffc00021000 rw-p 00000000 00:00 0          [stack]\n"
          "7ffc00100000-7ffc00102000 r--p 00000000 00:00 0          [vvar]\n";

    const auto ranges = privateAnonymousRanges(maps);

    QCOMPARE(ranges.size(), 4);
    QCOMPARE(ranges.at(0).start, quintptr(0x55d0c2000000));
    QCOMPARE(ranges.at(0).length, quintptr(0x6000000));
    QCOMPARE(ranges.at(1).start, quintptr(0x7f0000000000));
    QCOMPARE(ranges.at(1).length, quintptr(0x4000000));
    QCOMPARE(ranges.at(2).start, quintptr(0x7f3000000000));
    QCOMPARE(ranges.at(2).length, quintptr(0x200000));
    QCOMPARE(ranges.at(3).start, quintptr(0x7f4000000000));
}

// A machine with memory to spare puts nothing of the browser in swap, and a
// return there costs nothing to bring back, so the pass does not even read the
// mappings.
void ReturnPrefetchTest::doesNothingWhileNothingIsInSwap()
{
    int mapsRead = 0;
    QList<AddressRange> advised;
    const PrefetchSources sources {
        .status =
            [] {
                return QByteArray(
                    "Name:\tomaweb-browser\nVmRSS:\t  412000 kB\nVmSwap:\t       0 kB\n");
            },
        .maps =
            [&mapsRead] {
                ++mapsRead;
                return QByteArray("55d0c2000000-55d0c8000000 rw-p 00000000 00:00 0 [heap]\n");
            },
        .advise = [&advised](AddressRange range) { advised.append(range); },
    };

    QCOMPARE(prefetchSwapped(sources), 0);
    QCOMPARE(mapsRead, 0);
    QVERIFY(advised.isEmpty());
}

// zram keeps a little of almost every process in swap on most machines, and a
// few pages make no wait worth a pass: below 4 MiB the return is left alone.
void ReturnPrefetchTest::doesNothingWhileLessThanFourMebibytesAreInSwap()
{
    int mapsRead = 0;
    const PrefetchSources below {
        .status = [] { return QByteArray("VmSwap:\t    4095 kB\n"); },
        .maps =
            [&mapsRead] {
                ++mapsRead;
                return QByteArray("55d0c2000000-55d0c8000000 rw-p 00000000 00:00 0 [heap]\n");
            },
        .advise = [](AddressRange) { },
    };
    QCOMPARE(prefetchSwapped(below), 0);
    QCOMPARE(mapsRead, 0);

    auto at = below;
    at.status = [] { return QByteArray("VmSwap:\t    4096 kB\n"); };
    QCOMPARE(prefetchSwapped(at), 1);
}

void ReturnPrefetchTest::asksForEveryRangeWhileSomethingIsInSwap()
{
    QList<AddressRange> advised;
    const PrefetchSources sources {
        .status = [] { return QByteArray("VmRSS:\t   47000 kB\nVmSwap:\t  167000 kB\n"); },
        .maps =
            [] {
                return QByteArray("55d0c2000000-55d0c8000000 rw-p 00000000 00:00 0 [heap]\n"
                                  "7f2000000000-7f2000010000 r--p 00000000 00:1f 5 /usr/lib/x.so\n"
                                  "7f3000000000-7f3000200000 rw-p 00000000 00:00 0\n");
            },
        .advise = [&advised](AddressRange range) { advised.append(range); },
    };

    QCOMPARE(prefetchSwapped(sources), 2);
    QCOMPARE(advised.size(), 2);
    QCOMPARE(advised.at(0).start, quintptr(0x55d0c2000000));
    QCOMPARE(advised.at(1).start, quintptr(0x7f3000000000));
    QCOMPARE(advised.at(1).length, quintptr(0x200000));
}

// Outside Hyprland the first sign of a return is the window's own: the pass
// starts as it comes back, on a thread of its own, so the interface thread
// runs on into pages already on their way.
void ReturnPrefetchTest::bringsMemoryBackOffTheInterfaceThreadWhenAWindowReturns()
{
    Recorded recorded;
    ReturnPrefetch prefetch(
        QProcessEnvironment(), QCoreApplication::applicationPid(), recordingSources(recorded));
    QWindow window;
    window.resize(120, 80);
    QVERIFY(showAndWait(window));
    QTest::qWait(50);
    QCOMPARE(advisedSoFar(recorded), 0);

    window.hide();
    QTRY_VERIFY(!window.isExposed());
    QVERIFY(showAndWait(window));

    QTRY_COMPARE(advisedSoFar(recorded), 1);
    QMutexLocker locker(&recorded.mutex);
    QVERIFY(recorded.threads.constFirst() != QThread::currentThread());
}

// Hyprland tells of a workspace coming on show before it sends the window
// anything, so on Hyprland the pass starts before the interface thread has
// touched a page.
void ReturnPrefetchTest::bringsMemoryBackAsHyprlandShowsTheWorkspaceOfItsWindow()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    ReturnPrefetch prefetch(hyprland.environment(), pid, recordingSources(recorded));
    QTRY_VERIFY(hyprland.listened());

    hyprland.announce("workspace>>4\nworkspacev2>>4,4\n");

    QTRY_COMPARE(advisedSoFar(recorded), 1);
}

void ReturnPrefetchTest::leavesMemoryAloneForAWorkspaceWithoutItsWindow()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    ReturnPrefetch prefetch(hyprland.environment(), pid, recordingSources(recorded));
    QTRY_VERIFY(hyprland.listened());

    hyprland.announce("workspacev2>>3,3\n");

    QTRY_COMPARE(hyprland.asked, 1);
    QTest::qWait(100);
    QCOMPARE(advisedSoFar(recorded), 0);
}

// On a machine with nothing in swap, a workspace switch costs the compositor
// nothing extra.
void ReturnPrefetchTest::doesNotAskHyprlandWhileNothingIsInSwap()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    auto sources = recordingSources(recorded);
    sources.status = [] { return QByteArray("VmSwap:\t       0 kB\n"); };
    ReturnPrefetch prefetch(hyprland.environment(), pid, sources);
    QTRY_VERIFY(hyprland.listened());

    hyprland.announce("workspacev2>>4,4\n");
    QTest::qWait(200);

    QCOMPARE(hyprland.asked, 0);
    QCOMPARE(advisedSoFar(recorded), 0);
}

void ReturnPrefetchTest::doesNotAskHyprlandWhileLessThanFourMebibytesAreInSwap()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    auto sources = recordingSources(recorded);
    sources.status = [] { return QByteArray("VmSwap:\t    4095 kB\n"); };
    ReturnPrefetch prefetch(hyprland.environment(), pid, sources);
    QTRY_VERIFY(hyprland.listened());

    hyprland.announce("workspacev2>>4,4\n");
    QTest::qWait(200);

    QCOMPARE(hyprland.asked, 0);
    QCOMPARE(advisedSoFar(recorded), 0);
}

// On Hyprland a return is heard twice, from the compositor and then from the
// window, and the memory comes back once.
void ReturnPrefetchTest::bringsMemoryBackOncePerReturnHeardTwice()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    ReturnPrefetch prefetch(hyprland.environment(), pid, recordingSources(recorded));
    QTRY_VERIFY(hyprland.listened());
    QWindow window;
    window.resize(120, 80);
    QVERIFY(showAndWait(window));
    window.hide();
    QTRY_VERIFY(!window.isExposed());

    hyprland.announce("workspacev2>>4,4\n");
    QTRY_COMPARE(advisedSoFar(recorded), 1);
    QVERIFY(showAndWait(window));
    QTest::qWait(200);

    QCOMPARE(advisedSoFar(recorded), 1);
}

// A popup closing, or a second window hiding, is not the reader coming back:
// the return is the same window's.
void ReturnPrefetchTest::leavesMemoryAloneWhenAnotherWindowCloses()
{
    Recorded recorded;
    ReturnPrefetch prefetch(
        QProcessEnvironment(), QCoreApplication::applicationPid(), recordingSources(recorded));
    QWindow main;
    main.resize(120, 80);
    QWindow other;
    other.resize(60, 40);
    QVERIFY(showAndWait(main));
    QVERIFY(showAndWait(other));

    other.hide();
    QTRY_VERIFY(!other.isExposed());
    main.requestActivate();
    QTRY_VERIFY(main.isActive());
    QTest::qWait(100);

    QCOMPARE(advisedSoFar(recorded), 0);
}

// Only a pass that asked for something stands for the return it answered: a
// return with nothing in swap does not hold back the next one.
void ReturnPrefetchTest::bringsMemoryBackSoonAfterAReturnThatHadNothingToBring()
{
    Recorded recorded;
    auto swapped = std::make_shared<std::atomic<bool>>(false);
    auto sources = recordingSources(recorded);
    sources.status = [swapped] {
        return QByteArray(*swapped ? "VmSwap:\t  167000 kB\n" : "VmSwap:\t       0 kB\n");
    };
    ReturnPrefetch prefetch(QProcessEnvironment(), QCoreApplication::applicationPid(), sources);
    QWindow window;
    window.resize(120, 80);
    QVERIFY(showAndWait(window));
    window.hide();
    QTRY_VERIFY(!window.isExposed());
    QVERIFY(showAndWait(window));
    QTest::qWait(100);
    QCOMPARE(advisedSoFar(recorded), 0);

    *swapped = true;
    window.hide();
    QTRY_VERIFY(!window.isExposed());
    QVERIFY(showAndWait(window));

    QTRY_COMPARE(advisedSoFar(recorded), 1);
}

void ReturnPrefetchTest::listensAgainAfterHyprlandDropsItsSocket()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    ReturnPrefetch prefetch(hyprland.environment(), pid, recordingSources(recorded));
    QTRY_VERIFY(hyprland.listened());

    hyprland.drop();
    QTRY_VERIFY_WITH_TIMEOUT(hyprland.listened(), 10000);
    hyprland.announce("workspacev2>>4,4\n");

    QTRY_COMPARE(advisedSoFar(recorded), 1);
}

// The window can come back without its workspace changing: the reader moves
// to it on another monitor, where it stood all along without being used.
void ReturnPrefetchTest::bringsMemoryBackAsHyprlandFocusesItsWindow()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, 4);
    Recorded recorded;
    ReturnPrefetch prefetch(hyprland.environment(), pid, recordingSources(recorded));
    QTRY_VERIFY(hyprland.listened());

    hyprland.announce("activewindowv2>>2\n");
    QTRY_COMPARE(hyprland.asked, 1);
    QTest::qWait(100);
    QCOMPARE(advisedSoFar(recorded), 0);

    hyprland.announce("activewindow>>omaweb,Omaweb\nactivewindowv2>>1\n");

    QTRY_COMPARE(advisedSoFar(recorded), 1);
}

void ReturnPrefetchTest::bringsMemoryBackAsHyprlandShowsTheSpecialWorkspaceOfItsWindow()
{
    const auto pid = QCoreApplication::applicationPid();
    FakeHyprland hyprland(pid, -98);
    Recorded recorded;
    ReturnPrefetch prefetch(hyprland.environment(), pid, recordingSources(recorded));
    QTRY_VERIFY(hyprland.listened());

    hyprland.announce(
        "activespecial>>special:magic,eDP-1\nactivespecialv2>>-98,special:magic,eDP-1\n");

    QTRY_COMPARE(advisedSoFar(recorded), 1);
}

// A browser closing while the kernel reads its memory back does not wait for
// the reads: the pass is let finish on its own.
void ReturnPrefetchTest::doesNotHoldUpTheInterfaceThreadOnItsWayOut()
{
    auto started = std::make_shared<std::atomic<bool>>(false);
    PrefetchSources sources {
        .status = [] { return QByteArray("VmSwap:\t  167000 kB\n"); },
        .maps
        = [] { return QByteArray("55d0c2000000-55d0c8000000 rw-p 00000000 00:00 0 [heap]\n"); },
        .advise =
            [started](AddressRange) {
                *started = true;
                QThread::sleep(std::chrono::seconds(3));
            },
    };
    auto prefetch = std::make_unique<ReturnPrefetch>(
        QProcessEnvironment(), QCoreApplication::applicationPid(), sources);
    QWindow window;
    window.resize(120, 80);
    QVERIFY(showAndWait(window));
    window.hide();
    QTRY_VERIFY(!window.isExposed());
    QVERIFY(showAndWait(window));
    QTRY_VERIFY(started->load());

    QElapsedTimer clock;
    clock.start();
    prefetch.reset();

    QVERIFY2(clock.elapsed() < 1000, qPrintable(QString::number(clock.elapsed())));
}

QTEST_MAIN(ReturnPrefetchTest)
#include "tst_returnprefetch.moc"
