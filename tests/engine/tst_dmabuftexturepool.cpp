#include "DmaBufTexturePool.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <fcntl.h>
#include <gbm.h>
#include <unistd.h>

#include <QTest>

#include <algorithm>

using omaweb::DmaBufFrame;
using omaweb::DmaBufTexturePool;

namespace {

constexpr int frameSize = 64;

// A GL context on the machine's render node with no window, and a buffer
// object that can be handed over as a dma-buf, which is all an engine's frame
// is. A machine without a render node skips rather than fails.
class RenderNode final {
public:
    RenderNode()
    {
        const QByteArray path
            = qEnvironmentVariable("OMAWEB_RENDER_NODE", "/dev/dri/renderD128").toLocal8Bit();
        m_fd = ::open(path.constData(), O_RDWR | O_CLOEXEC);
        if (m_fd < 0) {
            return;
        }
        m_device = gbm_create_device(m_fd);
        const auto getDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (m_device == nullptr || getDisplay == nullptr) {
            return;
        }
        m_display = getDisplay(EGL_PLATFORM_GBM_KHR, m_device, nullptr);
        EGLint major = 0;
        EGLint minor = 0;
        if (m_display == EGL_NO_DISPLAY || !eglInitialize(m_display, &major, &minor)
            || !eglBindAPI(EGL_OPENGL_ES_API)) {
            m_display = EGL_NO_DISPLAY;
            return;
        }
        const EGLint attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        m_context = eglCreateContext(m_display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
        if (m_context == EGL_NO_CONTEXT
            || !eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, m_context)) {
            m_context = EGL_NO_CONTEXT;
        }
    }

    ~RenderNode()
    {
        if (m_display != EGL_NO_DISPLAY) {
            eglMakeCurrent(m_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (m_context != EGL_NO_CONTEXT) {
                eglDestroyContext(m_display, m_context);
            }
            eglTerminate(m_display);
        }
        if (m_device != nullptr) {
            gbm_device_destroy(m_device);
        }
        if (m_fd >= 0) {
            ::close(m_fd);
        }
    }

    bool usable() const { return m_context != EGL_NO_CONTEXT; }
    EGLDisplay display() const { return m_display; }
    gbm_device *device() const { return m_device; }

private:
    int m_fd = -1;
    gbm_device *m_device = nullptr;
    EGLDisplay m_display = EGL_NO_DISPLAY;
    EGLContext m_context = EGL_NO_CONTEXT;
};

// A buffer filled with one colour, as a frame.
class FilledBuffer final {
public:
    FilledBuffer(gbm_device *device, quint32 argb)
    {
        m_object = gbm_bo_create(device, frameSize, frameSize, GBM_FORMAT_ARGB8888,
            GBM_BO_USE_RENDERING | GBM_BO_USE_LINEAR);
        if (m_object == nullptr) {
            return;
        }
        quint32 stride = 0;
        void *mapping = nullptr;
        void *pixels = gbm_bo_map(
            m_object, 0, 0, frameSize, frameSize, GBM_BO_TRANSFER_WRITE, &stride, &mapping);
        if (pixels == nullptr) {
            gbm_bo_destroy(m_object);
            m_object = nullptr;
            return;
        }
        for (int row = 0; row < frameSize; ++row) {
            auto *line = reinterpret_cast<quint32 *>(static_cast<char *>(pixels) + row * stride);
            std::fill(line, line + frameSize, argb);
        }
        gbm_bo_unmap(m_object, mapping);
        m_frame.size = {frameSize, frameSize};
        m_frame.drmFormat = GBM_FORMAT_ARGB8888;
        m_frame.modifier = gbm_bo_get_modifier(m_object);
        m_frame.fd = gbm_bo_get_fd(m_object);
        m_frame.offset = gbm_bo_get_offset(m_object, 0);
        m_frame.pitch = gbm_bo_get_stride(m_object);
    }

    ~FilledBuffer()
    {
        if (m_frame.fd >= 0) {
            ::close(m_frame.fd);
        }
        if (m_object != nullptr) {
            gbm_bo_destroy(m_object);
        }
    }

    bool valid() const { return m_object != nullptr && m_frame.fd >= 0; }
    const DmaBufFrame &frame() const { return m_frame; }

private:
    gbm_bo *m_object = nullptr;
    DmaBufFrame m_frame;
};

// What the texture holds, read back through a framebuffer the GPU draws no
// differently from the page.
quint32 firstPixelOf(GLuint texture)
{
    GLuint framebuffer = 0;
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    quint32 pixel = 0;
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        quint8 rgba[4] = {};
        glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        pixel = (quint32(rgba[3]) << 24) | (quint32(rgba[0]) << 16) | (quint32(rgba[1]) << 8)
            | quint32(rgba[2]);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &framebuffer);
    return pixel;
}

} // namespace

class DmaBufTexturePoolTest final : public QObject {
    Q_OBJECT

private slots:
    void aFrameBecomesATextureHoldingItsPixels();
    void aPageDrawingForever_keepsOnlyAFewTextures();
    void destroyingThePoolFreesEveryTexture();
};

void DmaBufTexturePoolTest::aFrameBecomesATextureHoldingItsPixels()
{
    RenderNode node;
    if (!node.usable()) {
        QSKIP("no render node to import a dma-buf on");
    }
    FilledBuffer buffer(node.device(), 0xff2040c0);
    if (!buffer.valid()) {
        QSKIP("the render node cannot allocate a dma-buf");
    }

    DmaBufTexturePool pool(node.display());
    const GLuint texture = pool.import(buffer.frame());

    QVERIFY(texture != 0);
    QVERIFY(glIsTexture(texture));
    QCOMPARE(firstPixelOf(texture), quint32(0xff2040c0));
}

void DmaBufTexturePoolTest::aPageDrawingForever_keepsOnlyAFewTextures()
{
    RenderNode node;
    if (!node.usable()) {
        QSKIP("no render node to import a dma-buf on");
    }
    FilledBuffer buffer(node.device(), 0xff2040c0);
    if (!buffer.valid()) {
        QSKIP("the render node cannot allocate a dma-buf");
    }

    constexpr int capacity = 3;
    DmaBufTexturePool pool(node.display(), capacity);
    const GLuint first = pool.import(buffer.frame());
    QVERIFY(first != 0);
    for (int frame = 1; frame < 1000; ++frame) {
        QVERIFY(pool.import(buffer.frame()) != 0);
        QVERIFY(pool.liveTextures() <= capacity);
    }
    QCOMPARE(pool.liveTextures(), capacity);
    QVERIFY2(!glIsTexture(first), "a texture the scene graph can no longer sample is still held");
}

void DmaBufTexturePoolTest::destroyingThePoolFreesEveryTexture()
{
    RenderNode node;
    if (!node.usable()) {
        QSKIP("no render node to import a dma-buf on");
    }
    FilledBuffer buffer(node.device(), 0xff2040c0);
    if (!buffer.valid()) {
        QSKIP("the render node cannot allocate a dma-buf");
    }

    GLuint last = 0;
    {
        DmaBufTexturePool pool(node.display());
        for (int frame = 0; frame < 5; ++frame) {
            last = pool.import(buffer.frame());
        }
        QVERIFY(glIsTexture(last));
    }
    QVERIFY(!glIsTexture(last));
}

QTEST_GUILESS_MAIN(DmaBufTexturePoolTest)
#include "tst_dmabuftexturepool.moc"
