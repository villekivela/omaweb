#include "ReturnPrefetch.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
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
        // Of the kernel's named mappings only the heap is the process's own
        // memory: the stack is in use whenever the process runs, and the rest
        // are the kernel's.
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

qsizetype prefetchSwapped(const PrefetchSources &sources)
{
    if (swappedKibibytes(sources.status()) <= 0) {
        return 0;
    }
    const auto ranges = privateAnonymousRanges(sources.maps());
    for (const auto &range : ranges) {
        sources.advise(range);
    }
    return ranges.size();
}

std::optional<qint64> hyprlandWorkspaceShown(QByteArrayView eventLine)
{
    constexpr QByteArrayView shown = "workspacev2>>";
    if (!eventLine.startsWith(shown)) {
        return std::nullopt;
    }
    const auto id = eventLine.sliced(shown.size()).toByteArray().split(',').value(0);
    bool read = false;
    const auto workspace = id.toLongLong(&read);
    return read ? std::optional(workspace) : std::nullopt;
}

bool hyprlandShowsProcessOn(QByteArrayView clientsJson, qint64 pid, qint64 workspace)
{
    const auto clients = QJsonDocument::fromJson(clientsJson.toByteArray()).array();
    for (const auto &value : clients) {
        const auto client = value.toObject();
        if (client.value(QStringLiteral("pid")).toInteger() == pid
            && client.value(QStringLiteral("workspace"))
                    .toObject()
                    .value(QStringLiteral("id"))
                    .toInteger()
                == workspace) {
            return true;
        }
    }
    return false;
}

// What runs on the prefetch's own thread.
class ReturnPrefetch::Worker final : public QObject {
public:
    explicit Worker(PrefetchSources sources)
        : m_sources(std::move(sources))
    {
    }

    // One pass per return, however many signs of it arrive: the compositor
    // and the window can both tell of the same one.
    void pass()
    {
        using namespace std::chrono_literals;
        if (m_lastPass.isValid() && m_lastPass.durationElapsed() < 10s) {
            return;
        }
        m_lastPass.start();
        prefetchSwapped(m_sources);
    }

    // Hears Hyprland announce each workspace it puts on show. A socket that is
    // not there, or that goes, leaves the return to the window's own signs.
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
                if (const auto workspace = hyprlandWorkspaceShown(line)) {
                    workspaceShown(*workspace);
                }
            }
        });
        socket->connectToServer(events);
    }

private:
    // A workspace of no window of this process's is none of its business, and
    // asking which it is costs the compositor a moment, so it is asked only
    // while there is something in swap to bring back.
    void workspaceShown(qint64 workspace)
    {
        if (swappedKibibytes(m_sources.status()) <= 0) {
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
        while (socket.waitForReadyRead(1000)) {
            answer += socket.readAll();
        }
        answer += socket.readAll();
        if (hyprlandShowsProcessOn(answer, m_pid, workspace)) {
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
    m_thread.setObjectName(QStringLiteral("ReturnPrefetch"));
    m_worker->moveToThread(&m_thread);
    connect(&m_thread, &QThread::finished, m_worker, &QObject::deleteLater);
    m_thread.start();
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
    m_thread.quit();
    m_thread.wait();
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
    // A window that loses its exposure is away. The first sign of it coming
    // back is its activation or its exposure, whichever Qt hands on first.
    if (type == QEvent::Expose && !window->isExposed()) {
        m_away = true;
    } else if (m_away) {
        m_away = false;
        requestPass();
    }
    return false;
}

} // namespace omaweb
