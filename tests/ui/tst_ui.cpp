#include "AgentActivityLog.h"
#include "AgentControl.h"
#include "BrowserController.h"
#include "BrowserStateExchange.h"
#include "ContentBlocker.h"
#include "EngineBuild.h"
#include "EngineCapabilities.h"
#include "PageImages.h"
#include "CssHighlighter.h"
#include "FaviconTint.h"
#include "StoredFaviconProvider.h"
#include "ExternalProtocolHandler.h"
#include "InputMethod.h"
#include "LocaleReport.h"
#include "KeyboardNavigation.h"
#include "HttpsOnly.h"
#include "PageDarkening.h"
#include "SiteStyles.h"
#include "EngineSuggestions.h"
#include "../core/SuggestServer.h"
#include "SecureDns.h"
#include "FontSettings.h"
#include "PageScale.h"
#include "ProblemRecording.h"
#include "ProblemReporter.h"
#include "GestureSettings.h"
#include "SidebarOpacity.h"
#include "SqliteSessionStore.h"
#include "KitTheme.h"
#include "MediaAnnouncer.h"
#include "FileChooser.h"
#include "PagePrinter.h"
#include "PaymentCards.h"
#include "ProbeClock.h"
#include "ProcessResources.h"
#include "QtPageGlide.h"
#include "TelemetrySampler.h"
#include "RuntimeSecurity.h"
#include "SavedDownload.h"
#include "SoundingTabs.h"
#include "SystemNotifier.h"
#include "Quickshell.h"
#include "InputOrigin.h"
#include "PrimaryHold.h"
#include "SpaceSwipe.h"
#include "WindowSwipe.h"
#include "Scenes.h"
#include "SystemClipboard.h"
#include "ThemeController.h"
#include "WindowAppId.h"
#include "WindowManager.h"

#include <QColor>
#include <QCoreApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QPointingDevice>
#include <QQmlContext>
#include <QDir>
#include <QDateTime>
#include <QDesktopServices>
#include <QFile>
#include <QFontDatabase>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>
#include <QQuickStyle>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QUuid>
#ifdef Q_OS_LINUX
#include <QDBusConnection>
#endif
#include <QPointer>
#include <QUrl>
#include <QWindow>
#include <QtQuickTest/quicktest.h>

#include <algorithm>
#include <functional>
#include <memory>

namespace {

// A run by hand reaches the desktop it runs on through its session bus, and
// the desktop's file chooser portal opens a window there that outlives the
// suite (#894). The suite takes the bus away before Qt starts, as ctest
// does, and Qt's own dialogs are kept off the portal as well.
const bool g_cutOffFromTheDesktop = [] {
    qputenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/omaweb");
    qputenv("QT_NO_XDG_DESKTOP_PORTAL", "1");
    return true;
}();

// The seeded lists, fetched from the fixtures in `tests/ui/filter-lists` rather
// than from easylist.to, so a suite's list check never leaves the machine
// (#614). The blocker reads these from its settings as it would a reader's: the
// same ids and titles as the seeded lists, never fetched, so the check it runs
// five seconds after it starts fetches, compiles and swaps them in.
void writeFixtureSubscriptions(const QString &dataRoot)
{
    QJsonArray subscriptions;
    for (const auto &[id, title] :
        {std::pair {QStringLiteral("easylist"), QStringLiteral("EasyList")},
            std::pair {QStringLiteral("easyprivacy"), QStringLiteral("EasyPrivacy")}}) {
        subscriptions.append(QJsonObject {
            {QStringLiteral("id"), id},
            {QStringLiteral("title"), title},
            {QStringLiteral("source"), QStringLiteral("https://easylist.to/")},
            {QStringLiteral("license"), QStringLiteral("fixture")},
            {QStringLiteral("updateAddress"),
                QUrl::fromLocalFile(
                    QStringLiteral(OMAWEB_FILTER_LIST_FIXTURES_PATH "/%1.txt").arg(id))
                    .toString()},
            {QStringLiteral("updateStatus"), QStringLiteral("not updated")},
            {QStringLiteral("enabled"), true},
        });
    }
    const auto directory = QDir(dataRoot).filePath(QStringLiteral("content-blocking"));
    QDir().mkpath(directory);
    QFile file(QDir(directory).filePath(QStringLiteral("settings.json")));
    if (!file.open(QIODevice::WriteOnly)) {
        qFatal("Could not write the fixture subscriptions to %s", qPrintable(file.fileName()));
    }
    file.write(QJsonDocument(QJsonObject {
                                 {QStringLiteral("version"), 1},
                                 {QStringLiteral("seeded"), true},
                                 {QStringLiteral("subscriptions"), subscriptions},
                             })
            .toJson());
}

// A search engine's suggest endpoint on loopback, for the Omnibar's Engine
// suggestion rows to be asked for and answered without the network.
class SuggestServerProbe final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE QString suggestUrl() { return server().suggestUrl(); }
    Q_INVOKABLE int requestCount() { return static_cast<int>(server().requests().size()); }
    Q_INVOKABLE QString lastTarget()
    {
        return server().requests().isEmpty()
            ? QString {}
            : QString::fromUtf8(server().requests().constLast().target);
    }
    Q_INVOKABLE void answer(const QString &body) { server().body = body.toUtf8(); }

private:
    // Built on first use rather than with the harness, which exists before
    // the application's event loop does and so could not accept a socket.
    omaweb::test::SuggestServer &server()
    {
        if (!m_server) {
            m_server = std::make_unique<omaweb::test::SuggestServer>();
        }
        return *m_server;
    }

    std::unique_ptr<omaweb::test::SuggestServer> m_server;
};

