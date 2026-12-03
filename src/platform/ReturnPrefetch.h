#pragma once

#include <QByteArrayView>
#include <QByteArray>
#include <QList>
#include <QObject>
#include <QProcessEnvironment>
#include <QSet>
#include <QThread>

#include <functional>
#include <optional>

namespace omaweb {

struct AddressRange {
    quintptr start = 0;
    quintptr length = 0;
};

// The private anonymous mappings of a `/proc/<pid>/maps` the process can read,
// the heap among them: what of the process's own memory can be in swap. A
// file's mapping is read back from the file, a shared one is not the process's
// alone, an unreadable one is address space held in reserve, and of the
// kernel's named mappings the stack is in use whenever the process runs.
QList<AddressRange> privateAnonymousRanges(QByteArrayView maps);

// The `VmSwap` of a `/proc/<pid>/status` in KiB: how much of the process's
// own memory is in swap, 0 when it says nothing.
qint64 swappedKibibytes(QByteArrayView status);

// What a line from Hyprland's event socket says came on show: a workspace,
// from `workspacev2>>ID,NAME` or a special one's `activespecialv2>>ID,NAME,MON`,
// or the window given the keyboard, from `activewindowv2>>ADDRESS`.
struct HyprlandShown {
    std::optional<qint64> workspace;
    QByteArray window;
};
std::optional<HyprlandShown> hyprlandShown(QByteArrayView eventLine);

// Whether Hyprland's answer to `j/clients` puts a window of `pid` in what came
// on show.
bool hyprlandShowsProcess(QByteArrayView clientsJson, qint64 pid, const HyprlandShown &shown);

// Where a pass reads the process's state from, and how it asks for a range.
struct PrefetchSources {
    std::function<QByteArray()> status;
    std::function<QByteArray()> maps;
    std::function<void(AddressRange)> advise;
};

// The pass's sources for this process: its `/proc/self` files, and the
// kernel asked to read each range back from swap now (`MADV_WILLNEED`), which
// it does for many pages at once rather than as each is touched.
PrefetchSources thisProcessPrefetchSources();

// Whether the process has enough in swap for a pass: 4 MiB.
bool worthAPass(const PrefetchSources &sources);

// One pass: every range of `privateAnonymousRanges` advised, or none while the
// process has less than `worthAPass` in swap. Returns how many ranges it
// advised.
qsizetype prefetchSwapped(const PrefetchSources &sources);

// Brings the browser's own memory back from swap in one go when the reader
// returns to its window (#968).
//
// After a long time away, most of what the browser process holds is in swap.
// On the return the interface thread touches thousands of those pages as it
// activates the window and lays it out, and each touch is a read of its own:
// one after another, seconds on a busy disk, while the window draws and answers
// nothing. Asked for all of it at once, from a thread of its own, the kernel
// reads the pages side by side, and the interface thread runs on into pages
// already on their way.
//
// On Hyprland the return is heard on the compositor's event socket, before the
// window is sent anything. Elsewhere it is heard from the window itself, at its
// activation or its exposure, whichever Qt hands on first.
//
// The cost is that all of the process's own memory in swap comes back, more
// than a return touches: on the machine #968 was measured on, about 180 MB for
// a return that touches about 44 MB, taken from what other programs have in
// memory.
class ReturnPrefetch final : public QObject {
    Q_OBJECT

public:
    // Listens for a return of a window of `pid`, this process, on the
    // Hyprland that `environment` names if there is one, and on every window
    // of the application, through an event filter on it. Each return runs one
    // pass of `sources` on the prefetch's own thread.
    ReturnPrefetch(const QProcessEnvironment &environment, qint64 pid, PrefetchSources sources,
        QObject *parent = nullptr);
    ~ReturnPrefetch() override;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    class Worker;

    void requestPass();

    QThread *m_thread = new QThread;
    Worker *m_worker = nullptr;
    void forgetWindow(QObject *window);

    QSet<const QObject *> m_awayWindows;
};

} // namespace omaweb
