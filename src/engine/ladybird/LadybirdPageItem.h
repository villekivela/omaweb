#pragma once

#include <QQuickItem>
#include <qqmlintegration.h>

namespace omaweb {

class LadybirdPage;

// Draws the frame Ladybird last painted for a page. The frame arrives as a GPU
// buffer where Ladybird paints on the GPU, and is imported as a texture of the
// scene graph's own context without a copy through the CPU; otherwise it is an
// image.
class LadybirdPageItem : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(omaweb::LadybirdPage *page READ page WRITE setPage NOTIFY pageChanged FINAL)

public:
    explicit LadybirdPageItem(QQuickItem *parent = nullptr);

    LadybirdPage *page() const { return m_page; }
    void setPage(LadybirdPage *page);

signals:
    void pageChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    LadybirdPage *m_page = nullptr;
};

} // namespace omaweb