class SyncLauncherProbe final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QObject *controller READ controller CONSTANT)
    Q_PROPERTY(QString errorMessage READ errorMessage CONSTANT)
    Q_PROPERTY(bool configured READ configured CONSTANT)

public:
    QObject *controller() const { return nullptr; }
    QString errorMessage() const { return {}; }
    bool configured() const { return false; }
    Q_INVOKABLE bool load() { return false; }
};

// The desktop's default-browser setting, which a test sets for itself. It
// starts as a desktop that offers no way to ask for it answers: the real one
// runs `xdg-settings` on the host, which would make the settings page under
// test draw whatever this machine says. It counts how often the page asks
// again.
class DefaultBrowserProbe final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available MEMBER m_available NOTIFY changed)
    Q_PROPERTY(bool known MEMBER m_known NOTIFY changed)
    Q_PROPERTY(bool isDefault MEMBER m_isDefault NOTIFY changed)
    Q_PROPERTY(int refreshes READ refreshes NOTIFY changed)

public:
    int refreshes() const { return m_refreshes; }
    Q_INVOKABLE bool makeDefault() { return false; }
    Q_INVOKABLE void refresh()
    {
        ++m_refreshes;
        emit changed();
    }

signals:
    void changed();

private:
    bool m_available = false;
    bool m_known = false;
    bool m_isDefault = false;
    int m_refreshes = 0;
};

// What the shell's `buildStage` context property says, which a test sets the way
// an engine's build would have: through the property Main.qml reads, so the
// text reaches About by the path a build's does.
class BuildStageProbe final : public QObject {
    Q_OBJECT

public:
    explicit BuildStageProbe(QQmlContext *context)
        : m_context(context)
    {
    }
    Q_INVOKABLE void show(const QString &text)
    {
        m_context->setContextProperty(QStringLiteral("buildStage"), text);
    }
    Q_INVOKABLE void offerDefaultBrowser(bool offered)
    {
        m_context->setContextProperty(QStringLiteral("defaultBrowserOffered"), offered);
    }

private:
    QQmlContext *m_context;
};

// The desktop's reduced-motion preference, which a test sets for itself rather
// than asking whatever desktop runs the suite.
class SystemMotionProbe final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool reduced MEMBER m_reduced NOTIFY reducedChanged)

signals:
    void reducedChanged();

private:
    bool m_reduced = false;
};

// The engine's side of Secure DNS: whether it took the resolver it was given.
// A test says it did not, which a real engine does for a template Chromium's
// own parser refuses.
class EngineSecureDnsProbe final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool applied MEMBER m_applied NOTIFY appliedChanged)

signals:
    void appliedChanged();

private:
    bool m_applied = true;
};

// A page's icon as a web engine's icon store hands it over: an image provider
// the QML engine already has. The id names the icon's colour.
class ColourIcons final : public QQuickImageProvider {
public:
    ColourIcons()
        : QQuickImageProvider(QQuickImageProvider::Image)
    {
    }

    QImage requestImage(const QString &id, QSize *size, const QSize &) override
    {
        QImage icon(16, 16, QImage::Format_ARGB32);
        icon.fill(QColor(id));
        if (size) {
            *size = icon.size();
        }
        return icon;
    }
};

// A favicon on disk for the tests that check what colour a site's chip takes.
// A mark on a transparent plate is the shape a real favicon has.
QUrl writeFavicon(const QString &path, const QColor &mark)
{
    QImage icon(32, 32, QImage::Format_ARGB32);
    icon.fill(Qt::transparent);
    QPainter painter(&icon);
    painter.setPen(Qt::NoPen);
    painter.setBrush(mark);
    painter.drawRect(6, 6, 20, 20);
    painter.end();
    return icon.save(path) ? QUrl::fromLocalFile(path) : QUrl {};
}

// What a test needs to read an image the browser wrote: its size, one pixel,
// and the files in a directory of the harness's own.
class ImageProbe final : public QObject {
    Q_OBJECT

public:
    explicit ImageProbe(QString root)
        : m_root(std::move(root))
    {
    }

    Q_INVOKABLE QString directory(const QString &name) const
    {
        const QDir root(m_root);
        root.mkpath(name);
        return root.filePath(name);
    }
    Q_INVOKABLE QStringList files(const QString &directory) const
    {
        return QDir(directory).entryList(QDir::Files, QDir::Name);
    }
    Q_INVOKABLE QSize size(const QString &path) const { return QImage(path).size(); }
    Q_INVOKABLE QColor pixel(const QString &path, int x, int y) const
    {
        return QImage(path).pixelColor(x, y);
    }
    // Writes a favicon of one colour under the harness's own directory and
    // answers its address, the same each time the name is.
    Q_INVOKABLE QUrl favicon(const QString &name, const QColor &mark) const
    {
        return writeFavicon(QDir(m_root).filePath(name), mark);
    }

private:
    QString m_root;
};

// The shape a window asks the compositor for. QML reads an item's cursorShape
// but not which item's cursor won, and that is the window's.
class CursorProbe final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE int shape(QWindow *window) const { return window->cursor().shape(); }
};

// A wheel event as Wayland sends a touchpad's or a wheel's, which QtTest's
// `mouseWheel` cannot: pixel deltas, a scroll phase, the system as the source
// of a touchpad's, and a timestamp the test chooses, so a flick's speed is the
// one the test meant whatever the machine's load.
class WheelProbe final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE void send(QQuickItem *item, qreal x, qreal y, int pixelX, int pixelY, int angleX,
        int angleY, int phase, bool fromTouchpad, double timestamp) const
    {
        auto *window = item->window();
        const auto scenePoint = item->mapToScene(QPointF(x, y));
        QWheelEvent event(scenePoint, window->mapToGlobal(scenePoint), QPoint(pixelX, pixelY),
            QPoint(angleX, angleY), Qt::NoButton, Qt::NoModifier,
            static_cast<Qt::ScrollPhase>(phase), false,
            fromTouchpad ? Qt::MouseEventSynthesizedBySystem : Qt::MouseEventNotSynthesized);
        event.setTimestamp(static_cast<quint64>(timestamp));
        QCoreApplication::sendEvent(window, &event);
    }
};

