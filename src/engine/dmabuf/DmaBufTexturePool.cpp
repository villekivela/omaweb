#include "DmaBufTexturePool.h"

#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <array>

namespace omaweb {

namespace {

    struct EglEntryPoints {
        PFNEGLCREATEIMAGEKHRPROC createImage = nullptr;
        PFNEGLDESTROYIMAGEKHRPROC destroyImage = nullptr;
        PFNGLEGLIMAGETARGETTEXTURE2DOESPROC targetTexture = nullptr;
    };

    const EglEntryPoints &entryPoints()
    {
        static const EglEntryPoints points {
            reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR")),
            reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR")),
            reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
                eglGetProcAddress("glEGLImageTargetTexture2DOES")),
        };
        return points;
    }

} // namespace

DmaBufTexturePool::DmaBufTexturePool(EGLDisplay display, int capacity)
    : m_display(display)
    , m_capacity(capacity)
{
}

DmaBufTexturePool::~DmaBufTexturePool()
{
    for (const quint32 texture : m_textures) {
        glDeleteTextures(1, &texture);
    }
}

quint32 DmaBufTexturePool::import(const DmaBufFrame &frame)
{
    const auto &points = entryPoints();
    if (points.createImage == nullptr || points.destroyImage == nullptr
        || points.targetTexture == nullptr || frame.fd < 0 || frame.size.isEmpty()) {
        return 0;
    }
    const std::array<EGLint, 17> attributes {
        EGL_WIDTH,
        frame.size.width(),
        EGL_HEIGHT,
        frame.size.height(),
        EGL_LINUX_DRM_FOURCC_EXT,
        static_cast<EGLint>(frame.drmFormat),
        EGL_DMA_BUF_PLANE0_FD_EXT,
        frame.fd,
        EGL_DMA_BUF_PLANE0_OFFSET_EXT,
        static_cast<EGLint>(frame.offset),
        EGL_DMA_BUF_PLANE0_PITCH_EXT,
        static_cast<EGLint>(frame.pitch),
        EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT,
        static_cast<EGLint>(frame.modifier & 0xffffffff),
        EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT,
        static_cast<EGLint>(frame.modifier >> 32),
        EGL_NONE,
    };
    const EGLImageKHR image = points.createImage(
        m_display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, nullptr, attributes.data());
    if (image == EGL_NO_IMAGE_KHR) {
        return 0;
    }
    GLuint texture = 0;
    glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    points.targetTexture(GL_TEXTURE_2D, image);
    // The texture keeps what it needs of the image.
    points.destroyImage(m_display, image);
    glBindTexture(GL_TEXTURE_2D, 0);

    m_textures.push_back(texture);
    while (static_cast<int>(m_textures.size()) > m_capacity) {
        const quint32 oldest = m_textures.front();
        m_textures.pop_front();
        glDeleteTextures(1, &oldest);
    }
    return texture;
}

int DmaBufTexturePool::liveTextures() const { return static_cast<int>(m_textures.size()); }

} // namespace omaweb
