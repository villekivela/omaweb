#include "LadybirdPage.h"

#include "LadybirdPageItem.h"

#include <QDebug>
#include <QQmlEngine>

namespace omaweb {

namespace {
    bool isBlank(const QUrl &url)
    {
        return url.isEmpty() || url == QUrl(QStringLiteral("about:blank"));
    }

    PageBackendFactory &factory()
    {
        static PageBackendFactory instance;
        return instance;
    }
} // namespace

void setPageBackendFactory(PageBackendFactory value) { factory() = std::move(value); }

PageBackendFactory pageBackendFactory() { return factory(); }

void registerLadybirdTypes()
{
    qmlRegisterType<LadybirdPage>("Omaweb.Engine.Ladybird", 1, 0, "LadybirdPage");
    qmlRegisterType<LadybirdPageItem>("Omaweb.Engine.Ladybird", 1, 0, "LadybirdPageItem");
}

LadybirdPage::LadybirdPage(QObject *parent)
    : QObject(parent)
{
}

void LadybirdPage::componentComplete()
{
    const auto make = pageBackendFactory();
    if (!make) {
        qWarning() << "Ladybird: no page backend is installed";
        return;
    }
    m_backend = make(m_profilePath, this);
    connect(m_backend, &PageBackend::stateChanged, this, &LadybirdPage::backendStateChanged);
    connect(m_backend, &PageBackend::frameReady, this, &LadybirdPage::frameReady);
    connect(m_backend, &PageBackend::crashed, this, [this](const QString &reason) {
        m_crashed = true;
        emit crashedChanged();
        emit renderProcessGone(reason);
    });
    if (m_requestedUrl.isValid()) {
        m_backend->load(m_requestedUrl);
    }
}

QUrl LadybirdPage::url() const
{
    if (!m_backend || !m_backend->state().url.isValid()) {
        return m_requestedUrl;
    }
    const auto &reported = m_backend->state().url;
    // A new view is on about:blank until its first navigation, which is not
    // the page that was asked for.
    if (isBlank(reported) && m_requestedUrl.isValid() && !isBlank(m_requestedUrl)) {
        return m_requestedUrl;
    }
    return reported;
}

void LadybirdPage::setUrl(const QUrl &url)
{
    if (url == m_requestedUrl) {
        return;
    }
    m_requestedUrl = url;
    emit urlChanged();
    if (m_backend) {
        m_backend->load(url);
    }
}

void LadybirdPage::goBack()
{
    if (m_backend) {
        m_backend->goBack();
    }
}

void LadybirdPage::goForward()
{
    if (m_backend) {
        m_backend->goForward();
    }
}

void LadybirdPage::reload()
{
    if (!m_backend) {
        return;
    }
    if (m_crashed) {
        m_crashed = false;
        emit crashedChanged();
    }
    m_backend->reload();
}

void LadybirdPage::resize(const QSize &size, qreal devicePixelRatio)
{
    if (m_backend) {
        m_backend->resize(size, devicePixelRatio);
    }
}

bool LadybirdPage::displayedFrame(DmaBufFrame *frame) const
{
    return m_backend && m_backend->displayedFrame(frame);
}

QImage LadybirdPage::displayedImage() const
{
    return m_backend ? m_backend->displayedImage() : QImage();
}

void LadybirdPage::stop()
{
    if (m_backend) {
        m_backend->stop();
    }
}

// Tells each property that changed, and only those: a binding on the title
// does not run again because the page finished loading.
void LadybirdPage::backendStateChanged()
{
    const auto &now = m_backend->state();
    // Whether what the view reports as its address changed, which a blank
    // page under an address asked for does not.
    if (now.url != m_shown.url && !(isBlank(now.url) && !isBlank(m_requestedUrl))) {
        emit urlChanged();
    }
    if (!isBlank(now.url)) {
        m_requestedUrl = QUrl();
    }
    if (now.title != m_shown.title) {
        emit titleChanged();
    }
    if (now.iconUrl != m_shown.iconUrl) {
        emit iconUrlChanged();
    }
    if (now.loading != m_shown.loading) {
        emit loadingChanged();
    }
    if (now.canGoBack != m_shown.canGoBack) {
        emit canGoBackChanged();
    }
    if (now.canGoForward != m_shown.canGoForward) {
        emit canGoForwardChanged();
    }
    if (now.documentPainted != m_shown.documentPainted) {
        emit documentPaintedChanged();
    }
    if (now.renderProcessPid != m_shown.renderProcessPid) {
        emit renderProcessPidChanged();
    }
    m_shown = now;
}

} // namespace omaweb