// A swipe of several fingers as Qt's Wayland plugin hands one to the window: a
// begin, a pan for each movement, and an end. The offscreen platform has no
// touchpad, so the events are sent as the plugin would send them. Answers
// whether the window took the swipe rather than leave it to the item under
// the pointer.
class GestureProbe final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE bool swipe(QQuickItem *item, int fingers, qreal dx, int steps) const
    {
        auto *window = item->window();
        const auto point = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        const auto send = [&](Qt::NativeGestureType type, QPointF delta, quint64 at) {
            QNativeGestureEvent event(
                type, &m_touchpad, fingers, point, point, window->mapToGlobal(point), 0, delta);
            event.setTimestamp(at);
            QCoreApplication::sendEvent(window, &event);
            return event.isAccepted();
        };
        m_clock += 1000;
        const bool taken = send(Qt::BeginNativeGesture, {}, m_clock);
        for (int step = 0; step < steps; ++step) {
            m_clock += 50;
            send(Qt::PanNativeGesture, QPointF(dx, 0), m_clock);
        }
        send(Qt::EndNativeGesture, {}, ++m_clock);
        return taken;
    }

private:
    QPointingDevice m_touchpad {QStringLiteral("probe touchpad"), 2,
        QInputDevice::DeviceType::TouchPad, QPointingDevice::PointerType::Finger,
        QInputDevice::Capability::Position, 5, 0};
    mutable quint64 m_clock = 0;
};

// What the desktop is asked to open. The offscreen platform has no desktop to
// ask, so a local file or folder handed to it is kept here instead.
class DesktopProbe final : public QObject {
    Q_OBJECT

public:
    DesktopProbe() { QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "open"); }
    ~DesktopProbe() override { QDesktopServices::unsetUrlHandler(QStringLiteral("file")); }
    Q_INVOKABLE QStringList opened() const { return m_opened; }

public slots:
    void open(const QUrl &url) { m_opened.append(url.toLocalFile()); }

private:
    QStringList m_opened;
};

// The window losing the keyboard to another one. The offscreen platform has no
// other window to hand it to, so the event the compositor's would cause is sent.
class WindowFocusProbe final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE void deactivate(QWindow *window) const
    {
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(window, &deactivate);
    }
};

// A browser key the reader moves in their keybindings file, and the keymap
// reading the file again as it does after a Sync.
class KeymapProbe final : public QObject {
    Q_OBJECT

public:
    KeymapProbe(omaweb::KeyboardNavigation *keymap, QString path)
        : m_keymap(keymap)
        , m_path(std::move(path))
    {
    }
    Q_INVOKABLE bool rebind(const QString &from, const QString &to)
    {
        QFile file(m_path);
        if (!file.open(QIODevice::ReadOnly)) {
            return false;
        }
        auto configuration = QJsonDocument::fromJson(file.readAll()).object();
        file.close();
        auto browser = configuration.value(QStringLiteral("browser")).toObject();
        if (!browser.contains(from)) {
            return false;
        }
        browser.insert(to, browser.take(from));
        configuration.insert(QStringLiteral("browser"), browser);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return false;
        }
        file.write(QJsonDocument(configuration).toJson());
        file.close();
        return m_keymap->reload();
    }

private:
    omaweb::KeyboardNavigation *m_keymap;
    QString m_path;
};

// The application's release watch, which these tests never let ask GitHub. It
// announces no release, and counts the windows that ask it for the notes of an
// upgrade. Where they open, and that they open once, is tst_releasewatch's.
class ReleaseWatchProbe final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool checkEnabled READ checkEnabled WRITE setCheckEnabled NOTIFY changed)
    Q_PROPERTY(bool announcing READ announcing CONSTANT)
    Q_PROPERTY(QString release READ release CONSTANT)
    Q_PROPERTY(QString instruction READ instruction CONSTANT)
    Q_PROPERTY(QUrl notes READ notes CONSTANT)
    Q_PROPERTY(int asked READ asked)

public:
    bool checkEnabled() const { return false; }
    void setCheckEnabled(bool) { }
    bool announcing() const { return false; }
    QString release() const { return {}; }
    QString instruction() const { return {}; }
    QUrl notes() const { return {}; }
    int asked() const { return m_asked; }
    Q_INVOKABLE void dismiss() { }
    Q_INVOKABLE QUrl openUpgradeNotes()
    {
        ++m_asked;
        return {};
    }

signals:
    void changed();

private:
    int m_asked = 0;
};

// An Agent Space, which only the Agent socket makes in the browser.
class AgentSpaceProbe final : public QObject {
    Q_OBJECT

public:
    explicit AgentSpaceProbe(omaweb::BrowserController *browser)
        : m_browser(browser)
    {
    }
    Q_INVOKABLE QString create(const QString &name, const QString &creator, bool temporary)
    {
        return m_browser->createAgentSpace(name, creator, temporary);
    }

private:
    omaweb::BrowserController *m_browser;
};

