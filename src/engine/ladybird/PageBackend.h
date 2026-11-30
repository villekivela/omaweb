#pragma once

#include "DmaBufFrame.h"

#include <QImage>
#include <QObject>
#include <QSize>
#include <QString>
#include <QUrl>

#include <functional>

namespace omaweb {

// What the Ladybird view knows of one page. Whatever draws the page, a real
// WebContent process behind the Hub or a fake in a test, reports it in this
// and nothing else, so the view is the same code over both.
struct PageState {
    QUrl url;
    QString title;
    QUrl iconUrl;
    bool loading = false;
    bool canGoBack = false;
    bool canGoForward = false;
    // Whether the document on show has drawn a frame of its own.
    bool documentPainted = false;
    // The process that draws the page, 0 while there is none.
    int renderProcessPid = 0;

    friend bool operator==(const PageState &, const PageState &) = default;
};

// One page of the Ladybird engine, seen from Omaweb. Qt types only: the
// Ladybird tree's own types stay on the other side of the bridge that
// implements this (ADR 0074).
class PageBackend : public QObject {
    Q_OBJECT

public:
    using QObject::QObject;

    const PageState &state() const { return m_state; }

    virtual void load(const QUrl &url) = 0;
    virtual void goBack() = 0;
    virtual void goForward() = 0;
    virtual void reload() = 0;
    virtual void stop() = 0;
    // The size the page is laid out at, in device-independent pixels.
    virtual void resize(const QSize &size, qreal devicePixelRatio)
    {
        Q_UNUSED(size)
        Q_UNUSED(devicePixelRatio)
    }

    // The frame on show, as a GPU buffer when the engine painted on the GPU,
    // otherwise as an image. The file descriptor in the first is the engine's,
    // good until the next frame is asked for and never to be closed here.
    virtual bool displayedFrame(DmaBufFrame *frame) const
    {
        Q_UNUSED(frame)
        return false;
    }
    virtual QImage displayedImage() const { return {}; }

signals:
    // A new frame is ready to be drawn.
    void frameReady();
    // Something in `state()` changed.
    void stateChanged();
    // The process that draws the page is gone. Omaweb and the Space's
    // session are not: the reader reloads, and the page comes back.
    void crashed(const QString &reason);

protected:
    // Replaces the state and says so only if it differs.
    void setState(const PageState &state)
    {
        if (state == m_state) {
            return;
        }
        m_state = state;
        emit stateChanged();
    }

private:
    PageState m_state;
};

// How the view gets its backend. The Ladybird bridge installs the real one at
// startup, and a test installs a fake. A page of the view is made with the
// profile directory of its Space.
using PageBackendFactory
    = std::function<PageBackend *(const QString &profilePath, QObject *parent)>;
void setPageBackendFactory(PageBackendFactory factory);
PageBackendFactory pageBackendFactory();

} // namespace omaweb
