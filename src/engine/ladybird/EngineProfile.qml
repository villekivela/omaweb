import QtQuick

// A Space's browsing identity as Ladybird keeps it: its profile directory, and
// nothing else that the Qt engine's profile carries yet. Whatever the shell
// reads from a profile is here and inert, so a feature Ladybird cannot do
// reports nothing rather than failing.
QtObject {
    property string profilePath: ""
    property var engineContentBlocker: null
    property var engineCookiePolicy: null
    property var cookieController: null
    property string spaceId: ""
    readonly property bool thirdPartyCookiesBlocked: false
    property var siteDataEntries: []
    property var retainedDataEntries: []
    property var knownExtensions: []
    property var hostedExtensions: []
    property var untouchedCategories: []
    function resetOriginPermissions(origin) {
    }
    signal browsingDataCleared
    property string downloadDirectory: ""
    property bool acceptDownloads: false
    property var downloads: null
    property var downloadHolds: null
    property bool privateBrowsing: false
    property string downloadNamespace: ""
    property int activeDownloadCount: 0
    property bool downloadObserversConnected: false
    property bool notificationObserversConnected: false
    readonly property var profile: this
}