// Sync bringing in another machine's state: it writes the store the way Sync's
// apply does, through a connection of its own, then hands the browser the
// same refresh.
class SyncApplyProbe final : public QObject {
    Q_OBJECT

public:
    SyncApplyProbe(omaweb::BrowserController *browser, QString dataRoot)
        : m_browser(browser)
        , m_dataRoot(dataRoot)
        , m_exchange(browser, nullptr, nullptr, std::move(dataRoot), QString {})
    {
    }
    // Whether the store holds the tabs of the Space on show as the window
    // has them. The browser writes them a moment after they change, and Sync
    // applies only once they are written.
    Q_INVOKABLE bool tabsWritten() const
    {
        omaweb::SqliteSessionStore store(m_dataRoot);
        if (!store.open()) {
            return false;
        }
        const auto stored = store.loadTabs(m_browser->activeSpaceId());
        const auto *shown = m_browser->tabs();
        if (stored.size() != shown->rowCount()) {
            return false;
        }
        for (int row = 0; row < shown->rowCount(); ++row) {
            const auto index = shown->index(row, 0);
            if (stored.at(row).id != shown->data(index, omaweb::TabListModel::IdRole).toString()
                || stored.at(row).url
                    != shown->data(index, omaweb::TabListModel::UrlRole).toUrl()) {
                return false;
            }
        }
        return true;
    }
    // A Space made on the other machine, which leaves every tab here as it
    // was. Answers the new Space's id, or nothing if the store refused it.
    Q_INVOKABLE QString applySpace(const QString &name)
    {
        omaweb::SqliteSessionStore store(m_dataRoot);
        omaweb::SpaceState space;
        space.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        space.name = name;
        space.color = omaweb::spaceColourNames().constFirst();
        if (!store.open() || !store.saveSpace(space)) {
            return {};
        }
        m_exchange.refresh(omaweb::BrowserStateSection::Browser);
        return space.id;
    }
    // A tab the reader took to another address on the other machine.
    Q_INVOKABLE bool applyTabAddress(const QString &spaceId, const QString &tabId, const QUrl &url)
    {
        return applyTabs(spaceId, [&](QVector<omaweb::TabState> &tabs) {
            const auto tab = std::ranges::find(tabs, tabId, &omaweb::TabState::id);
            if (tab == tabs.end()) {
                return false;
            }
            tab->url = url;
            return true;
        });
    }
    // A tab the reader closed on the other machine.
    Q_INVOKABLE bool applyTabClosed(const QString &spaceId, const QString &tabId)
    {
        return applyTabs(spaceId, [&](QVector<omaweb::TabState> &tabs) {
            return tabs.removeIf([&](const omaweb::TabState &tab) { return tab.id == tabId; }) == 1;
        });
    }

private:
    // The Space's tabs as the other machine left them, after `change`, which
    // answers whether it found what it was to change.
    bool applyTabs(
        const QString &spaceId, const std::function<bool(QVector<omaweb::TabState> &)> &change)
    {
        omaweb::SqliteSessionStore store(m_dataRoot);
        if (!store.open()) {
            return false;
        }
        auto tabs = store.loadTabs(spaceId);
        const auto active = std::ranges::find_if(tabs, &omaweb::TabState::active);
        const auto activeTabId = active == tabs.end() ? QString {} : active->id;
        if (!change(tabs) || !store.saveTabs(spaceId, tabs, activeTabId)) {
            return false;
        }
        m_exchange.refresh(omaweb::BrowserStateSection::Browser);
        return true;
    }

    omaweb::BrowserController *m_browser;
    QString m_dataRoot;
    omaweb::BrowserStateExchangeAdapter m_exchange;
};

// A request as the Agent socket hands it to the core, so a test reaches the
// window the way `omaweb run` does and reads the answer the CLI would.
class AgentSocketProbe final : public QObject {
    Q_OBJECT
    // The answers `send` has had so far, in the order they came.
    Q_PROPERTY(QVariantList replies READ replies NOTIFY repliesChanged)

public:
    explicit AgentSocketProbe(omaweb::AgentControl &control)
        : m_control(control)
    {
    }

    Q_INVOKABLE QVariantMap ask(const QVariantMap &request)
    {
        return m_control.answer(QJsonObject::fromVariantMap(request)).toVariantMap();
    }

    // A request answered later, by the page or by the reader, as a page verb
    // is.
    Q_INVOKABLE void send(const QVariantMap &request)
    {
        m_control.handle(QJsonObject::fromVariantMap(request), [this](const QJsonObject &answer) {
            m_replies.append(answer.toVariantMap());
            emit repliesChanged();
        });
    }

    QVariantList replies() const { return m_replies; }

signals:
    void repliesChanged();

private:
    omaweb::AgentControl &m_control;
    QVariantList m_replies;
};

} // namespace

namespace {

// The desktop's file chooser as the suite has it: it records what was asked
// and answers as a test says, so nothing in a run reaches the portal of the
// desktop the suite runs on (#894). `available` false is a desktop with no
// portal, where the picker opens Qt's own dialog.
class FileChooserStandIn final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available MEMBER available NOTIFY availableChanged)
    Q_PROPERTY(QVariantList asked READ asked NOTIFY askedChanged)
    Q_PROPERTY(int closes READ closes NOTIFY askedChanged)
    Q_PROPERTY(bool sessionBusReachable READ sessionBusReachable CONSTANT)

public:
    static FileChooserStandIn &instance()
    {
        static FileChooserStandIn standIn;
        return standIn;
    }

    bool available = false;

    QVariantList asked() const { return m_asked; }
    int closes() const { return m_closes; }
    bool sessionBusReachable() const
    {
#ifdef Q_OS_LINUX
        return QDBusConnection::sessionBus().isConnected();
#else
        return false;
#endif
    }

    void opened(QObject *chooser, const QVariantMap &question)
    {
        m_asked.append(question);
        m_open = chooser;
        emit askedChanged();
    }
    void closed(QObject *chooser, bool taken)
    {
        if (m_open != chooser) {
            return;
        }
        m_open = nullptr;
        if (taken) {
            ++m_closes;
            emit askedChanged();
        }
    }

    Q_INVOKABLE void reset()
    {
        available = false;
        m_asked.clear();
        m_closes = 0;
        emit availableChanged();
        emit askedChanged();
    }
    Q_INVOKABLE void choose(const QStringList &urls);
    Q_INVOKABLE void cancel();

