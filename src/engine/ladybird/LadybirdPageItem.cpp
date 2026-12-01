#include "LadybirdPageItem.h"

#include "DmaBufTexturePool.h"
#include "LadybirdPage.h"

#include <QQuickWindow>
#include <QSGSimpleTextureNode>
#include <QSGTexture>
#include <QtQuick/qsgtexture_platform.h>

#include <memory>

namespace omaweb {

namespace {

    // The node owns the pool its frames were imported through, so the textures
    // are freed with the node, on the render thread with its context current.
    class FrameNode final : public QSGSimpleTextureNode {
    public:
        // The scene graph's texture for `frame`, or null where this context
        // cannot import one.
        QSGTexture *import(QQuickWindow *window, const DmaBufFrame &frame)
        {
            if (!m_pool) {
                const auto display = eglGetCurrentDisplay();
                if (display == EGL_NO_DISPLAY) {
                    return nullptr;
                }
                m_pool = std::make_unique<DmaBufTexturePool>(display);
            }
            const auto id = m_pool->import(frame);
            if (!id) {
                return nullptr;
            }
            return QNativeInterface::QSGOpenGLTexture::fromNative(
                id, window, frame.size, QQuickWindow::TextureHasAlphaChannel);
        }

    private:
        std::unique_ptr<DmaBufTexturePool> m_pool;
    };

} // namespace

LadybirdPageItem::LadybirdPageItem(QQuickItem *parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents);
}

void LadybirdPageItem::setPage(LadybirdPage *page)
{
    if (page == m_page) {
        return;
    }
    if (m_page) {
        disconnect(m_page, nullptr, this, nullptr);
    }
    m_page = page;
    if (m_page) {
        connect(m_page, &LadybirdPage::frameReady, this, &QQuickItem::update);
        m_page->resize(size().toSize(), window() ? window()->effectiveDevicePixelRatio() : 1.0);
    }
    update();
    emit pageChanged();
}

void LadybirdPageItem::geometryChange(const QRectF &now, const QRectF &before)
{
    QQuickItem::geometryChange(now, before);
    if (m_page && now.size() != before.size()) {
        m_page->resize(now.size().toSize(), window() ? window()->effectiveDevicePixelRatio() : 1.0);
    }
}

QSGNode *LadybirdPageItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *)
{
    auto *node = static_cast<FrameNode *>(old);
    if (!m_page) {
        return node;
    }

    QSGTexture *texture = nullptr;
    if (!node) {
        node = new FrameNode;
    }
    DmaBufFrame frame;
    if (m_page->displayedFrame(&frame)) {
        texture = node->import(window(), frame);
    }
    if (!texture) {
        const auto image = m_page->displayedImage();
        if (!image.isNull()) {
            texture = window()->createTextureFromImage(image);
        }
    }
    if (!texture) {
        // Nothing has been drawn yet, or a frame cannot be shown: what was on
        // show stays on show.
        if (!old) {
            delete node;
            return nullptr;
        }
        return node;
    }
    node->setOwnsTexture(true);
    node->setTexture(texture);
    node->setRect(boundingRect());
    return node;
}

} // namespace omaweb
