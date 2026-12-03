#include "ReturnPrefetch.h"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QSet>
#include <QTimer>
#include <QWindow>

#include "SystemMotion.h"

#include <sys/mman.h>

#include <chrono>

namespace omaweb {

QList<AddressRange> privateAnonymousRanges(QByteArrayView maps)
{
    QList<AddressRange> ranges;
    for (const auto &line : maps.toByteArray().split('\n')) {
        // address perms offset dev inode [path]
        const auto fields = line.simplified().split(' ');
        if (fields.size() < 5) {
            continue;
        }
        const auto &permissions = fields.at(1);
        if (permissions.size() < 4 || permissions.at(0) != 'r' || permissions.at(3) != 'p'
            || fields.at(4) != "0") {
            continue;
        }
        if (fields.size() > 5 && fields.at(5) != "[heap]") {
            continue;
        }
        const auto bounds = fields.at(0).split('-');
        bool startRead = false;
        bool endRead = false;
        const auto start = bounds.value(0).toULongLong(&startRead, 16);
        const auto end = bounds.value(1).toULongLong(&endRead, 16);
        if (!startRead || !endRead || end <= start) {
            continue;
        }
        ranges.append({.start = quintptr(start), .length = quintptr(end - start)});
    }
    return ranges;
}

qint64 swappedKibibytes(QByteArrayView status)
{
    for (const auto &line : status.toByteArray().split('\n')) {
        if (!line.startsWith("VmSwap:")) {
            continue;
        }
        const auto fields = line.simplified().split(' ');
        return fields.size() >= 2 ? fields.at(1).toLongLong() : 0;
    }
    return 0;
}

PrefetchSources thisProcessPrefetchSources()
{
    const auto read = [](const QString &path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    return {
        .status = [read] { return read(QStringLiteral("/proc/self/status")); },
        .maps = [read] { return read(QStringLiteral("/proc/self/maps")); },
        .advise =
            [](AddressRange range) {
                // A range that went away since the maps were read is refused,
                // and nothing is lost by that.
                madvise(reinterpret_cast<void *>(range.start), range.length, MADV_WILLNEED);
            },
    };
}

bool worthAPass(const PrefetchSources &sources)
{
    // zram keeps a little of almost every process in swap, and a few pages
    // read one at a time make no wait a reader would notice.
    constexpr qint64 floorKibibytes = 4 * 1024;
    return swappedKibibytes(sources.status()) >= floorKibibytes;
}

qsizetype prefetchSwapped(const PrefetchSources &sources)
{
    if (!worthAPass(sources)) {
        return 0;
    }
    const auto ranges = privateAnonymousRanges(sources.maps());
    for (const auto &range : ranges) {
        sources.advise(range);
    }
    return ranges.size();
}

std::optional<HyprlandShown> hyprlandShown(QByteArrayView eventLine)
{
    constexpr QByteArrayView window = "activewindowv2>>";
    if (eventLine.startsWith(window)) {
        const auto address = eventLine.sliced(window.size()).toByteArray().trimmed();
        if (address.isEmpty()) {
            return std::nullopt;
        }
        return HyprlandShown {.workspace = std::nullopt, .window = address};
    }
    // A special workspace that closes is announced with no id.
    for (const QByteArrayView workspace : {"workspacev2>>", "activespecialv2>>"}) {
        if (!eventLine.startsWith(workspace)) {
            continue;
        }
        const auto id = eventLine.sliced(workspace.size()).toByteArray().split(',').value(0);
        bool read = false;
        const auto number = id.toLongLong(&read);
        if (!read) {
            return std::nullopt;
        }
        return HyprlandShown {.workspace = number, .window = {}};
    }
    return std::nullopt;
}

bool hyprlandShowsProcess(QByteArrayView clientsJson, qint64 pid, const HyprlandShown &shown)
{
    // `j/clients` writes an address with `0x` and the event without it.
    const auto bare
        = [](QByteArray address) { return address.startsWith("0x") ? address.sliced(2) : address; };
    const auto clients = QJsonDocument::fromJson(clientsJson.toByteArray()).array();
    for (const auto &value : clients) {
        const auto client = value.toObject();
        if (client.value(QStringLiteral("pid")).toInteger() != pid) {
            continue;
        }
        if (shown.workspace
            && client.value(QStringLiteral("workspace"))
                    .toObject()
                    .value(QStringLiteral("id"))
                    .toInteger()
                == *shown.workspace) {
            return true;
        }
        if (!shown.window.isEmpty()
            && bare(client.value(QStringLiteral("address")).toString().toLatin1())
                == bare(shown.window)) {
            return true;
        }
    }
    return false;
}

// How long after a pass another sign of a return is taken for the same one.
// The window's own sign follows the compositor's by the interface thread's
// way back to its event loop, which is seconds on the busy disk #968 is about;
// memory that went back to swap in less time than this is not worth reading
// again.
constexpr std::chrono::seconds sameReturn {10};

// How long a dropped event socket waits before it is tried again.
constexpr std::chrono::seconds reconnectAfter {2};

// What runs on the prefetch's own thread.
class ReturnPrefetch::Worker final : public QObject {
public:
    explicit Worker(PrefetchSources sources)
        : m_sources(std::move(sources))
    {
    }

    // One pass per return, however many signs of it arrive: the compositor
    // and the window can both tell of the same one, a moment apart. A pass
    // that found nothing in swap answered no return.
    void pass()
    {
        if (m_lastPass.isValid() && m_lastPass.durationElapsed() < sameReturn) {
            return;
        }
        if (prefetchSwapped(m_sources) > 0) {
            m_lastPass.start();
        }
    }

    // Hears Hyprland announce each workspace it puts on show. A socket the
    // compositor dropped is tried again for as long as it is there, and one
    // that is gone leaves the return to the window's own signs: a restarted
    // Hyprland is another instance, under another signature.
    void listen(const QString &events, const QString &requests, qint64 pid)
    {
        m_requests = requests;
        m_pid = pid;
        auto *socket = new QLocalSocket(this);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
            m_pending += socket->readAll();
            qsizetype end = 0;
            while ((end = m_pending.indexOf('\n')) >= 0) {
                const auto line = m_pending.left(end);
                m_pending.remove(0, end + 1);
                if (const auto shown = hyprlandShown(line)) {
                    cameOnShow(*shown);
                }
            }
        });
        const auto retry = [this, socket, events] {
            m_pending.clear();
            QTimer::singleShot(reconnectAfter, this, [socket, events] {
                if (socket->state() == QLocalSocket::UnconnectedState
                    && QFileInfo::exists(events)) {
                    socket->connectToServer(events);
                }
            });
        };
        connect(socket, &QLocalSocket::disconnected, this, retry);
        connect(socket, &QLocalSocket::errorOccurred, this, [socket, retry](auto) {
            if (socket->state() == QLocalSocket::UnconnectedState) {
                retry();
            }
        });
        socket->connectToServer(events);
    }

private:
    // What came on show may hold no window of this process's, and asking
    // which costs the compositor a moment, so it is asked only while there is
    // enough in swap for a pass and no pass has just run.
    void cameOnShow(const HyprlandShown &shown)
    {
        if (m_lastPass.isValid() && m_lastPass.durationElapsed() < sameReturn) {
            return;
        }
        if (!worthAPass(m_sources)) {
            return;
        }
        QLocalSocket socket;
        socket.connectToServer(m_requests);
        if (!socket.waitForConnected(500)) {
            return;
        }
        // Once it accepts, Hyprland waits on the request with the whole
        // compositor, so it is sent at once. It answers and closes.
        socket.write("j/clients");
        socket.flush();
        QByteArray answer;
        QDeadlineTimer deadline(1000);
        while (!deadline.hasExpired() && socket.waitForReadyRead(int(deadline.remainingTime()))) {
            answer += socket.readAll();
        }
        answer += socket.readAll();
        if (hyprlandShowsProcess(answer, m_pid, shown)) {
            pass();
        }
    }