signals:
    void availableChanged();
    void askedChanged();

private:
    QVariantList m_asked;
    int m_closes = 0;
    // The stand-in the picker currently holds a dialog open on, if any.
    QPointer<QObject> m_open;
};

// `omaweb::FileChooser` with no D-Bus behind it, under the name QML knows.
class StandInFileChooser : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)

public:
    explicit StandInFileChooser(QObject *parent = nullptr)
        : QObject(parent)
    {
    }
    ~StandInFileChooser() override { close(); }

    bool isOpen() const { return m_open; }

    Q_INVOKABLE bool ask(const QVariantMap &question, QWindow * = nullptr)
    {
        close();
        auto &standIn = FileChooserStandIn::instance();
        if (!standIn.available) {
            return false;
        }
        m_open = true;
        standIn.opened(this, question);
        emit openChanged();
        return true;
    }
    Q_INVOKABLE void close()
    {
        if (!m_open) {
            return;
        }
        m_open = false;
        FileChooserStandIn::instance().closed(this, true);
        emit openChanged();
    }

    void answer(const QList<QUrl> &urls)
    {
        if (!m_open) {
            return;
        }
        m_open = false;
        FileChooserStandIn::instance().closed(this, false);
        emit openChanged();
        if (urls.isEmpty()) {
            emit cancelled();
        } else {
            emit chosen(urls);
        }
    }

signals:
    void openChanged();
    void chosen(const QList<QUrl> &urls);
    void cancelled();

private:
    bool m_open = false;
};

void FileChooserStandIn::choose(const QStringList &urls)
{
    QList<QUrl> answer;
    for (const auto &url : urls) {
        answer.append(QUrl(url));
    }
    if (auto *chooser = qobject_cast<StandInFileChooser *>(m_open.data())) {
        chooser->answer(answer);
    }
}

void FileChooserStandIn::cancel() { choose({}); }

} // namespace

