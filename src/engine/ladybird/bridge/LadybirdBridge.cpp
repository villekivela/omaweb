#include "LadybirdBridge.h"

#include <AK/Vector.h>
#include <LibGfx/Bitmap.h>
#include <LibGfx/LinuxDmaBufHandle.h>
#include <LibURL/Parser.h>
#include <LibWebView/PageBackingStores.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/WebContentView.h>

#include <QCoreApplication>
#include <QImage>
#include <QWidget>

namespace omaweb::bridge {

namespace {
    OwnPtr<Ladybird::Application> s_application;
    Vector<StringView> s_arguments;

    QString toQString(StringView view)
    {
        return QString::fromUtf8(
            view.characters_without_null_termination(), qsizetype(view.length()));
    }

    // One page: a Ladybird view that is never shown on screen. Ladybird's view
    // is a widget, and it paints into the shared frames that the engine view
    // reads from, whether or not it is mapped.
    class HubPage final : public PageBackend {
    public:
        explicit HubPage(QObject *parent)
            : PageBackend(parent)
            , m_host(new QWidget)
        {
            m_host->setAttribute(Qt::WA_DontShowOnScreen);
            m_host->resize(1280, 800);
            m_view = new Ladybird::WebContentView(m_host.get());
            m_view->resize(1280, 800);
            m_host->show();

            auto draws = std::move(m_view->on_ready_to_paint);
            m_view->on_ready_to_paint = [this, draws = std::move(draws)] {
                if (draws) {
                    draws();
                }
                m_painted = true;
                refresh();
                emit frameReady();
            };
            m_view->on_title_change = [this](auto const &) { refresh(); };
            m_view->on_url_change = [this](auto const &) { refresh(); };
            m_view->on_loading_state_change = [this](bool) { refresh(); };
            m_view->on_top_level_navigation_commit = [this] {
                m_painted = false;
                refresh();
            };
            m_view->on_web_content_crashed = [this](auto reason) {
                QString what = QStringLiteral("unknown");
                switch (reason) {
                case WebView::ViewImplementation::WebContentCrashReason::ProcessCrash:
                    what = QStringLiteral("process-crash");
                    break;
                case WebView::ViewImplementation::WebContentCrashReason::RejectedIPC:
                    what = QStringLiteral("rejected-ipc");
                    break;
                case WebView::ViewImplementation::WebContentCrashReason::ExceededMemoryLimit:
                    what = QStringLiteral("memory-limit");
                    break;
                }
                m_painted = false;
                refresh();
                emit crashed(what);
            };
        }

        ~HubPage() override
        {
            // The view calls back into this page, which is going away.
            m_view->on_ready_to_paint = nullptr;
            m_view->on_title_change = nullptr;
            m_view->on_url_change = nullptr;
            m_view->on_loading_state_change = nullptr;
            m_view->on_top_level_navigation_commit = nullptr;
            m_view->on_web_content_crashed = nullptr;
        }

        void load(const QUrl &url) override
        {
            const auto address = url.toEncoded();
            if (auto parsed = URL::Parser::basic_parse(
                    StringView {address.constData(), size_t(address.size())});
                parsed.has_value()) {
                m_view->load(parsed.release_value());
            }
        }
        void goBack() override { m_view->traverse_the_history_by_delta(-1); }
        void goForward() override { m_view->traverse_the_history_by_delta(1); }
        void reload() override { m_view->reload(); }
        void stop() override { m_view->stop_loading(); }

        void resize(const QSize &size, qreal) override
        {
            m_host->resize(size);
            m_view->resize(size);
        }

        bool displayedFrame(DmaBufFrame *out) const override
        {
            auto frame = m_view->backing_stores().displayed_frame();
            if (!frame.has_value() || !frame->shared_image_buffer) {
                return false;
            }
            auto const *dmabuf = frame->shared_image_buffer->linux_dmabuf_handle();
            if (!dmabuf || dmabuf->planes.size() != 1) {
                return false;
            }
            auto const &plane = dmabuf->planes[0];
            out->size = QSize(dmabuf->size.width(), dmabuf->size.height());
            out->drmFormat = dmabuf->drm_format;
            out->modifier = dmabuf->modifier;
            out->fd = dmabuf->objects[plane.object_index].fd();
            out->offset = plane.offset;
            out->pitch = plane.pitch;
            return true;
        }

        QImage displayedImage() const override
        {
            auto frame = m_view->backing_stores().displayed_frame();
            if (!frame.has_value() || !frame->shared_image_buffer) {
                return {};
            }
            auto bitmap = frame->shared_image_buffer->bitmap_if_present();
            if (!bitmap) {
                return {};
            }
            return QImage(bitmap->scanline_u8(0), frame->size.width(), frame->size.height(),
                bitmap->pitch(), QImage::Format_ARGB32_Premultiplied)
                .copy();
        }

    private:
        // Reads what Ladybird now says and tells the view if it differs.
        void refresh()
        {
            PageState next;
            auto const address = m_view->url().serialize(URL::ExcludeFragment::No);
            auto const title = m_view->title().to_utf8();
            next.url = QUrl(toQString(address.bytes_as_string_view()));
            next.title = toQString(title.bytes_as_string_view());
            next.loading = m_view->is_loading();
            next.canGoBack = m_view->can_navigate_back();
            next.canGoForward = m_view->can_navigate_forward();
            next.documentPainted = m_painted;
            next.renderProcessPid = m_view->web_content_pid();
            setState(next);
        }

        std::unique_ptr<QWidget> m_host;
        // A child of m_host, so it lives exactly as long as it.
        Ladybird::WebContentView *m_view = nullptr;
        bool m_painted = false;
    };
} // namespace

QCoreApplication *start(int argc, char **argv)
{
    QCoreApplication::setAttribute(Qt::AA_DontCreateNativeWidgetSiblings);
    s_arguments.ensure_capacity(size_t(argc));
    for (int i = 0; i < argc; ++i) {
        s_arguments.unchecked_append({argv[i], strlen(argv[i])});
    }
    auto created = Ladybird::Application::create(
        {.argc = argc, .argv = argv, .strings = s_arguments.span()});
    if (created.is_error()) {
        warnln("Ladybird did not start: {}", created.error());
        return nullptr;
    }
    s_application = created.release_value();
    if (auto status = s_application->exit_status_if_done(); status.has_value()) {
        warnln("Ladybird has this profile open already");
        s_application = nullptr;
        return nullptr;
    }
    // NB: Messages to the Hub arrive in order, so this follows whatever the pages ask for first.
    if (auto *hub = Ladybird::HubConnection::the_if_connected()) {
        hub->async_ui_did_start();
    }
    return QCoreApplication::instance();
}

int run()
{
    auto status = s_application->execute();
    if (status.is_error()) {
        warnln("Ladybird stopped: {}", status.error());
        return 1;
    }
    return status.value();
}

void shutdown() { s_application = nullptr; }

// The Hub owns one profile per process, the one it was started with, so the
// Space's profile path has nothing to select yet (ADR 0074).
PageBackend *createPage(const QString &, QObject *parent) { return new HubPage(parent); }

} // namespace omaweb::bridge