    PrefetchSources m_sources;
    QElapsedTimer m_lastPass;
    QString m_requests;
    qint64 m_pid = 0;
    QByteArray m_pending;
};

ReturnPrefetch::ReturnPrefetch(
    const QProcessEnvironment &environment, qint64 pid, PrefetchSources sources, QObject *parent)
    : QObject(parent)
    , m_worker(new Worker(std::move(sources)))
{
    m_thread->setObjectName(QStringLiteral("ReturnPrefetch"));
    m_worker->moveToThread(m_thread);
    connect(m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread->start();
    const auto events = hyprlandSocketPath(environment, HyprlandSocket::Events);
    const auto requests = hyprlandSocketPath(environment, HyprlandSocket::Requests);
    if (!events.isEmpty()) {
        QMetaObject::invokeMethod(
            m_worker,
            [worker = m_worker, events, requests, pid] { worker->listen(events, requests, pid); },
            Qt::QueuedConnection);
    }
    if (auto *application = QCoreApplication::instance()) {
        application->installEventFilter(this);
    }
}

ReturnPrefetch::~ReturnPrefetch()
{
    // The kernel may still be reading a pass back from a busy disk, and a
    // browser on its way out does not wait for it: the thread is left to
    // finish on its own, and the process's end takes it.
    m_thread->quit();
    using namespace std::chrono_literals;
    if (m_thread->wait(QDeadlineTimer(200ms))) {
        delete m_thread;
    }
}

void ReturnPrefetch::requestPass()
{
    QMetaObject::invokeMethod(
        m_worker, [worker = m_worker] { worker->pass(); }, Qt::QueuedConnection);
}

bool ReturnPrefetch::eventFilter(QObject *watched, QEvent *event)
{
    const auto type = event->type();
    if (type != QEvent::Expose && type != QEvent::WindowActivate) {
        return false;
    }
    auto *window = qobject_cast<QWindow *>(watched);
    if (!window) {
        return false;
    }
    // A window that loses its exposure is away. The first sign of that same
    // window coming back is its activation or its exposure, whichever Qt
    // hands on first; another window's, a popup's say, is not the reader's.
    if (type == QEvent::Expose && !window->isExposed()) {
        m_awayWindows.insert(window);
        connect(
            window, &QObject::destroyed, this, &ReturnPrefetch::forgetWindow, Qt::UniqueConnection);
    } else if (m_awayWindows.remove(window)) {
        requestPass();
    }
    return false;
}

void ReturnPrefetch::forgetWindow(QObject *window) { m_awayWindows.remove(window); }

} // namespace omaweb
