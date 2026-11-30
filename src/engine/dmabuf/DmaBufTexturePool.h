#pragma once

#include <EGL/egl.h>

#include <QSize>
#include <QtGlobal>

#include <deque>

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

// Turns the dma-buf frames of an engine into GL textures for the scene graph
// without a copy through the CPU, and owns every texture it makes: a page
// that draws sixty frames a second must not leave sixty textures a second
// behind it. A texture stays valid while the pool is alive and for `capacity`
// newer frames, which is as long as the scene graph can still be sampling it.
// All calls, and the destructor, run with the GL context of `display` current.
class DmaBufTexturePool final {
public:
    explicit DmaBufTexturePool(EGLDisplay display, int capacity = 3);
    ~DmaBufTexturePool();
    DmaBufTexturePool(const DmaBufTexturePool &) = delete;
    DmaBufTexturePool &operator=(const DmaBufTexturePool &) = delete;

    // The texture holding `frame`, or 0 when the display cannot import it.
    quint32 import(const DmaBufFrame &frame);
    int liveTextures() const;

private:
    EGLDisplay m_display;
    int m_capacity;
    std::deque<quint32> m_textures;
};

} // namespace omaweb