class UiTestSetup final : public QObject {
    Q_OBJECT

public slots:
    void qmlEngineAvailable(QQmlEngine *engine)
    {
        // The settings page's about section reads Qt.application.version, so the
        // test host has to carry the version the browser does.
        QCoreApplication::setApplicationVersion(QStringLiteral(OMAWEB_VERSION));
        omaweb::quickshell::installShim(*engine);
        omaweb::installStoredFavicons(*engine);
        if (!m_glide) {
            m_glide = std::make_unique<omaweb::QtPageGlide>();
        }
        engine->addImageProvider(QStringLiteral("omawebtesticon"), new ColourIcons);
        omaweb::registerBrowserController();
        omaweb::registerDownloads();
        omaweb::registerCssHighlighter();
        omaweb::registerFaviconTint();
        omaweb::registerFontSettings();
        omaweb::registerEngineCapabilities();
        omaweb::registerEngineBuild();
        omaweb::registerPageImages();
        omaweb::registerSystemClipboard();
        omaweb::registerInputOrigin();
        omaweb::registerPrimaryHold();
        omaweb::registerSpaceSwipe();
        omaweb::registerWindowSwipe();
        omaweb::registerScenes();
        omaweb::registerExternalProtocolHandler();
        omaweb::registerPagePrinter();
        qmlRegisterType<StandInFileChooser>("Omaweb", 1, 0, "FileChooser");
        qmlRegisterSingletonType<FileChooserStandIn>(
            "Omaweb", 1, 0, "FileChooserStandIn", [](QQmlEngine *, QJSEngine *) -> QObject * {
                auto &standIn = FileChooserStandIn::instance();
                QQmlEngine::setObjectOwnership(&standIn, QQmlEngine::CppOwnership);
                return &standIn;
            });
        omaweb::registerSystemNotifier();
        omaweb::registerSoundingTabs();
        omaweb::registerMediaAnnouncer();
        omaweb::registerProcessResources();
        omaweb::registerTelemetrySampler(&m_telemetry);
        omaweb::registerSavedDownload();
        omaweb::registerWindowAppId();
        qmlRegisterSingletonType<SystemMotionProbe>("Omaweb", 1, 0, "SystemMotion",
            [](QQmlEngine *, QJSEngine *) -> QObject * { return new SystemMotionProbe; });
        qmlRegisterSingletonType<DefaultBrowserProbe>("Omaweb", 1, 0, "DefaultBrowser",
            [](QQmlEngine *, QJSEngine *) -> QObject * { return new DefaultBrowserProbe; });
        m_runtimeSecurity = std::make_unique<omaweb::RuntimeSecurity>(
            omaweb::SandboxHost {}, omaweb::RuntimeSecurity::EngineBuild {});
        omaweb::registerRuntimeSecurity(m_runtimeSecurity.get());
        // A desktop that asked for no input method, so the chrome under test is
        // the ordinary one rather than one carrying a notice about this host.
        m_inputMethod = std::make_unique<omaweb::InputMethodReport>(omaweb::InputMethodHost {});
        omaweb::registerInputMethodReport(m_inputMethod.get());
        // A Finnish desktop that chose it with LANG, so the page's wording is read against a
        // locale it names rather than the machine the tests run on.
        m_localeReport = std::make_unique<omaweb::LocaleReport>(
            omaweb::LocaleChoice {QLocale(QStringLiteral("fi_FI")), QStringLiteral("LANG")},
            QStringList {QStringLiteral("English"), QStringLiteral("Suomi")});
        omaweb::registerLocaleReport(m_localeReport.get());
        m_dataRoot = std::make_unique<QTemporaryDir>();
        m_engineSuggestions = std::make_unique<omaweb::EngineSuggestions>(
            m_dataRoot->filePath(QStringLiteral("config")));
        // A config root of its own, so a test can save a search engine.
        m_browser = std::make_unique<omaweb::BrowserController>(
            omaweb::SpaceStorage(m_dataRoot->path(), QStringLiteral("mock")),
            m_dataRoot->filePath(QStringLiteral("config")));
        m_browser->setEngineSuggestions(m_engineSuggestions.get());
        // A keyring in memory: these tests never reach the desktop's.
        m_paymentCards = std::make_unique<omaweb::PaymentCards>(
            std::make_unique<omaweb::MemoryPaymentCardKeyring>());
        m_browser->setPaymentCards(m_paymentCards.get());
        writeFixtureSubscriptions(m_dataRoot->path());
        m_contentBlocker = std::make_unique<omaweb::ContentBlocker>(m_dataRoot->path());
        m_imageProbe = std::make_unique<ImageProbe>(m_dataRoot->filePath(QStringLiteral("images")));
        const auto keybindingsPath = m_dataRoot->filePath(QStringLiteral("keybindings.json"));
        QFile::copy(QStringLiteral(OMAWEB_DEFAULT_KEYBINDINGS_PATH), keybindingsPath);
        QFile::setPermissions(keybindingsPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        m_keyboardNavigation = std::make_unique<omaweb::KeyboardNavigation>(keybindingsPath);
        m_keymapProbe = std::make_unique<KeymapProbe>(m_keyboardNavigation.get(), keybindingsPath);
        m_theme = std::make_unique<omaweb::ThemeController>(QStringLiteral(OMAWEB_THEME_PATH));
        // A config root of its own, so a test can set a size and the reader's
        // configuration never learns of it.
        m_fontSettings = std::make_unique<omaweb::FontSettings>(
            m_dataRoot->filePath(QStringLiteral("config")), QFontDatabase::families());
        m_sidebarOpacity = std::make_unique<omaweb::SidebarOpacity>(
            m_dataRoot->filePath(QStringLiteral("config")));
        m_theme->followSidebarOpacity(m_sidebarOpacity.get());
        m_gestureSettings = std::make_unique<omaweb::GestureSettings>(
            m_dataRoot->filePath(QStringLiteral("config")));
        m_pageScale
            = std::make_unique<omaweb::PageScale>(m_dataRoot->filePath(QStringLiteral("config")));
        m_problemRecording = std::make_unique<omaweb::ProblemRecording>();
        m_problemReporter = std::make_unique<omaweb::ProblemReporter>(
            m_browser.get(), m_dataRoot->filePath(QStringLiteral("config")));
        m_problemReporter->setRecording(m_problemRecording.get());
        m_problemReporter->setPageScale(m_pageScale.get());
        m_problemReporter->setEngineVersions({QStringLiteral("Omaweb test")});
        // The machine's own programs are not asked: the report's sections are
        // checked in tst_agentcontrol, and this one only reaches the chrome.
        m_problemReporter->setRun([](const QString &, const QStringList &) { return QString(); });
        m_windowManager = std::make_unique<omaweb::WindowManager>();
        // A real choice under the throwaway config root, so a test can name a
        // resolver and read what the chrome says about it.
        m_secureDns
            = std::make_unique<omaweb::SecureDns>(m_dataRoot->filePath(QStringLiteral("config")));
        m_httpsOnly
            = std::make_unique<omaweb::HttpsOnly>(m_dataRoot->filePath(QStringLiteral("config")));
        m_pageDarkening = std::make_unique<omaweb::PageDarkening>(
            m_dataRoot->filePath(QStringLiteral("config")));
        m_siteStyles
            = std::make_unique<omaweb::SiteStyles>(m_dataRoot->filePath(QStringLiteral("config")));
        // Two Agents' lines, a minute apart, for the Agent activity page to
        // list and filter.
        m_agentActivity = std::make_unique<omaweb::AgentActivityLog>(
            m_dataRoot->filePath(QStringLiteral("agent-activity")));
        const auto now = QDateTime::currentMSecsSinceEpoch();
        m_agentActivity->record({.time = now - 60000,
            .agent = QStringLiteral("claude"),
            .spaceId = QStringLiteral("research-space"),
            .space = QStringLiteral("Research"),
            .tabId = QStringLiteral("research-tab"),
            .address = QStringLiteral("https://shop.example/login"),
            .verb = QStringLiteral("do"),
            .target = QStringLiteral("fill 7, click 9"),
            .outcome = QStringLiteral("ok")});
        m_agentActivity->record({.time = now,
            .agent = QStringLiteral("script"),
            .spaceId = QStringLiteral("errands-space"),
            .space = QStringLiteral("Errands"),
            .tabId = {},
            .address = {},
            .verb = QStringLiteral("open"),
            .target = QStringLiteral("https://errands.example/"),
            .outcome = QStringLiteral("refused")});
        engine->rootContext()->setContextProperty(QStringLiteral("browser"), m_browser.get());
        m_agentSpaceProbe = std::make_unique<AgentSpaceProbe>(m_browser.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("agentSpaceProbe"), m_agentSpaceProbe.get());
        m_syncApplyProbe = std::make_unique<SyncApplyProbe>(m_browser.get(), m_dataRoot->path());
        engine->rootContext()->setContextProperty(
            QStringLiteral("syncApplyProbe"), m_syncApplyProbe.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("agentActivity"), m_agentActivity.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("contentBlocker"), m_contentBlocker.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("keyboardNavigation"), m_keyboardNavigation.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineContentBlocker"), QVariant::fromValue<QObject *>(nullptr));
        // The lab runs no engine, so there is no third-party filter to attach.
        // Site information reads the gap off the adapter's capabilities.
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineCookiePolicy"), QVariant::fromValue<QObject *>(nullptr));
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineHeldDownloads"), QVariant::fromValue<QObject *>(nullptr));
        engine->rootContext()->setContextProperty(QStringLiteral("buildStage"), QString());
        m_buildStageProbe = std::make_unique<BuildStageProbe>(engine->rootContext());
        engine->rootContext()->setContextProperty(
            QStringLiteral("buildStageProbe"), m_buildStageProbe.get());
        // A process a test can name as a page's renderer and be sure is there.
        engine->rootContext()->setContextProperty(
            QStringLiteral("testProcessId"), QCoreApplication::applicationPid());
        engine->rootContext()->setContextProperty(QStringLiteral("theme"), m_theme.get());
        engine->rootContext()->setContextProperty(QStringLiteral("imageProbe"), m_imageProbe.get());
        engine->rootContext()->setContextProperty(QStringLiteral("cursorProbe"), &m_cursorProbe);
        engine->rootContext()->setContextProperty(QStringLiteral("wheelProbe"), &m_wheelProbe);
        engine->rootContext()->setContextProperty(QStringLiteral("gestureProbe"), &m_gestureProbe);
        engine->rootContext()->setContextProperty(QStringLiteral("desktopProbe"), &m_desktopProbe);
        engine->rootContext()->setContextProperty(
            QStringLiteral("windowFocusProbe"), &m_windowFocusProbe);
        engine->rootContext()->setContextProperty(
            QStringLiteral("keymapProbe"), m_keymapProbe.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("fontSettings"), m_fontSettings.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("sidebarOpacity"), m_sidebarOpacity.get());
        engine->rootContext()->setContextProperty(QStringLiteral("pageScale"), m_pageScale.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("gestureSettings"), m_gestureSettings.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("problemRecording"), m_problemRecording.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("problemReporter"), m_problemReporter.get());
        // A run without `--diagnose`. A test names the run's overrides on the
        // window it checks.
        engine->rootContext()->setContextProperty(
            QStringLiteral("diagnosticOverrides"), QStringList());
        // These tests run no engine, so there is nothing to draw a page's
        // fonts with; the page shows the controls and they reach nothing.
        engine->rootContext()->setContextProperty(
            QStringLiteral("pageFonts"), QVariant::fromValue<QObject *>(nullptr));
        engine->rootContext()->setContextProperty(QStringLiteral("syncLauncher"), &m_syncLauncher);
        // The tests draw the chrome without asking GitHub anything, so the
        // watch announces no release and the Release mark is not shown.
        engine->rootContext()->setContextProperty(QStringLiteral("releaseWatch"), &m_releaseWatch);
        engine->rootContext()->setContextProperty(
            QStringLiteral("globalPrivacyControl"), QVariant::fromValue<QObject *>(nullptr));
        engine->rootContext()->setContextProperty(
            QStringLiteral("webRtcPolicy"), QVariant::fromValue<QObject *>(nullptr));
        engine->rootContext()->setContextProperty(QStringLiteral("secureDns"), m_secureDns.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineSecureDns"), &m_engineSecureDns);
        engine->rootContext()->setContextProperty(QStringLiteral("httpsOnly"), m_httpsOnly.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("pageDarkening"), m_pageDarkening.get());
        engine->rootContext()->setContextProperty(QStringLiteral("siteStyles"), m_siteStyles.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineSuggestions"), m_engineSuggestions.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("suggestServer"), &m_suggestServer);
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineWebRtcPolicy"), QVariant::fromValue<QObject *>(nullptr));
        engine->rootContext()->setContextProperty(
            QStringLiteral("windowManager"), m_windowManager.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("engineViewSource"), QUrl(QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_URL)));
        engine->rootContext()->setContextProperty(QStringLiteral("engineProfileSource"),
            QUrl(QStringLiteral(OMAWEB_MOCK_ENGINE_PROFILE_URL)));
        engine->rootContext()->setContextProperty(
            QStringLiteral("iconFontSource"), QUrl(QStringLiteral(OMAWEB_ICON_FONT_URL)));
        // The mock engine reports no icon of its own here; the tests that care
        // about artwork set one themselves.
        engine->rootContext()->setContextProperty(
            QStringLiteral("mockFaviconUrls"), QVariantList {});
        engine->rootContext()->setContextProperty(QStringLiteral("colouredFaviconUrl"),
            writeFavicon(
                m_dataRoot->filePath(QStringLiteral("coloured.png")), QColor(0x2f, 0x5c, 0xe6)));
        engine->rootContext()->setContextProperty(QStringLiteral("colourlessFaviconUrl"),
            writeFavicon(m_dataRoot->filePath(QStringLiteral("colourless.png")), Qt::white));
        // The shim picks the Qt Quick Controls style the vendored kit needs; a
        // native style refuses the kit's replaced `background` and paints its
        // own. Reading the resolved name back is the only way QML can tell.
        engine->rootContext()->setContextProperty(
            QStringLiteral("controlsStyle"), QQuickStyle::name());
        m_probeClock = std::make_unique<omaweb::test::ProbeClock>();
        engine->rootContext()->setContextProperty(QStringLiteral("probeClock"), m_probeClock.get());
        // The core the browser answers the Agent socket with, with no config
        // root, so Allow agents is off as it is until the reader turns it on.
        m_agentControl = std::make_unique<omaweb::AgentControl>(m_browser.get(), QString());
        // `:ask` never opens a terminal on the machine running the tests: the
        // one it looks for is not there, which the chrome then reports.
        m_agentControl->setTerminalProgram(QStringLiteral("omaweb-test-no-terminal"));
        m_agentSocket = std::make_unique<AgentSocketProbe>(*m_agentControl);
        engine->rootContext()->setContextProperty(
            QStringLiteral("agentControl"), m_agentControl.get());
        engine->rootContext()->setContextProperty(
            QStringLiteral("agentSocket"), m_agentSocket.get());
        // The CRT road's key colours as the website draws them, which the
        // browser's road is held to (tests/scenes/crt-road-key-colours.mjs).
        QFile keyColours(QStringLiteral(OMAWEB_SCENE_KEY_COLOURS_PATH));
        if (keyColours.open(QIODevice::ReadOnly)) {
            engine->rootContext()->setContextProperty(QStringLiteral("crtRoadKeyColours"),
                QJsonDocument::fromJson(keyColours.readAll()).toVariant());
        } else {
            qWarning(
                "Could not read the road's key colours from %s", qPrintable(keyColours.fileName()));
        }
        engine->addImportPath(QStringLiteral(OMAWEB_UI_DIRECTORY));
        engine->addImportPath(QStringLiteral(OMAWEB_OMARCHY_IMPORT_PATH));
        m_kitTheme
            = std::make_unique<omaweb::KitTheme>(engine, m_theme.get(), m_fontSettings.get());
        engine->rootContext()->setContextProperty(QStringLiteral("kitTheme"), m_kitTheme.get());
    }

    void cleanupTestCase()
    {
        m_agentSocket.reset();
        m_agentControl.reset();
        m_probeClock.reset();
        m_kitTheme.reset();
        m_runtimeSecurity.reset();
        m_problemReporter.reset();
        m_problemRecording.reset();
        m_pageScale.reset();
        m_sidebarOpacity.reset();
        m_gestureSettings.reset();
        m_fontSettings.reset();
        m_theme.reset();
        m_windowManager.reset();
        m_agentSpaceProbe.reset();
        m_syncApplyProbe.reset();
        m_browser.reset();
        m_paymentCards.reset();
        m_engineSuggestions.reset();
        m_agentActivity.reset();
        m_contentBlocker.reset();
        m_secureDns.reset();
        m_httpsOnly.reset();
        m_pageDarkening.reset();
        m_siteStyles.reset();
        m_keymapProbe.reset();
        m_keyboardNavigation.reset();
        m_imageProbe.reset();
        m_dataRoot.reset();
    }

private:
    SyncLauncherProbe m_syncLauncher;
    CursorProbe m_cursorProbe;
    WheelProbe m_wheelProbe;
    GestureProbe m_gestureProbe;
    // The browser's own glide, which carries a touchpad scroll in the chrome on past the lift
    // as it does a page's. It watches the application's events, so it is made once there is one.
    std::unique_ptr<omaweb::QtPageGlide> m_glide;
    DesktopProbe m_desktopProbe;
    WindowFocusProbe m_windowFocusProbe;
    ReleaseWatchProbe m_releaseWatch;
    std::unique_ptr<BuildStageProbe> m_buildStageProbe;
    std::unique_ptr<QTemporaryDir> m_dataRoot;
    SuggestServerProbe m_suggestServer;
    std::unique_ptr<omaweb::EngineSuggestions> m_engineSuggestions;
    std::unique_ptr<omaweb::PageDarkening> m_pageDarkening;
    std::unique_ptr<omaweb::SiteStyles> m_siteStyles;
    std::unique_ptr<omaweb::PaymentCards> m_paymentCards;
    std::unique_ptr<omaweb::BrowserController> m_browser;
    std::unique_ptr<AgentSpaceProbe> m_agentSpaceProbe;
    std::unique_ptr<SyncApplyProbe> m_syncApplyProbe;
    std::unique_ptr<omaweb::AgentActivityLog> m_agentActivity;
    std::unique_ptr<omaweb::ContentBlocker> m_contentBlocker;
    std::unique_ptr<ImageProbe> m_imageProbe;
    std::unique_ptr<omaweb::SecureDns> m_secureDns;
    EngineSecureDnsProbe m_engineSecureDns;
    std::unique_ptr<omaweb::HttpsOnly> m_httpsOnly;
    std::unique_ptr<omaweb::KeyboardNavigation> m_keyboardNavigation;
    std::unique_ptr<KeymapProbe> m_keymapProbe;
    std::unique_ptr<omaweb::ThemeController> m_theme;
    std::unique_ptr<omaweb::FontSettings> m_fontSettings;
    std::unique_ptr<omaweb::SidebarOpacity> m_sidebarOpacity;
    std::unique_ptr<omaweb::GestureSettings> m_gestureSettings;
    std::unique_ptr<omaweb::PageScale> m_pageScale;
    std::unique_ptr<omaweb::ProblemRecording> m_problemRecording;
    std::unique_ptr<omaweb::ProblemReporter> m_problemReporter;
    std::unique_ptr<omaweb::KitTheme> m_kitTheme;
    std::unique_ptr<omaweb::WindowManager> m_windowManager;
    std::unique_ptr<omaweb::RuntimeSecurity> m_runtimeSecurity;
    omaweb::TelemetrySampler m_telemetry;
    std::unique_ptr<omaweb::InputMethodReport> m_inputMethod;
    std::unique_ptr<omaweb::LocaleReport> m_localeReport;
    std::unique_ptr<omaweb::test::ProbeClock> m_probeClock;
    std::unique_ptr<omaweb::AgentControl> m_agentControl;
    std::unique_ptr<AgentSocketProbe> m_agentSocket;
};

QUICK_TEST_MAIN_WITH_SETUP(omaweb_ui, UiTestSetup)

#include "tst_ui.moc"
