#include "RunningBrowser.h"

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QEventLoop>
#include <QVariantMap>

namespace omaweb {
namespace {

    // The application's own name, which is the macOS bundle identifier as well,
    // so Omaweb is one identity on both platforms.
    //
    // The desktop entry is deliberately not named after it. Qt takes the desktop
    // file name as the Wayland app id and the X11 window class, and a desktop's
    // window rules are written against that, so the entry stays `omaweb` and the
    // freedesktop convention of naming it after the bus name is given up. That
    // costs `DBusActivatable`, which needs the two to match; the launcher runs
    // the command instead, and the process handles the handover itself.
    const auto kBusName = QStringLiteral("dev.omaweb.browser");
    const auto kObjectPath = QStringLiteral("/dev/omaweb/browser");
    const auto kInterface = QStringLiteral("org.freedesktop.Application");
    // Where the freedesktop interface carries a Wayland activation token.
    const auto kActivationToken = QStringLiteral("activation-token");
    // Omaweb's own key in the same platform data, asking for a Private window.
    // A flag beside the address rather than an action of its own, so the
    // address still travels as the standard `Open`: a browser that does not
    // know the flag opens the page in its ordinary window rather than losing
    // it, which is what an unknown action would do.
    const auto kPrivateWindow = QStringLiteral("dev.omaweb.private-window");

    // The freedesktop application interface rather than one of Omaweb's own.
    // Nothing here needs a private protocol, and answering the standard one
    // means the desktop can reach the browser the way it reaches any other
    // application.
    class ApplicationAdaptor final : public QDBusAbstractAdaptor {
        Q_OBJECT
        Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Application")

    public:
        explicit ApplicationAdaptor(RunningBrowser *browser)
            : QDBusAbstractAdaptor(browser)
            , m_browser(browser)
        {
        }

    public slots:
        void Activate(const QVariantMap &platformData)
        {
            if (wantsPrivateWindow(platformData)) {
                emit m_browser->privateWindowRequested({}, activationToken(platformData));
                return;
            }
            emit m_browser->activationRequested(activationToken(platformData));
        }

        void Open(const QStringList &uris, const QVariantMap &platformData)
        {
            const auto privateWindow = wantsPrivateWindow(platformData);
            auto openedPrivately = false;
            for (const auto &uri : uris) {
                // Whatever arrives here came from outside the browser, so it is
                // read exactly as strictly as a command line is.
                const QUrl url(uri, QUrl::StrictMode);
                if (!url.isValid() || url.isRelative()) {
                    continue;
                }
                // The Private window is the one that comes forward, so it takes
                // the token with the address.
                if (privateWindow) {
                    emit m_browser->privateWindowRequested(url, activationToken(platformData));
                    openedPrivately = true;
                } else {
                    emit m_browser->openRequested(url);
                }
            }
            if (privateWindow) {
                // Nothing here was an address, and the reader still asked for
                // the window.
                if (!openedPrivately) {
                    emit m_browser->privateWindowRequested({}, activationToken(platformData));
                }
                return;
            }
            // The link was opened from another app, which is the one on show,
            // and the reader wants to see the page.
            emit m_browser->activationRequested(activationToken(platformData));
        }

        void ActivateAction(
            const QString &name, const QVariantList &parameter, const QVariantMap &platformData)
        {
            Q_UNUSED(name)
            Q_UNUSED(parameter)
            // Omaweb's desktop entry declares no actions, so anything named here
            // is a caller guessing. Coming forward is the harmless reading.
            emit m_browser->activationRequested(activationToken(platformData));
        }

    private:
        static QString activationToken(const QVariantMap &platformData)
        {
            return platformData.value(kActivationToken).toString();
        }

        static bool wantsPrivateWindow(const QVariantMap &platformData)
        {
            return platformData.value(kPrivateWindow).toBool();
        }

        RunningBrowser *m_browser;
    };

} // namespace

RunningBrowser::RunningBrowser(QObject *parent)
    : RunningBrowser(Names {kBusName, kObjectPath}, parent)
{
}

RunningBrowser::RunningBrowser(const Names &names, QObject *parent)
    : QObject(parent)
    , m_names(names)
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        // No session bus is a desktop that cannot tell one launch from another.
        // Being the browser that answers is the only useful thing to be.
        return;
    }

    // The claim is the name, and taking it is what decides this. Registering
    // the object first means a later launch never finds the name owned by a
    // process that cannot yet answer on it.
    new ApplicationAdaptor(this);
    if (!bus.registerObject(m_names.objectPath, this)) {
        return;
    }
    m_primary = bus.registerService(m_names.busName);
}

RunningBrowser::~RunningBrowser()
{
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return;
    }
    if (m_primary) {
        bus.unregisterService(m_names.busName);
    }
    bus.unregisterObject(m_names.objectPath);
}

bool RunningBrowser::isPrimary() const { return m_primary; }

RunningBrowser::HandOver RunningBrowser::handOver(
    const QUrl &url, bool privateWindow, std::chrono::milliseconds patience)
{
    if (m_primary) {
        return HandOver::NoBrowser;
    }
    auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        return HandOver::NoBrowser;
    }

    // An address to open, or nothing to open and a browser to come forward.
    const auto method = url.isValid() ? QStringLiteral("Open") : QStringLiteral("Activate");
    auto message
        = QDBusMessage::createMethodCall(m_names.busName, m_names.objectPath, kInterface, method);
    if (url.isValid()) {
        // Encoded, because the running browser parses it strictly: the decoded form of a link
        // with a space or a newline in its query is not an address to it, and
        // the link is dropped without a tab.
        message << QStringList {QString::fromLatin1(url.toEncoded())};
    }
    // The compositor gives the process it starts a token to come forward
    // with, and this process exits once it has handed over. The token goes to
    // the browser that will be on show, or the window stays behind the app the
    // link came from.
    QVariantMap platformData;
    if (const auto token = qEnvironmentVariable("XDG_ACTIVATION_TOKEN"); !token.isEmpty()) {
        platformData.insert(kActivationToken, token);
    }
    if (privateWindow) {
        platformData.insert(kPrivateWindow, true);
    }
    message << platformData;

    // A browser that dies fails the call at once, but one that lets go of the
    // name and is still shutting down never answers, so the name is watched as
    // well as the reply.
    QEventLoop waiting;
    QDBusServiceWatcher owner(m_names.busName, bus, QDBusServiceWatcher::WatchForUnregistration);
    QObject::connect(
        &owner, &QDBusServiceWatcher::serviceUnregistered, &waiting, &QEventLoop::quit);
    QDBusPendingCallWatcher reply(bus.asyncCall(message, static_cast<int>(patience.count())));
    QObject::connect(&reply, &QDBusPendingCallWatcher::finished, &waiting, &QEventLoop::quit);
    if (!reply.isFinished()) {
        waiting.exec();
    }
    if (reply.isFinished() && reply.reply().type() == QDBusMessage::ReplyMessage) {
        return HandOver::Taken;
    }
    // A call that timed out is not one the browser never got. It is in that
    // browser's queue, so sending it again would open the page twice. One it
    // refused is not, but a browser beside it would still share its profiles.
    return bus.interface()->isServiceRegistered(m_names.busName) ? HandOver::Unanswered
                                                                 : HandOver::NoBrowser;
}

} // namespace omaweb

#include "LinuxRunningBrowser.moc"
