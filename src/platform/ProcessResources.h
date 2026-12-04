#pragma once

#include <QByteArrayView>
#include <QObject>

namespace omaweb {

// What one process is costing, asked of the operating system. A retained tab
// keeps a renderer running while the reader is looking at another Space, and
// Omaweb has to be able to say what that costs rather than only that it is
// happening. The engine adapter reports which process draws a page; this
// answers for that process.
//
// What is asked for is the page's memory wherever it is, in RAM or in swap: a
// frozen renderer the kernel has pushed out holds as much as it did, and its
// return costs the reader the time to read it back (#996). The engine's shared
// libraries are mapped by every renderer, so each is counted for its share of
// them rather than whole.
class ProcessResources final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)

public:
    explicit ProcessResources(QObject *parent = nullptr);

    bool available() const;

    // Bytes in RAM and in swap, or zero where the platform cannot say and for
    // a process that is not there — a page with no renderer costs nothing, and
    // reporting a made-up number would be worse than reporting none.
    Q_INVOKABLE qint64 memoryBytes(qint64 pid) const;
};

// Linux's answer, from a process's `smaps_rollup` and `status`: its
// proportional set size, which shares a page mapped by several processes
// between them, plus `VmSwap`.
qint64 pageMemoryBytes(QByteArrayView smapsRollup, QByteArrayView status);

// Makes `ProcessResources` available to QML as `import Omaweb`. Call once per
// process, before loading QML that uses it.
void registerProcessResources();

} // namespace omaweb
