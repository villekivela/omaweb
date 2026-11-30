#pragma once

#include "EngineCapabilities.h"
#include "PageBackend.h"

#include <QObject>
#include <QQmlParserStatus>
#include <QUrl>
#include <qqmlintegration.h>

namespace omaweb {

// The part of Ladybird's engine view that is not QML: one page, made through
// the installed backend, with the state the shared contract reads from it. The
// rest of the view reports what Ladybird cannot do yet and does nothing for it.
class LadybirdPage : public QObject, public QQmlParserStatus {
    Q_OBJECT
    Q_INTERFACES(QQmlParserStatus)
    QML_ELEMENT
    // Writing the address navigates. Until the page reports one, it is the
    // address that was asked for.
    Q_PROPERTY(QUrl url READ url WRITE setUrl NOTIFY urlChanged FINAL)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged FINAL)
    Q_PROPERTY(QUrl iconUrl READ iconUrl NOTIFY iconUrlChanged FINAL)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged FINAL)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY canGoBackChanged FINAL)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY canGoForwardChanged FINAL)
    Q_PROPERTY(bool documentPainted READ documentPainted NOTIFY documentPaintedChanged FINAL)
    Q_PROPERTY(int renderProcessPid READ renderProcessPid NOTIFY renderProcessPidChanged FINAL)
    // The Space's profile directory, read once when the page is made.
    Q_PROPERTY(QString profilePath READ profilePath WRITE setProfilePath FINAL)
    // Whether the process that drew the page is gone and the page has not been
    // reloaded since.
    Q_PROPERTY(bool crashed READ crashed NOTIFY crashedChanged FINAL)
    Q_PROPERTY(int capabilities READ capabilities CONSTANT FINAL)

public:
    explicit LadybirdPage(QObject *parent = nullptr);

    QUrl url() const;
    void setUrl(const QUrl &url);
    QString title() const { return m_backend ? m_backend->state().title : QString(); }
    QUrl iconUrl() const { return m_backend ? m_backend->state().iconUrl : QUrl(); }
    bool loading() const { return m_backend && m_backend->state().loading; }
    bool canGoBack() const { return m_backend && m_backend->state().canGoBack; }
    bool canGoForward() const { return m_backend && m_backend->state().canGoForward; }
    bool documentPainted() const { return m_backend && m_backend->state().documentPainted; }
    int renderProcessPid() const { return m_backend ? m_backend->state().renderProcessPid : 0; }
    QString profilePath() const { return m_profilePath; }
    void setProfilePath(const QString &path) { m_profilePath = path; }
    bool crashed() const { return m_crashed; }
    int capabilities() const { return int(ladybirdCapabilities()); }

    Q_INVOKABLE void goBack();
    Q_INVOKABLE void goForward();
    // Also what the reader does about a crash: the backend starts the page's
    // process again.
    Q_INVOKABLE void reload();
    Q_INVOKABLE void stop();
    void resize(const QSize &size, qreal devicePixelRatio);
    bool displayedFrame(DmaBufFrame *frame) const;
    QImage displayedImage() const;

    void classBegin() override { }
    void componentComplete() override;

signals:
    void urlChanged();
    void titleChanged();
    void iconUrlChanged();
    void loadingChanged();
    void canGoBackChanged();
    void canGoForwardChanged();
    void documentPaintedChanged();
    void renderProcessPidChanged();
    void crashedChanged();
    void renderProcessGone(const QString &reason);
    void frameReady();

private:
    void backendStateChanged();

    PageBackend *m_backend = nullptr;
    QString m_profilePath;
    QUrl m_requestedUrl;
    PageState m_shown;
    bool m_crashed = false;
};

void registerLadybirdTypes();

} // namespace omaweb
