#include "ProcessResources.h"

#include <QQmlEngine>

#if defined(Q_OS_MACOS)
#include <libproc.h>
#include <sys/resource.h>
#elif defined(Q_OS_LINUX)
#include <QFile>
#endif

#include <QByteArray>

namespace omaweb {

ProcessResources::ProcessResources(QObject *parent)
    : QObject(parent)
{
}

bool ProcessResources::available() const
{
#if defined(Q_OS_MACOS) || defined(Q_OS_LINUX)
    return true;
#else
    return false;
#endif
}

namespace {

    // A `Name:   1234 kB` line's value in bytes, or zero where there is none.
    qint64 kilobytesField(QByteArrayView text, QByteArrayView name)
    {
        for (const auto &line : text.toByteArray().split('\n')) {
            if (!line.startsWith(name) || line.mid(name.size(), 1) != ":") {
                continue;
            }
            const auto fields = line.mid(name.size() + 1).simplified().split(' ');
            bool read = false;
            const auto kilobytes = fields.constFirst().toLongLong(&read);
            return read ? kilobytes * 1024 : 0;
        }
        return 0;
    }

} // namespace

qint64 pageMemoryBytes(QByteArrayView smapsRollup, QByteArrayView status)
{
    return kilobytesField(smapsRollup, "Pss") + kilobytesField(status, "VmSwap");
}

qint64 ProcessResources::memoryBytes(qint64 pid) const
{
    if (pid <= 0) {
        return 0;
    }
#if defined(Q_OS_MACOS)
    // The engine's renderers are Omaweb's own children and so run as the same
    // user, which is all this call needs; it answers for no one else's.
    rusage_info_current usage {};
    if (proc_pid_rusage(
            static_cast<int>(pid), RUSAGE_INFO_CURRENT, reinterpret_cast<rusage_info_t *>(&usage))
        != 0) {
        return 0;
    }
    // The footprint counts what was compressed or swapped out as well.
    return static_cast<qint64>(usage.ri_phys_footprint);
#elif defined(Q_OS_LINUX)
    const auto read = [pid](const char *name) {
        QFile file(QStringLiteral("/proc/%1/%2").arg(pid).arg(QString::fromLatin1(name)));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray {};
    };
    return pageMemoryBytes(read("smaps_rollup"), read("status"));
#else
    return 0;
#endif
}

void registerProcessResources()
{
    qmlRegisterSingletonType<ProcessResources>("Omaweb", 1, 0, "ProcessResources",
        [](QQmlEngine *, QJSEngine *) -> QObject * { return new ProcessResources; });
}

} // namespace omaweb
