#pragma once

#include <QSize>
#include <QtGlobal>

namespace omaweb {

// One single-plane frame in a dma-buf, as an engine that paints on the GPU
// hands it over. The pool borrows the file descriptor for the call and never
// closes it.
struct DmaBufFrame {
    QSize size;
    quint32 drmFormat = 0;
    quint64 modifier = 0;
    int fd = -1;
    quint32 offset = 0;
    quint32 pitch = 0;
};

} // namespace omaweb
