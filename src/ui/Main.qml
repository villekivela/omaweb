import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import Omaweb
import Omaweb.Engine
import qs.Commons
import "DevicePixels.mjs" as DevicePixels
import "SpaceColour.mjs" as SpaceColour
import "SettingsAttention.mjs" as SettingsAttention

ApplicationWindow {
    id: window
    objectName: privateWindow ? "privateBrowserWindow" : "mainBrowserWindow"

    width: 1360
    height: 860
    minimumWidth: 840
    minimumHeight: 560
    color: "transparent"
    flags: Qt.platform.os === "osx" ? Qt.Window | Qt.ExpandedClientAreaHint | Qt.NoTitleBarBackgroundHint :
                                      Qt.Window | Qt.FramelessWindowHint
    topPadding: 0
    visible: true
    // The title names the Space as well as the page, so the bar and the
    // window switcher say which Space is on show without the sidebar giving
    // room to it. A Private window says only that it is one.
    title: window.privateWindow ? qsTr("Private — Omaweb") : qsTr("%1 — %2 — Omaweb").arg(
                                      window.windowBrowser.activeTitle).arg(
                                      window.windowBrowser.activeSpaceName)

    property var windowBrowser: browser
    readonly property var syncLauncherService: syncLauncher
    property bool privateWindow: false
    // False for a launch with --remote-debugging, which has no Private windows.
    property bool privateWindowsAvailable: windowManager.privateWindowsAvailable
    property string profilePathOverride: ""
    property var sharedEngineProfile: null
    property var colors: privateWindow ? privatePalette(theme.palette) : theme.palette
    property bool sidebarCollapsed: false
    // A deliberate pause at the window edge borrows the page for the sidebar
    // without changing whether the reader left it collapsed.
    property bool sidebarPeeked: false
    // The window edge the sidebar stands against, "left" or "right". The page,
    // the seam and the edge it peeks from follow it.
    property string sidebarSide: "left"
    // The desktop asking for no movement, which stills everything the chrome
    // would move, whatever started it.
    readonly property bool reducedMotion: SystemMotion.reduced
    // Whether what the chrome does next moves or arrives settled. The pointer's
    // actions move, so the eye can follow where something went; a key is a
    // decision already made, and its result is there at once.
    readonly property bool chromeEase: !window.reducedMotion && InputOrigin.pointer
    property bool useFavicons: true
    // A favicon is how a reader finds a tab without reading it, so it is shown
    // as the site drew it. Recolouring every mark to one hue takes away the one
    // thing telling them apart, however well it sits in a palette, so tinting
    // is the reader's to ask for rather than the default.
    property bool tintFavicons: false
    // Which icon the launcher shows: the package's, or the Omarchy theme's.
    // The browser applies it; the window only shows and saves the choice.
    property string appIcon: "black-and-white"
    // The reader owns the sidebar's width. It is clamped rather than free: too
    // narrow and a tab row stops being readable, too wide and the page it is
    // an outline of loses the window.
    readonly property real sidebarMinimumWidth: 220
    readonly property real sidebarMaximumWidth: Math.max(sidebarMinimumWidth, Math.min(560,
                                                                                       window.width
                                                                                       * 0.5))
    readonly property real sidebarDefaultWidth: 292
    property real sidebarWidth: sidebarDefaultWidth
    // The width the sidebar is drawn at, on the display's pixel grid, so the
    // page area beside it starts on a whole pixel at any scale.
    readonly property real sidebarDrawnWidth: DevicePixels.snap(sidebarWidth, devicePixelRatio)
    // Developer tools are docked to the right of the page they inspect, and the
    // reader owns that seam as they own the sidebar's. The floor is what the
    // inspector's own toolbar needs before its panels start collapsing.
    readonly property real developerToolsMinimumWidth: 320
    readonly property real developerToolsMaximumWidth: Math.max(developerToolsMinimumWidth, Math.min(
                                                                    920, window.width * 0.6))
    // Whether the reader asked for the Site style panel. It stands only where
    // their styles apply, so not in an Agent Space, and comes back with the
    // reader's Space. It stays open across navigation and tab switches.
    property bool siteStylePanelOpen: false
    readonly property bool siteStylesHere: window.readerSiteStyles !== null &&
                                           !window.agentSpaceOnShow
    // The command and the page menu offer the panel only for a page with a site
    // a style can be written for, which a Start page or an IPv6 address has not.
    readonly property bool siteStyleAvailable: window.siteStylesHere
                                               && window.readerSiteStyles.siteFor(
                                                   window.windowBrowser.activeUrl).length > 0
    readonly property bool siteStylePanelShown: window.siteStylePanelOpen && window.siteStylesHere
    readonly property int siteStylePanelWidth: 400
    readonly property real developerToolsDefaultWidth: 480
    property real developerToolsWidth: developerToolsDefaultWidth
    // The dock stands only for the tab on show, and only once the engine has
    // handed its inspector over. A Space being put away takes its pages off the
    // screen before the next Space's arrive, and the inspector goes with them
    // rather than hanging over an empty viewport.
    readonly property bool developerToolsOpen: window.windowBrowser.activeTabInspected
                                               && engineLoader.item !== null
                                               && engineLoader.developerToolsView !== null
    // An engine without an inspector leaves the command unavailable rather than
    // offering a dock nothing can fill.
    readonly property bool developerToolsAvailable: engineLoader.item !== null && (
                                                        engineLoader.item.capabilities
                                                        & EngineCapabilities.DeveloperTools) !== 0
    // The everyday page operations an engine may or may not have. Each is read
    // off the adapter itself, so a command Omaweb cannot carry out here is listed
    // and unavailable rather than doing nothing when it is run.
    readonly property bool findAvailable: engineLoader.item !== null && (
                                              engineLoader.item.capabilities
                                              & EngineCapabilities.PageFind) !== 0
    readonly property bool zoomAvailable: engineLoader.item !== null && (
                                              engineLoader.item.capabilities
                                              & EngineCapabilities.PageZoom) !== 0
    // Two halves have to hold: an engine that can render the page for printing,
    // and a desktop with a print dialog to answer.
    readonly property bool printingAvailable: engineLoader.item !== null && (
                                                  engineLoader.item.capabilities
                                                  & EngineCapabilities.Printing) !== 0
                                              && PagePrinter.available
    // A PDF the engine draws in its own sandbox, with find, zoom, print and
    // download inside it. An engine without one downloads the document, and
    // says so.
    readonly property bool inlinePdfViewingAvailable: engineLoader.item !== null && (
                                                          engineLoader.item.capabilities
                                                          & EngineCapabilities.InlinePdfViewing)
                                                      !== 0
    // The two halves of a site's security contract an engine can be missing,
    // and whether it keeps a Space's site data on disk at all. Site information
    // says which of its lines the engine cannot answer for rather than drawing
    // a reassuring blank.
    readonly property bool certificateDecisionsAvailable: engineLoader.item !== null && (
                                                              engineLoader.item.capabilities
                                                              & EngineCapabilities.CertificateDecisions)
                                                          !== 0
    // The certificate chain of the page on show, and whether the engine can
    // report the one a page arrived over rather than only one it refused.
    readonly property var certificateChain: engineLoader.item && engineLoader.item.certificateChain
                                            ? engineLoader.item.certificateChain : []
    readonly property bool pageCertificatesAvailable: engineLoader.item !== null && (
                                                          engineLoader.item.capabilities
                                                          & EngineCapabilities.PageCertificates)
                                                      !== 0
    readonly property bool thirdPartyCookieControlAvailable: engineLoader.item !== null && (
                                                                 engineLoader.item.capabilities
                                                                 & EngineCapabilities.ThirdPartyCookieControl)
                                                             !== 0
    readonly property bool siteDataOnDisk: engineLoader.item !== null && (
                                               engineLoader.item.capabilities
                                               & EngineCapabilities.PersistentProfiles) !== 0
    // The permission policies the core answers with, named here so nothing in
    // the interface compares against a bare number.
    readonly property int permissionRefused: 0
    readonly property int permissionAskedEachTime: 1
    readonly property int permissionRememberable: 2
    // How long a remembered answer lasts, said where the reader gives one.
    // Private windows share their answers in memory and lose them when the
    // last of them closes, so they cannot promise what a Space does.
    readonly property string permissionMemory: window.privateWindow ? qsTr(
                                                                          "kept until the last Private window closes") :
                                                                      qsTr("remembered for this Space only")
    // Bumped whenever the core's record of granted certificate exceptions
    // changes, and read by the state below so that the state follows it. A
    // binding cannot see into an invokable on its own.
    property int certificateExceptionGeneration: 0
    // Bumped when the engine reports it has finished clearing, so Site
    // information re-reads a size that has actually moved.
    property int siteDataGeneration: 0
    // Every third party this page has had refused, and every one it has been
    // allowed, as the rows the dialog offers.
    property var thirdPartyRows: []
    // What the connection to the page on show is, read off the engine drawing
    // it — and then contradicted where Omaweb knows better. An engine keeps an
    // accepted certificate for as long as its profile lives and offers no way
    // back, so once the reader has waived a check the engine stops reporting
    // it and starts calling the connection secure. Omaweb's own record of the
    // waiver is what keeps the address trigger honest about it.
    readonly property string connectionState: {
        const generation = window.certificateExceptionGeneration;
        const reported = engineLoader.item ? engineLoader.item.connectionState : "internal";
        if (reported === "internal" || generation < 0)
            return reported;
        return window.windowBrowser.certificateExceptionInEffect(window.windowBrowser.activeUrl)
                ? "certificate-error" : reported;
    }
    // The Secure DNS resolver that could not find the page on show, by the name
    // Settings gives it, or empty when the system looked the name up, which it
    // also does when the engine would not take the resolver.
    // Written when the failure arrives rather than bound, so that choosing
    // another resolver afterwards does not blame it for a page it never saw.
    property string lookupFailedBy: ""

    function noteLookupFailure() {
        const failed = !!engineLoader.item && engineLoader.item.lastLoadNameUnresolved === true && !
              !window.dnsResolver && window.dnsResolver.resolver !== "" && (
                  !window.engineDnsResolver || window.engineDnsResolver.applied);
        window.lookupFailedBy = failed ? window.dnsResolver.resolverTitle : "";
    }
    readonly property bool insecureContentBlocked: engineLoader.item === null
                                                   || engineLoader.item.insecureContentBlocked

    // No page to show: the tab on show is blank and no engine is drawing it.
    // That covers a resting Space and an `about:blank` the reader navigated to
    // — and leaves out the blank tab a page opened, which has its engine
    // already and is about to be a page.
    readonly property bool pagelessViewport: window.windowBrowser.activeTabBlank &&
                                             !engineLoader.item
    // The Omnibar over a page. The Start page's Omnibar is the same one at
    // rest, and is open whenever the Start page is on show.
    property bool omnibarOpen: false
    // A new-tab request over a page opens the Omnibar over it, heading to a
    // new tab, unless the reader asked for the Start page instead.
    property bool newTabShowsStartPage: false
    // Whether the sidebar ends its tab list in a "+ New tab" row.
    property bool sidebarNewTab: true
    // With that setting on, a new-tab request shows the Start page over the
    // page on show, which stays where it is until a destination is committed.
    property bool startPageSummoned: false
    // A new tab's Omnibar or Start page is open and nothing is committed yet.
    // The Start page that carries a committed destination while its page
    // loads is past that, so this is narrower than `startPageShown`.
    readonly property bool newTabStartPageWaits: (window.pagelessViewport
                                                  || window.startPageSummoned) &&
                                                 !window.settingsOpen && !window.historyOpen
    readonly property bool newTabAwaited: (window.omnibarOpen && omnibar.newTabIntent)
                                          || window.newTabStartPageWaits
    // A destination was committed from the Start page and the tab it went to
    // has not painted yet. The road is the loading state until it has, for up
    // to `startPageDriveLimit` milliseconds.
    property bool startPageDriving: false
    property string startPageDriveTabId: ""
    readonly property int startPageDriveLimit: 2000
    // The Space on show waits for its project's address to answer (`omaweb
    // dev` before the dev server is up). The road drives for as long as it
    // does, with no limit, since nothing is loading yet.
    readonly property bool projectAddressAwaited: window.windowBrowser.activeSpaceAwaitsAddress
                                                  === true
    // The Scene the Start page stands on, by its id: "crt-road", "night-sky",
    // "game-of-life", "vector-terrain", "radar", "hyperspace", "telemetry", or
    // "none" for the sidebar's fill. Local to this installation, like the Glance: Sync
    // carries neither.
    property string startPageScene: "crt-road"
    // Whether the Scene is shown through its CRT glass. Local the same way.
    property bool startPageGlass: true
    readonly property var startPageScenes: ["crt-road", "night-sky", "game-of-life",
        "vector-terrain", "radar", "hyperspace", "telemetry", "none"]
    // The Telemetry Scene's text size, "large" or "small", and the modules
    // the reader turned off. Local the same way.
    property string telemetryText: "large"
    property var telemetryHidden: []
    readonly property var telemetryModules: Scenes.parameters("telemetry").modules
    // The window whose Scene settings this one shows and changes: a Private
    // window keeps no preferences, so it follows the ordinary window's.
    readonly property var sceneSettingsWindow: window.privateWindow && window.opener
                                               ? window.opener : window

    // What a bar over the page blurs under its ground: the Start page or the
    // page on show, and nothing over a blank viewport. In a split the Start
    // page fills one pane, and the page host holds both.
    readonly property Item pageBarBackdropSource: window.windowBrowser.splitOnShow ? engineLoader :
                                                                                     window.startPageShown
                                                                                     ? startPage :
                                                                                       window.pagelessViewport
                                                                                       ? null : engineLoader
    readonly property bool startPageShown: (window.pagelessViewport || window.startPageSummoned
                                            || window.startPageDriving
                                            || window.projectAddressAwaited) &&
                                           !window.settingsOpen && !window.historyOpen
    readonly property bool omnibarShown: window.omnibarOpen || window.startPageShown
    // The application's release watch, named apart from the context property it
    // holds: a binding written `releaseWatch: releaseWatch` inside a component
    // that has a property of that name binds the property to itself.
    readonly property var releases: releaseWatch
    // The browser's Global Privacy Control, named apart from its context
    // property for the same reason.
    readonly property var privacyControl: globalPrivacyControl
    // Engine suggestions' setting, named apart from its context property
    // because the Omnibar and Settings each have a property of that name.
    readonly property var engineSuggestionSetting: engineSuggestions
    readonly property var webRtcAddressPolicy: webRtcPolicy
    readonly property var dnsResolver: secureDns
    readonly property var engineDnsResolver: engineSecureDns
    readonly property var engineWebRtcAddressPolicy: engineWebRtcPolicy
    // The reader's type and the engine adapter that draws pages in it, named
    // apart from their context properties for the same reason again.
    readonly property var readerFonts: fontSettings
    readonly property var readerSidebarOpacity: sidebarOpacity
    // What each touchpad swipe does, and how far every one goes before it acts.
    readonly property var readerGestures: gestureSettings
    readonly property real swipeDistance: window.readerGestures ? window.readerGestures.distance :
                                                                  120
    readonly property string pageSwipeAction: window.readerGestures
                                              ? window.readerGestures.pageAction :
                                                "back-and-forward"
    readonly property string sidebarSwipeAction: window.readerGestures
                                                 ? window.readerGestures.sidebarAction :
                                                   "switch-space"
    readonly property string threeFingerSwipeAction: window.readerGestures
                                                     ? window.readerGestures.threeFingerAction :
                                                       "switch-tab"
    readonly property var readerPageScale: pageScale
    // The Problem recording and the report (ADR 0068), named apart from their
    // context properties. A Private window records nothing.
    readonly property var recording: window.privateWindow ? null : problemRecording
    readonly property var reporter: problemReporter
    // The run's Diagnostic overrides, `<name>=<value>` each, which the strip
    // across the top of this window and every window it opens names.
    property var diagnosticOverrideNames: diagnosticOverrides
    readonly property var enginePageFonts: pageFonts
    // Which tabs have the find bar showing, by tab id. Find belongs to a tab,
    // so opening it on one page does not open it over the next — and a tab that
    // has been closed takes its entry with it rather than leaving the map to
    // grow for the life of the session.
    property var tabsShowingFind: ({})
    property bool findOpen: false
    // Fullscreen the reader asked for, which is not fullscreen a site asked
    // for. Keeping them apart is what lets a site hand the screen back without
    // taking the reader's own fullscreen with it.
    property bool browserFullscreen: false
    // The sidebar was showing when a site took the screen, so it comes back
    // when the screen does.
    property bool sidebarHiddenForFullscreen: false
    property string pendingMoveTabId: ""
    property string pendingMoveSpaceId: ""
    // The row the tab menu was opened on, and where it hangs. A menu is about
    // one tab, which is not always the tab on show.
    property string tabMenuTabId: ""
    // The Folder the tab menu is open on instead, whose row has no tab.
    property string tabMenuFolderId: ""
    property real tabMenuX: 0
    property real tabMenuY: 0
    property bool tabMenuOpen: false
    // The entries the open menu is offering, taken when it opens. A binding
    // would answer with the list it built the first time it was asked about a
    // row: the entries depend on whether the tab is pinned and kept active,
    // which the core answers as calls rather than as properties, so nothing
    // tells the binding to look again when either changes.
    property var tabMenuItems: []
    property var privateProfileHost: null
    // The window that opened this Private window, so it can be dropped from
    // that window's list once it closes. Empty in every other window.
    property var opener: null
    // A Private window is a browsing window in its own right, not a panel of
    // the window that opened it. Declaring one under another Window would give
    // it a transient parent, which a compositor reads as a dialog belonging to
    // the opener and floats out of the tiling. So a Private window is created
    // without a parent, and this list is what keeps it alive and closable.
    readonly property var privateWindows: []
    property var spaceProfileHost: null
    // Every Known extension Omaweb names, with the reader's answer and what is
    // on disk. Read rather than bound: a package arriving is a change to the
    // filesystem that nothing in QML is watching.
    property var knownExtensions: []
    // The Known extensions this window hosts: what the reader enabled, that is
    // actually on disk, and only where the engine can host one at all. A
    // Private window hosts none, whatever is enabled.
    readonly property var enabledExtensions: window.privateWindow ||
                                             !window.knownExtensionsAvailable ? [] :
                                                                                window.knownExtensions.filter(
                                                                                    entry => entry.enabled
                                                                                             && entry.installed)
    // What this window's Space is hosting right now. A window whose profile
    // host keeps none, which is every window of an engine that cannot host an
    // extension, reports an empty list rather than nothing.
    readonly property var hostedExtensions: window.spaceProfileHost
                                            && window.spaceProfileHost.hostedExtensions
                                            ? window.spaceProfileHost.hostedExtensions : []
    // Whether an extension can be hosted at all is a property of the build
    // rather than of a page: a Space at rest has no engine view to ask, and the
    // extension belongs to the profile, which is there first. The adapter
    // reports the same thing per view for the engine contract.
    readonly property bool knownExtensionsAvailable: EngineBuild.knownExtensions
    readonly property bool cnameUncloakingAvailable: EngineBuild.cnameUncloaking
    readonly property bool proceduralCosmeticFilteringAvailable:
        EngineBuild.proceduralCosmeticFiltering
    // Why the last package did not arrive, kept until the reader asks again.
    property string extensionFailure: ""
    // The menu the extension mark opens, and where it was asked from. The
    // rectangle is kept because the popup grows out of the mark, not out of
    // the menu row that chose it.
    property bool extensionMenuOpen: false
    property real extensionMenuX: 0
    property real extensionMenuY: 0
    property real extensionMenuTop: 0
    property rect extensionMenuOrigin: Qt.rect(0, 0, 0, 0)
    // One row per enabled Known extension, under the publisher's own mark. An
    // extension that is enabled and installed but has not come up in this
    // Space is listed rather than hidden, dimmed the way any row the keyboard
    // cannot land on is: a reader looking for it wants to see that it is there
    // and not running, rather than wonder where it went.
    readonly property var extensionMenuItems: window.enabledExtensions.map(function (entry) {
        return {
            "label": entry.name,
            "icon": entry.iconUrl,
            "enabled": window.hostedExtensions.some(item => item.key === entry.key),
            "key": entry.key
        };
    })
    // The menu the footer's count of the Spaces it left out opens, and those
    // Spaces, each drawn the way the footer draws it.
    property bool spaceOverflowMenuOpen: false
    property real spaceOverflowMenuX: 0
    property real spaceOverflowMenuY: 0
    property real spaceOverflowMenuTop: 0
    property var spaceOverflowMenuItems: []
    property var omnibarSuggestions: []
    // The latest Engine suggestion answer for the Omnibar's text, as the
    // browser gave it: the engine asked, the terms, and its proposals.
    property var omnibarEngineSuggestions: ({})
    // What the retained-tab list is showing. Rebuilt when the retained set
    // changes and while the list is open, because a renderer's memory
    // moves on its own and a number that never moves is worse than none.
    property var visibleRetainedTabs: []
    // What each Space's pages hold, by Space, while Settings is open.
    property var visibleSpaceMemory: ({})
    property var visibleSubscriptions: []
    property var pendingPermissionRequest: null
    property string pendingPermissionOrigin: ""
    property string pendingPermissionType: ""
    property var pendingPermissionResponder: null
    // The window's downloads, running and recorded, in one list that says
    // which is which. Callers bind to it; nothing refreshes it.
    readonly property var downloads: window.windowBrowser ? window.windowBrowser.downloads : null
    // Which engine profile started a download, keyed by the namespace its
    // runtime id begins with. Reaching an engine is the window's to do: the
    // list says which engine, and this says how to reach it.
    property var downloadHostsByNamespace: ({})
    readonly property var downloadQuestion: window.downloads ? window.downloads.question : ({})
    // A save-as question is a file dialog rather than a bar, so the bar opens
    // for every other kind.
    readonly property bool downloadQuestionOpen: window.downloadQuestion.token !== undefined
                                                 && window.downloadQuestion.disposition
                                                 !== BrowserController.SaveDownloadAs
    property bool settingsOpen: false
    // What Settings' button is marked for, read here because the mark is on
    // show before the page is built.
    readonly property bool settingsNeedAttention: SettingsAttention.needed(keyboardNavigation
                                                                           ? keyboardNavigation.errorMessage :
                                                                             "", InputMethodReport.available,
                                                                           !!window.readerSettings
                                                                           && window.readerSettings.needsAttention)
    property bool historyOpen: false
    property bool shortcutsOpen: false
    // A page's new-tab request opens a Glance over the page, unless the reader
    // has asked for tabs instead. One Glance at a time: the engine drawing its
    // page, and the tab it stands over, which is the tab it ends with.
    property bool glanceEnabled: true
    // Whether the reader's Spaces are drawn in their colours or in the muted
    // text colour. Local to the machine, as the Scene is.
    property bool spaceColours: true
    property var glanceEngine: null
    property string glanceTabId: ""
    // Whether the Glance on show is an extension's popup rather than a page.
    // A popup is a control, so it is not kept as a tab.
    property bool glanceIsExtension: false
    readonly property bool glanceOpen: glanceEngine !== null
    // What the outline draws of a Glance on the tab it stands over. An
    // extension's popup is not a page to keep, so it has no button.
    readonly property var glanceRow: glanceEngine !== null && !glanceIsExtension ? ({
                                                                                        "tabId": glanceTabId,
                                                                                        "iconUrl":
                                                                                        glanceEngine.pageIconUrl,
                                                                                        "url": glanceEngine.currentUrl,
                                                                                        "title": glanceEngine.pageTitle
                                                                                    }) : null
    // What the reader pointed at on the page, and the menu Omaweb draws for it.
    property var pageContext: null
    property var pageContextEngine: null
    property bool pageMenuOpen: false
    property real pageMenuX: 0
    property real pageMenuY: 0
    property var pageMenuActions: []
    // A page's own tooltip: the text, where the page asked for it, and which
    // engine at which page raised it. The last two are what keep a tooltip from
    // outliving what it describes, because a page that navigates or a tab the
    // reader leaves never says Hide.
    property var pageTooltipEngine: null
    property string pageTooltipText: ""
    property real pageTooltipX: 0
    property real pageTooltipY: 0
    property int pageTooltipGeneration: -1
    property bool pageTooltipOpen: false
    // The engine still entitled to the tooltip on show: null once the reader
    // has left the tab that raised it, so a Glance closing takes its tooltip.
    readonly property var pageTooltipHolder: window.inFront(window.pageTooltipEngine)
                                             ? window.pageTooltipEngine : null
    readonly property bool pageTooltipVisible: window.pageTooltipOpen && window.pageTooltipHolder
                                               && window.pageTooltipHolder.pageGeneration
                                               === window.pageTooltipGeneration
    property bool permissionOpen: false
    // A certificate failure the engine is holding a load for. Refusing is the
    // default and has already happened; what is decided here is only whether
    // Omaweb will offer the reader a way past this one.
    property var pendingCertificateFailure: ({})
    property string pendingCertificateFailureId: ""
    property var pendingCertificateResponder: null
    property bool certificateQuestionOpen: false

    // Site information, and the certificate its certificate detail shows when
    // the certificate question opened it: the chain the engine refused, as it
    // was when the reader asked to see it.
    property bool siteInformationOpen: false
    property var refusedCertificateChain: []
    property string refusedCertificateOrigin: ""
    // Whether the certificate question opened it, so closing it hands the
    // keyboard back to the question rather than the page.
    property bool siteInformationFromQuestion: false
    property var pendingBrowserPrompt: ({})
    property var pendingBrowserPromptResponder: null
    property string pendingBrowserPromptId: ""
    property string pendingBrowserPromptTabId: ""
    property bool browserPromptOpen: false
    property var browserPromptsByTab: ({})
    // A security key's request in progress: the page that made it and the step
    // the engine is on. A page makes one at a time, and only the page in front
    // of the reader may make one, so the window holds one.
    property var securityKeyResponder: null
    property string securityKeyRequestId: ""
    property var securityKeyStep: ({})
    // The tab whose page asked, or empty for an Auxiliary window's page, which
    // a tab switch in this window does not move.
    property string securityKeyTabId: ""
    property var pendingFileSelection: ({})
    property var pendingFileSelectionResponder: null
    property string pendingFileSelectionId: ""
    property string pendingFileSelectionTabId: ""
    property var pendingSaveEngine: null
    property string pendingSaveAction: ""
    property string pendingSaveTabId: ""
    property int pendingSaveGeneration: -1
    // One dialog is open at a time, so one panel serves them all and the
    // question it is asking is the only thing that changes.
    property string dialogMode: ""
    property string dialogSpaceId: ""
    property string dialogSpaceName: ""
    property var moveTargets: []

    function privatePalette(source) {
        const palette = Object.assign({}, source);
        palette.window = source.privateWindow;
        palette.windowOpaque = source.privateWindowOpaque;
        palette.sidebar = source.privateSidebar;
        palette.sidebarOpaque = source.privateSidebarOpaque;
        palette.sheet = source.privateSheet;
        palette.sheetOpaque = source.privateSheetOpaque;
        palette.overlay = source.privateOverlay;
        palette.overlayOpaque = source.privateOverlayOpaque;
        palette.surface = source.privateSurface;
        palette.surfaceHover = source.privateSurfaceHover;
        palette.mutedText = source.privateMutedText;
        palette.fieldText = source.privateFieldText;
        palette.border = source.privateBorder;
        palette.accent = source.privateAccent;
        return palette;
    }

    FontLoader {
        id: materialSymbols
        objectName: "materialSymbolsFont"
        source: iconFontSource
    }

    KeyMap {
        id: keymap
        configuration: keyboardNavigation
    }

    readonly property var commands: browserCommands
    readonly property var notifications: siteNotifications
    readonly property var profiles: spaceProfiles

    BrowserCommands {
        id: browserCommands
        objectName: "browserCommands"
        window: window
        browser: window.windowBrowser
        keymap: keymap
    }

    FilePicker {
        id: openFileDialog
        objectName: "openFileDialog"
        title: qsTr("Open file")
        nameFilters: [qsTr(
                "Web pages, text, images, and PDF (*.html *.htm *.txt *.png *.jpg *.jpeg *.gif *.webp *.svg *.pdf)")]
        onAccepted: function (urls) {
            window.openLocalFile(urls[0]);
        }
    }

    // A page's own chooser, for files, several files, a folder or a place to
    // save, as the page asked.
    FilePicker {
        id: pageFileDialog
        objectName: "pageFileDialog"
        title: mode === "folder" ? qsTr("Choose folder") : qsTr("Choose file")
        onAccepted: function (urls) {
            const files = [];
            for (let index = 0; index < urls.length; ++index)
                files.push(String(urls[index]));
            window.respondToFileSelection(files);
        }
        onRejected: window.respondToFileSelection([])
    }

    FilePicker {
        id: downloadTargetDialog
        objectName: "downloadTargetDialog"
        title: qsTr("Save download as")
        mode: "save"
        onAccepted: function (urls) {
            window.downloads.answer(true, window.localPath(urls[0]), 0);
        }
        onRejected: window.downloads.answer(false, "", 0)
    }

    FilePicker {
        id: downloadDirectoryDialog
        objectName: "downloadDirectoryDialog"
        title: qsTr("Download directory")
        mode: "folder"
        onAccepted: function (urls) {
            window.chooseDownloadDirectory(urls[0]);
        }
    }

    FilePicker {
        id: saveTargetDialog
        objectName: "saveTargetDialog"
        title: qsTr("Save as")
        mode: "save"
        onAccepted: function (urls) {
            window.completeTargetSave(urls[0]);
        }
        onRejected: window.forgetPendingSave()
    }

    function openCommandScope() {
        window.endStartPageDrive();
        omnibar.beginCommand();
        if (window.startPageShown) {
            omnibar.restart();
            return;
        }
        omnibarOpen = true;
    }

    // The Tab windows (ADR 0062), one for each tab the core lists as popped
    // out, by tab id. Each is kept for as long as its tab is listed and
    // follows what the core says of it, so a title or a strip changing does
    // not close and open the window again.
    property var tabWindows: ({})
    // The Tab window the reader was in last, which a command about "the Tab
    // window" from the main window means.
    property string lastTabWindowId: ""
    readonly property int tabWindowCount: Object.keys(window.tabWindows).length

    Component {
        id: tabWindowComponent
        TabWindow {}
    }

    // What the tests and the windows' own commands ask a Tab window of.
    function tabWindowFor(tabId) {
        return window.tabWindows[tabId] || null;
    }

    function reconcileTabWindows() {
        if (window.privateWindow)
            return;
        const listed = window.windowBrowser.tabWindows;
        const kept = ({});
        for (let index = 0; index < listed.length; ++index) {
            const entry = listed[index];
            let tabWindow = window.tabWindows[entry.tabId];
            if (tabWindow) {
                tabWindow.entry = entry;
            } else {
                tabWindow = tabWindowComponent.createObject(null, {
                                                                "entry": entry,
                                                                "browser": window.windowBrowser,
                                                                "engineHost": engineLoader,
                                                                "mainWindow": window,
                                                                "colors": Qt.binding(function () {
                                                                    return window.colors;
                                                                }),
                                                                "commands": browserCommands,
                                                                "keymap": keymap,
                                                                "iconFontFamily":
                                                                materialSymbols.name,
                                                                "spaceColours": Qt.binding(function (
                                                                    ) {
                                                                    return window.spaceColours;
                                                                }),
                                                                "useFavicons": Qt.binding(function (
                                                                    ) {
                                                                    return window.useFavicons;
                                                                }),
                                                                "tintFavicons": Qt.binding(function (
                                                                    ) {
                                                                    return window.tintFavicons;
                                                                }),
                                                                "glanceEnabled": Qt.binding(
                                                                                     function () {
                                                                                         return window.glanceEnabled;
                                                                                     }),
                                                                "diagnosticOverrideNames":
                                                                Qt.binding(function () {
                                                                    return window.diagnosticOverrideNames;
                                                                })
                                                            });
                if (!tabWindow)
                    continue;
                tabWindow.activeChanged.connect(function () {
                    if (tabWindow.active)
                        window.lastTabWindowId = tabWindow.tabId;
                });
                window.lastTabWindowId = entry.tabId;
            }
            kept[entry.tabId] = tabWindow;
        }
        // A tab no longer listed was put back, closed or deleted with its
        // Space. Its page, where it is still there, goes back to this window
        // before its Tab window goes.
        for (const tabId in window.tabWindows) {
            if (kept[tabId])
                continue;
            const leaving = window.tabWindows[tabId];
            leaving.release();
            leaving.close();
            leaving.destroy();
        }
        window.tabWindows = kept;
        if (!kept[window.lastTabWindowId])
            window.lastTabWindowId = Object.keys(kept).length > 0 ? Object.keys(kept)[0] : "";
    }

    // The tab a Tab window command names, or `fallback` where it names none.
    function namedTab(tabId, fallback) {
        return tabId && String(tabId).length > 0 ? String(tabId) : fallback;
    }

    // The tab on show, or the one named, out of this window and into one of
    // its own.
    function popOutTab(tabId) {
        const named = window.namedTab(tabId, window.windowBrowser.activeTabId);
        if (window.glanceOpen && named === window.windowBrowser.activeTabId)
            return false;
        return window.windowBrowser.popOutTab(named);
    }

    // Back to the sidebar, and shown there: the named tab, or the Tab window
    // the reader was in last.
    function putBackTab(tabId) {
        const named = window.namedTab(tabId, window.lastTabWindowId);
        const tabWindow = window.tabWindows[named];
        if (tabWindow) {
            tabWindow.putBack(true);
            return true;
        }
        return window.windowBrowser.putBackTab(named, true);
    }

    function toggleTabWindowStrip(tabId) {
        const named = window.namedTab(tabId, window.lastTabWindowId);
        const tabWindow = window.tabWindows[named];
        if (!tabWindow)
            return false;
        tabWindow.toggleStrip();
        return true;
    }

    Connections {
        target: window.privateWindow ? null : window.windowBrowser

        function onTabWindowsChanged() {
            window.reconcileTabWindows();
        }

        function onTabWindowRaiseRequested(tabId) {
            const tabWindow = window.tabWindows[tabId];
            if (tabWindow)
                tabWindow.bringForward();
        }
    }

    // Everything a row can be asked on its own. The ordinary rows and the pins
    // are offered different lists: a pin has no close and no rows below it, and
    // Keep active is a pin's setting alone.
    function tabMenuActionsFor(tabId) {
        if (tabId.length === 0)
            return [];
        // A marked row is asked for what the marked rows are asked together.
        if (sidebar.marks.count > 1 && sidebar.marks.has(tabId))
            return window.markedMenuActions();
        // A tab in a Tab window is still this Space's, and its row is asked
        // what any row is, except what would move it or show it here.
        const poppedOut = !window.privateWindow && window.windowBrowser.tabPoppedOut(tabId);
        if (window.windowBrowser.tabPinned(tabId)) {
            const keptActive = window.windowBrowser.tabKeepActive(tabId);
            return [
                        {
                            "label": qsTr("Duplicate tab"),
                            "command": "duplicate-tab"
                        },
                        {
                            "label": keptActive ? qsTr("Stop keeping active") : qsTr("Keep active"),
                            "command": "keep-tab-active"
                        },
                        {
                            "label": qsTr("Unpin tab"),
                            "command": "pin-tab",
                            "enabled": !poppedOut
                        },
                        window.tabWindowMenuAction(tabId),
                        {
                            "separator": true
                        },
                        {
                            "label": qsTr("Move to another Space"),
                            "command": "move-tab",
                            "enabled": !window.privateWindow && !poppedOut
                        }
                    ];
        }
        // A split's tab cannot be pinned until it is separated, so the entry
        // that would pin it gives way to the one that separates it. Any other
        // ordinary tab can be put beside the active one, or, if it is the
        // active one, be given a blank tab beside it. The entry stands even
        // when the active tab cannot take a partner, unavailable rather than
        // missing, so the reader learns why: they are on a pin, or already in
        // a split.
        const inSplit = window.windowBrowser.tabInSplit(tabId);
        const activeTabId = window.windowBrowser.activeTabId;
        const actions = [];
        actions.push({
                         "label": qsTr("Duplicate tab"),
                         "command": "duplicate-tab"
                     });
        if (inSplit) {
            actions.push({
                             "label": qsTr("Separate split view"),
                             "command": "separate-split"
                         });
        } else {
            actions.push({
                             "label": qsTr("Add split view"),
                             "command": "add-split",
                             "enabled": !poppedOut && (tabId === activeTabId || (
                                                           !window.windowBrowser.activeTabPinned &&
                                                           !window.windowBrowser.splitOnShow))
                         });
            actions.push({
                             "label": qsTr("Pin tab"),
                             "command": "pin-tab",
                             "enabled": !window.privateWindow && !poppedOut
                         });
        }
        if (!window.privateWindow)
            actions.push(window.tabWindowMenuAction(tabId));
        actions.push({
                         "label": qsTr("Move to another Space"),
                         "command": "move-tab",
                         "enabled": !window.privateWindow && !poppedOut
                     });
        if (window.windowBrowser.foldersAvailable) {
            actions.push({
                             "label": qsTr("New folder"),
                             "command": "folder-tab"
                         });
        }
        actions.push({
                         "separator": true
                     });
        actions.push({
                         "label": qsTr("Close other tabs"),
                         "command": "close-other-tabs"
                     });
        actions.push({
                         "label": qsTr("Close tabs below"),
                         "command": "close-tabs-below"
                     });
        actions.push({
                         "label": qsTr("Close tab"),
                         "command": "close-tab",
                         "destructive": true
                     });
        return actions;
    }

    // What the marked rows can be asked at once: a Private window has no pins
    // and no Spaces to offer.
    function markedMenuActions() {
        const count = sidebar.marks.count;
        const actions = [];
        if (!window.privateWindow) {
            actions.push({
                             "label": qsTr("Pin %1 tabs").arg(count),
                             "command": "pin-marked"
                         });
            if (window.windowBrowser.foldersAvailable) {
                actions.push({
                                 "label": qsTr("New folder with %1 tabs").arg(count),
                                 "command": "folder-marked"
                             });
            }
            actions.push({
                             "label": qsTr("Move %1 tabs to a Space").arg(count),
                             "command": "move-marked"
                         });
            actions.push({
                             "separator": true
                         });
        }
        actions.push({
                         "label": qsTr("Close %1 tabs").arg(count),
                         "command": "close-marked",
                         "destructive": true
                     });
        return actions;
    }

    // The marked tabs, and the marks let go: acting on them finishes the marking.
    function takeMarkedTabs() {
        const ids = sidebar.marks.ids.slice();
        sidebar.marks.clear();
        return ids;
    }

    // Closing asks nothing. If the tab on show is among them, the nearest
    // unmarked row below comes on show, or else the nearest above.
    function closeMarkedTabs() {
        const marks = sidebar.marks;
        const rows = sidebar.markRows();
        const shown = window.windowBrowser.activeTabId;
        // A Folder's tab is kept rather than open, so it is not fallen back on
        // from outside its Folder: the core brings a Space left with only those
        // to rest.
        const browser = window.windowBrowser;
        const unmarked = function (row) {
            return browser.tabFolder(row[0]) === browser.tabFolder(shown) && !row.some(function (
                id) {
                return marks.has(id);
            });
        };
        if (marks.has(shown)) {
            const at = rows.findIndex(function (row) {
                return row.indexOf(shown) >= 0;
            });
            const next = rows.slice(at + 1).find(unmarked) || rows.slice(0, Math.max(0, at)).reverse(
                      ).find(unmarked);
            if (next)
                window.windowBrowser.activateTab(next[0]);
        }
        for (const id of window.takeMarkedTabs())
            window.windowBrowser.closeTab(id);
    }

    // Each tab goes through the rule pinning already has: a split's tab is
    // separated first, and a tab in a Tab window is left where it is.
    function pinMarkedTabs() {
        const browser = window.windowBrowser;
        for (const id of window.takeMarkedTabs()) {
            if (browser.tabPoppedOut(id))
                continue;
            if (browser.tabInSplit(id))
                browser.separateSplit(id);
            browser.setTabPinned(id, true);
        }
    }

    // `x`, `m` and `p` while the sidebar holds the keyboard: they are about the
    // marked rows if there are any, and about the tab on show as ever if not.
    function actOnMarks(command) {
        if (window.actOnFolderRow(command))
            return true;
        if (!window.sidebarHoldsKeyboard || sidebar.marks.count === 0)
            return false;
        switch (command) {
        case "close-tab":
            window.closeMarkedTabs();
            return true;
        case "pin-tab":
            if (window.privateWindow)
                return false;
            window.pinMarkedTabs();
            return true;
        case "move-tab":
            window.requestMoveMarkedTabs();
            return true;
        }
        return false;
    }

    // A Folder's row has no page, so `x` and `p` have nothing to act on there,
    // `m` moves the Folder and `M` opens its menu.
    function actOnFolderRow(command) {
        const row = window.sidebarHoldsKeyboard ? sidebar.cursorRow() : null;
        if (!row || !row.isFolder)
            return false;
        switch (command) {
        case "close-tab":
        case "pin-tab":
            return true;
        case "move-tab":
            window.requestMoveFolder(row.folderRowId);
            return true;
        case "tab-menu":
            row.openMenu(0, row.height);
            return true;
        case "move-tab-up":
            window.windowBrowser.moveFolderBy(row.folderRowId, -1);
            return true;
        case "move-tab-down":
            window.windowBrowser.moveFolderBy(row.folderRowId, 1);
            return true;
        }
        return false;
    }

    // Pop out, or put back, whichever the row's tab can be asked.
    function tabWindowMenuAction(tabId) {
        if (window.windowBrowser.tabPoppedOut(tabId)) {
            return {
                "label": qsTr("Put back in the sidebar"),
                "command": "put-back-tab"
            };
        }
        return {
            "label": qsTr("Pop out into a window"),
            "command": "pop-out-tab",
            "enabled": window.windowBrowser.canPopOutTab(tabId) && !(window.glanceOpen && tabId
                                                                     === window.windowBrowser.activeTabId)
        };
    }

    // The Omnibar's way in: the menu belongs to the tab on show, and
    // hangs off that tab's row where there is a row on screen to hang it off.
    function openActiveTabMenu() {
        const row = sidebar.activeTabItem;
        if (!window.sidebarCollapsed && row && row.visible) {
            row.openMenu(0, row.height);
            return;
        }
        window.openTabMenu(window.windowBrowser.activeTabId, window.width / 2, window.height / 2);
    }

    function openFolderMenu(folderId, anchorX, anchorY) {
        window.tabMenuTabId = "";
        window.tabMenuFolderId = folderId;
        window.tabMenuItems = window.folderMenuActions();
        window.tabMenuX = anchorX;
        window.tabMenuY = anchorY;
        window.tabMenuOpen = true;
    }

    function folderMenuActions() {
        return [
                    {
                        "label": qsTr("Rename", "verb: give a Folder another name"),
                        "command": "rename-folder"
                    },
                    {
                        "label": qsTr("Unload tabs"),
                        "command": "unload-folder"
                    },
                    {
                        "label": qsTr("Move to Space"),
                        "command": "move-folder"
                    },
                    {
                        "separator": true
                    },
                    {
                        "label": qsTr("Close folder"),
                        "command": "close-folder",
                        "destructive": true
                    },
                    {
                        "label": qsTr("Remove folder"),
                        "command": "remove-folder"
                    }
                ];
    }

    function runFolderMenu(command) {
        const folderId = window.tabMenuFolderId;
        const browser = window.windowBrowser;
        switch (command) {
        case "rename-folder":
            window.dialogFolderId = folderId;
            window.dialogFolderName = browser.folderName(folderId);
            window.dialogMode = "rename-folder";
            break;
        case "unload-folder":
            browser.unloadFolder(folderId);
            break;
        case "move-folder":
            window.requestMoveFolder(folderId);
            break;
        case "close-folder":
            window.dialogFolderId = folderId;
            window.dialogFolderName = browser.folderName(folderId);
            window.dialogFolderTabs = browser.folderTabIds(folderId).length;
            window.dialogMode = "close-folder";
            break;
        case "remove-folder":
            browser.removeFolder(folderId);
            break;
        }
    }

    function openTabMenu(tabId, anchorX, anchorY) {
        window.tabMenuFolderId = "";
        window.tabMenuTabId = tabId;
        window.tabMenuItems = window.tabMenuActionsFor(tabId);
        window.tabMenuX = anchorX;
        window.tabMenuY = anchorY;
        window.tabMenuOpen = true;
    }

    // A menu row names the command the registry names, so the vocabulary is
    // one vocabulary. Every command here is about a named tab, and the ones the
    // registry states as being about the tab on show are given that tab first.
    function runTabMenu(index) {
        const action = window.tabMenuItems[index];
        const tabId = window.tabMenuTabId;
        window.tabMenuOpen = false;
        if (action && window.tabMenuFolderId.length > 0) {
            window.runFolderMenu(action.command);
            return;
        }
        if (!action || tabId.length === 0)
            return;
        switch (action.command) {
        case "duplicate-tab":
            window.windowBrowser.duplicateTab(tabId);
            break;
        case "close-other-tabs":
            window.windowBrowser.closeOtherTabs(tabId);
            break;
        case "close-tabs-below":
            window.windowBrowser.closeTabsBelow(tabId);
            break;
        case "close-tab":
            window.windowBrowser.closeTab(tabId);
            break;
        case "keep-tab-active":
            window.windowBrowser.setTabKeepActive(tabId, !window.windowBrowser.tabKeepActive(
                                                      tabId));
            break;
        case "add-split":
            // Both are about the row the menu was opened on and the tab on
            // show as it stands: pairing the row with the active tab, or
            // parting the row.
            window.windowBrowser.addSplit(tabId);
            break;
        case "separate-split":
            window.windowBrowser.separateSplit(tabId);
            break;
        case "pop-out-tab":
            window.popOutTab(tabId);
            break;
        case "put-back-tab":
            window.putBackTab(tabId);
            break;
        case "close-marked":
            window.closeMarkedTabs();
            break;
        case "pin-marked":
            window.pinMarkedTabs();
            break;
        case "move-marked":
            window.requestMoveMarkedTabs();
            break;
        case "folder-tab":
            window.requestNewFolder([tabId]);
            break;
        case "folder-marked":
            window.requestNewFolder(sidebar.marks.ids.slice());
            break;
        default:
            window.windowBrowser.activateTab(tabId);
            window.commands.run(action.command, -1);
        }
    }

    function refreshRetainedTabs() {
        window.visibleRetainedTabs = engineLoader.retainedTabReport();
        const memory = {};
        if (!window.privateWindow) {
            for (const space of window.telemetrySpaces())
                memory[space.spaceId] = space;
        }
        window.visibleSpaceMemory = memory;
    }

    // Unload Space: every page of the Space goes but what the reader is
    // using, and each tab loads again when it is next on show.
    function unloadSpace(spaceId) {
        window.windowBrowser.unloadSpace(spaceId);
        window.refreshRetainedTabs();
    }

    // Stopping one from the list is the same decision as the row's own Keep
    // active, made about a tab in a Space that is not on show — so the setting
    // is written to that Space's store rather than to the tab model, which
    // holds the Space the reader is looking at.
    function releaseRetainedTab(tabId) {
        window.windowBrowser.releaseRetainedTab(tabId);
        window.refreshRetainedTabs();
    }

    // The tabs the chooser is moving when it was opened for the marked rows,
    // and none when it was opened for the tab on show.
    property var movingTabIds: []
    onDialogModeChanged: if (window.dialogMode !== "move")
                             window.movingTabIds = []

    function requestMoveMarkedTabs() {
        if (privateWindow)
            return;
        window.requestMoveTab();
        window.movingTabIds = window.dialogMode === "move" ? sidebar.marks.ids.slice() : [];
    }

    function requestMoveTab() {
        window.movingTabIds = [];
        if (privateWindow)
            return;
        const spaces = window.windowBrowser.spaces;
        const targets = [];
        for (let row = 0; row < spaces.rowCount(); ++row) {
            const index = spaces.index(row, 0);
            const spaceId = spaces.data(index, Qt.UserRole + 1);
            if (spaceId === window.windowBrowser.activeSpaceId)
                continue;
            targets.push({
                             "id": spaceId,
                             "label": spaces.data(index, Qt.UserRole + 2)
                         });
        }
        window.moveTargets = targets;
        window.dialogMode = targets.length > 0 ? "move" : "";
    }

    // The Omnibar's way into a split: a chooser of the tabs a split
    // could still take, headed by a blank tab, which is what confirming with
    // nothing picked gives.
    property var splitTargets: []
    function requestAddSplit() {
        if (window.windowBrowser.activeTabPinned || window.windowBrowser.splitOnShow)
            return;
        const tabs = window.windowBrowser.tabs;
        const targets = [
                  {
                      "id": "",
                      "label": qsTr("New blank tab")
                  }
              ];
        const wanted = window.windowBrowser.splittableTabIds();
        for (let row = 0; row < tabs.rowCount(); ++row) {
            const index = tabs.index(row, 0);
            const tabId = tabs.data(index, Qt.UserRole + 1);
            if (wanted.indexOf(tabId) === -1)
                continue;
            targets.push({
                             "id": tabId,
                             "label": tabs.data(index, Qt.UserRole + 4),
                             "note": String(tabs.data(index, Qt.UserRole + 3)).replace(
                                         /^[a-z]+:\/\//, "")
                         });
        }
        window.splitTargets = targets;
        window.dialogMode = "split";
    }

    function requestMoveToSpace(spaceId) {
        const moving = window.movingTabIds;
        window.movingTabIds = [];
        if (moving.length > 0) {
            window.moveTabsToSpace(moving, spaceId);
            return;
        }
        const tabId = window.windowBrowser.activeTabId;
        engineLoader.checkForEditedFormState(function (hasEditedFormState) {
            window.windowBrowser.requestTabMoveToSpace(tabId, spaceId, hasEditedFormState);
        });
    }

    // The tab on show is asked about edited forms as it always is, and goes
    // last, so the others are not waiting on the answer.
    function moveTabsToSpace(tabIds, spaceId) {
        sidebar.marks.clear();
        const browser = window.windowBrowser;
        const shown = browser.activeTabId;
        for (const id of tabIds) {
            if (id !== shown)
                browser.requestTabMoveToSpace(id, spaceId, false);
        }
        if (tabIds.indexOf(shown) >= 0) {
            engineLoader.checkForEditedFormState(function (hasEditedFormState) {
                browser.requestTabMoveToSpace(shown, spaceId, hasEditedFormState);
            });
        }
    }

    // The Folder the dialog is about, and the tabs a new one will take.
    property string dialogFolderId: ""
    property string dialogFolderName: ""
    property int dialogFolderTabs: 0
    property var pendingFolderTabs: []

    function requestNewFolder(tabIds) {
        if (!window.windowBrowser.foldersAvailable)
            return;
        window.pendingFolderTabs = tabIds;
        window.dialogMode = "new-folder";
    }

    // The Spaces a Folder can go to, which leaves out an Agent's until it is
    // taken over.
    function requestMoveFolder(folderId) {
        const spaces = window.windowBrowser.spaces;
        const targets = [];
        for (let row = 0; row < spaces.rowCount(); ++row) {
            const index = spaces.index(row, 0);
            const spaceId = spaces.data(index, Qt.UserRole + 1);
            if (spaceId === window.windowBrowser.activeSpaceId || window.windowBrowser.agentSpace(
                        spaceId))
                continue;
            targets.push({
                             "id": spaceId,
                             "label": spaces.data(index, Qt.UserRole + 2)
                         });
        }
        window.moveTargets = targets;
        window.dialogFolderId = folderId;
        window.dialogMode = targets.length > 0 ? "move-folder" : "";
    }

    // As for a tab, the question is about the page on show.
    function moveFolderToSpace(folderId, spaceId) {
        const browser = window.windowBrowser;
        if (browser.tabFolder(browser.activeTabId) !== folderId) {
            browser.requestFolderMoveToSpace(folderId, spaceId, false);
            return;
        }
        engineLoader.checkForEditedFormState(function (hasEditedFormState) {
            browser.requestFolderMoveToSpace(folderId, spaceId, hasEditedFormState);
        });
    }

    function requestNewSpace() {
        if (!privateWindow)
            window.dialogMode = "new";
    }

    // The dialog Settings' × opens, for the Space on show. It names the Space
    // and asks for its name, so the command adds no confirmation of its own.
    function requestDeleteSpace() {
        const browser = window.windowBrowser;
        if (window.privateWindow || browser.spaces.rowCount() < 2)
            return false;
        window.dialogSpaceId = browser.activeSpaceId;
        window.dialogSpaceName = browser.activeSpaceName;
        window.dialogMode = "delete";
        return true;
    }

    function requestSettings() {
        window.historyOpen = false;
        window.settingsOpen = true;
    }

    // Settings follows the window's first frame rather than holding it back.
    Connections {
        target: window
        enabled: !settingsLoader.active

        function onFrameSwapped() {
            settingsLoader.active = true;
        }
    }

    // Builds the Settings page now if it has not been built yet, rather than
    // a piece at a time, and gives it back.
    function buildSettings() {
        settingsLoader.asynchronous = false;
        settingsLoader.active = true;
        return settingsLoader.item;
    }

    function requestSettingsSection(name) {
        window.historyOpen = false;
        const settings = window.buildSettings();
        const section = settings.sections.indexOf(name);
        if (section >= 0)
            settings.section = section;
        window.settingsOpen = true;
    }

    function requestDownloads() {
        window.requestSettingsSection("downloads");
    }

    function requestPutAwaySetting() {
        window.requestSettingsSection("interface");
    }

    function requestSync() {
        window.requestSettingsSection("sync");
    }

    function requestHistory() {
        if (window.privateWindow)
            return;
        window.settingsOpen = false;
        window.shortcutsOpen = false;
        window.historyOpen = true;
    }

    function requestShortcuts() {
        window.shortcutsOpen = !window.shortcutsOpen;
    }

    // An Auxiliary window opened by an Agent tab's page is the Agent's, under
    // the id the core gives it, and the core lists it so it is marked as its
    // tab is.
    //
    // One opened from a Tab window's page belongs to that Tab window, `owner`:
    // it stands over it and asks its questions there.
    function openAuxiliaryWindow(engine, request, requestedUrl, owner) {
        const openerTabId = engineLoader.agentTabIdOf(engine);
        const control = engineLoader.agentControl;
        const windowId = control && openerTabId.length > 0 ? control.attachWindow(openerTabId) : "";
        return auxiliaryWindowComponent.createObject(owner || window, {
                                                         "tabWindow": owner || null,
                                                         "openerEngine": engine,
                                                         "request": request,
                                                         "requestedUrl": requestedUrl,
                                                         "agentControl": windowId.length > 0
                                                                         ? control : null,
                                                         "agentWindowId": windowId
                                                     });
    }

    // What a page's new-tab request becomes when it is not a Glance: a tab,
    // active, with the request handed to that tab's engine.
    function openRequestedTab(request, requestedUrl) {
        const destination = requestedUrl.toString().length > 0 ? requestedUrl.toString() :
                                                                 "about:blank";
        window.windowBrowser.openInput(request ? "about:blank" : destination, true);
        // The tab the request opened is the active one, and it is named rather
        // than left to `item`: the tab starts blank, a blank tab is given no
        // engine, and the request has to reach that tab's engine and not
        // whichever page happened to be showing.
        if (request)
            engineLoader.adoptNewWindowRequest(window.windowBrowser.activeTabId, request);
    }

    // The Glance's page is an engine of the Space on show that answers for no
    // tab: the window builds it, draws it in the Glance, and takes it down
    // again. It is one page at a time, so a second request from the page
    // beneath replaces the first rather than stacking over it.
    function openGlance(request, requestedUrl) {
        window.closeGlance();
        glance.preferredSize = Qt.size(0, 0);
        window.glanceIsExtension = false;
        const destination = requestedUrl.toString().length > 0 ? requestedUrl.toString() :
                                                                 "about:blank";
        const opener = engineLoader.item;
        const engine = engineLoader.createDetachedEngine(glance.pageHost, request ? "about:blank" :
                                                                                    destination);
        if (!engine)
            return false;
        // From the link the reader pressed, where the page named one.
        glance.origin = opener && opener.pressOrigin.width > 0 ? opener.mapToItem(glance,
                                                                                  opener.pressOrigin) :
                                                                 Qt.rect(0, 0, 0, 0);
        engine.anchors.fill = glance.pageHost;
        engine.visible = true;
        window.glanceTabId = window.windowBrowser.activeTabId;
        window.glanceEngine = engine;
        if (request)
            engine.acceptNewWindowRequest(request);
        return true;
    }

    // What Omaweb names, what the reader answered, and what is on disk. Read
    // rather than bound, because the package arriving is a change to the
    // filesystem that nothing in QML is watching.
    function readKnownExtensions() {
        // A controller that does not name extensions is not an error to
        // report: the UI lab runs the chrome without one, and a build whose
        // engine cannot host an extension has nothing to list either.
        window.knownExtensions = window.windowBrowser && window.windowBrowser.knownExtensions
                ? window.windowBrowser.knownExtensions() : [];
    }

    // The mark answers with what this window hosts rather than with a page:
    // which extensions are enabled, and which of them the engine is actually
    // running. Even one gets the menu, because the reader pressing the mark is
    // asking what is there, and an answer that sometimes lists and sometimes
    // opens is two controls wearing one icon.
    //
    // An empty origin is the keyboard asking, which still means the mark: the
    // menu hangs off it and the popup grows out of it either way.
    function openExtensionMenu(origin) {
        const mark = origin && origin.width > 0 ? origin : sidebar.extensionMarkRect();
        if (mark.width <= 0)
            return false;
        window.extensionMenuOrigin = mark;
        window.extensionMenuX = mark.x + mark.width;
        window.extensionMenuY = mark.y + mark.height;
        window.extensionMenuTop = mark.y;
        window.extensionMenuOpen = true;
        return true;
    }

    function openSpaceOverflowMenu(spaces, origin) {
        window.spaceOverflowMenuItems = spaces.map(function (space) {
            // Each drawn as the footer draws it: an Agent Space as the Agent's
            // mark, one of the reader's as its square, or as the mark in its
            // own colour while an Agent is attached.
            const colour = SpaceColour.drawn(window.colors, space.spaceColor, window.spaceColours);
            const marked = space.agentMade || space.attached;
            return {
                "label": space.spaceName,
                "spaceId": space.spaceId,
                "swatch": marked ? undefined : colour,
                "swatchLarge": space.active,
                "glyph": marked ? "smart_toy" : undefined,
                "glyphColor": !space.agentMade ? colour : (space.attached
                                                           ? window.colors.agentAccent :
                                                             window.colors.mutedText)
            };
        });
        window.spaceOverflowMenuX = origin.x + origin.width;
        window.spaceOverflowMenuY = origin.y + origin.height;
        window.spaceOverflowMenuTop = origin.y;
        window.spaceOverflowMenuOpen = true;
    }

    function runExtensionMenu(index) {
        const item = window.extensionMenuItems[index];
        window.extensionMenuOpen = false;
        if (!item || item.enabled === false)
            return;
        window.openExtensionPopup(item.key, window.extensionMenuOrigin);
    }

    // A Known extension's popup is a page drawn over the page, which is what a
    // Glance is, so it opens as one: the same panel, the same blur, and the
    // same Escape. It lifts from the sidebar mark rather than from a link,
    // because the mark is where the reader asked from.
    function openExtensionPopup(key, origin) {
        const hosted = window.hostedExtensions.filter(entry => entry.key === key);
        if (hosted.length === 0)
            return false;
        const popupUrl = hosted[0].popupUrl;
        if (!popupUrl || popupUrl.length === 0)
            return false;
        window.closeGlance();
        const engine = engineLoader.createDetachedEngine(glance.pageHost, popupUrl);
        if (!engine)
            return false;
        // What a browser gives an extension's popup, and what the popup is
        // drawn for. Chromium's own maximum is 800 by 600; a password
        // manager's is narrower than that and lays out badly when it is given
        // a page's worth of room.
        // Those are the popup's own pixels, which the Page scale enlarges.
        const scale = engineLoader.drawnZoom(1);
        glance.preferredSize = Qt.size(400 * scale, 600 * scale);
        glance.origin = origin && origin.width > 0 ? glance.mapFromItem(null, origin) : Qt.rect(0, 0,
                                                                                                0, 0);
        window.glanceIsExtension = true;
        engine.anchors.fill = glance.pageHost;
        engine.visible = true;
        window.glanceTabId = window.windowBrowser.activeTabId;
        window.glanceEngine = engine;
        return true;
    }

    // The engine stays drawn for the length of the drop, so the panel does not
    // empty before it has gone.
    function closeGlance() {
        // A Glance the reader kept is on its way to being a tab, and nothing
        // that would end a Glance takes the page from it.
        if (glance.keeping)
            return;
        const engine = window.glanceEngine;
        window.glanceIsExtension = false;
        if (!engine)
            return;
        window.refuseRequestsFrom(engine);
        window.glanceEngine = null;
        window.glanceTabId = "";
        engine.destroy(window.chromeEase ? 120 : 0);
        window.focusPage();
    }

    // Keeping a Glance grows it into the page area first, and the tab takes
    // its page once it is there (#704). With motion off it is a cut.
    // An extension's popup is not a page to keep, however the command reached
    // here.
    function openGlanceAsTab() {
        if (window.glanceEngine && !window.glanceIsExtension)
            glance.keepAsTab();
    }

    // The Glance's page becomes an ordinary tab, engine and all, so what the
    // reader scrolled to and typed into comes with it. The Glance is let go of
    // before the tab is made: making the tab changes the tab on show, which
    // would otherwise end the Glance and take the engine down with it. The
    // page is already where the tab draws it, so its arrival is held.
    function keepGlance() {
        const engine = window.glanceEngine;
        if (!engine) {
            glance.settle();
            return;
        }
        const openerId = window.glanceTabId;
        window.refuseRequestsFrom(engine);
        window.glanceEngine = null;
        window.glanceTabId = "";
        sidebar.arrivalHeld = true;
        window.windowBrowser.openInput("about:blank", true);
        const tabId = window.windowBrowser.activeTabId;
        window.placeAfterOpener(tabId, openerId);
        engineLoader.adoptEngine(tabId, engine);
        sidebar.arrivalHeld = false;
        if (!glance.keeping)
            return;
        sidebar.washArrival(tabId);
        window.keptEngine = engine;
        if (engineLoader.item === engine)
            glance.settle();
    }

    // The engine a kept Glance handed its tab, until the tab draws it or the
    // Glance lets go of keeping by itself.
    property var keptEngine: null

    // A kept Glance's tab stands right after the tab it came from, where the
    // reader was reading, rather than at the end of the list. A split's two
    // halves stand together, so it goes after both; a pin's place is among the
    // pins, so a pin's Glance heads the list instead.
    function placeAfterOpener(tabId, openerId) {
        const browser = window.windowBrowser;
        if (openerId === "" || browser.tabSectionIndex(openerId) < 0)
            return;
        if (browser.tabPinned(openerId)) {
            browser.moveTab(tabId, 0);
            return;
        }
        let after = browser.tabSectionIndex(openerId);
        if (browser.tabInSplit(openerId) && browser.tabBesideId !== "")
            after = Math.max(after, browser.tabSectionIndex(browser.tabBesideId));
        browser.moveTab(tabId, after + 1);
    }

    // A question an engine asked is dropped with the engine: a bar left
    // standing would answer to a page that is gone, and a prompt left pending
    // would hold a page nobody can reach. Nothing is recorded, because the
    // reader did not answer.
    function refuseRequestsFrom(engine) {
        if (window.pendingBrowserPromptResponder === engine)
            window.respondToBrowserPrompt(false, "", "", "", false, false);
        if (window.securityKeyResponder === engine)
            window.declineSecurityKey();
        if (window.pendingFileSelectionResponder === engine)
            window.respondToFileSelection([]);
        if (window.pendingPermissionResponder === engine) {
            window.permissionOpen = false;
            window.pendingPermissionResponder = null;
        }
        if (window.pendingCertificateResponder === engine) {
            window.certificateQuestionOpen = false;
            window.pendingCertificateResponder = null;
            window.pendingCertificateFailureId = "";
        }
        if (window.pageContextEngine === engine)
            window.pageMenuOpen = false;
        if (window.pendingSaveEngine === engine)
            window.forgetPendingSave();
    }

    // The close-tab key closes what the reader is looking at, and a Glance is
    // in front of the tab.
    function closeActiveTab() {
        if (window.glanceOpen) {
            window.closeGlance();
            return;
        }
        window.windowBrowser.closeActiveTab();
    }

    // A Glance stands over one tab and ends with it: a switch to another tab or
    // Space, the tab closing, or a sheet taking the page area.
    onSettingsOpenChanged: if (settingsOpen) {
                               window.buildSettings();
                               window.closeGlance();
                           }
    onHistoryOpenChanged: if (historyOpen)
                              window.closeGlance()

    // The two halves of the shell, each one key away from the other: the
    // outline of what is open, and the page itself.
    function focusSidebar() {
        window.sidebarCollapsed = false;
        sidebar.focusOutline();
    }

    // The commands a key answers only while the sidebar has the keyboard, so
    // the page keeps the key otherwise.
    readonly property var sidebarKeyCommands: ["mark-tab", "mark-range"]
    // Whether the keyboard is on something in the sidebar: a row, or a control
    // beside the rows.
    readonly property bool sidebarHoldsKeyboard: {
        for (let item = window.activeFocusItem; item; item = item.parent) {
            if (item === sidebar)
                return true;
        }
        return false;
    }

    function markAtCursor(range) {
        return window.sidebarHoldsKeyboard && sidebar.markAtCursor(range);
    }

    function focusPage() {
        if (window.startPageShown) {
            omnibar.focusField();
            return;
        }
        engineLoader.focusPage();
    }

    // The regions the keyboard moves between, each one a rectangle in the
    // window and the way into it: the outline, the page — one region per pane
    // while a split is on show — and the inspector. A region that is not on
    // screen is left out of the list, so a move never lands on a collapsed
    // outline, a closed inspector, or a page area a sheet is standing in, and
    // never shows one either.
    function visibleRegions() {
        const regions = [];
        if (sidebar.visible && !window.sidebarCollapsed)
            regions.push(window.measureRegion("sidebar", sidebar, 0, sidebar.width));
        if (!window.settingsOpen && !window.historyOpen) {
            if (engineLoader.splitOnShow) {
                regions.push(window.measureRegion("split-left", engineLoader, 0,
                                                  engineLoader.leftPaneDrawnWidth));
                regions.push(window.measureRegion("split-right", engineLoader,
                                                  engineLoader.rightPaneX,
                                                  engineLoader.rightPaneWidth));
            } else {
                regions.push(window.measureRegion("page", engineLoader, 0, engineLoader.width));
            }
        }
        if (developerToolsDock.visible)
            regions.push(window.measureRegion("developer-tools", developerToolsDock, 0,
                                              developerToolsDock.width));
        if (siteStylePanel.visible)
            regions.push(window.measureRegion("site-style", siteStylePanel, 0,
                                              siteStylePanel.width));
        return regions;
    }

    // A region named and measured in the window's own coordinates, so the
    // regions of a row can be compared however each one is anchored.
    function measureRegion(name, item, offsetX, width) {
        const at = item.mapToItem(null, offsetX, 0);
        return {
            "name": name,
            "x": at.x,
            "y": at.y,
            "width": width,
            "height": item.height
        };
    }

    // The page area is one region, or one per pane: the pane the reader is in
    // is the one drawing the active tab, since that is what being in a pane
    // means.
    function pageRegionName() {
        if (!engineLoader.splitOnShow)
            return "page";
        return window.windowBrowser.activeTabId === engineLoader.splitLeftTabId ? "split-left" :
                                                                                  "split-right";
    }

    // Which region a piece of the chrome belongs to. A seam handle belongs to
    // the panel it moves, as it does everywhere else in the window, and the
    // Start page stands where the page would.
    function regionOf(item) {
        if (item === sidebar || item === sidebarResizer)
            return "sidebar";
        if (item === developerToolsDock || item === developerToolsResizer)
            return "developer-tools";
        if (item === siteStylePanel)
            return "site-style";
        if (item === engineLoader || item === startPage || (item === omnibar && omnibar.resting))
            return window.pageRegionName();
        return "";
    }

    function focusedRegionName() {
        let at = window.activeFocusItem;
        while (at) {
            const name = window.regionOf(at);
            if (name.length > 0)
                return name;
            at = at.parent;
        }
        return "";
    }

    function focusRegion(name) {
        if (name === "sidebar") {
            sidebar.focusOutline();
            return;
        }
        if (name === "developer-tools") {
            developerToolsDock.focusInspector();
            return;
        }
        if (name === "site-style") {
            siteStylePanel.focusEditor();
            return;
        }
        // The pane that is not showing the active tab is reached by focusing
        // the tab beside: the page then takes the keyboard as it does on any
        // other switch.
        if (name !== window.pageRegionName()) {
            window.windowBrowser.focusSplitPartner();
            return;
        }
        window.focusPage();
    }

    // The nearest region whose centre lies in the direction asked for, within
    // 45 degrees of it, measured between centres. Nothing that way leaves the
    // keyboard where it is, and so does a keyboard that is in none of the
    // regions: a sheet or a dialog owns its own keys.
    function moveFocus(stepX, stepY) {
        // A Glance holds the keyboard over the regions and moves it between
        // its own controls and page.
        if (window.glanceOpen && glance.moveFocus(stepY))
            return;
        const regions = window.visibleRegions();
        const fromName = window.focusedRegionName();
        let from = null;
        for (let index = 0; index < regions.length; ++index) {
            if (regions[index].name === fromName)
                from = regions[index];
        }
        if (!from)
            return;
        let best = null;
        let bestAlong = 0;
        for (let index = 0; index < regions.length; ++index) {
            const region = regions[index];
            if (region.name === from.name)
                continue;
            const across = region.x + region.width / 2 - (from.x + from.width / 2);
            const down = region.y + region.height / 2 - (from.y + from.height / 2);
            const along = across * stepX + down * stepY;
            const aside = Math.abs(across * stepY - down * stepX);
            if (along <= aside)
                continue;
            if (best === null || along < bestAlong) {
                best = region;
                bestAlong = along;
            }
        }
        if (best !== null)
            window.focusRegion(best.name);
    }

    function openPageContextMenu() {
        engineLoader.requestPageContextMenu();
    }

    // The address of the page on show, and nothing else with it. A blank tab
    // has no address worth putting on the clipboard, and clearing what the
    // reader had there is not what asking to copy it means.
    // The menu is built from what was under the pointer: a link offers what you
    // do with a link, a selection offers copying, and what the page can always
    // do comes last. Every row carries the command it runs, so the list and the
    // doing cannot drift apart.
    function mediaLabel(action, type) {
        // One string per kind and action, because Finnish inflects the noun.
        switch (type) {
        case "image":
            return action === "open" ? qsTr("Open image in new tab") : action === "copy" ? qsTr(
                                                                                               "Copy image address") :
                                                                                           qsTr("Save image as");
        case "video":
            return action === "open" ? qsTr("Open video in new tab") : action === "copy" ? qsTr(
                                                                                               "Copy video address") :
                                                                                           qsTr("Save video as");
        case "audio":
            return action === "open" ? qsTr("Open audio in new tab") : action === "copy" ? qsTr(
                                                                                               "Copy audio address") :
                                                                                           qsTr("Save audio as");
        }
        return action === "open" ? qsTr("Open media in new tab") : action === "copy" ? qsTr(
                                                                                           "Copy media address") :
                                                                                       qsTr("Save media as");
    }

    // What a selection is searched for as: its whitespace collapsed to single
    // spaces, and cut to a length the menu can hold.
    function searchLabel(selection) {
        const words = String(selection).replace(/\s+/g, " ").trim();
        const shown = words.length > 32 ? words.slice(0, 31).replace(/\s+$/, "") + "\u2026" : words;
        return qsTr("Search for \"%1\"").arg(shown);
    }

    // The Spaces a link can be sent to: the reader's own, except the one on
    // show, in the order the footer lists them.
    function linkSpaceRows() {
        const browser = window.windowBrowser;
        const spaces = browser.spaces;
        const rows = [];
        for (let row = 0; row < spaces.rowCount(); ++row) {
            const index = spaces.index(row, 0);
            const spaceId = spaces.data(index, Qt.UserRole + 1);
            if (spaceId === browser.activeSpaceId || browser.agentSpace(spaceId))
                continue;
            rows.push({
                          "label": spaces.data(index, Qt.UserRole + 2),
                          "swatch": SpaceColour.drawn(window.colors, spaces.data(index, Qt.UserRole
                                                                                 + 3), window.spaceColours),
                          "run": "send-link",
                          "spaceId": spaceId
                      });
        }
        return rows;
    }

    // Whether the Space on show is the reader's own rather than an Agent's,
    // whose pages the menu does not send links from.
    function linkRowsAvailable() {
        return !window.windowBrowser.agentSpace(window.windowBrowser.activeSpaceId);
    }

    function pageMenuFor(context) {
        const rows = [];
        const link = context.linkUrl ? String(context.linkUrl) : "";
        const media = context.mediaUrl ? String(context.mediaUrl) : "";
        const selection = String(context.selectedText || "");
        if (link.length > 0) {
            rows.push({
                          "label": qsTr("Open link in new tab"),
                          "run": "open-link"
                      });
            rows.push({
                          "label": qsTr("Open link in background"),
                          "run": "open-link-background"
                      });
            rows.push({
                          "label": qsTr("Open link in Space"),
                          "run": "open-link-space",
                          "enabled": !window.privateWindow && window.linkRowsAvailable()
                                     && window.linkSpaceRows().length > 0
                      });
            rows.push({
                          "label": qsTr("Open link in Private window"),
                          "run": "open-link-private",
                          "enabled": window.privateWindowsAvailable && window.linkRowsAvailable()
                      });
            rows.push({
                          "label": qsTr("Copy link address"),
                          "run": "copy-link"
                      });
            rows.push({
                          "label": qsTr("Save link as"),
                          "run": "save-link"
                      });
            rows.push({
                          "separator": true
                      });
        }
        if (media.length > 0) {
            rows.push({
                          "label": window.mediaLabel("open", context.mediaType),
                          "run": "open-media"
                      });
            rows.push({
                          "label": window.mediaLabel("copy", context.mediaType),
                          "run": "copy-media"
                      });
            if (context.mediaType === "image")
                rows.push({
                              "label": qsTr("Copy image"),
                              "run": "copy-image"
                          });
            rows.push({
                          "label": window.mediaLabel("save", context.mediaType),
                          "run": "save-media"
                      });
            rows.push({
                          "separator": true
                      });
        }
        if (selection.length > 0) {
            rows.push({
                          "label": qsTr("Copy"),
                          "run": "copy-selection"
                      });
            if (selection.trim().length > 0)
                rows.push({
                              "label": window.searchLabel(selection),
                              "run": "search-selection"
                          });
            rows.push({
                          "separator": true
                      });
        }
        rows.push({
                      "label": qsTr("Back"),
                      "command": "back",
                      "enabled": engineLoader.item ? engineLoader.item.canGoBack : false
                  });
        rows.push({
                      "label": qsTr("Forward"),
                      "command": "forward",
                      "enabled": engineLoader.item ? engineLoader.item.canGoForward : false
                  });
        rows.push({
                      "label": qsTr("Reload"),
                      "command": "reload"
                  });
        if (String(window.windowBrowser.activeUrl).startsWith("https://")) {
            rows.push({
                          "label": qsTr("Retry over insecure HTTP"),
                          "run": "retry-insecure"
                      });
        }
        rows.push({
                      "separator": true
                  });
        rows.push({
                      "label": qsTr("Copy address"),
                      "command": "copy-address",
                      "enabled": !window.windowBrowser.activeTabBlank
                  });
        rows.push({
                      "separator": true
                  });
        rows.push({
                      "label": qsTr("Style this site"),
                      "command": "site-style",
                      "enabled": window.siteStyleAvailable
                  });
        rows.push({
                      "label": qsTr("Inspect element"),
                      "command": "inspect-element",
                      "enabled": window.developerToolsAvailable
                  });
        return rows;
    }

    function openPageMenu(engine, context) {
        // The engine reports the point in its own coordinates; the menu lives
        // in the window, so the point has to travel with it.
        const point = engine.mapToItem(window.contentItem, context.x, context.y);
        window.pageContext = context;
        window.pageContextEngine = engine;
        window.pageMenuActions = window.pageMenuFor(context);
        window.pageMenuX = point.x;
        window.pageMenuY = point.y;
        window.pageMenuOpen = true;
    }

    function showPageTooltip(engine, tooltip) {
        if (!tooltip.visible) {
            window.hidePageTooltip(engine);
            return;
        }
        // The engine reports the point in its own coordinates; the tooltip
        // lives in the window, so the point has to travel with it.
        const point = engine.mapToItem(window.contentItem, tooltip.x, tooltip.y);
        window.pageTooltipEngine = engine;
        window.pageTooltipText = String(tooltip.text);
        window.pageTooltipX = point.x;
        window.pageTooltipY = point.y;
        window.pageTooltipGeneration = Number(tooltip.pageGeneration);
        window.pageTooltipOpen = true;
    }

    // A withdrawal from an engine that is not the one holding the tooltip says
    // nothing about the tooltip on show: two engines run at once whenever a
    // Glance stands over the page it came from.
    function hidePageTooltip(engine) {
        if (engine && window.pageTooltipEngine && engine !== window.pageTooltipEngine)
            return;
        window.pageTooltipOpen = false;
        window.pageTooltipEngine = null;
    }

    // The Private window shown most recently, or a new one, which comes
    // forward either way.
    function openLinkInPrivateWindow(url) {
        const controller = windowManager.showPrivateWindow(url);
        const root = window.privateWindow ? window.opener : window;
        if (!controller || !root)
            return;
        const shown = root.privateWindows.find(function (candidate) {
            return candidate.windowBrowser === controller;
        });
        if (shown) {
            shown.raise();
            shown.requestActivate();
        }
    }

    function runPageMenu(index) {
        const action = window.pageMenuActions[index];
        const context = window.pageContext;
        const engine = window.pageContextEngine;
        window.pageMenuOpen = false;
        if (!action || !context || !window.inFront(engine) || Number(context.pageGeneration)
                !== Number(engine.pageGeneration) || action.enabled === false)
            return;
        if (action.run === "open-link-space") {
            // The menu stays where it is, and lists the Spaces instead.
            window.pageMenuActions = window.linkSpaceRows();
            window.pageMenuOpen = true;
            return;
        }
        if (action.command) {
            browserCommands.run(action.command, -1);
            return;
        }
        switch (action.run) {
        case "open-link":
            window.windowBrowser.openInput(String(context.linkUrl), true);
            break;
        case "open-link-background":
            window.windowBrowser.openInputInBackground(context.linkUrl);
            break;
        case "send-link":
            // As a routed link arrives: switched to, then a tab of its own.
            if (window.windowBrowser.switchSpace(action.spaceId))
                window.windowBrowser.openLink(context.linkUrl, true);
            break;
        case "open-link-private":
            window.openLinkInPrivateWindow(context.linkUrl);
            break;
        case "search-selection":
            window.windowBrowser.searchFor(String(context.selectedText));
            break;
        case "copy-link":
            SystemClipboard.copyText(String(context.linkUrl));
            break;
        case "open-media":
            window.windowBrowser.openInput(String(context.mediaUrl), true);
            break;
        case "copy-media":
            SystemClipboard.copyText(String(context.mediaUrl));
            break;
        case "copy-selection":
            SystemClipboard.copyText(String(context.selectedText));
            break;
        case "copy-image":
            engine.performPageContextAction("copy-image", "");
            break;
        case "save-link":
            window.requestTargetSave(engine, "save-link", context.linkUrl);
            break;
        case "save-media":
            window.requestTargetSave(engine, "save-media", context.mediaUrl);
            break;
        case "retry-insecure":
            // The reader asked for this load over plain HTTP, which HTTPS-only
            // mode would otherwise send straight back over HTTPS.
            if (window.httpsOnlyPolicy)
                window.httpsOnlyPolicy.allowOnce(engine.spaceId, String(
                                                     window.windowBrowser.activeUrl).replace(
                                                     /^https:/, "http:"));
            window.windowBrowser.retryActiveUrlInsecurely();
            break;
        }
    }

    // GitHub's bug form in a new tab of the Space on show, with the report in
    // its field. A report the link cannot carry whole is cut, and the whole of
    // it goes to the clipboard for the reader to paste below.
    function reportProblem() {
        const reporting = window.windowBrowser;
        const tabId = window.privateWindow || reporting.activeTabBlank ? "" : reporting.activeTabId;
        const form = window.reporter.form(tabId, window.privateWindow);
        if (form.cut)
            SystemClipboard.copyText(form.text);
        window.settingsOpen = false;
        reporting.openLink(form.address, true);
    }

    function toggleProblemRecording() {
        if (!window.recording)
            return false;
        window.recording.toggle();
        return true;
    }

    function copyAddress() {
        if (window.windowBrowser.activeTabBlank)
            return;
        SystemClipboard.copyText(window.windowBrowser.activeUrl.toString());
        window.showNotice("content_copy", qsTr("Address copied"), "", 3000);
    }

    // A statement about the page, over the page, that takes itself away. What
    // Omaweb has just done, and what it could not do.
    function showNotice(glyph, message, detail, duration) {
        pageNotice.show(glyph, message, detail, duration);
    }

    // A command that cannot run here says so. Doing nothing at all would leave
    // the reader to guess whether the key reached the browser. A tab with no
    // page is not an engine that lacks something, and does not say it is.
    function reportUnavailable(what) {
        window.showNotice("block", qsTr("%1 is not available").arg(what), engineLoader.item ? qsTr(
                                                                                                  "This engine does not offer it") :
                                                                                              qsTr("There is no page here"));
    }

    // Find belongs to one tab. The bar's openness is per tab, and the query and
    // the match position are the tab's engine's, so coming back to a tab finds
    // the search exactly where it was left.
    function refreshFindOpen() {
        const tabs = window.windowBrowser.tabs;
        const showing = ({});
        for (let row = 0; row < tabs.rowCount(); ++row) {
            const tabId = tabs.data(tabs.index(row, 0), Qt.UserRole + 1);
            if (window.tabsShowingFind[tabId] === true)
                showing[tabId] = true;
        }
        window.tabsShowingFind = showing;
        window.findOpen = showing[window.windowBrowser.activeTabId] === true;
    }

    function openFind() {
        if (!window.findAvailable) {
            window.reportUnavailable(qsTr("Find"));
            return;
        }
        window.tabsShowingFind[window.windowBrowser.activeTabId] = true;
        window.refreshFindOpen();
        Qt.callLater(findBar.focusField);
    }

    function closeFind() {
        delete window.tabsShowingFind[window.windowBrowser.activeTabId];
        window.refreshFindOpen();
        window.focusPage();
    }

    function stepFind(forward) {
        if (!window.findAvailable) {
            window.reportUnavailable(qsTr("Find"));
            return;
        }
        if (!window.findOpen || findBar.text.length === 0) {
            window.openFind();
            return;
        }
        engineLoader.findText(findBar.text, forward);
    }

    function stepZoom(direction) {
        if (!window.zoomAvailable) {
            window.reportUnavailable(qsTr("Zoom"));
            return;
        }
        window.windowBrowser.stepActiveZoom(direction, engineLoader.pageScaleValue);
        window.showZoomNotice();
    }

    function resetZoom() {
        if (!window.zoomAvailable) {
            window.reportUnavailable(qsTr("Zoom"));
            return;
        }
        window.windowBrowser.resetActiveZoom();
        window.showZoomNotice();
    }

    // The tab's zoom, which is the reader's to step, and not the size the
    // page comes to over the Page scale.
    function showZoomNotice() {
        window.showNotice("zoom_in", qsTr("Zoom %1%").arg(Math.round(
                                                              window.windowBrowser.activeTabZoom
                                                              * 100)), qsTr("this tab only"));
    }

    // A PDF is drawn inside the engine's own sandbox where there is one, and
    // downloaded where there is not. Either way the reader is told which
    // happened rather than left wondering where the document went.
    property string reportedPdfAddress: ""

    function reportPdfHandling(url) {
        if (!engineLoader.item)
            return;
        const address = String(url).split("?")[0].split("#")[0];
        if (!address.toLowerCase().endsWith(".pdf") || address === window.reportedPdfAddress) {
            return;
        }
        window.reportedPdfAddress = address;
        if (window.inlinePdfViewingAvailable)
            return;
        window.showNotice("download", qsTr("This engine cannot show PDFs"), qsTr(
                              "The document was downloaded instead"), 4200);
    }

    // Back, forward and reload go to the page in front: a Glance's, which keeps
    // a history of its own in its own engine, or else the tab's. With nowhere
    // to go in the Glance, back does nothing rather than move the tab beneath
    // it (#839).
    function goBack() {
        if (window.glanceEngine) {
            if (window.glanceEngine.canGoBack)
                window.glanceEngine.goBack();
            return;
        }
        engineLoader.goBack();
    }

    function goForward() {
        if (window.glanceEngine) {
            if (window.glanceEngine.canGoForward)
                window.glanceEngine.goForward();
            return;
        }
        engineLoader.goForward();
    }

    function reloadPage() {
        if (window.glanceEngine) {
            window.glanceEngine.reloadPage();
            return;
        }
        engineLoader.reloadPage();
    }

    function reloadBypassingCache() {
        if (window.glanceEngine) {
            window.glanceEngine.reloadPageBypassingCache();
            return;
        }
        if (!engineLoader.item) {
            window.reportUnavailable(browserCommands.descriptions["reload-bypassing-cache"].title);
            return;
        }
        engineLoader.reloadPageBypassingCache();
    }

    function stopLoading() {
        if (!engineLoader.item) {
            window.reportUnavailable(browserCommands.descriptions["stop-loading"].title);
            return;
        }
        engineLoader.stopLoading();
    }

    // The engine renders the page into a file; the desktop's own print dialog,
    // with its PDF destination, is what the reader answers.
    function printPage() {
        if (!window.printingAvailable) {
            // Two halves, and the reader is told which one is missing.
            window.showNotice("block", qsTr("Print is not available"), PagePrinter.available ? qsTr(
                                                                                                   "This engine cannot render a page for printing") :
                                                                                               qsTr("This desktop has no print dialog to answer"));
            return;
        }
        const destination = PagePrinter.reserveDestination(window.windowBrowser.activeTitle);
        if (destination.length === 0) {
            window.showNotice("print_disabled", qsTr("Printing failed"), qsTr(
                                  "Omaweb could not make a file to render the page into"));
            return;
        }
        engineLoader.printPage(destination);
    }

    // settings.json, where this window has one: the lab runs without it.
    readonly property bool readerDefaultBrowserOffered: typeof defaultBrowserOffered === "boolean"
                                                        ? defaultBrowserOffered : true
    readonly property string readerBuildStage: typeof buildStage === "string" ? buildStage : ""
    readonly property var readerSettings: typeof settingsFile !== "undefined" ? settingsFile : null
    // The browser theme, where this window has one: the tests run without it.
    readonly property var readerBrowserTheme: typeof browserTheme !== "undefined" ? browserTheme :
                                                                                    null
    // HTTPS-only mode's policy, where this window has one: the lab and the
    // tests run without it.
    readonly property var httpsOnlyPolicy: typeof httpsOnly !== "undefined" ? httpsOnly : null
    // Whether pages with no dark theme are darkened, and whether the engine on
    // show can do it.
    readonly property var pageDarkeningSetting: typeof pageDarkening !== "undefined"
                                                ? pageDarkening : null
    // The reader's own CSS by site, which the tests run without.
    readonly property var readerSiteStyles: typeof siteStyles !== "undefined" ? siteStyles : null
    // Settings says so beside the switch, so with no page open there is no
    // engine to fall short and it is not said.
    readonly property bool pageDarkeningAvailable: engineLoader.item === null || (
                                                       engineLoader.item.capabilities
                                                       & EngineCapabilities.PageDarkening) !== 0
    // What an Agent may do through the socket, which reaches only the ordinary
    // window: a Private window is never an Agent's.
    readonly property var agentControlSource: !window.privateWindow && typeof agentControl
                                              !== "undefined" ? agentControl : null
    // What Agents did, which the Agent activity page lists. The ordinary
    // window's alone, for the same reason.
    readonly property var agentActivitySource: !window.privateWindow && typeof agentActivity
                                               !== "undefined" ? agentActivity : null
    // Each Agent tab by id, with its Space, the connection's name, its last
    // act and whether a command is in flight, for the marks on the row, the
    // page and the Space. It is read from the page area's control, which
    // holds this window's Agent rules.
    // A Private window is never an Agent's, so it has nothing to mark.
    readonly property var agentTabActivity: !window.privateWindow && engineLoader.agentControl
                                            && engineLoader.agentControl.agentActivity
                                            ? engineLoader.agentControl.agentActivity : ({})
    // The Spaces an Agent made that the reader has not taken over. A Private
    // window has no Spaces, and its controller lists none.
    readonly property var agentSpaceIds: window.windowBrowser.agentSpaceIds
    readonly property bool agentSpaceOnShow: window.agentSpaceIds.indexOf(
                                                 window.windowBrowser.activeSpaceId) >= 0
    // The Agent Space whose notice the reader dismissed, for as long as it
    // stays on show: opening it again asks again.
    property string dismissedAgentSpaceId: ""

    // Taking an Agent Space over removes its mark and, for a temporary one,
    // keeps it after the connection that made it closes.
    function takeOverSpace() {
        if (!window.agentSpaceOnShow)
            return false;
        return window.windowBrowser.takeOverSpace(window.windowBrowser.activeSpaceId);
    }

    // A card the reader typed and submitted, offered for saving (ADR 0053):
    // the card, and the site, Space and tab it was typed in. Held in memory
    // until the offer is answered or put away, and never anywhere else.
    property var cardOffer: null
    readonly property bool cardOfferOpen: !!window.cardOffer
                                          && window.windowBrowser.paymentCardsState === "ready" &&
                                          !window.windowBrowser.paymentCardSaved(
                                              window.cardOffer.card.number)

    // Whether a card may be offered or taken on the engine's page: a
    // certificate the engine accepted without an exception. An engine calls a
    // waived check secure again once it has accepted it, so Omaweb's own
    // record of the waiver is asked too.
    function cardSecure(engine) {
        return !!engine && engine.connectionState === "secure" &&
                !window.windowBrowser.certificateExceptionInEffect(engine.currentUrl);
    }

    // Offered only in a secure context, never in a Private window, never
    // without a Secret Service and never for a card already saved; the
    // keyring is read to know that, and the offer waits for it. A tab not on
    // show is not where the reader is typing, a payment frame whose check was
    // waived is no more secure than a page whose was, and a keyring that gave
    // no cards up, locked or not, is not asked again at a moment a page chose.
    function cardKeyringAnswers(state) {
        return state === "unread" || state === "reading" || state === "ready";
    }

    function offerToSaveCard(engine, card, tabId) {
        const browser = window.windowBrowser;
        if (window.privateWindow || tabId !== browser.activeTabId || !window.cardSecure(engine)
                || browser.certificateExceptionInEffect(String(card.origin || "")) ||
                !window.cardKeyringAnswers(browser.paymentCardsState) ||
                !browser.isPaymentCardNumber(card.number))
            return;
        browser.paymentCards();
        if (browser.paymentCardSaved(card.number))
            return;
        const address = String(card.origin || "");
        const separator = address.indexOf("://");
        window.cardOffer = {
            "card": {
                "number": String(card.number),
                "name": String(card.name || ""),
                "expiryMonth": Number(card.expiryMonth) || 0,
                "expiryYear": Number(card.expiryYear) || 0
            },
            "site": separator < 0 ? address : address.substring(separator + 3),
            "spaceName": browser.activeSpaceName,
            "tabId": tabId
        };
    }

    function answerCardOffer(save) {
        if (save && window.cardOffer)
            window.windowBrowser.savePaymentCard(window.cardOffer.card);
        window.cardOffer = null;
    }

    // `:ask` hands the tab on show to the reader's own agent in their
    // terminal (ADR 0058). The words wait here while the reader is asked to
    // turn Allow agents on, and go to the tab that was on show when they were
    // typed.
    property bool agentQuestionOpen: false
    property string agentQuestionTabId: ""
    property string agentQuestionWords: ""

    function askAgent(words) {
        // A Private window is never an Agent's, so it has no agent to ask.
        if (!window.agentControlSource) {
            window.showNotice("block", qsTr("Asking an agent is not available here"), qsTr(
                                  "A Private window is never an Agent's"));
            return true;
        }
        window.handAgent(window.windowBrowser.activeTabId, words);
        return true;
    }

    function handAgent(tabId, words) {
        const answer = window.agentControlSource.askAgent(tabId, words);
        if (answer.ok)
            return;
        if (answer.code === "allow-agents") {
            window.agentQuestionTabId = tabId;
            window.agentQuestionWords = words;
            window.agentQuestionOpen = true;
            return;
        }
        const program = String(answer.program || "");
        if (answer.code === "no-terminal")
            window.showNotice("terminal", qsTr("Omaweb could not find %1").arg(program), qsTr(
                                  "It opens your terminal. Install it to ask an agent."), 8000);
        else if (answer.code === "no-agent")
            window.showNotice("smart_toy", qsTr("Omaweb could not find %1").arg(program), qsTr(
                                  "Change the agent command in Settings, under agents."), 8000);
        else if (answer.code === "not-started")
            window.showNotice("error", qsTr("Omaweb could not start %1").arg(program), "", 8000);
        else
            window.showNotice("block", qsTr("There is no tab to ask about"));
    }

    // The reader's answer to the question: turning Allow agents on goes on
    // with what they typed, and Not now drops it.
    function answerAgentQuestion(turnOn) {
        const tabId = window.agentQuestionTabId;
        const words = window.agentQuestionWords;
        window.agentQuestionOpen = false;
        window.agentQuestionTabId = "";
        window.agentQuestionWords = "";
        if (!turnOn || !window.agentControlSource)
            return;
        window.agentControlSource.allowAgents = true;
        window.handAgent(tabId, words);
    }

    // Stop on an Agent tab's row or on its window's bar: the core closes the
    // connection that drives it, and every tab it drove is the reader's again.
    function stopAgentOf(tabId) {
        if (engineLoader.agentControl)
            engineLoader.agentControl.stopAgent(tabId);
    }

    // The film's Agent beat, which has no pointer either: the window holds a
    // tab's row as a pointer resting on it would, so Stop shows beside Close,
    // and answers where Stop is and the row's line under its title. `mode`
    // is "hold"; "where" only answers, so the pointer can be drawn on its way
    // there first; and "stop" presses Stop, as a click would. An empty id lets
    // the row go.
    function holdTabRow(tabId, mode) {
        const id = String(tabId || "");
        if (id.length === 0) {
            sidebar.heldTabId = "";
            return {
                ok: true
            };
        }
        const row = sidebar.tabRow(id);
        if (!row || !row.showsAgent) {
            return {
                ok: false,
                code: "not-found",
                error: "The sidebar shows no Agent tab " + id + "."
            };
        }
        if (mode === "hold")
            sidebar.heldTabId = id;
        const button = row.agentStopButton;
        const corner = button.mapToItem(window.contentItem, 0, 0);
        const held = {
            ok: true,
            x: corner.x,
            y: corner.y,
            width: button.width,
            height: button.height,
            windowWidth: window.contentItem.width,
            windowHeight: window.contentItem.height,
            line: row.agentLine
        };
        if (mode === "stop") {
            sidebar.heldTabId = "";
            // After the answer, since stopping closes connections the request
            // may share a socket with.
            Qt.callLater(window.stopAgentOf, id);
        }
        return held;
    }

    // The introductory film has no pointer, so its recording holds a Space's
    // name on show through the footer button's own hover state, and draws a
    // cursor where this answers the button is. An empty id lets the name go.
    // Only a browser built with OMAWEB_FILM_HOOKS passes the request on
    // (scripts/record_film.py).
    function holdSpaceNote(spaceId) {
        const id = String(spaceId || "");
        if (id.length === 0) {
            sidebar.heldSpaceId = "";
            return {
                ok: true
            };
        }
        const button = sidebar.spaceButton(id);
        if (!button || !button.visible) {
            return {
                ok: false,
                code: "not-found",
                error: "The footer shows no Space " + id + "."
            };
        }
        sidebar.heldSpaceId = id;
        const corner = button.mapToItem(window.contentItem, 0, 0);
        return {
            ok: true,
            x: corner.x,
            y: corner.y,
            width: button.width,
            height: button.height,
            windowWidth: window.contentItem.width,
            windowHeight: window.contentItem.height
        };
    }

    // The film's Omnibar beat presses Down until its suggestion is the row
    // selected (scripts/record_film.py). This answers the selected row's kind
    // and title, or null for none.
    function omnibarSelection() {
        const row = omnibar.selectedRow;
        if (row === null)
            return {
                ok: true,
                row: null
            };
        return {
            ok: true,
            row: {
                kind: row.kind,
                title: row.title
            }
        };
    }

    // The film's Blocking beat clicks the Site information button, then the
    // card's blocked tile. Its recording has no pointer, so this answers where
    // `target` ("button" or "blocked") is, for the edit to draw one there, and with
    // `press` clicks it as a pointer would. Either way, or with no target, it
    // answers what the card shows and where it is. Only a browser built with
    // OMAWEB_FILM_HOOKS passes the request on (scripts/record_film.py).
    function pointAtSiteInformation(target, press) {
        const card = siteInformationCard;
        const button = sidebar.siteInformationButton;
        const named = String(target || "");
        function rectangle(item) {
            const corner = item.mapToItem(window.contentItem, 0, 0);
            return {
                x: corner.x,
                y: corner.y,
                width: item.width,
                height: item.height
            };
        }
        if (named.length > 0 && named !== "button" && named !== "blocked") {
            return {
                ok: false,
                code: "bad-request",
                error: "There is no " + named + " to point at."
            };
        }
        const item = named === "button" ? button : named === "blocked" && window.siteInformationOpen
                                          ? card.tileItem("blocked") : null;
        if (named.length > 0 && (!item || !item.visible)) {
            return {
                ok: false,
                code: "not-found",
                error: named === "button" ? "The address shows no Site information button." :
                                            "Site information shows no blocked tile."
            };
        }
        const answer = item ? rectangle(item) : {};
        if (press && named === "button") {
            if (window.siteInformationOpen)
                window.dismissSiteInformation();
            else
                window.openSiteInformation("");
        } else if (press && named === "blocked") {
            card.openTile(card.tiles.findIndex(tile => tile.key === "blocked"));
        }
        answer.ok = true;
        answer.open = window.siteInformationOpen;
        answer.detail = card.detail;
        const listed = card.detail === "blocked" ? card.refusals.requests : [];
        answer.listed = listed.slice(0, card.listedRefusals).map(refusal => card.requestLabel(
                                                                                refusal.address));
        answer.button = rectangle(button);
        answer.card = rectangle(card);
        answer.windowWidth = window.contentItem.width;
        answer.windowHeight = window.contentItem.height;
        return answer;
    }

    // `omaweb commands` and `omaweb run` reach this window's command registry,
    // and only the ordinary window's.
    Connections {
        target: window.agentControlSource

        function onCommandRequested(requestId, request) {
            if (request.verb === "film-row") {
                window.agentControlSource.answerCommand(requestId, window.holdTabRow(request.tabId,
                                                                                     request.mode));
                return;
            }
            if (request.verb === "film-site") {
                window.agentControlSource.answerCommand(requestId, window.pointAtSiteInformation(
                                                            request.target, request.press));
                return;
            }
            if (request.verb === "film-omnibar") {
                window.agentControlSource.answerCommand(requestId, window.omnibarSelection());
                return;
            }
            if (request.verb === "film-hover") {
                window.agentControlSource.answerCommand(requestId, window.holdSpaceNote(
                                                            request.spaceId));
                return;
            }
            window.agentControlSource.answerCommand(requestId, browserCommands.answerAgent(
                                                        request));
        }

        // `omaweb focus --raise` is how Omarchy's menu sends the reader here, from a window
        // that has the keyboard.
        function onWindowRequested() {
            window.raise();
            window.requestActivate();
        }
    }

    // The Space grant the reader is being asked for, as the prompt bar reads a
    // prompt. It stands over whatever page is on show, since the Space asked
    // for is usually not the one on show.
    readonly property var agentGrantRequest: window.agentControlSource
                                             ? window.agentControlSource.grantRequest : ({})
    readonly property bool agentGrantOpen: String(window.agentGrantRequest.spaceId || "").length > 0
    readonly property var agentGrantPrompt: window.agentGrantOpen ? window.grantPrompt(
                                                                        window.agentGrantRequest) : (
                                                                        {})

    function grantPrompt(request) {
        const space = String(request.spaceName);
        return {
            "kind": "agent-grant",
            "message": qsTr("An Agent named %1 wants to use Space %2").arg(request.name).arg(space),
            "detail": qsTr(
                          "It could read and act in every tab of %1, Pinned tabs too, until you revoke it in Settings.").arg(
                          space)
        };
    }

    // The reader let a site through HTTPS-only mode: for this load, or for
    // good in this Space, which a Private window never keeps.
    function loadPlainHttp(failure, always) {
        const engine = engineLoader.item;
        const plainUrl = String(failure.plainUrl || "");
        if (!engine || plainUrl.length === 0)
            return;
        if (always)
            window.windowBrowser.rememberPlainHttp(plainUrl);
        if (window.httpsOnlyPolicy)
            window.httpsOnlyPolicy.allowOnce(engine.spaceId, plainUrl);
        // The view is on the upgraded address its load failed at, so the
        // plain one is a navigation of its own; a site that sent the load
        // back left the view on the plain address, which a reload asks again.
        if (String(engine.currentUrl) === plainUrl)
            engine.reloadPage();
        else
            engine.currentUrl = plainUrl;
    }

    // What a capture on its way is for, keyed by the file it is written to:
    // the downloads list, or the clipboard.
    property var pendingCaptures: ({})

    // The page area as the engine drew it, or with `fullPage` the whole page
    // from top to bottom, saved into the downloads location or copied. A tab
    // with no page has nothing to capture, and says so rather than saving a
    // picture of Omaweb's own Start page. `command` is the command's title,
    // which the notices name.
    function screenshotPage(command, toClipboard, fullPage) {
        // A Space at rest and a blank tab both show the Start page, and are
        // told so by name; Settings or History over them leaves no page at all.
        if (!engineLoader.item || window.windowBrowser.activeTabBlank) {
            window.showNotice("block", qsTr("%1 is not available").arg(command),
                              window.startPageShown ? qsTr(
                                                          "The Start page is not a page to capture") :
                                                      qsTr("There is no page here"));
            return;
        }
        const destination = toClipboard ? SystemClipboard.reserveImage() :
                                          window.downloads.screenshotDestination(
                                              window.windowBrowser.downloadDirectory,
                                              window.windowBrowser.activeTitle);
        if (destination.length === 0) {
            window.showNotice("error", qsTr("%1 failed").arg(command), qsTr(
                                  "The downloads location cannot be written to"));
            return;
        }
        const pending = window.pendingCaptures;
        pending[destination] = {
            "clipboard": toClipboard,
            "page": window.windowBrowser.activeUrl
        };
        if (fullPage)
            engineLoader.capturePageFully(destination);
        else
            engineLoader.capturePage(destination);
    }

    function presentCapture(destination, succeeded, reason) {
        const capture = window.pendingCaptures[destination];
        if (!capture)
            return;
        delete window.pendingCaptures[destination];
        if (!succeeded) {
            window.showNotice("error", qsTr("Screenshot failed"), String(reason || "").length > 0
                              ? reason : qsTr("The page could not be captured"));
            return;
        }
        if (!capture.clipboard) {
            window.downloads.saved(destination, capture.page);
        } else if (SystemClipboard.copyImage(destination)) {
            window.showNotice("content_copy", qsTr("Screenshot copied"), "", 3000);
        } else {
            window.showNotice("error", qsTr("Screenshot failed"), qsTr(
                                  "The clipboard did not take the image"));
        }
    }

    function presentPrint(destination, succeeded) {
        if (!succeeded) {
            PagePrinter.discard(destination);
            window.showNotice("print_disabled", qsTr("Printing failed"), qsTr(
                                  "The page could not be rendered for printing"));
            return;
        }
        if (!PagePrinter.present(destination, window.windowBrowser.activeTitle, window)) {
            window.showNotice("print_disabled", qsTr("Printing failed"), qsTr(
                                  "This desktop has no print dialog to present"));
        }
    }

    // The reader's own fullscreen. A site's is `siteFullscreenActive`, and the
    // two are tracked apart so handing one back never takes the other away.
    function toggleBrowserFullscreen() {
        window.browserFullscreen = !window.browserFullscreen;
        window.applyFullscreen();
    }

    function applyFullscreen() {
        window.visibility = (window.browserFullscreen || engineLoader.siteFullscreenActive)
                ? Window.FullScreen : Window.Windowed;
    }

    // The window is also the desktop's to move: a menu command, ⌃⌘F, or the
    // green button all take it in and out of fullscreen without asking Omaweb.
    // What Omaweb believes is read back off the window afterwards, or the next
    // fullscreen command would toggle the wrong way and appear to do nothing.
    onVisibilityChanged: window.reconcileFullscreen()

    function reconcileFullscreen() {
        const filling = window.visibility === Window.FullScreen;
        if (!filling && engineLoader.siteFullscreenActive) {
            // The screen was handed back by a route the page knows nothing
            // about, and a page left believing it still has the screen draws
            // for one. Telling it is also what gives the outline back.
            window.exitSiteFullscreen();
            return;
        }
        window.browserFullscreen = filling && !engineLoader.siteFullscreenActive;
    }

    function exitSiteFullscreen() {
        engineLoader.exitSiteFullscreen();
    }

    // The panel is opened to type in, so the editor takes the keyboard; closed,
    // the keyboard goes back to the page.
    function toggleSiteStylePanel() {
        if (window.siteStylePanelOpen) {
            window.closeSiteStylePanel();
            return;
        }
        if (!window.siteStyleAvailable)
            return;
        window.siteStylePanelOpen = true;
        siteStylePanel.focusEditor();
    }

    // A site style's Edit in Settings: the panel on that host over a page of
    // it, the one on show if it is one, or the file in the reader's editor
    // where no page of the host is open here.
    function editSiteStyle(host) {
        const under = function (url) {
            return window.readerSiteStyles.reaches(host, url);
        };
        let tabId = under(window.windowBrowser.activeUrl) ? window.windowBrowser.activeTabId : "";
        const tabs = window.windowBrowser.tabs;
        for (let row = 0; tabId.length === 0 && row < tabs.rowCount(); ++row) {
            const index = tabs.index(row, 0);
            if (under(tabs.data(index, Qt.UserRole + 3)))
                tabId = String(tabs.data(index, Qt.UserRole + 1));
        }
        if (tabId.length === 0 || !window.siteStylesHere) {
            window.readerSiteStyles.openInEditor(host);
            return;
        }
        window.settingsOpen = false;
        window.windowBrowser.activateTab(tabId);
        window.siteStylePanelOpen = true;
        siteStylePanel.chooseHost(host);
        siteStylePanel.focusEditor();
    }

    function closeSiteStylePanel() {
        const focused = window.focusedRegionName() === "site-style";
        window.siteStylePanelOpen = false;
        if (focused)
            window.focusPage();
    }

    function toggleDeveloperTools() {
        if (!window.developerToolsAvailable)
            return;
        window.windowBrowser.toggleDeveloperTools();
    }

    function inspectElement() {
        if (!window.developerToolsAvailable)
            return;
        engineLoader.inspectElement();
    }

    function setDeveloperToolsWidth(width) {
        window.developerToolsWidth = Math.round(Math.max(window.developerToolsMinimumWidth, Math.min(
                                                             window.developerToolsMaximumWidth,
                                                             width)));
    }

    function setSidebarWidth(width) {
        window.sidebarWidth = Math.round(Math.max(window.sidebarMinimumWidth, Math.min(
                                                      window.sidebarMaximumWidth, width)));
    }

    // Widening is also the way back from a hidden sidebar: asking for more of
    // something that is not there means show it.
    function nudgeSidebar(step) {
        if (window.sidebarCollapsed) {
            if (step < 0)
                return;
            window.sidebarCollapsed = false;
        }
        window.setSidebarWidth(window.sidebarWidth + step);
    }

    // A window narrow enough to break the clamp pulls the sidebar back in
    // with it, so the page is never squeezed out of its own window.
    onSidebarMaximumWidthChanged: window.setSidebarWidth(window.sidebarWidth)
    onDeveloperToolsMaximumWidthChanged: window.setDeveloperToolsWidth(window.developerToolsWidth)

    // A width the reader chose outlives the session that chose it. The clamp
    // runs on the way back in, so a saved width from a wider window or an older
    // build still lands somewhere usable.
    function restoreSidebarWidth() {
        const saved = parseFloat(window.windowBrowser.preference("sidebar-width", ""));
        if (!isNaN(saved))
            window.setSidebarWidth(saved);
    }

    function restoreDeveloperToolsWidth() {
        const saved = parseFloat(window.windowBrowser.preference("developer-tools-width", ""));
        if (!isNaN(saved))
            window.setDeveloperToolsWidth(saved);
    }

    function restoreTabAppearance() {
        window.useFavicons = window.windowBrowser.preference("use-favicons", "true") === "true";
        window.tintFavicons = window.windowBrowser.preference("tint-favicons", "false") === "true";
    }

    function restoreChromeAppearance() {
        window.glanceEnabled = window.windowBrowser.preference("glance", "true") === "true";
        window.newTabShowsStartPage = window.windowBrowser.preference("new-tab-start-page",
                                                                      "false") === "true";
        window.sidebarNewTab = window.windowBrowser.preference("sidebar-new-tab", "true")
                === "true";
        const scene = window.windowBrowser.preference("start-page-scene", "crt-road");
        window.startPageScene = window.startPageScenes.indexOf(scene) >= 0 ? scene : "crt-road";
        window.startPageGlass = window.windowBrowser.preference("start-page-glass", "true")
                === "true";
        window.telemetryText = window.windowBrowser.preference("telemetry-text", "large")
                === "small" ? "small" : "large";
        const hidden = window.windowBrowser.preference("telemetry-hidden", "").split(",");
        window.telemetryHidden = window.telemetryModules.filter(module => hidden.indexOf(module)
                                                                          >= 0);
        window.sidebarSide = window.windowBrowser.preference("sidebar-side", "left") === "right"
                ? "right" : "left";
        window.spaceColours = window.windowBrowser.preference("space-colours", "true") === "true";
    }

    function restoreAppIcon() {
        window.appIcon = window.windowBrowser.preference("app-icon", "black-and-white") === "theme"
                ? "theme" : "black-and-white";
    }

    function setAppIcon(icon) {
        window.appIcon = icon;
        window.windowBrowser.setPreference("app-icon", icon);
    }

    function setSidebarSide(side) {
        window.sidebarSide = side;
        window.windowBrowser.setPreference("sidebar-side", side);
    }

    function setStartPageScene(scene) {
        window.startPageScene = scene;
        window.windowBrowser.setPreference("start-page-scene", scene);
    }

    function setStartPageGlass(enabled) {
        window.startPageGlass = enabled;
        window.windowBrowser.setPreference("start-page-glass", enabled ? "true" : "false");
    }

    // A Telemetry module on or off, kept in the order the Scene drops them.
    function setTelemetryModule(module, shown) {
        const hidden = window.telemetryModules.filter(key => key === module ? !shown :
                                                                              window.telemetryHidden.indexOf(
                                                                                  key) >= 0);
        window.telemetryHidden = hidden;
        window.windowBrowser.setPreference("telemetry-hidden", hidden.join(","));
    }

    function setTelemetryText(size) {
        window.telemetryText = size;
        window.windowBrowser.setPreference("telemetry-text", size);
    }

    // The Spaces of this window, for the Telemetry Scene: their ids, whose
    // refusals it counts, and their names with what the renderers of their
    // open pages hold, each renderer once.
    function telemetrySpaceIds() {
        // A Private window's pages are refused under its session's empty
        // Space, as sessionSpaceId says.
        if (window.privateWindow)
            return [window.windowBrowser.sessionSpaceId];
        const spaces = window.windowBrowser.spaces;
        const ids = [];
        for (let row = 0; row < spaces.rowCount(); ++row)
            ids.push(spaces.data(spaces.index(row, 0), Qt.UserRole + 1));
        return ids;
    }

    // What each Space's pages hold, in RAM and in swap, from the renderers
    // their engines name. A renderer drawing two of a Space's pages is counted
    // once, and a released page has no engine to count.
    function telemetrySpaces() {
        const spaces = window.windowBrowser.spaces;
        const renderers = {};
        const pages = {};
        for (const tabId in engineLoader.engines) {
            const engine = engineLoader.engines[tabId];
            const pid = engine ? engine.renderProcessPid : 0;
            if (pid <= 0)
                continue;
            const spaceId = engineLoader.engineSpaces[tabId];
            renderers[pid] = spaceId;
            pages[spaceId] = (pages[spaceId] || 0) + 1;
        }
        const out = [];
        for (let row = 0; row < spaces.rowCount(); ++row) {
            const index = spaces.index(row, 0);
            const spaceId = spaces.data(index, Qt.UserRole + 1);
            let bytes = 0;
            for (const pid in renderers) {
                if (renderers[pid] === spaceId)
                    bytes += ProcessResources.memoryBytes(Number(pid));
            }
            out.push({
                         "spaceId": spaceId,
                         "name": spaces.data(index, Qt.UserRole + 2),
                         "pages": pages[spaceId] || 0,
                         "bytes": bytes
                     });
        }
        return out;
    }

    // The sampler runs while the reader has Telemetry chosen, whether or not
    // a Start page is on show, so a new tab's graphs are full. The window
    // whose Scene settings are shown decides: a Private window opened from an
    // ordinary one leaves it to that one.
    Binding {
        target: TelemetrySampler
        property: "running"
        value: window.startPageScene === "telemetry"
        when: window.sceneSettingsWindow === window
    }

    function setSpaceColours(enabled) {
        window.spaceColours = enabled;
        window.windowBrowser.setPreference("space-colours", enabled ? "true" : "false");
    }

    function setGlanceEnabled(enabled) {
        window.glanceEnabled = enabled;
        window.windowBrowser.setPreference("glance", enabled ? "true" : "false");
    }

    function setSidebarNewTab(enabled) {
        window.sidebarNewTab = enabled;
        window.windowBrowser.setPreference("sidebar-new-tab", enabled ? "true" : "false");
    }

    function setNewTabShowsStartPage(enabled) {
        window.newTabShowsStartPage = enabled;
        window.windowBrowser.setPreference("new-tab-start-page", enabled ? "true" : "false");
    }

    function setUseFavicons(enabled) {
        window.useFavicons = enabled;
        window.windowBrowser.setPreference("use-favicons", enabled ? "true" : "false");
    }

    function setTintFavicons(enabled) {
        window.tintFavicons = enabled;
        window.windowBrowser.setPreference("tint-favicons", enabled ? "true" : "false");
    }

    // A Link rule sent a link from another app to a Space the reader has not
    // got, so it opened in the Space on show instead.
    Connections {
        target: window.windowBrowser

        function onLinkRuleSpaceMissing(spaceName) {
            window.showNotice("link_off", qsTr("No Space named %1, opened here").arg(spaceName), "",
                              5000);
        }
    }

    Connections {
        target: engineLoader.item
        ignoreUnknownSignals: true

        function onLastLoadNameUnresolvedChanged() {
            window.noteLookupFailure();
        }
    }

    Connections {
        target: engineLoader

        function onItemChanged() {
            window.noteLookupFailure();
            // A kept Glance's page is drawn by its tab now. Not before: making
            // the tab changes what the host shows once already.
            const drawsKept = window.keptEngine !== null && engineLoader.item === window.keptEngine;
            if (glance.keeping && drawsKept)
                glance.settle();
        }
    }

    Connections {
        target: window.windowBrowser

        function onPreferenceChanged(name) {
            if (name === "glance" || name === "start-page-scene" || name === "start-page-glass" || name
                    === "sidebar-side" || name === "space-colours" || name === "telemetry-text"
                    || name === "telemetry-hidden" || name === "new-tab-start-page" || name
                    === "sidebar-new-tab")
                window.restoreChromeAppearance();
            else if (name === "app-icon")
                window.restoreAppIcon();
            else if (name === "use-favicons" || name === "tint-favicons")
                window.restoreTabAppearance();
        }

        function onKnownExtensionsChanged() {
            window.readKnownExtensions();
        }

        // Said where the reader asked, which is Settings, and also as a notice:
        // a download starts from a switch and finishes minutes later, by which
        // time the reader has gone back to reading.
        function onKnownExtensionFailed(key, reason) {
            window.extensionFailure = reason;
            window.showNotice("extension_off", qsTr("The extension was not installed"), reason,
                              8000);
        }
    }

    onSidebarWidthChanged: sidebarWidthWriter.restart()
    onDeveloperToolsWidthChanged: developerToolsWidthWriter.restart()

    // A drag reports every pixel it crosses. The store hears the width the
    // hand came to rest at, not the path it took to get there.
    Timer {
        id: sidebarWidthWriter
        interval: 400
        onTriggered: window.windowBrowser.setPreference("sidebar-width", String(
                                                            window.sidebarWidth))
    }

    Timer {
        id: developerToolsWidthWriter
        interval: 400
        onTriggered: window.windowBrowser.setPreference("developer-tools-width", String(
                                                            window.developerToolsWidth))
    }

    // 1 allow once, 2 always allow, 3 block — the decisions BrowserController
    // stores, in the order the bar offers them.
    function askPermission(engine, requestId, origin, permission) {
        window.pendingPermissionRequest = requestId;
        window.pendingPermissionResponder = engine;
        window.pendingPermissionOrigin = origin;
        window.pendingPermissionType = permission;
        window.permissionOpen = true;
    }

    // What the tab beside asked while it was beside, asked once it is the
    // active tab. One question stands at a time; the rest wait their turn
    // behind it, and a question whose page is gone is dropped.
    property var heldPermissionRequests: []
    function presentHeldPermissionRequests() {
        if (window.permissionOpen || window.heldPermissionRequests.length === 0)
            return;
        const held = window.heldPermissionRequests.filter(function (request) {
            return request.engine !== null;
        });
        window.heldPermissionRequests = held;
        for (let index = 0; index < held.length; ++index) {
            const request = held[index];
            if (request.engine !== engineLoader.item)
                continue;
            window.heldPermissionRequests = held.slice(0, index).concat(held.slice(index + 1));
            window.askPermission(request.engine, request.requestId, request.origin,
                                 request.permission);
            return;
        }
    }
    onPermissionOpenChanged: if (!permissionOpen)
                                 window.presentHeldPermissionRequests()

    function respondToPermission(decision) {
        window.windowBrowser.setPermissionDecision(window.pendingPermissionOrigin,
                                                   window.pendingPermissionType, decision,
                                                   window.pendingPermissionResponder ? String(
                                                                                           window.pendingPermissionResponder.spaceId
                                                                                           || "") : "");
        if (window.pendingPermissionResponder) {
            window.pendingPermissionResponder.respondToPermission(window.pendingPermissionRequest,
                                                                  decision);
        }
        window.permissionOpen = false;
        window.pendingPermissionResponder = null;
    }

    // The engine is blocking the load and waiting. An exception is offered only
    // for what the core's rule allows: an overridable, non-fatal failure in the
    // main frame of a Local-development site. Everything else is refused here,
    // and nothing about an answer is written down.
    function showCertificateError(engine, requestId, failure, inFront) {
        // A question about a page nobody is looking at is a question the reader
        // cannot answer, so it is refused: a retained tab in another Space
        // reaches no bar. An Auxiliary window is in front of them by
        // definition, and says so.
        const visible = inFront === true || window.inFront(engine);
        const offerable = visible && window.windowBrowser.mayOfferCertificateException(failure.url,
                                                                                       failure.overridable
                                                                                       === true, failure.mainFrame
                                                                                       === true, failure.fatal
                                                                                       === true);
        if (!offerable) {
            engine.respondToCertificateError(requestId, false);
            return;
        }
        window.pendingCertificateFailure = failure;
        window.pendingCertificateFailureId = requestId;
        window.pendingCertificateResponder = engine;
        window.certificateQuestionOpen = true;
    }

    // Site information floats from the address, so a collapsed sidebar peeks
    // for as long as the card is open. `detail` opens it at one of its tiles.
    function openSiteInformation(detail) {
        if (window.sidebarCollapsed)
            window.sidebarPeeked = true;
        if (detail !== "certificate")
            window.siteInformationFromQuestion = false;
        siteInformationCard.detail = detail || "";
        siteInformationLayer.place();
        window.siteInformationOpen = true;
        siteInformationCard.forceActiveFocus();
    }

    function closeSiteInformation() {
        window.siteInformationOpen = false;
        window.siteInformationFromQuestion = false;
    }

    // Escape at the card's top, or a click off it: the keyboard goes back to
    // where the card was asked from, the certificate question or the page.
    function dismissSiteInformation() {
        const fromQuestion = window.siteInformationFromQuestion;
        window.closeSiteInformation();
        if (fromQuestion && window.certificateQuestionOpen)
            certificateQuestionBar.forceActiveFocus();
        else
            window.focusPage();
    }

    // The certificate question's chain is one the engine refused before any
    // page arrived over it, so the card shows that one rather than the page's.
    function showRefusedCertificate(chain, address) {
        if (!chain || chain.length === 0)
            return;
        const text = String(address);
        const separator = text.indexOf("://");
        window.refusedCertificateChain = chain;
        window.refusedCertificateOrigin = (separator === -1 ? text : text.substring(separator + 3)).split(
                    "/")[0];
        window.openSiteInformation("certificate");
        window.siteInformationFromQuestion = true;
    }

    function respondToCertificateError(accepted) {
        if (window.pendingCertificateResponder) {
            window.pendingCertificateResponder.respondToCertificateError(
                        window.pendingCertificateFailureId, accepted);
        }
        // The engine will now keep the accepted certificate for as long as its
        // profile lives and stop reporting the failure. Recording the waiver
        // is what lets the address trigger keep saying the check was waived.
        if (accepted) {
            window.windowBrowser.recordCertificateException(window.pendingCertificateFailure.url);
        }
        window.certificateQuestionOpen = false;
        window.pendingCertificateResponder = null;
        window.pendingCertificateFailureId = "";
    }

    // A third party a page had refused can be allowed for one named flow, and
    // an allowance can be taken back. Both are rows rather than buttons: the
    // reader is choosing among origins they cannot judge by name, so each row
    // says the whole origin and what allowing it would be for.
    function refreshThirdPartyRows() {
        const rows = [];
        const allowances = window.windowBrowser.thirdPartyCookieAllowances();
        for (let index = 0; index < allowances.length; ++index) {
            rows.push({
                          "label": qsTr("stop allowing %1").arg(allowances[index].origin),
                          "note": allowances[index].purpose === "payment" ? qsTr(
                                                                                "allowed for a payment") :
                                                                            qsTr("allowed for a sign-in"),
                          "origin": allowances[index].origin,
                          "purpose": ""
                      });
        }
        // Read from the card, which asked the engine's filter when it opened.
        // Asking again here would be a second place that knows how to.
        const refused = siteInformationCard.refusedThirdParties;
        for (let index = 0; index < refused.length; ++index) {
            rows.push({
                          "label": qsTr("allow %1 for a sign-in").arg(refused[index]),
                          "note": qsTr("until this session ends"),
                          "origin": refused[index],
                          "purpose": "authentication"
                      });
            rows.push({
                          "label": qsTr("allow %1 for a payment").arg(refused[index]),
                          "note": qsTr("until this session ends"),
                          "origin": refused[index],
                          "purpose": "payment"
                      });
        }
        window.thirdPartyRows = rows;
    }

    function answerThirdPartyRow(index) {
        const row = window.thirdPartyRows[index];
        if (!row)
            return;
        if (row.purpose.length === 0) {
            if (window.windowBrowser.revokeThirdPartyCookieAllowance(row.origin)) {
                window.showNotice("cookie", qsTr("Stopped allowing %1").arg(row.origin), qsTr(
                                      "it is refused again from the next request"), 4200);
            }
            return;
        }
        if (window.windowBrowser.allowThirdPartyCookies(row.origin, row.purpose)) {
            window.showNotice("cookie", qsTr("Allowing %1").arg(row.origin), row.purpose
                              === "payment" ? qsTr(
                                                  "for a payment · until this session ends · reload the page to use it") :
                                              qsTr("for a sign-in · until this session ends · reload the page to use it"),
                              4200);
        }
    }

    function resetSitePermissions() {
        const origin = window.windowBrowser.activeUrl;
        const reset = window.windowBrowser.resetSitePermissions(origin);
        // Reloading does not take a capability off a page: the engine answers a
        // granted one from a store keyed by the frame that asked, and a reload
        // reuses that frame. Opening the site again is a new frame, and asks.
        window.showNotice(reset ? "shield_person" : "block", reset ? qsTr(
                                                                         "Reset every decision for this site") :
                                                                     qsTr("Could not reset the decisions for this site"),
                          reset ? qsTr(
                                      "a page already holding one keeps it until you open the site again") :
                                  "");
    }

    // The page the reader is looking at: the tab on show, or the Glance over
    // it. A question from any other page is one they cannot answer.
    // The engine in front whose page has a field form history may keep
    // focused: the Glance's, or else the tab's beneath it.
    function formFieldEngine() {
        if (window.glanceEngine && window.glanceEngine.formField)
            return window.glanceEngine;
        const tab = engineLoader.item;
        return tab && tab.formField ? tab : null;
    }

    function inFront(engine) {
        return engine !== null && (engine === engineLoader.item || engine === window.glanceEngine);
    }

    function showBrowserPrompt(engine, requestId, prompt) {
        if (!window.inFront(engine)) {
            engine.respondToBrowserPrompt(requestId, false, {});
            return;
        }
        const tabId = window.windowBrowser.activeTabId;
        const prompts = Object.assign({}, window.browserPromptsByTab);
        // The prompt this one takes the place of is answered, or the page
        // that asked would wait on it for good.
        const replaced = prompts[tabId];
        if (replaced && replaced.responder)
            replaced.responder.respondToBrowserPrompt(replaced.requestId, false, {});
        prompts[tabId] = {
            "responder": engine,
            "requestId": requestId,
            "prompt": prompt,
            "generation": engine.pageGeneration
        };
        window.browserPromptsByTab = prompts;
        window.presentBrowserPromptForActiveTab();
    }

    function presentBrowserPromptForActiveTab() {
        const tabId = window.windowBrowser.activeTabId;
        const pending = window.browserPromptsByTab[tabId];
        if (!pending) {
            window.browserPromptOpen = false;
            window.pendingBrowserPromptResponder = null;
            window.pendingBrowserPromptId = "";
            window.pendingBrowserPromptTabId = "";
            window.pendingBrowserPrompt = ({});
            return;
        }
        if (!pending.responder || Number(pending.generation) !== Number(
                    pending.responder.pageGeneration)) {
            const prompts = Object.assign({}, window.browserPromptsByTab);
            delete prompts[tabId];
            window.browserPromptsByTab = prompts;
            if (pending.responder)
                pending.responder.respondToBrowserPrompt(pending.requestId, false, {});
            window.presentBrowserPromptForActiveTab();
            return;
        }
        window.pendingBrowserPromptResponder = pending.responder;
        window.pendingBrowserPromptId = pending.requestId;
        window.pendingBrowserPromptTabId = tabId;
        window.pendingBrowserPrompt = pending.prompt;
        window.browserPromptOpen = true;
    }

    function respondToBrowserPrompt(accepted, text, user, password, stopPrompts, remember) {
        const responder = window.pendingBrowserPromptResponder;
        const tabId = window.pendingBrowserPromptTabId;
        if (responder) {
            responder.respondToBrowserPrompt(window.pendingBrowserPromptId, accepted, {
                                                 "text": text,
                                                 "user": user,
                                                 "password": password,
                                                 "stopPrompts": stopPrompts,
                                                 "remember": remember
                                             });
        }
        const prompts = Object.assign({}, window.browserPromptsByTab);
        delete prompts[tabId];
        window.browserPromptsByTab = prompts;
        window.presentBrowserPromptForActiveTab();
    }

    // Each step of a request comes under the request's id. The first one opens
    // the bar, the later ones change it in place, and a closed one puts it
    // away. A request from a page the reader is not looking at, or made while
    // another stands, is declined: the reader could not see what a touch of
    // their key would answer.
    function showSecurityKey(engine, requestId, step, inFront) {
        const current = window.securityKeyResponder === engine && window.securityKeyRequestId
              === requestId;
        if (step.state === "closed") {
            if (current)
                window.clearSecurityKey();
            return;
        }
        const visible = inFront === true || window.inFront(engine);
        if (!current && (window.securityKeyResponder !== null || !visible)) {
            engine.respondToSecurityKey(requestId, {
                                            "action": "cancel"
                                        });
            return;
        }
        if (!current) {
            window.securityKeyResponder = engine;
            window.securityKeyRequestId = requestId;
            window.securityKeyTabId = inFront === true ? "" : window.windowBrowser.activeTabId;
        }
        window.securityKeyStep = step;
    }

    function clearSecurityKey() {
        window.securityKeyResponder = null;
        window.securityKeyRequestId = "";
        window.securityKeyTabId = "";
        window.securityKeyStep = ({});
    }

    // A decline puts the bar away at once. The engine reports the request
    // closed afterwards, and that finds nothing left to put away.
    function answerSecurityKey(answer) {
        const responder = window.securityKeyResponder;
        const requestId = window.securityKeyRequestId;
        if (!responder)
            return;
        if (answer.action === "cancel")
            window.clearSecurityKey();
        responder.respondToSecurityKey(requestId, answer);
    }

    function declineSecurityKey() {
        window.answerSecurityKey({
                                     "action": "cancel"
                                 });
    }

    function openLocalFile(fileUrl) {
        const address = String(fileUrl);
        if (!address.startsWith("file:"))
            return;
        window.windowBrowser.openInput(address, false);
    }

    function requestOpenFile() {
        openFileDialog.open();
    }

    function showFileSelection(engine, requestId, selection) {
        if (!window.inFront(engine)) {
            engine.respondToFileSelection(requestId, []);
            return;
        }
        window.pendingFileSelectionResponder = engine;
        window.pendingFileSelectionId = requestId;
        window.pendingFileSelectionTabId = window.windowBrowser.activeTabId;
        window.pendingFileSelection = selection;
        pageFileDialog.mode = selection.mode;
        pageFileDialog.acceptedTypes = selection.mimeTypes || [];
        pageFileDialog.startAt(window.windowBrowser.downloadDirectory, selection.suggestedName);
        pageFileDialog.open();
    }

    function respondToFileSelection(files) {
        const responder = window.pendingFileSelectionResponder;
        const requestId = window.pendingFileSelectionId;
        window.pendingFileSelectionResponder = null;
        window.pendingFileSelectionId = "";
        window.pendingFileSelectionTabId = "";
        window.pendingFileSelection = ({});
        if (responder)
            responder.respondToFileSelection(requestId, files);
        pageFileDialog.close();
    }

    function cancelTabModalRequests() {
        if (window.browserPromptOpen)
            window.respondToBrowserPrompt(false, "", "", "", false, false);
        if (window.pendingFileSelectionResponder)
            window.respondToFileSelection([]);
        window.pageMenuOpen = false;
        window.forgetPendingSave();
    }

    function reconcileTabModalRequests() {
        const active = window.windowBrowser.activeTabId;
        window.presentBrowserPromptForActiveTab();
        if (window.pendingFileSelectionResponder && window.pendingFileSelectionTabId !== active)
            window.respondToFileSelection([]);
        if (window.pendingSaveEngine && window.pendingSaveTabId !== active)
            window.forgetPendingSave();
        window.pageMenuOpen = false;
    }

    // Recording what the reader asked to save and asking them where to put it
    // are two things. Keeping them apart lets a caller, a test above all, set up
    // a pending save without a dialog standing in the way.
    function recordPendingSave(engine, action) {
        window.pendingSaveEngine = engine;
        window.pendingSaveAction = action;
        window.pendingSaveTabId = window.windowBrowser.activeTabId;
        window.pendingSaveGeneration = Number(engine.pageGeneration);
    }

    function forgetPendingSave() {
        window.pendingSaveEngine = null;
        window.pendingSaveAction = "";
        window.pendingSaveTabId = "";
        window.pendingSaveGeneration = -1;
        saveTargetDialog.close();
    }

    function requestTargetSave(engine, action, url) {
        window.recordPendingSave(engine, action);
        const address = String(url).split("?")[0].split("#")[0];
        const slash = address.lastIndexOf("/");
        const segment = slash >= 0 && slash + 1 < address.length ? address.substring(slash + 1) :
                                                                   "";


        saveTargetDialog.startAt(window.windowBrowser.downloadDirectory, window.decodedName(
                                     segment) || "download");
        saveTargetDialog.open();
    }

    // A link's last segment as the name it spells: `my%20file.zip` is
    // "my file.zip". A segment that is not valid escaping is taken as written.
    function decodedName(segment) {
        try {
            return decodeURIComponent(segment);
        } catch (error) {
            return segment;
        }
    }

    function completeTargetSave(fileUrl) {
        const engine = window.pendingSaveEngine;
        if (engine && engine === engineLoader.item && window.pendingSaveGeneration === Number(
                    engine.pageGeneration))
            engine.performPageContextAction(window.pendingSaveAction, String(fileUrl));
        window.forgetPendingSave();
    }

    // What a committed touchpad swipe does, the way the fingers went: 1 is the
    // next, -1 the previous, as the footer runs. Back and forward goes on the
    // page swiped over, or the page on show, a Glance over the tab included.
    function runSwipe(action, direction, engine) {
        if (action === "back-and-forward") {
            const page = engine || window.glanceEngine || engineLoader;
            if (direction < 0)
                page.goBack();
            else
                page.goForward();
        } else if (action === "switch-space") {
            window.stepSpace(direction);
        } else if (action === "switch-tab") {
            window.stepTab(direction);
        }
    }

    // Three fingers sideways anywhere in the window, over the page included.
    WindowSwipe {
        objectName: "windowSwipe"
        enabled: window.threeFingerSwipeAction !== "nothing"
        distance: window.swipeDistance
        onCommitted: function (direction) {
            window.runSwipe(window.threeFingerSwipeAction, direction, null);
        }
    }

    // The core counts the stops: a split is one of them.
    function stepTab(delta) {
        window.windowBrowser.stepTab(delta);
    }

    function activateTabAt(position) {
        const tabIds = window.windowBrowser.countedTabIds();
        if (position < 0 || position >= tabIds.length)
            return;
        window.windowBrowser.activateTab(tabIds[position]);
    }

    function stepSpace(delta) {
        if (privateWindow)
            return;
        const spaces = window.windowBrowser.spaces;
        const count = spaces.rowCount();
        if (count === 0)
            return;
        let current = 0;
        for (let row = 0; row < count; ++row) {
            if (spaces.data(spaces.index(row, 0), Qt.UserRole + 4)) {
                current = row;
                break;
            }
        }
        const next = (current + delta + count) % count;
        window.windowBrowser.switchSpace(spaces.data(spaces.index(next, 0), Qt.UserRole + 1));
    }

    function activateSpaceAt(position) {
        if (privateWindow)
            return;
        const spaces = window.windowBrowser.spaces;
        if (position < 0 || position >= spaces.rowCount())
            return;
        window.windowBrowser.switchSpace(spaces.data(spaces.index(position, 0), Qt.UserRole + 1));
    }

    function openOmnibar(forNewTab) {
        // A reader who asks for somewhere else while the road still drives to
        // the last destination is done waiting for it: the page takes over.
        window.endStartPageDrive();
        // The Start page is the Omnibar at rest, so asking for the Omnibar or
        // for a new tab while it is on show focuses the one already there,
        // keeping what is typed. Only the command scope is left for the address.
        if (window.startPageShown) {
            if (omnibar.commandScope)
                window.restartStartPageField();
            else
                omnibar.focusField();
            return;
        }
        // A new tab is asked of the Start page, over the page on show, where
        // the reader chose it. Otherwise the Omnibar opens over the page with
        // an empty field, heading to a new tab.
        if (forNewTab && window.newTabShowsStartPage) {
            window.shortcutsOpen = false;
            window.closeGlance();
            window.startPageSummoned = true;
            return;
        }
        const preset = forNewTab ? "" : window.windowBrowser.activeUrl.toString();
        // Suggestions arrive from the search thread, so the panel opens on the
        // typing it was opened for rather than on a scan of the Space's
        // history finishing first.
        window.forgetOmnibarSuggestions();
        if (!window.privateWindow)
            window.windowBrowser.requestHistorySuggestions(preset);
        omnibar.beginAddress(preset, forNewTab);
        omnibarOpen = true;
    }

    // What the Omnibar was answered with, and the Engine suggestion request
    // still out for it: nothing typed before now is listed or asked about.
    function forgetOmnibarSuggestions() {
        window.omnibarSuggestions = [];
        window.omnibarEngineSuggestions = ({});
        window.windowBrowser.cancelEngineSuggestions();
    }

    // The profile the Space on show runs in. Which is the same table every
    // other Space's profile is in, so coming back to a Space finds the one it
    // was left with rather than a new one.
    function createSpaceProfile() {
        if (window.privateWindow)
            return;
        const host = spaceProfiles.hostFor(window.windowBrowser.activeSpaceId);
        if (host) {
            window.spaceProfileHost = host;
            window.reportWhatSitesSee(host.profile);
        }
    }

    // What a page reads of the browser, for the Problem report: the engine's
    // user agent, client hints and languages, which every Space's profile
    // presents alike. An engine that keeps no client hints reports none.
    function reportWhatSitesSee(profile) {
        if (!profile || !window.reporter)
            return;
        const hints = profile.clientHints || null;
        const versions = hints && hints.fullVersionList ? hints.fullVersionList : ({});
        const brands = Object.keys(versions);
        window.reporter.setSites({
                                     "userAgent": String(profile.httpUserAgent || ""),
                                     "brands": brands.map(function (brand) {
                                         return brand + " " + String(versions[brand]).split(".")[0];
                                     }).join(", "),
                                     "fullVersionList": brands.map(function (brand) {
                                         return brand + " " + versions[brand];
                                     }).join(", "),
                                     "platform": hints ? [hints.platform, hints.platformVersion,
                                                          hints.arch].filter(function (part) {
                                                              return !!part;
                                                          }).join(" ") : "",
                                     "language": String(profile.httpAcceptLanguage || "")
                                 });
    }

    // Whoever built a Space's profile — this window on the way to showing that
    // Space, or the engine host on the way to retaining a tab in one — the
    // downloads and notifications that come out of it are the window's to
    // route, so every profile passes through here once.
    function adoptSpaceProfile(spaceId, host) {
        if (!host)
            return;
        window.adoptDownloadHost(host);
        if (!host.downloadObserversConnected) {
            host.downloadStarted.connect(window.noteDownloadStarted);
            host.downloadUpdated.connect(window.downloads.updated);
            host.downloadHeld.connect(function (token, disposition, origin, sourceUrl, fileName,
                                                risk) {
                window.downloads.hold(host.downloadNamespace, token, disposition, origin, sourceUrl,
                                      fileName, risk, host.spaceId);
            });
            host.downloadRefused.connect(function (sourceUrl, fileName, origin) {
                window.showNotice("block", qsTr("Download refused"), qsTr(
                                      "%1 · %2 may not download here").arg(fileName).arg(origin),
                                  4200);
            });
            host.downloadObserversConnected = true;
        }
        siteNotifications.watch(spaceId, host);
    }

    function retireSpaceProfile(spaceId) {
        const retired = spaceProfiles.retire(spaceId);
        if (retired && window.spaceProfileHost === retired)
            window.spaceProfileHost = null;
    }

    // The list is told what the engine did; the window says what that looks
    // like. Everything the notice needs is on the row the list just made.
    function noteDownloadStarted(runtimeId, sourceUrl, pageUrl, path, state, receivedBytes,
                                 totalBytes) {
        window.downloads.started(runtimeId, sourceUrl, pageUrl, path, state, receivedBytes,
                                 totalBytes);
        window.showNotice("download", qsTr("Downloading %1").arg(window.downloadFileName(path)),
                          String(sourceUrl), 3000);
    }

    function localPath(fileUrl) {
        return String(fileUrl).replace(/^file:\/\//, "");
    }

    function downloadFileName(path) {
        const separator = Math.max(String(path).lastIndexOf("/"), String(path).lastIndexOf("\\"));
        return separator >= 0 ? String(path).substring(separator + 1) : String(path);
    }

    function downloadHost(downloadNamespace) {
        return window.downloadHostsByNamespace[String(downloadNamespace)] || null;
    }

    // A Private window's shared profile has the empty namespace, which is a
    // key like any other: its runtime ids begin with the same empty name.
    function adoptDownloadHost(host) {
        if (!host)
            return;
        const hosts = window.downloadHostsByNamespace;
        hosts[String(host.downloadNamespace)] = host;
        window.downloadHostsByNamespace = hosts;
    }

    function revealDownload(path) {
        if (!SavedDownload.reveal(path))
            window.showNotice("block", qsTr("Nothing to show"), qsTr(
                                  "The file is no longer where Omaweb put it"), 4200);
    }

    function chooseDownloadDirectory(folderUrl) {
        const path = window.localPath(folderUrl);
        if (!window.windowBrowser.setDownloadDirectory(path))
            window.showNotice("block", qsTr("That directory cannot take downloads"), path, 4200);
    }

    // What the list asks of an engine, and what the window says about what the
    // list did. The list holds no engine and draws nothing.
    Connections {
        target: window.downloads

        function onCancelRequested(downloadNamespace, runtimeId) {
            const host = window.downloadHost(downloadNamespace);
            if (host)
                host.cancelDownload(runtimeId);
        }

        function onRetryRequested(downloadNamespace, runtimeId, sourceUrl) {
            const host = window.downloadHost(downloadNamespace);
            if (host && host.retryDownload(runtimeId))
                return;
            if (String(sourceUrl).length > 0) {
                window.windowBrowser.openInput(String(sourceUrl), false);
                return;
            }
            window.showNotice("block", qsTr("This download cannot be retried"), qsTr(
                                  "Ask the page for it again"), 4200);
        }

        function onReleaseRequested(downloadNamespace, token, path) {
            const host = window.downloadHost(downloadNamespace);
            if (host)
                host.releaseHeldDownload(token, path);
        }

        function onDiscardRequested(downloadNamespace, token, fileName) {
            const host = window.downloadHost(downloadNamespace);
            if (host)
                host.discardHeldDownload(token);
            window.showNotice("block", qsTr("Download discarded"), fileName, 3000);
        }

        function onDownloadCompleted(path, sourceUrl, pageUrl, fileName) {
            const marked = SavedDownload.quarantine(path, sourceUrl, pageUrl);
            window.showNotice("download_done", qsTr("Saved %1").arg(fileName), marked ? path : qsTr(
                                                                                            "%1 · this filesystem carries no origin metadata").arg(
                                                                                            path), 4200);
        }

        function onDownloadFailed(fileName, error) {
            window.showNotice("error", qsTr("Download failed"), String(error).length > 0 ? qsTr(
                                                                                               "%1 · %2").arg(
                                                                                               fileName).arg(
                                                                                               error) : fileName,
                              4200);
        }

        // A save-as question is answered with a path, so it opens the dialog
        // instead of the question bar. The list presents one question at a
        // time, so this runs once per question.
        function onQuestionChanged() {
            const question = window.downloads.question;
            if (question.disposition === BrowserController.SaveDownloadAs) {
                downloadTargetDialog.startAt(window.windowBrowser.downloadDirectory,
                                             question.fileName);
                downloadTargetDialog.open();
            } else {
                downloadTargetDialog.close();
            }
        }
    }

    // Closing the Omnibar also gives back the page a new-tab request's Start
    // page stood over. A Start page standing in for no page stays.
    function closeOmnibar() {
        omnibarOpen = false;
        if (!window.startPageDriving)
            window.startPageSummoned = false;
        window.forgetOmnibarSuggestions();
        if (!window.privateWindow)
            window.windowBrowser.cancelHistorySuggestions();
        window.focusPage();
    }

    // The Start page's field, emptied and focused, heading where the Start
    // page's destination goes.
    function restartStartPageField() {
        omnibar.beginAddress("", window.startPageSummoned);
        omnibar.restart();
    }

    // Escape at rest. Command scope goes back to the address; a Start page
    // summoned over a page gives the page back; a Space at rest has nothing
    // behind its Start page, so there it does nothing.
    function dismissStartPage() {
        // Waiting for a project's address is the reader's to give up on.
        if (window.projectAddressAwaited) {
            window.windowBrowser.stopAwaitingAddress(window.windowBrowser.activeSpaceId);
            return;
        }
        if (window.startPageDriving)
            return;
        if (omnibar.commandScope) {
            window.restartStartPageField();
            return;
        }
        // In a Space at rest there is no page to go back to. Escape hands the
        // keyboard to the browser instead: the field is released, so the bare
        // keys of the key map work as they do over a page, and `o`,
        // Primary+L or a click on the field take it back.
        if (!window.startPageSummoned) {
            startPage.forceActiveFocus();
            return;
        }
        window.startPageSummoned = false;
        window.forgetOmnibarSuggestions();
        window.focusPage();
    }

    // The Start page arrived, or came back after settings or history: its
    // Omnibar starts from an empty field, heading where the Start page's
    // destination goes.
    onStartPageShownChanged: {
        if (!window.startPageShown) {
            if (!window.omnibarOpen)
                window.forgetOmnibarSuggestions();
            return;
        }
        window.forgetOmnibarSuggestions();
        omnibar.beginAddress("", window.startPageSummoned);
        if (omnibar.open)
            omnibar.restart();
    }

    // A tab switch or a Space switch leaves a summoned Start page behind: the
    // page it stood over is no longer the page on show. A Start page still on
    // show now stands in for another tab, perhaps in another Space, so what
    // was typed and what that Space's history answered stay behind too. The
    // keyboard stays where it was, which may be the sidebar the switch came
    // from.
    Connections {
        target: window.windowBrowser
        function onActiveTabChanged() {
            if (window.startPageDriving)
                return;
            window.startPageSummoned = false;
            if (!window.startPageShown || window.omnibarOpen)
                return;
            window.forgetOmnibarSuggestions();
            omnibar.beginAddress("", false);
            omnibar.clearField();
        }
    }

    // What the Omnibar at rest commits. A summoned Start page creates its tab
    // now, and not before; a Start page standing in for a page loads it in
    // place. The road runs until the tab's page first paints.
    function commitFromStartPage(text) {
        // The reader went somewhere else, so the Space no longer waits.
        if (window.projectAddressAwaited)
            window.windowBrowser.stopAwaitingAddress(window.windowBrowser.activeSpaceId);
        const newTab = window.startPageSummoned;
        window.windowBrowser.cancelHistorySuggestions();
        if (window.sceneSettingsWindow.startPageScene === "none") {
            window.windowBrowser.openInput(text, newTab);
            window.startPageSummoned = false;
            window.focusPage();
            return;
        }
        // The drive starts before the address is handed over: loading it ends
        // the blank tab and the summons, and with neither the Start page
        // would close for the moment before the drive holds it open.
        window.startPageDriving = true;
        window.windowBrowser.openInput(text, newTab);
        window.startPageSummoned = false;
        window.startStartPageDrive(window.windowBrowser.activeTabId);
    }

    // The road drives until this tab's page first paints, for up to
    // `startPageDriveLimit` milliseconds.
    function startStartPageDrive(tabId) {
        window.startPageDriving = true;
        window.startPageDriveTabId = tabId;
        startPageDriveLimitTimer.restart();
    }

    // The committed tab has something to show: its first paint, or a failure
    // whose own page takes over at once.
    function startPageDriveLanded() {
        if (window.windowBrowser.activeTabId !== window.startPageDriveTabId)
            return true;
        const engine = engineLoader.item;
        if (!engine || engine !== engineLoader.engines[window.startPageDriveTabId])
            return false;
        return engine.documentPainted === true || engine.lastLoadFailed === true || Object.keys(
                    engine.httpsUpgradeFailure || {}).length > 0 || String(
                    engine.certificateErrorOrigin || "").length > 0;
    }

    // The project's address answered and its tab is loading: the road that
    // drove while the Space waited drives on until the page first paints, as
    // after a commit.
    Connections {
        target: window.windowBrowser
        function onAwaitedAddressLoaded(spaceId, tabId) {
            if (spaceId !== window.windowBrowser.activeSpaceId
                    || window.sceneSettingsWindow.startPageScene === "none")
                return;
            window.startStartPageDrive(tabId);
        }
    }

    // The page takes the keyboard from the road, not from whatever the reader
    // opened while it drove: a dialog that lost it to a first paint would send
    // what was typed for it to the page (#795).
    function endStartPageDrive() {
        if (!window.startPageDriving)
            return;
        startPageDriveLimitTimer.stop();
        window.startPageDriving = false;
        window.startPageDriveTabId = "";
        if (window.startPageDriveHoldsKeyboard())
            window.focusPage();
    }

    // Whether the keyboard is still where the drive left it. The Omnibar is
    // disabled while the road drives, so its field lets go and the keyboard
    // falls to the window itself; it may also still be in the Omnibar or on
    // the Start page. A window that is not active has no focus item to ask.
    function startPageDriveHoldsKeyboard() {
        const focused = window.activeFocusItem;
        if (!window.active || !focused || !focused.parent || focused === window.contentItem)
            return true;
        for (let item = focused; item; item = item.parent) {
            if (item === omnibar || item === startPage)
                return true;
        }
        return false;
    }

    Timer {
        id: startPageDriveLimitTimer
        interval: window.startPageDriveLimit
        onTriggered: window.endStartPageDrive()
    }

    // The engine reports its first paint as a property, and the tab it
    // belongs to arrives a moment after the commit, so the drive checks rather
    // than waits on one signal.
    Timer {
        interval: 30
        repeat: true
        running: window.startPageDriving
        onTriggered: if (window.startPageDriveLanded())
                         window.endStartPageDrive()
    }

    // Every binding — chord, single key, or sequence — comes from the keyboard
    // configuration, so rebinding is editing assets/keybindings/default.json.
    // Chords are always live while the page owns the keyboard. Single keys
    // also follow the Keyboard navigation setting, because only they can be
    // confused with typing on a page. Settings owns every key until it closes.
    Repeater {
        model: Object.keys(keymap.browserBindings)

        Item {
            required property string modelData

            Shortcut {
                sequences: keymap.keySequences(modelData)
                enabled: !window.settingsOpen && (keymap.isChord(modelData) || (
                                                      keymap.pageCommandsEnabled &&
                                                      !engineLoader.hintModeActive)) && (
                             window.sidebarHoldsKeyboard || window.sidebarKeyCommands.indexOf(
                                 keymap.commandFor(modelData)) < 0)
                context: Qt.WindowShortcut
                onActivated: {
                    const command = keymap.commandFor(modelData);
                    if (!keymap.isChord(modelData) && window.actOnMarks(command))
                        return;
                    browserCommands.run(command, parseInt(modelData.slice(-1), 10) - 1);
                }
            }
        }
    }

    // Site-requested fullscreen always exits with Escape, whatever the page
    // does with the key. It is not a keymap binding: a reader who has lost the
    // window to a page must not have to know what their keymap says.
    Shortcut {
        sequence: "Esc"
        enabled: engineLoader.siteFullscreenActive && !window.omnibarOpen && !window.settingsOpen
                 && !window.historyOpen && !window.pageMenuOpen && !window.permissionOpen &&
                 !window.certificateQuestionOpen && window.dialogMode.length === 0 &&
                 !window.siteInformationOpen
        context: Qt.WindowShortcut
        onActivated: window.exitSiteFullscreen()
    }

    // A Glance closes with Escape whatever its page does with the key, for the
    // same reason: the reader must not have to know their keymap to get back to
    // the page they were on. The exceptions are a suggestion list Omaweb drew
    // under a field of the Glance, which that Escape closes first, and the
    // Glance's controls, where it returns the keyboard to the Glance's page.
    Shortcut {
        sequence: "Esc"
        enabled: window.glanceOpen && !formSuggestions.shown && !glance.controlsFocused &&
                 !engineLoader.siteFullscreenActive && !window.omnibarOpen && !window.settingsOpen
                 && !window.historyOpen && !window.pageMenuOpen && !window.permissionOpen &&
                 !window.certificateQuestionOpen && window.dialogMode.length === 0 &&
                 !window.siteInformationOpen
        context: Qt.WindowShortcut
        onActivated: window.closeGlance()
    }

    DiagnosticBanner {
        id: diagnosticBanner
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        colors: window.colors
        iconFontFamily: materialSymbols.name
        overrides: window.diagnosticOverrideNames
    }

    Rectangle {
        id: shell
        anchors.fill: parent
        // The chrome and the page start under the strip a diagnostic run
        // draws, and fill the window without one.
        anchors.topMargin: diagnosticBanner.height
        color: window.colors.window
        // A window filling the screen has no edge to draw: the frame belongs to
        // a window sitting on a desktop, not to one that is the desktop.
        border.width: window.visibility === Window.FullScreen ? 0 : 1
        border.color: window.colors.border
        clip: true

        Item {
            id: chromeRow
            anchors.fill: parent

            // How much of the sidebar is on show. Only hiding and showing move
            // it, so they are what eases: a resize changes the width the reader
            // owns, and the seam follows that at once as it always has.
            property real revealed: window.sidebarCollapsed ? 0 : 1
            readonly property real seam: chromeRow.revealed * window.sidebarDrawnWidth
            readonly property real settledSeam: window.sidebarCollapsed ? 0 :
                                                                          window.sidebarDrawnWidth
            property real peekRevealed: window.sidebarPeeked ? 1 : 0
            readonly property bool sidebarOnRight: window.sidebarSide === "right"
            // Where a right sidebar's inner edge stands. A window need not be
            // a whole number of the display's pixels wide at a fractional
            // scale, so the edge is snapped rather than taken from the width.
            readonly property real rightSeamX: DevicePixels.snap(chromeRow.width - chromeRow.seam,
                                                                 window.devicePixelRatio)
            // Where the page starts: at the seam beside a left sidebar, at the
            // window's edge beside a right one.
            readonly property real pageX: chromeRow.sidebarOnRight ? 0 : chromeRow.seam
            readonly property real settledPageX: chromeRow.sidebarOnRight ? 0 :
                                                                            chromeRow.settledSeam
            // Beside a right sidebar at rest the page ends on its snapped edge;
            // without an inset it reaches the window's.
            readonly property real pageWidth: chromeRow.sidebarOnRight && chromeRow.pageInset > 0
                                              ? DevicePixels.snap(chromeRow.width
                                                                  - chromeRow.pageInset,
                                                                  window.devicePixelRatio) :
                                                chromeRow.width - chromeRow.pageInset
            // The page is a webpage's viewport, so every width it is handed is
            // a layout of that page. It takes the wider of the two widths the
            // slide ends at and gives it up once the seam has settled, riding
            // the seam on its leading edge while the shell clips what runs past
            // the far one. One layout each way, not one a frame.
            readonly property real pageInset: seamEase.running ? 0 : chromeRow.settledSeam
            // How far the page area is carried by a Space arriving: a fraction
            // of the list's travel, from the side the list arrives from.
            readonly property real pageArrival: sidebar.arriving ? sidebar.arrivalOffset * 32 : 0

            Behavior on revealed {
                // A reader who has refused the ease gets the step the property
                // makes on its own, so the seam settles in the frame the
                // sidebar was hidden in and the page lays out once, as it does
                // at the end of the movement.
                enabled: window.chromeEase

                NumberAnimation {
                    id: seamEase
                    duration: 120
                    easing.type: Easing.OutCubic
                }
            }

            // A peek is the pointer's alone, so it moves unless the desktop
            // asks for no movement.
            Behavior on peekRevealed {
                enabled: !window.reducedMotion

                NumberAnimation {
                    duration: 120
                    easing.type: Easing.OutCubic
                }
            }

            SpaceOutline {
                id: sidebar
                objectName: "sidebar"
                swipeDistance: window.swipeDistance
                swipeAction: window.sidebarSwipeAction
                onSwiped: function (direction) {
                    window.runSwipe(window.sidebarSwipeAction, direction, null);
                }
                // A floating outline has to sit above the blur that samples
                // the composed shell. Reparenting it keeps that sample from
                // including the outline and feeding the effect back into
                // itself. Both parents span the window's width, and the
                // window's own is lowered to the row's top, so its coordinates
                // do not change at the handoff.
                parent: floating ? window.contentItem : chromeRow
                y: floating ? shell.y : 0
                height: chromeRow.height
                // The sidebar's own width does not change as it leaves or
                // arrives, so the rows in it are not laid out again on the way.
                width: window.sidebarDrawnWidth
                // Its outer edge against the window's, the shown part of it
                // inside the row: a hidden sidebar leaves toward its own edge.
                readonly property real shown: chromeRow.seam + (window.sidebarCollapsed
                                                                ? chromeRow.peekRevealed * width :
                                                                  0)
                x: chromeRow.sidebarOnRight ? DevicePixels.snap(chromeRow.width - shown,
                                                                window.devicePixelRatio) : shown
                                              - width
                visible: chromeRow.seam > 0 || (chromeRow.peekRevealed > 0 &&
                                                !engineLoader.siteFullscreenActive)
                // Above the page while a Space arrives, so a page arriving
                // from the left slides in from under the shelf rather than
                // over it.
                z: chromeRow.peekRevealed > 0 || sidebar.arriving ? 10 : 0
                colors: window.colors
                iconFontFamily: materialSymbols.name
                onRight: chromeRow.sidebarOnRight
                browser: window.windowBrowser
                keyMap: keymap
                keyLabelsShown: PrimaryHold.held && !window.settingsOpen
                agentActivity: window.agentTabActivity
                glance: window.glanceRow
                onGlanceKeepRequested: window.openGlanceAsTab()
                agentSpaceIds: window.agentSpaceIds
                spaceColours: window.spaceColours
                privateWindow: window.privateWindow
                collapsed: window.sidebarCollapsed
                floating: chromeRow.peekRevealed > 0 && window.sidebarCollapsed
                easeSpaces: window.chromeEase
                spacesCanMove: !window.reducedMotion
                connectionState: window.connectionState
                siteInformationOpen: window.siteInformationOpen
                siteInformationVerdict: siteInformationCard.verdict
                onSiteInformationRequested: window.openSiteInformation("")
                onSiteInformationDismissed: window.dismissSiteInformation()
                canGoBack: engineLoader.item ? engineLoader.item.canGoBack : false
                canGoForward: engineLoader.item ? engineLoader.item.canGoForward : false
                useFavicons: window.useFavicons
                tintFavicons: window.tintFavicons
                settingsAttention: window.settingsNeedAttention
                sync: window.syncLauncherService ? window.syncLauncherService.controller : null
                downloads: window.downloads
                // The mark stays until the saved-file notice goes, which is
                // the rule rather than a matching pair of durations.
                savedFileNoticeShowing: pageNotice.showing && pageNotice.glyph === "download_done"
                onDownloadsRequested: window.requestDownloads()
                hostedExtensions: window.hostedExtensions
                extensionAttention: window.extensionMenuOpen || window.glanceIsExtension
                onExtensionRequested: function (origin) {
                    window.openExtensionMenu(origin);
                }
                onReleaseNotesRequested: function (notes) {
                    // A new tab rather than this one: the reader was doing
                    // something else, and a notice that takes the page away is
                    // the interruption this deliberately is not.
                    window.windowBrowser.openInput(notes.toString(), true);
                }

                onAddressRequested: window.openOmnibar(false)
                onTabActivated: function (tabId) {
                    window.windowBrowser.activateTab(tabId);
                    if (window.settingsOpen)
                        window.buildSettings().forceActiveFocus();
                }
                onTabCloseRequested: function (tabId) {
                    window.windowBrowser.closeTab(tabId);
                }
                onAgentStopRequested: function (tabId) {
                    window.stopAgentOf(tabId);
                }
                // The speaker is the one place a row's sound can be given
                // back, so it answers for both reasons a tab is silent: the
                // reader's own muting, and an origin they have not dealt with.
                onTabMuteToggled: function (tabId) {
                    if (window.windowBrowser.tabSoundSuppressed(tabId)) {
                        window.windowBrowser.grantTabSound(tabId);
                        return;
                    }
                    window.windowBrowser.toggleTabMuted(tabId);
                }
                onTabDropped: function (tabId, destination) {
                    window.windowBrowser.moveTab(tabId, destination);
                }
                onTabsPlaced: function (tabIds, folderId, beforeTabId) {
                    window.windowBrowser.placeTabs(tabIds, folderId, beforeTabId);
                }
                onFolderDropped: function (folderId, destination) {
                    window.windowBrowser.moveFolder(folderId, destination);
                }
                onFolderMenuRequested: function (folderId, anchorX, anchorY) {
                    window.openFolderMenu(folderId, anchorX, anchorY);
                }
                // The rows that move go to the end of the section, and then each
                // to its place in turn, in order: the rows that stay, a split's
                // among them, are never moved, and keep the order they had.
                onTabsDropped: function (order, moving) {
                    const browser = window.windowBrowser;
                    const last = order.length - 1;
                    const group = order.filter(function (id) {
                        return moving.indexOf(id) >= 0;
                    });
                    for (const id of group)
                        browser.moveTab(id, last);
                    for (const id of group)
                        browser.moveTab(id, order.indexOf(id));
                }
                onTabMenuRequested: function (tabId, anchorX, anchorY) {
                    window.openTabMenu(tabId, anchorX, anchorY);
                }
                onHiddenSpacesRequested: function (spaces, origin) {
                    window.openSpaceOverflowMenu(spaces, origin);
                }
                onSpaceActivated: function (spaceId) {
                    window.windowBrowser.switchSpace(spaceId);
                }
                releaseWatch: window.releases
                problemRecording: window.recording
                onProblemReportRequested: window.reportProblem()
                onSettingsRequested: window.requestSettings()
                onNewTabRequested: window.commands.run("new-tab", -1)
                newTabWaiting: window.newTabAwaited
                newTabRowEnabled: window.sidebarNewTab
                onSyncRequested: window.requestSync()
                onBackRequested: engineLoader.goBack()
                onForwardRequested: engineLoader.goForward()
                onReloadRequested: engineLoader.reloadPage()
                onSidebarToggled: window.sidebarCollapsed = !window.sidebarCollapsed
                onWindowMoveRequested: window.startSystemMove()
                onPageFocusRequested: window.focusPage()

                HoverHandler {
                    id: sidebarHover
                }
            }

            // The Space notice belongs to the row rather than to the page, so
            // the page's own arrival does not carry it. It stands over the
            // middle of the page, which gives the developer tools their width.
            SpaceNotice {
                id: spaceNotice
                objectName: "spaceNotice"
                x: DevicePixels.snap(chromeRow.settledPageX + (chromeRow.width
                                                               - chromeRow.settledSeam - (
                                                                   developerToolsDock.visible
                                                                   ? developerToolsDock.width : 0)
                                                               - width) / 2,
                                     window.devicePixelRatio)
                z: 40
                colors: window.colors
                spaceName: window.windowBrowser.activeSpaceName
                // It tells the reader where they landed, so it comes down
                // after a key as after a click.
                ease: !window.reducedMotion

                // The controller also says the active Space changed when it
                // is renamed or when Sync reloads it, which is not a switch.
                property string shownSpaceId: ""
                Component.onCompleted: shownSpaceId = window.windowBrowser.activeSpaceId

                Connections {
                    target: window.windowBrowser
                    enabled: !window.privateWindow
                    function onActiveSpaceChanged() {
                        const spaceId = window.windowBrowser.activeSpaceId;
                        if (spaceId === spaceNotice.shownSpaceId)
                            return;
                        spaceNotice.shownSpaceId = spaceId;
                        spaceNotice.show();
                    }
                }
            }

            // The page area's bounds. Beside a right sidebar the page stays
            // where it is while the seam moves, keeping one width for the
            // slide, and this ends it at the seam so it is not drawn over the
            // sidebar. The two items below are its children.
            Item {
                id: pageClip
                objectName: "pageClip"
                width: chromeRow.sidebarOnRight ? chromeRow.rightSeamX : chromeRow.width
                height: parent.height
                clip: chromeRow.sidebarOnRight && seamEase.running
            }

            // What shows where the page is not while it arrives: the page's
            // own opaque ground, standing still, rather than the desktop.
            Rectangle {
                parent: pageClip
                x: chromeRow.pageX
                width: chromeRow.pageWidth
                height: parent.height
                visible: sidebar.arriving
                color: arrivalDither.fill

                GroundDither {
                    id: arrivalDither
                    ground: window.pagelessViewport ? window.colors.sheet :
                                                      window.colors.windowOpaque
                }
            }

            Item {
                objectName: "engineViewport"
                parent: pageClip
                x: chromeRow.pageX
                width: chromeRow.pageWidth
                height: parent.height
                // The page arrives with the Space, from the side the sidebar's
                // list arrives from, by a fraction of the list's travel: it is
                // the heavy thing on the screen and only has to agree about
                // the direction. A slide and nothing else, so the viewport is
                // never drawn through a layer.
                transform: Translate {
                    x: chromeRow.pageArrival
                }

                // The shell around it is translucent by theme; a webpage viewport
                // never is, so it gets its own opaque backing rather than
                // inheriting whatever the desktop is showing. A Space at rest
                // has no webpage to back, and the start page over it is
                // translucent like the sidebar, so the backing goes away with
                // the page rather than sealing the desktop out of an empty
                // viewport.
                Rectangle {
                    objectName: "engineBacking"
                    anchors.fill: parent
                    // A split with a blank half still has a page beside it.
                    visible: !window.pagelessViewport || window.windowBrowser.splitOnShow
                    color: window.colors.windowOpaque
                }

                TabEngineHost {
                    id: engineLoader
                    glanceEngine: window.glanceEngine
                    scale: glance.beneathScale
                    pageSwipeAction: window.pageSwipeAction
                    swipeDistance: window.swipeDistance
                    // A tab further down the list arrives from below, one
                    // further up from above, and a pin further along the row
                    // from the right, by less than a row: the arriving page
                    // alone, over the ground that stays.
                    tabNudgeX: sidebar.tabOffsetX
                    tabNudgeY: sidebar.tabOffsetY
                    // A page arriving from the left would otherwise start
                    // over the seam and paint the sidebar's edge out for the
                    // length of the nudge.
                    clip: sidebar.tabOffsetX !== 0
                    // The page gives up the width a dock takes rather than
                    // being covered by it, so nothing the inspector or the
                    // picker points at is hidden behind the panel doing so.
                    anchors.left: siteStylePanel.visible && siteStylePanel.dockedLeft
                                  ? siteStylePanel.right : parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.right: developerToolsDock.visible ? developerToolsDock.left :
                                                                siteStylePanel.visible &&
                                                                !siteStylePanel.dockedLeft
                                                                ? siteStylePanel.left : parent.right
                    focus: true
                    browserController: window.windowBrowser
                    agentControl: window.agentControlSource
                    pageScale: window.readerPageScale
                    pageDarkening: window.pageDarkeningSetting
                    siteStyles: window.readerSiteStyles
                    problemRecording: window.recording
                    engineSource: engineViewSource
                    spaceProfiles: spaceProfiles
                    profilePath: window.profilePathOverride.length > 0 ? window.profilePathOverride :
                                                                         window.windowBrowser.activeProfilePath
                    sharedProfile: window.privateWindow ? window.sharedEngineProfile : (
                                                              window.spaceProfileHost
                                                              ? window.spaceProfileHost.profile :
                                                                null)
                    permissionController: window.windowBrowser
                    blocker: contentBlocker
                    engineBlocker: engineContentBlocker
                    cookiePolicy: engineCookiePolicy
                    keyboardManager: keyboardNavigation
                    // A tab becomes active before its engine asks for focus on
                    // the next event turn. Settings keeps that later request
                    // from taking the keyboard back after a tab click.
                    // The Start page's Omnibar keeps the keyboard over a page as well.
                    pageFocusAllowed: !window.settingsOpen && !window.startPageShown
                    hintTheme: window.colors
                    developerToolsColors: window.colors
                    // Chromium's own pre-paint colour, so a navigation never
                    // flashes a bright frame through the dark shell.
                    pageBackgroundColor: window.colors.windowOpaque
                    pageControlAccent: window.colors.accent
                    colors: window.colors
                    ease: window.chromeEase
                    spaceId: window.windowBrowser.activeSpaceId

                    onAuxiliaryWindowRequested: function (engine, request, requestedUrl) {
                        window.openAuxiliaryWindow(engine, request, requestedUrl);
                    }

                    // A Glance is opened by the page on show. A page the
                    // reader cannot see has nothing to stand its Glance over:
                    // a Keep active tab's in the Space on show gets a tab,
                    // and one in a Space that is away gets a tab in its own
                    // Space, in the background. An Agent tab's page opens a
                    // window the Agent drives instead, since a tab would take
                    // the reader's view.
                    onNewTabRequested: function (engine, request, requestedUrl, spaceId) {
                        if (engineLoader.agentTabIdOf(engine).length > 0) {
                            window.openAuxiliaryWindow(engine, request, requestedUrl);
                            return;
                        }
                        // A page of a Space not on show opens a tab in its own
                        // Space and leaves the window where it is.
                        if (spaceId !== window.windowBrowser.activeSpaceId) {
                            engineLoader.openRequestInSpace(spaceId, request, requestedUrl);
                            return;
                        }
                        if (window.glanceEnabled && engine === engineLoader.item
                                && window.openGlance(request, requestedUrl))
                            return;
                        window.openRequestedTab(request, requestedUrl);
                    }

                    onBackgroundTabRequested: function (requestedUrl, spaceId) {
                        if (spaceId !== window.windowBrowser.activeSpaceId)
                            window.windowBrowser.openTabInSpace(spaceId, requestedUrl);
                        else
                            window.windowBrowser.openInputInBackground(requestedUrl);
                    }

                    onPageContextRequested: function (engine, context) {
                        window.openPageMenu(engine, context);
                    }

                    onPageSwiped: function (engine, direction) {
                        window.runSwipe(window.pageSwipeAction, direction, engine);
                    }

                    onPageTooltipRequested: function (engine, tooltip) {
                        window.showPageTooltip(engine, tooltip);
                    }

                    onPrintFinished: function (destination, succeeded) {
                        window.presentPrint(destination, succeeded);
                    }

                    onPageCaptured: function (destination, succeeded, reason) {
                        window.presentCapture(destination, succeeded, reason);
                    }

                    // A site taking the screen is a state the window is in, not
                    // something the engine did to it behind Omaweb's back: the
                    // window goes fullscreen, the outline stands aside, and the
                    // reader is told whose page is holding it and how to leave.
                    onSiteFullscreenActiveChanged: {
                        if (engineLoader.siteFullscreenActive) {
                            window.sidebarPeeked = false;
                            window.sidebarHiddenForFullscreen = !window.sidebarCollapsed;
                            window.sidebarCollapsed = true;
                            window.applyFullscreen();
                            window.showNotice("fullscreen", qsTr(
                                                  "%1 is showing this page fullscreen").arg(
                                                  engineLoader.siteFullscreenOrigin), qsTr(
                                                  "press esc to leave"), 4200);
                            return;
                        }
                        window.applyFullscreen();
                        if (window.sidebarHiddenForFullscreen) {
                            window.sidebarCollapsed = false;
                            window.sidebarHiddenForFullscreen = false;
                        }
                        pageNotice.dismiss();
                    }

                    // The tab beside shows its page and nothing else: a
                    // question its page asks waits until the pane is
                    // focused, and is asked then.
                    onSitePermissionRequested: function (engine, requestId, origin, permission) {
                        if (engine === engineLoader.besideEngine) {
                            window.heldPermissionRequests = window.heldPermissionRequests.concat([
                                                                                                     {
                                                                                                         "engine": engine,
                                                                                                         "requestId":
                                                                                                         requestId,
                                                                                                         "origin": origin,
                                                                                                         "permission":
                                                                                                         permission
                                                                                                     }
                                                                                                 ]);
                            return;
                        }
                        window.askPermission(engine, requestId, origin, permission);
                    }

                    onCertificateErrorRaised: function (engine, requestId, failure) {
                        window.showCertificateError(engine, requestId, failure);
                    }

                    onPaymentCardSubmitted: function (engine, card, tabId) {
                        window.offerToSaveCard(engine, card, tabId);
                    }

                    // What the page managed to empty of its own storage. A page
                    // that held nothing says so rather than reporting a success
                    // the reader would read as having taken something.
                    onPageSiteDataCleared: function (origin, cleared, error) {
                        if (error.length > 0) {
                            window.showNotice("block", qsTr("Could not empty %1's storage").arg(
                                                  origin), error, 4200);
                            return;
                        }
                        if (cleared.length === 0) {
                            window.showNotice("delete_sweep", qsTr("%1 had nothing stored").arg(
                                                  origin), "", 3000);
                            return;
                        }
                        window.showNotice("delete_sweep", qsTr("Emptied %1's storage").arg(origin),
                                          qsTr("%1 · cookies are cleared for the whole Space").arg(
                                              cleared.join(", ")), 4200);
                    }

                    onBrowserPromptRequested: function (engine, requestId, prompt) {
                        window.showBrowserPrompt(engine, requestId, prompt);
                    }

                    onSecurityKeyRequested: function (engine, requestId, step) {
                        window.showSecurityKey(engine, requestId, step);
                    }

                    onFileSelectionRequested: function (engine, requestId, selection) {
                        window.showFileSelection(engine, requestId, selection);
                    }
                }

                // One mark per pane: each page reports its own work, over its
                // own half while a split is on show.
                PageLoadingIndicator {
                    x: DevicePixels.snap(engineLoader.x + engineLoader.activePaneX + (
                                             engineLoader.activePaneWidth - width) / 2,
                                         window.devicePixelRatio)
                    anchors.top: engineLoader.top
                    anchors.topMargin: 8
                    z: 3
                    colors: window.colors
                    motionEnabled: !window.reducedMotion
                    active: engineLoader.item !== null && engineLoader.item.loading
                    allowed: !window.pagelessViewport && !window.settingsOpen &&
                             !window.historyOpen && !window.shortcutsOpen &&
                             !engineLoader.siteFullscreenActive
                }

                PageLoadingIndicator {
                    objectName: "besideLoadingIndicator"
                    x: DevicePixels.snap(engineLoader.x + engineLoader.besidePaneX + (
                                             engineLoader.besidePaneWidth - width) / 2,
                                         window.devicePixelRatio)
                    anchors.top: engineLoader.top
                    anchors.topMargin: 8
                    z: 3
                    colors: window.colors
                    motionEnabled: !window.reducedMotion
                    active: engineLoader.besideEngine !== null && engineLoader.besideEngine.loading
                    allowed: engineLoader.splitOnShow && !window.settingsOpen &&
                             !window.historyOpen && !window.shortcutsOpen &&
                             !engineLoader.siteFullscreenActive
                }

                // Opposite the sidebar, against the viewport's outer edge, with
                // Developer tools inside it when both are open.
                SiteStylePanel {
                    id: siteStylePanel
                    objectName: "siteStylePanel"
                    dockedLeft: chromeRow.sidebarOnRight
                    x: dockedLeft ? 0 : DevicePixels.snap(parent.width - width,
                                                          window.devicePixelRatio)
                    width: window.siteStylePanelWidth
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    visible: window.siteStylePanelShown && !window.settingsOpen &&
                             !window.historyOpen
                    z: 4
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    styles: window.readerSiteStyles
                    pageUrl: window.windowBrowser.activeUrl
                    engine: engineLoader.item
                    onCloseRequested: window.closeSiteStylePanel()
                }

                DeveloperToolsDock {
                    id: developerToolsDock
                    objectName: "developerToolsDock"
                    // Against the right edge, or the Site style panel there,
                    // starting on a whole pixel of the display, so the page
                    // beside it ends on one.
                    readonly property real outerEdge: siteStylePanel.visible &&
                                                      !siteStylePanel.dockedLeft ? siteStylePanel.x :
                                                                                   parent.width
                    x: DevicePixels.snap(outerEdge - window.developerToolsWidth,
                                         window.devicePixelRatio)
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: outerEdge - x
                    visible: window.developerToolsOpen && !window.settingsOpen &&
                             !window.historyOpen
                    z: 4
                    colors: window.colors
                    // A Tab window's tab has its inspector in its own window.
                    developerToolsView: engineLoader.lent(engineLoader.inspectedTabId) ? null :
                                                                                         engineLoader.developerToolsView
                }

                PanelResizer {
                    id: developerToolsResizer
                    objectName: "developerToolsResizer"
                    visible: developerToolsDock.visible
                    enabled: visible
                    height: parent.height
                    x: developerToolsDock.x - width / 2
                    z: 6
                    colors: window.colors
                    measureFromRight: true
                    panelName: qsTr("Developer tools")
                    currentWidth: window.developerToolsWidth
                    minimumWidth: window.developerToolsMinimumWidth
                    maximumWidth: window.developerToolsMaximumWidth
                    defaultWidth: window.developerToolsDefaultWidth

                    onWidthRequested: function (width) {
                        window.setDeveloperToolsWidth(width);
                    }
                    onPageFocusRequested: window.focusPage()
                }

                Glance {
                    id: glance
                    // The page's own extent, not the viewport's: the dock
                    // beside the page is not covered.
                    anchors.fill: engineLoader
                    // Above the Start page, which stands where a page would:
                    // a Glance is a panel over whatever the tab is showing,
                    // and a Space at rest is showing something. A Glance used
                    // to arrive only from a link on a live page, where the
                    // Start page is not drawn, so the order never came up
                    // until an extension's popup could open at rest.
                    z: 35
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    open: window.glanceOpen
                    ease: window.chromeEase
                    openAsTabAllowed: !window.glanceIsExtension
                    engine: window.glanceEngine
                    escapeTaken: formSuggestions.shown
                    keyMap: keymap
                    keyLabelsShown: PrimaryHold.held && !window.settingsOpen

                    onBackRequested: window.goBack()
                    onForwardRequested: window.goForward()
                    onReloadRequested: window.reloadPage()
                    onClosed: window.closeGlance()
                    onOpenAsTabRequested: window.openGlanceAsTab()
                    onKept: window.keepGlance()
                    onKeepingChanged: if (!keeping)
                                          window.keptEngine = null
                }

                // What the Glance's page asks of the browser, answered as the
                // page on show is answered, since it is. What it asks to open
                // is a tab, or a background tab, or an Auxiliary window, as
                // before, and a tab ends the Glance since the tab on show
                // changes. Its visits are the Space's history: the tab path
                // records them off the tab's report, and a Glance has no tab.
                Connections {
                    target: window.glanceEngine
                    ignoreUnknownSignals: true

                    function onWindowCloseRequested() {
                        window.closeGlance();
                    }

                    function onNewTabRequested(request, requestedUrl) {
                        window.openRequestedTab(request, requestedUrl);
                    }

                    function onBackgroundTabRequested(requestedUrl) {
                        window.windowBrowser.openInputInBackground(requestedUrl);
                    }

                    function onAuxiliaryWindowRequested(request, requestedUrl) {
                        auxiliaryWindowComponent.createObject(window, {
                                                                  "openerEngine":
                                                                  window.glanceEngine,
                                                                  "request": request,
                                                                  "requestedUrl": requestedUrl
                                                              });
                    }

                    function onPageContextRequested(context) {
                        window.openPageMenu(window.glanceEngine, context);
                    }

                    function onPageTooltipRequested(tooltip) {
                        window.showPageTooltip(window.glanceEngine, tooltip);
                    }

                    function onPageSwiped(direction) {
                        window.runSwipe(window.pageSwipeAction, direction, window.glanceEngine);
                    }

                    function onFormSubmitted(fields) {
                        window.windowBrowser.rememberFormFields(window.glanceEngine.spaceId,
                                                                fields);
                    }

                    function onPaymentCardSubmitted(card) {
                        window.offerToSaveCard(window.glanceEngine, card,
                                               window.windowBrowser.activeTabId);
                    }

                    function onSitePermissionRequested(requestId, origin, permission) {
                        window.pendingPermissionRequest = requestId;
                        window.pendingPermissionResponder = window.glanceEngine;
                        window.pendingPermissionOrigin = origin;
                        window.pendingPermissionType = permission;
                        window.permissionOpen = true;
                    }

                    function onCertificateErrorRaised(requestId, failure) {
                        window.showCertificateError(window.glanceEngine, requestId, failure, true);
                    }

                    function onBrowserPromptRequested(requestId, prompt) {
                        window.showBrowserPrompt(window.glanceEngine, requestId, prompt);
                    }

                    function onSecurityKeyRequested(requestId, step) {
                        window.showSecurityKey(window.glanceEngine, requestId, step);
                    }

                    function onFileSelectionRequested(requestId, selection) {
                        window.showFileSelection(window.glanceEngine, requestId, selection);
                    }

                    function onUserActivated() {
                        window.windowBrowser.recordOriginInteraction(
                                    window.glanceEngine.currentUrl);
                    }

                    function onLoadingChanged() {
                        const engine = window.glanceEngine;
                        if (engine.loading || String(engine.currentUrl) === "about:blank")
                            return;
                        window.windowBrowser.recordVisit(engine.currentUrl, engine.pageTitle);
                    }

                    function onRendererFailed(reason) {
                        window.closeGlance();
                        window.showNotice("error", qsTr("The Glance's page stopped working"), reason,
                                          4200);
                    }
                }

                // The Agent activity page stands where the tab holding it would
                // draw a page, under the Start page summoned over it.
                AgentActivityPage {
                    anchors.fill: parent
                    z: 29
                    colors: window.colors
                    activity: window.agentActivitySource
                    open: !window.privateWindow && String(window.windowBrowser.activeUrl) === String(
                              window.windowBrowser.agentActivityAddress)
                }

                StartPage {
                    id: startPage
                    // A blank half of a split takes the Start page in its own
                    // pane. Summoned over a page, it covers the whole area,
                    // which is where the committed tab lands.
                    readonly property bool inPane: window.windowBrowser.splitOnShow
                                                   && window.pagelessViewport &&
                                                   !window.startPageSummoned
                    x: inPane ? engineLoader.x + engineLoader.activePaneX : 0
                    y: 0
                    width: inPane ? engineLoader.activePaneWidth : parent.width
                    height: parent.height
                    z: 30
                    colors: window.colors
                    privateWindow: window.privateWindow
                    open: window.startPageShown
                    ease: window.chromeEase
                    sceneId: window.sceneSettingsWindow.startPageScene
                    omnibarReach: omnibar.restReach
                    omnibarWidth: omnibar.restWidth
                    glassEnabled: window.sceneSettingsWindow.startPageGlass
                    reducedMotion: window.reducedMotion
                    windowActive: window.active && window.visible && window.visibility
                                  !== Window.Minimized
                    driving: window.startPageDriving || window.projectAddressAwaited
                    tabs: window.windowBrowser.tabs
                    arrivingTabId: window.startPageDriveTabId
                    pageSource: window.pagelessViewport ? null : engineLoader
                    telemetryText: window.sceneSettingsWindow.telemetryText
                    telemetryHidden: window.sceneSettingsWindow.telemetryHidden
                    downloads: window.downloads
                    spaceIds: window.telemetrySpaceIds
                    spaceMemory: window.telemetrySpaces
                }

                ShortcutSheet {
                    id: shortcutSheet
                    // Where the Start page stands, which is the page area or,
                    // for a blank half of a split, that pane.
                    x: startPage.x
                    y: 0
                    width: startPage.width
                    height: parent.height
                    z: 31
                    SheetLift {
                        id: shortcutSheetLift
                        shown: shortcutSheet.open
                        ease: window.chromeEase
                    }
                    lift: shortcutSheetLift.y
                    opacity: shortcutSheetLift.progress
                    // Drawn for the length of the drop.
                    visible: shortcutSheetLift.showing
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    commands: browserCommands
                    keymap: keymap
                    privateWindow: window.privateWindow
                    open: window.shortcutsOpen && !window.settingsOpen && !window.historyOpen
                    // What the sheet covers, never the viewport that owns
                    // both, so the blur never samples itself.
                    pageSource: window.startPageShown ? startPage : engineLoader

                    onClosed: {
                        window.shortcutsOpen = false;
                        window.focusPage();
                    }
                }

                // HTTPS-only mode's own page, over the engine's error for a
                // load the mode upgraded and could not complete, in the pane
                // that failed.
                HttpsOnlyPage {
                    id: httpsOnlyPage

                    readonly property bool inPane: window.windowBrowser.splitOnShow

                    x: inPane ? engineLoader.x + engineLoader.activePaneX : 0
                    y: 0
                    width: inPane ? engineLoader.activePaneWidth : parent.width
                    height: parent.height
                    z: 29
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    privateWindow: window.privateWindow
                    failure: engineLoader.item && engineLoader.item.httpsUpgradeFailure
                             ? engineLoader.item.httpsUpgradeFailure : ({})

                    onGoBack: {
                        if (engineLoader.item && engineLoader.item.canGoBack)
                            engineLoader.goBack();
                        else
                            window.windowBrowser.openInput("about:blank", false);
                    }
                    onLoadOnce: window.loadPlainHttp(failure, false)
                    onLoadAlways: window.loadPlainHttp(failure, true)
                }

                FindBar {
                    id: findBar
                    objectName: "findBar"
                    // Across the page from the sidebar's side, clear of the
                    // edge it peeks from while it is hidden.
                    x: chromeRow.sidebarOnRight ? 20 : DevicePixels.snap(parent.width - width - 20,
                                                                         window.devicePixelRatio)
                    anchors.top: parent.top
                    anchors.topMargin: 16
                    z: 41
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    // The bar stands for the tab on show, and only where there
                    // is a page to search.
                    open: window.findOpen && window.findAvailable && !window.settingsOpen &&
                          !window.historyOpen
                    query: engineLoader.item ? engineLoader.item.findQuery : ""
                    matchCount: engineLoader.item ? engineLoader.item.findMatchCount : 0
                    activeMatch: engineLoader.item ? engineLoader.item.findActiveMatch : 0

                    onSearchRequested: function (text, forward) {
                        engineLoader.findText(text, forward);
                    }
                    onClosed: window.closeFind()
                }

                PageNotice {
                    id: pageNotice
                    objectName: "pageNotice"
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: parent.top
                    anchors.topMargin: 16
                    z: 42
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                }

                // An Agent made the Space on show. The reader can take it over,
                // which removes the mark and keeps the Space, or put the notice
                // away until the Space is opened again. It leaves the keyboard
                // where it was: a Space switch hands it to the page, and the
                // `take-over-space` command reaches the same answer.
                PageQuestionBar {
                    id: agentSpaceBar
                    objectName: "agentSpaceBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 39
                    focus: false
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.agentSpaceOnShow && window.dismissedAgentSpaceId
                          !== window.windowBrowser.activeSpaceId
                    glyph: "smart_toy"
                    readonly property string creator: agentSpaceBar.open
                                                      ? window.windowBrowser.agentSpaceCreator(
                                                            window.windowBrowser.activeSpaceId) : ""
                    readonly property bool temporary: agentSpaceBar.open
                                                      && window.windowBrowser.temporarySpace(
                                                          window.windowBrowser.activeSpaceId)
                    message: agentSpaceBar.creator.length > 0 ? qsTr("%1 made this Space").arg(
                                                                    agentSpaceBar.creator) : qsTr(
                                                                    "An Agent made this Space")
                    detail: agentSpaceBar.temporary ? qsTr(
                                                          "It goes when the Agent's connection closes. Take it over to keep it.") :
                                                      qsTr("Take it over to make it yours.")
                    actions: [
                        {
                            "label": qsTr("Take over")
                        },
                        {
                            "label": qsTr("Dismiss")
                        }
                    ]

                    onActionTriggered: function (index) {
                        if (index === 0)
                            window.takeOverSpace();
                        else
                            window.dismissedAgentSpaceId = window.windowBrowser.activeSpaceId;
                    }

                    Connections {
                        target: window.windowBrowser
                        function onActiveSpaceChanged() {
                            if (window.dismissedAgentSpaceId !== window.windowBrowser.activeSpaceId)
                                window.dismissedAgentSpaceId = "";
                        }
                    }
                }

                // The first time Omaweb puts tabs away, once for the
                // installation. Like the Agent Space bar it leaves the keyboard
                // where it was, and either answer puts it away for good.
                PageQuestionBar {
                    id: putAwayNoticeBar
                    objectName: "putAwayNoticeBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 38
                    focus: false
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: !window.privateWindow && window.windowBrowser.putAwayNotice
                    glyph: "inventory_2"
                    message: qsTr("Omaweb puts away tabs you have not shown for a while")
                    detail: qsTr(
                                "The ones it put away wait in History and the Omnibar for 30 days. Settings chooses how long a while is, or turns it off.")
                    actions: [
                        {
                            "label": qsTr("Change in Settings")
                        },
                        {
                            "label": qsTr("Dismiss", "verb: close the notice")
                        }
                    ]

                    onActionTriggered: function (index) {
                        window.windowBrowser.dismissPutAwayNotice();
                        if (index === 0)
                            window.requestPutAwaySetting();
                    }
                }

                // `:ask` while Allow agents is off. The bar takes the keyboard,
                // since the reader has just asked for this and answers it next.
                PageQuestionBar {
                    objectName: "askAgentBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 39
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.agentQuestionOpen
                    glyph: "smart_toy"
                    message: qsTr("Asking an agent needs Allow agents. Turn it on?")
                    detail: qsTr("Agents can then read and act in pages, and ask once for each of "
                                 + "your Spaces they use.")
                    actions: [
                        {
                            "label": qsTr("Turn on", "button: turn Allow agents on")
                        },
                        {
                            "label": qsTr("Not now", "button: leave Allow agents off")
                        }
                    ]

                    onActionTriggered: function (index) {
                        window.answerAgentQuestion(index === 0);
                    }

                    // The question is about the tab that was on show, and is
                    // put away unanswered once another one is.
                    Connections {
                        target: window.windowBrowser
                        enabled: window.agentQuestionOpen
                        function onActiveTabChanged() {
                            if (window.windowBrowser.activeTabId !== window.agentQuestionTabId)
                                window.answerAgentQuestion(false);
                        }
                    }
                }

                // A card the reader typed and submitted. Not now forgets it,
                // and nothing is remembered about the site.
                PageQuestionBar {
                    objectName: "cardSaveBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 38
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.cardOfferOpen
                    glyph: "credit_card"
                    message: window.cardOffer ? qsTr("Save card •••• %1 to the keyring?").arg(
                                                    window.cardOffer.card.number.slice(-4)) : ""
                    detail: window.cardOffer ? qsTr("%1 · %2",
                                                    "the site a card was typed on · its Space").arg(
                                                   window.cardOffer.site).arg(
                                                   window.cardOffer.spaceName) : ""
                    actions: [
                        {
                            "label": qsTr("Save", "button: save a typed card to the keyring")
                        },
                        {
                            "label": qsTr("Not now", "button: do not save a typed card")
                        }
                    ]

                    onActionTriggered: function (index) {
                        window.answerCardOffer(index === 0);
                    }

                    Connections {
                        target: window.windowBrowser
                        enabled: !!window.cardOffer
                        function onActiveTabChanged() {
                            if (window.cardOffer && window.windowBrowser.activeTabId
                                    !== window.cardOffer.tabId)
                                window.answerCardOffer(false);
                        }
                        // A keyring that could not be read has no answer to
                        // whether the card is saved, and the offer goes, as
                        // it does once the keyring is read and holds it.
                        function onPaymentCardsChanged() {
                            if (!window.cardKeyringAnswers(window.windowBrowser.paymentCardsState)
                                    || window.windowBrowser.paymentCardSaved(
                                        window.cardOffer.card.number))
                                window.answerCardOffer(false);
                        }
                    }
                }

                PageQuestionBar {
                    id: permissionBar
                    objectName: "sitePermissionBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 40
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.permissionOpen
                    glyph: "shield_person"
                    // What Omaweb will do with the answer is the core's rule,
                    // not the bar's: a capability whose use the reader cannot
                    // see being spent is never offered a persistent answer, and
                    // the bar says so instead of quietly dropping the button.
                    readonly property int policy: window.pendingPermissionType.length > 0
                                                  ? window.windowBrowser.permissionPolicy(
                                                        window.pendingPermissionType) : 0
                    message: qsTr("%1 asked for a protected browser capability").arg(
                                 window.pendingPermissionOrigin)
                    detail: permissionBar.policy === window.permissionRememberable ? qsTr(
                                                                                         "%1 · %2").arg(
                                                                                         window.pendingPermissionType).arg(
                                                                                         window.permissionMemory) :
                                                                                     qsTr("%1 · asked every time, never remembered").arg(
                                                                                         window.pendingPermissionType)
                    actions: permissionBar.policy === window.permissionRememberable ? [
                                                                                          {
                                                                                              "label": qsTr(
                                                                                                           "Allow once"),
                                                                                              "decision":
                                                                                              1
                                                                                          },
                                                                                          {
                                                                                              "label": qsTr(
                                                                                                           "Always allow"),
                                                                                              "decision":
                                                                                              2,
                                                                                              "enabled":
                                                                                                  !window.privateWindow
                                                                                          },
                                                                                          {
                                                                                              "label": qsTr(
                                                                                                           "Block"),
                                                                                              "decision":
                                                                                              3
                                                                                          }
                                                                                      ] : [
                                                                                          {
                                                                                              "label": qsTr(
                                                                                                           "Allow once"),
                                                                                              "decision":
                                                                                              1
                                                                                          },
                                                                                          {
                                                                                              "label": qsTr(
                                                                                                           "Block"),
                                                                                              "decision":
                                                                                              3
                                                                                          }
                                                                                      ]

                    onActionTriggered: function (index) {
                        window.respondToPermission(permissionBar.actions[index].decision);
                    }
                }

                // A certificate failure the reader is being offered a way past.
                // It reaches this bar only where the core's rule allows one, so
                // the question is always about a Local-development site's own
                // main frame and always about this load alone.
                PageQuestionBar {
                    id: certificateQuestionBar
                    objectName: "certificateQuestionBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 41
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.certificateQuestionOpen
                    glyph: "warning"
                    message: qsTr("%1 could not prove its certificate").arg(String(
                                                                                window.pendingCertificateFailure.origin
                                                                                || ""))
                    detail: qsTr(
                                "%1 · local development site · this load only, never remembered").arg(
                                String(window.pendingCertificateFailure.description || ""))
                    // Looking at the certificate answers nothing: the bar stays
                    // for the answer.
                    actions: [
                        {
                            "label": qsTr("Continue once")
                        },
                        {
                            "label": qsTr("View certificate"),
                            "enabled": (window.pendingCertificateFailure.certificateChain
                                        || []).length > 0
                        },
                        {
                            "label": qsTr("Block")
                        }
                    ]

                    onActionTriggered: function (index) {
                        if (index === 1) {
                            window.showRefusedCertificate(
                                        window.pendingCertificateFailure.certificateChain,
                                        window.pendingCertificateFailure.url);
                            return;
                        }
                        window.respondToCertificateError(index === 0);
                    }
                }

                PageQuestionBar {
                    id: downloadQuestionBar
                    objectName: "downloadQuestionBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 42
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.downloadQuestionOpen
                    glyph: "download"
                    readonly property var held: window.downloadQuestion || ({})
                    readonly property bool automatic: held.disposition
                                                      === BrowserController.AskDownloadPermission
                    message: downloadQuestionBar.automatic ? qsTr(
                                                                 "%1 wants to download files by itself").arg(
                                                                 String(held.origin || "")) : qsTr(
                                                                 "%1 wants to download %2").arg(
                                                                 String(held.origin || "")).arg(
                                                                 String(held.fileName || ""))
                    detail: downloadQuestionBar.automatic ? qsTr("%1 · %2").arg(String(
                                                                                    held.fileName
                                                                                    || "")).arg(
                                                                window.permissionMemory) : qsTr(
                                                                "%1 · Omaweb never runs a download").arg(
                                                                String(held.risk || ""))
                    actions: downloadQuestionBar.automatic ? [
                                                                 {
                                                                     "label": qsTr("Allow once"),
                                                                     "keep": true,
                                                                     "decision": 1
                                                                 },
                                                                 {
                                                                     "label": qsTr("Always allow"),
                                                                     "keep": true,
                                                                     "decision": 2,
                                                                     "enabled":
                                                                         !window.privateWindow
                                                                 },
                                                                 {
                                                                     "label": qsTr("Block"),
                                                                     "keep": false,
                                                                     "decision": 3
                                                                 }
                                                             ] : [
                                                                 {
                                                                     "label": qsTr("Download"),
                                                                     "keep": true,
                                                                     "decision": 0
                                                                 },
                                                                 {
                                                                     "label": qsTr("Discard"),
                                                                     "keep": false,
                                                                     "decision": 0
                                                                 }
                                                             ]

                    onActionTriggered: function (index) {
                        const action = downloadQuestionBar.actions[index];
                        window.downloads.answer(action.keep, "", action.decision);
                    }
                }

                SecurityKeyBar {
                    objectName: "securityKeyBar"
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.top: parent.top
                    z: 43
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.securityKeyResponder !== null
                    step: window.securityKeyStep
                    transports: window.securityKeyResponder
                                ? window.securityKeyResponder.securityKeyTransports : []
                    place: window.privateWindow ? qsTr("Private window") :
                                                  window.windowBrowser.activeSpaceName

                    onAnswered: function (answer) {
                        window.answerSecurityKey(answer);
                    }

                    // The reader left the page the key would have answered for.
                    Connections {
                        target: window.windowBrowser
                        enabled: window.securityKeyTabId.length > 0
                        function onActiveTabChanged() {
                            if (window.windowBrowser.activeTabId !== window.securityKeyTabId)
                                window.declineSecurityKey();
                        }
                    }
                }

                PagePromptBar {
                    objectName: "browserPromptBar"
                    anchors.fill: parent
                    z: 43
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.browserPromptOpen
                    prompt: window.pendingBrowserPrompt

                    onAnswered: function (accepted, text, user, password, stopPrompts, remember) {
                        window.respondToBrowserPrompt(accepted, text, user, password, stopPrompts,
                                                      remember);
                    }
                }

                PagePromptBar {
                    objectName: "agentGrantBar"
                    anchors.fill: parent
                    z: 44
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    backdropSource: window.pageBarBackdropSource
                    open: window.agentGrantOpen
                    prompt: window.agentGrantPrompt

                    onAnswered: function (accepted) {
                        if (window.agentControlSource)
                            window.agentControlSource.answerGrant(String(
                                                                      window.agentGrantRequest.spaceId),
                                                                  accepted);
                    }
                }

                // Settings is the heaviest page in the window, and none of it is on show
                // when the window comes up: built before the first frame, it held the
                // window back by half a second (#618). It is built after that frame, a
                // piece at a time between the frames that follow, and at once when a
                // reader asks for it first. Left unsized, so the page keeps the width it
                // was last drawn at rather than taking the Loader's (#594).
                Loader {
                    id: settingsLoader
                    z: 45
                    // A Loader is a focus scope, and the page takes the
                    // keyboard while it is open.
                    focus: window.settingsOpen
                    active: false
                    asynchronous: true
                    sourceComponent: Component {
                        SettingsPage {
                            id: settingsSurface
                            objectName: "settingsSurface"
                            // As wide as the page area while it is drawn. Closed, it
                            // keeps the width it was last drawn at: following the
                            // page area would lay every row out again each time the
                            // sidebar's slide settles, and the slide would wait on it
                            // (#594). Opening takes the width before the first frame.
                            height: settingsLoader.parent.height
                            Component.onCompleted: width = settingsLoader.parent.width
                            Binding on width {
                                when: settingsLift.showing
                                value: settingsLoader.parent.width
                                restoreMode: Binding.RestoreNone
                            }
                            releaseWatch: window.releases
                            buildStage: window.readerBuildStage
                            defaultBrowserOffered: window.readerDefaultBrowserOffered
                            globalPrivacyControl: window.privacyControl
                            httpsOnly: window.httpsOnlyPolicy
                            pageDarkening: window.pageDarkeningSetting
                            pageDarkeningAvailable: window.pageDarkeningAvailable
                            siteStyles: window.readerSiteStyles
                            engineSuggestions: window.engineSuggestionSetting
                            webRtcPolicy: window.webRtcAddressPolicy
                            secureDns: window.dnsResolver
                            engineSecureDns: window.engineDnsResolver
                            engineWebRtcPolicy: window.engineWebRtcAddressPolicy
                            fontSettings: window.readerFonts
                            sidebarOpacity: window.readerSidebarOpacity
                            gestureSettings: window.readerGestures
                            pageScale: window.readerPageScale
                            browserTheme: window.readerBrowserTheme
                            settingsFile: window.readerSettings
                            pageFonts: window.enginePageFonts
                            knownExtensions: window.knownExtensions
                            knownExtensionsAvailable: window.knownExtensionsAvailable
                            cnameUncloakingAvailable: window.cnameUncloakingAvailable
                            certificateDecisionsAvailable: window.certificateDecisionsAvailable
                            pageCertificatesAvailable: window.pageCertificatesAvailable
                            thirdPartyCookieControlAvailable:
                                window.thirdPartyCookieControlAvailable
                            siteDataOnDisk: window.siteDataOnDisk
                            insecureContentBlocked: window.insecureContentBlocked
                            proceduralCosmeticFilteringAvailable:
                                window.proceduralCosmeticFilteringAvailable
                            privateWindow: window.privateWindow
                            extensionFailure: window.extensionFailure
                            SheetLift {
                                id: settingsLift
                                shown: settingsSurface.open
                                ease: window.chromeEase
                            }
                            lift: settingsLift.y
                            opacity: settingsLift.progress
                            // Drawn for the length of the drop.
                            visible: settingsLift.showing
                            colors: window.colors
                            iconFontFamily: materialSymbols.name
                            browser: window.windowBrowser
                            blocker: contentBlocker
                            keyboard: keyboardNavigation
                            syncLauncher: window.privateWindow ? null : window.syncLauncherService
                            agentControl: window.agentControlSource
                            open: window.settingsOpen
                            // As the sheet does: the page itself, never the viewport
                            // that owns both.
                            pageSource: window.pagelessViewport ? null : engineLoader
                            useFavicons: window.useFavicons
                            tintFavicons: window.tintFavicons
                            appIcon: window.appIcon
                            sidebarSide: window.sidebarSide
                            glanceEnabled: window.glanceEnabled
                            newTabShowsStartPage: window.newTabShowsStartPage
                            sidebarNewTab: window.sidebarNewTab
                            spaceColours: window.spaceColours
                            startPageScene: window.sceneSettingsWindow.startPageScene
                            startPageGlass: window.sceneSettingsWindow.startPageGlass
                            telemetryText: window.sceneSettingsWindow.telemetryText
                            telemetryHidden: window.sceneSettingsWindow.telemetryHidden
                            retainedTabs: window.visibleRetainedTabs
                            spaceMemory: window.visibleSpaceMemory

                            downloads: window.downloads

                            onNewSpaceRequested: window.requestNewSpace()
                            onSpaceActionRequested: function (action, spaceId, spaceName) {
                                window.dialogSpaceId = spaceId;
                                window.dialogSpaceName = spaceName;
                                window.dialogMode = action;
                            }
                            onClosed: window.settingsOpen = false
                            onKnownExtensionToggled: function (key, enabled) {
                                if (enabled)
                                    window.extensionFailure = "";
                                if (window.windowBrowser.setKnownExtensionEnabled(key, enabled))
                                    window.readKnownExtensions();
                            }
                            onSyncCodeCopied: function (notice) {
                                window.showNotice("content_copy", notice, qsTr(
                                                      "Paste it into the authorization page"),
                                                  3000);
                            }
                            onSyncConsentRequested: function (url) {
                                window.windowBrowser.openInput(String(url), true);
                            }
                            onSyncConnectionFailed: function (title, detail) {
                                window.showNotice("sync_problem", title, detail, 8000);
                            }
                            onRetainedTabReleased: function (tabId) {
                                window.releaseRetainedTab(tabId);
                            }
                            onSpaceUnloadRequested: function (spaceId) {
                                window.unloadSpace(spaceId);
                            }
                            onDownloadDirectoryRequested: downloadDirectoryDialog.open()
                            onDownloadCancelled: function (row) {
                                window.downloads.cancel(row);
                            }
                            onDownloadRetried: function (row) {
                                window.downloads.retry(row);
                            }
                            onDownloadRevealed: function (path) {
                                window.revealDownload(path);
                            }
                            onProblemReportRequested: window.reportProblem()
                            onSiteStyleEdited: function (host) {
                                window.editSiteStyle(host);
                            }
                            onSettingsFileRevealed: function (path) {
                                SavedDownload.reveal(path);
                            }
                            onDownloadForgotten: function (row) {
                                window.downloads.forget(row);
                            }
                            onUseFaviconsToggled: function (enabled) {
                                window.setUseFavicons(enabled);
                            }
                            onGlanceToggled: function (enabled) {
                                window.setGlanceEnabled(enabled);
                            }
                            onSidebarNewTabToggled: function (enabled) {
                                window.setSidebarNewTab(enabled);
                            }
                            onNewTabShowsStartPageToggled: function (enabled) {
                                window.setNewTabShowsStartPage(enabled);
                            }
                            onSpaceColoursToggled: function (enabled) {
                                window.setSpaceColours(enabled);
                            }
                            onStartPageSceneChosen: function (scene) {
                                window.sceneSettingsWindow.setStartPageScene(scene);
                            }
                            onStartPageGlassToggled: function (enabled) {
                                window.sceneSettingsWindow.setStartPageGlass(enabled);
                            }
                            onTelemetryModuleToggled: function (module, shown) {
                                window.sceneSettingsWindow.setTelemetryModule(module, shown);
                            }
                            onTelemetryTextChosen: function (size) {
                                window.sceneSettingsWindow.setTelemetryText(size);
                            }
                            onTintFaviconsToggled: function (enabled) {
                                window.setTintFavicons(enabled);
                            }
                            onAppIconChosen: function (icon) {
                                window.setAppIcon(icon);
                            }
                            onSidebarSideChosen: function (side) {
                                window.setSidebarSide(side);
                            }
                        }
                    }
                }

                HistoryPage {
                    id: historySurface
                    anchors.fill: parent
                    z: 46
                    SheetLift {
                        id: historyLift
                        shown: historySurface.open
                        ease: window.chromeEase
                    }
                    lift: historyLift.y
                    opacity: historyLift.progress
                    // Drawn for the length of the drop.
                    visible: historyLift.showing
                    colors: window.colors
                    iconFontFamily: materialSymbols.name
                    browser: window.windowBrowser
                    open: window.historyOpen
                    pageSource: window.pagelessViewport ? null : engineLoader
                    onClosed: window.historyOpen = false
                }

                Connections {
                    target: window.windowBrowser

                    function onTabMoveConfirmationRequested(tabId, destinationSpaceId) {
                        window.pendingMoveTabId = tabId;
                        window.pendingMoveSpaceId = destinationSpaceId;
                        window.dialogMode = "confirm-move";
                    }

                    function onFolderMoveConfirmationRequested(folderId, destinationSpaceId) {
                        window.dialogFolderId = folderId;
                        window.pendingMoveSpaceId = destinationSpaceId;
                        window.dialogMode = "confirm-move-folder";
                    }

                    // Only the Space on show keeps live pages. Putting one away
                    // takes its renderers with it, except the tabs the core
                    // names: a Pinned tab marked Keep active, and the tab an
                    // inspector is attached to. The profile stays, so coming
                    // back does not reopen the Space's cookies and cache.
                    function onSpaceSuspended(spaceId, retainedTabIds) {
                        window.closeGlance();
                        engineLoader.suspend(spaceId, retainedTabIds);
                    }

                    function onSpaceRestored(spaceId) {
                        if (spaceId === window.windowBrowser.activeSpaceId) {
                            Qt.callLater(function () {
                                window.createSpaceProfile();
                                engineLoader.resume();
                            });
                        }
                    }

                    function onSpaceDiscarded(spaceId) {
                        engineLoader.discardEnginesForSpace(spaceId);
                        window.retireSpaceProfile(spaceId);
                    }

                    function onAwayTabDiscarded(tabId) {
                        engineLoader.discardEngine(tabId);
                    }

                    function onEngineDataClearRequested(spaceIds, dataTypes, since) {
                        engineLoader.clearBrowsingData(spaceIds, dataTypes, since);
                    }

                    function onEngineOriginPermissionsResetRequested(spaceId, origin) {
                        engineLoader.resetOriginPermissions(spaceId, origin);
                    }

                    function onCloseWindowRequested() {
                        if (window.privateWindow)
                            window.close();
                    }

                    // The find bar stands for one tab, so it comes and goes
                    // with the tab it was opened on.
                    function onActiveTabChanged() {
                        if (window.glanceOpen && window.windowBrowser.activeTabId
                                !== window.glanceTabId)
                            window.closeGlance();
                        window.reconcileTabModalRequests();
                        window.refreshFindOpen();
                        window.reportPdfHandling(window.windowBrowser.activeUrl);
                        // The engine follows the tab a turn later.
                        Qt.callLater(window.presentHeldPermissionRequests);
                    }

                    // A split changes what is on show, which is what ends a
                    // Glance.
                    function onSplitChanged() {
                        window.closeGlance();
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    visible: window.windowBrowser.activeRendererFailed
                    color: window.colors.windowOpaque
                    z: 10

                    ColumnLayout {
                        anchors.centerIn: parent
                        spacing: 12

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("This page stopped working")
                            color: window.colors.text
                            font.pixelSize: 20
                            font.weight: Font.DemiBold
                            Accessible.role: Accessible.Heading
                        }

                        Text {
                            Layout.alignment: Qt.AlignHCenter
                            text: window.windowBrowser.activeRendererFailureReason
                            color: window.colors.mutedText
                            font.pixelSize: 13
                        }

                        ChromeButton {
                            objectName: "recoverButton"
                            Layout.alignment: Qt.AlignHCenter
                            implicitWidth: 96
                            label: qsTr("Reload")
                            accessibleName: qsTr("Reload crashed page")
                            accent: window.colors.accent
                            background: window.colors.surface
                            onClicked: window.windowBrowser.recoverActiveTab()
                        }
                    }
                }

                Rectangle {
                    objectName: "browserErrorBanner"
                    anchors.top: parent.top
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.min(620, parent.width - 40)
                    height: window.windowBrowser.errorMessage.length > 0 ? 52 : 0
                    visible: height > 0
                    radius: 10
                    color: window.colors.surface
                    border.width: 1
                    border.color: window.colors.border
                    z: 20

                    Text {
                        anchors.fill: parent
                        anchors.margins: 12
                        text: window.windowBrowser.errorMessage
                        color: window.colors.text
                        wrapMode: Text.WordWrap
                    }
                }
            }
        }

        MouseArea {
            objectName: "siteInformationDismissArea"
            x: chromeRow.sidebarOnRight ? 0 : chromeRow.seam
            width: chromeRow.sidebarOnRight ? chromeRow.rightSeamX : parent.width - chromeRow.seam
            height: parent.height
            visible: window.siteInformationOpen
            z: 50
            // A MouseArea wears the arrow unless told otherwise, and the
            // topmost item with a cursor is the one the window shows. The page
            // under this still gets hover, so it says which shape the pointer
            // takes; the click stays here and only closes the status.
            cursorShape: undefined
            onClicked: window.dismissSiteInformation()
        }

        MouseArea {
            id: sidebarRevealEdge
            objectName: "sidebarRevealEdge"
            x: chromeRow.sidebarOnRight ? parent.width - width : 0
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: 6
            z: 48
            visible: window.sidebarCollapsed && !window.sidebarPeeked &&
                     !engineLoader.siteFullscreenActive
            hoverEnabled: true
            acceptedButtons: Qt.NoButton

            Timer {
                // Crossing the edge on the way to something else must not
                // summon a panel over the page. Holding there is the gesture.
                interval: 550
                running: sidebarRevealEdge.visible && sidebarRevealEdge.containsMouse
                onTriggered: window.sidebarPeeked = true
            }
        }

        Timer {
            // Give the hover handler one event turn to take over from the edge
            // when the sidebar first appears, then put a peek away on exit.
            interval: 120
            running: window.sidebarPeeked && !sidebarHover.hovered && !window.siteInformationOpen
            onTriggered: window.sidebarPeeked = false
        }

        PanelResizer {
            id: sidebarResizer
            objectName: "sidebarResizer"
            // The handle is part of the sidebar, so it leaves with it rather
            // than blinking out from under the reader's pointer first.
            visible: sidebar.visible && !sidebar.floating && !window.settingsOpen &&
                     !window.historyOpen

            enabled: visible
            height: parent.height
            x: (chromeRow.sidebarOnRight ? sidebar.x : sidebar.x + sidebar.width) - width / 2
            z: 6
            colors: window.colors
            measureFromRight: chromeRow.sidebarOnRight
            currentWidth: window.sidebarWidth
            minimumWidth: window.sidebarMinimumWidth
            maximumWidth: window.sidebarMaximumWidth
            defaultWidth: window.sidebarDefaultWidth

            onWidthRequested: function (width) {
                window.setSidebarWidth(width);
            }
            onPageFocusRequested: window.focusPage()
        }
    }

    Component {
        id: auxiliaryWindowComponent

        AuxiliaryWindow {
            // The Tab window whose page opened this one, or null.
            property var tabWindow: null
            engineSource: engineViewSource
            colors: window.colors
            iconFontFamily: materialSymbols.name
            diagnosticOverrideNames: window.diagnosticOverrideNames
            drawnZoom: engineLoader.drawnZoom(1)
            permissionController: window.windowBrowser
            pageDarkening: window.pageDarkeningSetting
            siteStyles: window.readerSiteStyles
            pageSwipeAction: window.pageSwipeAction
            swipeDistance: window.swipeDistance
            browserController: window.windowBrowser
            contentBlocker: contentBlocker
            engineContentBlocker: engineContentBlocker
            cookiePolicy: engineCookiePolicy
            onSitePermissionRequested: function (responder, requestId, origin, permission) {
                if (tabWindow) {
                    tabWindow.askPermission(responder, requestId, origin, permission);
                    return;
                }
                window.pendingPermissionRequest = requestId;
                window.pendingPermissionResponder = responder;
                window.pendingPermissionOrigin = origin;
                window.pendingPermissionType = permission;
                window.permissionOpen = true;
            }

            onCertificateErrorRaised: function (responder, requestId, failure) {
                if (tabWindow)
                    tabWindow.askAboutCertificate(responder, requestId, failure);
                else
                    window.showCertificateError(responder, requestId, failure, true);
            }

            onSecurityKeyRequested: function (responder, requestId, step) {
                if (tabWindow)
                    tabWindow.showSecurityKey(responder, requestId, step);
                else
                    window.showSecurityKey(responder, requestId, step, true);
            }

            onClosing: {
                if (tabWindow)
                    tabWindow.refuseRequestsFrom(pageEngine);
                window.refuseRequestsFrom(pageEngine);
            }
        }
    }

    Connections {
        target: windowManager

        function onPrivateWindowRequested(controller, profilePath) {
            if (window.privateWindow)
                return;
            if (!window.privateProfileHost) {
                const profileComponent = Qt.createComponent(engineProfileSource);
                window.privateProfileHost = profileComponent.createObject(window, {
                                                                              "profilePath":
                                                                              profilePath,
                                                                              "downloadDirectory":
                                                                              controller.downloadDirectory,
                                                                              "acceptDownloads":
                                                                              controller.acceptDownloads,
                                                                              "downloads":
                                                                              controller.downloads,
                                                                              "downloadHolds":
                                                                              engineHeldDownloads,
                                                                              "privateBrowsing":
                                                                              true,
                                                                              "engineContentBlocker":
                                                                              engineContentBlocker,
                                                                              // A Private window has no Space of its own, so its
                                                                              // third-party allowances key on the empty name its shared
                                                                              // session already uses for Site permissions.
                                                                              "engineCookiePolicy":
                                                                              engineCookiePolicy,
                                                                              "cookieController":
                                                                              controller,
                                                                              "spaceId": ""
                                                                          });
                // A Private page is not given the desktop's notification
                // centre. A notification would put the origin into a list that
                // outlives the private session and is read by whoever is at
                // the machine, which is the one thing a Private window
                // promises not to do. The shared private profile is watched
                // like any other so that its pages hear their notifications
                // close, and refused because the window refuses them.
                siteNotifications.watch("", window.privateProfileHost);
            }
            const component = Qt.createComponent(Qt.resolvedUrl("Main.qml"));
            const opened = component.createObject(null, {
                                                      "windowBrowser": controller,
                                                      "privateWindow": true,
                                                      "opener": window,
                                                      "profilePathOverride": profilePath,
                                                      "sharedEngineProfile":
                                                      window.privateProfileHost.profile,
                                                      "privateProfileHost":
                                                      window.privateProfileHost
                                                  });
            if (opened)
                window.privateWindows.push(opened);
        }

        function onPrivateSessionEnding() {
            if (window.privateWindow || windowManager.privateWindowCount > 0 ||
                    !window.privateProfileHost)
                return;
            window.privateProfileHost.retire();
            window.privateProfileHost = null;
        }
    }

    Connections {
        target: window.windowBrowser

        function onHistorySuggestionsReady(suggestions) {
            if (!window.omnibarShown || omnibar.commandScope)
                return;
            window.omnibarSuggestions = suggestions;
        }
        function onEngineSuggestionsReady(answer) {
            if (!window.omnibarShown || omnibar.commandScope)
                return;
            window.omnibarEngineSuggestions = answer;
        }
        function onRetainedTabsChanged() {
            window.refreshRetainedTabs();
        }
        function onCertificateExceptionsChanged() {
            window.certificateExceptionGeneration += 1;
        }
    }

    // A renderer's memory is a moving number, so the open lists ask again
    // rather than showing what was true when they were opened. Nothing ticks
    // while Settings is closed.
    Timer {
        running: window.settingsOpen && !window.privateWindow
        interval: 2000
        repeat: true
        triggeredOnStart: true
        onTriggered: window.refreshRetainedTabs()
    }

    Connections {
        target: contentBlocker

        // Rebuilding the subscription list means copying every list's title,
        // address and status into new values, so the chrome holds a copy and
        // renews it only when the lists themselves change.
        function onSubscriptionsChanged() {
            window.visibleSubscriptions = contentBlocker.subscriptions;
        }
    }

    Component.onCompleted: {
        if (window.privateWindow && window.privateProfileHost)
            window.adoptSpaceProfile("", window.privateProfileHost);
        // Before the profile, which loads what the list names as it is built,
        // and before the first page, which holds for those loads: a page that
        // came up first would run without its password manager until reloaded.
        window.readKnownExtensions();
        window.createSpaceProfile();
        window.visibleSubscriptions = contentBlocker.subscriptions;
        engineLoader.resume();
        // A Private window loads no extension and has no storage to keep one
        // in, so it asks about none. The check is a day apart whatever a reader
        // does, so every window asking is one window asking.
        if (!window.privateWindow && window.knownExtensionsAvailable
                && window.windowBrowser.refreshKnownExtensionsIfDue)
            window.windowBrowser.refreshKnownExtensionsIfDue();
        // Last, and on its own: how wide a panel was left is never a reason
        // for the page not to come up.
        window.restoreSidebarWidth();
        window.restoreDeveloperToolsWidth();
        window.restoreTabAppearance();
        window.restoreChromeAppearance();
        window.restoreAppIcon();
        // A restart brings the Tab windows back from the session.
        window.reconcileTabWindows();
        // The notes an upgrade owes the reader, which the watch opens once,
        // behind the page on show and in a Space of the reader's own. A
        // Private window says nothing about this installation, so it never
        // asks, and leaves them to an ordinary window.
        if (!window.privateWindow && window.releases)
            window.releases.openUpgradeNotes();
    }

    // A launch asking for a Private window goes to the one the reader saw last.
    onActiveChanged: {
        if (window.privateWindow && window.active)
            windowManager.notePrivateWindowShown(window.windowBrowser);
    }

    function forgetPrivateWindow(instance) {
        const index = window.privateWindows.indexOf(instance);
        if (index !== -1)
            window.privateWindows.splice(index, 1);
    }

    onClosing: function (close) {
        // Parentless windows outlive their opener unless they are asked not to.
        if (!window.privateWindow) {
            for (const openWindow of window.privateWindows.slice())
                openWindow.close();
            // The Tab windows close with the browser and keep their tabs
            // popped out, so the next start brings them back.
            for (const tabId in window.tabWindows) {
                window.tabWindows[tabId].quitting = true;
                window.tabWindows[tabId].close();
            }
            return;
        }
        if (!window.windowBrowser)
            return;
        const controller = window.windowBrowser;
        const opener = window.opener;
        Qt.callLater(function () {
            if (opener)
                opener.forgetPrivateWindow(window);
            window.destroy();
            windowManager.releasePrivateWindow(controller);
        });
    }

    SpaceProfiles {
        id: spaceProfiles
        browser: window.windowBrowser
        // A Private window runs one shared temporary profile rather than a
        // Space's, so there is nothing here for it to build.
        profileSource: window.privateWindow ? "" : engineProfileSource
        contentBlocker: engineContentBlocker
        cookiePolicy: engineCookiePolicy
        downloadHolds: engineHeldDownloads
        knownExtensions: window.enabledExtensions
        owner: window

        onCreated: function (spaceId, host) {
            window.adoptSpaceProfile(spaceId, host);
        }
    }

    Connections {
        target: window.spaceProfileHost
        ignoreUnknownSignals: true

        function onBrowsingDataCleared() {
            window.siteDataGeneration += 1;
        }
    }

    SiteNotifications {
        id: siteNotifications
        browser: window.windowBrowser
        allowed: !window.privateWindow

        onActivationRequested: function (spaceId, tabId) {
            window.windowBrowser.activateNotificationTarget(spaceId, tabId);
            window.raise();
            window.requestActivate();
        }
    }

    MediaAnnouncement {
        engineHost: engineLoader
    }

    ChromeMenu {
        id: tabMenu
        objectName: "tabMenu"
        anchors.fill: parent
        z: 56
        colors: window.colors
        open: window.tabMenuOpen
        fromPointer: true
        itemWidth: 224
        anchorX: window.tabMenuX
        anchorY: window.tabMenuY
        items: window.tabMenuItems

        onDismissed: window.tabMenuOpen = false
        onTriggered: function (index) {
            window.runTabMenu(index);
        }
    }

    // Under the menus, which are the reader's own and outrank anything a page
    // asked to put on screen.
    PageToolTip {
        id: pageTooltip
        objectName: "pageTooltip"
        anchors.fill: parent
        z: 55
        open: window.pageTooltipVisible
        text: window.pageTooltipText
        anchorX: window.pageTooltipX
        anchorY: window.pageTooltipY
    }

    // Form history's suggestions for the field that has the keyboard, in the
    // tab on show or the Glance over it. Under the menus and the page's own
    // tooltip, which are drawn over a page and not over a field.
    FormSuggestions {
        id: formSuggestions
        anchors.fill: parent
        z: 54
        browser: window.windowBrowser
        engine: window.formFieldEngine()
        pageSecure: window.cardSecure(engine)
        agentTyping: engineLoader.agentTypingIn(engine)
    }

    ChromeMenu {
        id: extensionMenu
        objectName: "extensionMenu"
        anchors.fill: parent
        z: 56
        colors: window.colors
        open: window.extensionMenuOpen
        // Marks alone, standing over the mark that opened them: an extension
        // is recognised by its icon, and the publisher's name spelled out is a
        // sentence where a column of icons says the same thing.
        labelsVisible: false
        itemWidth: 44
        anchorX: window.extensionMenuX
        anchorY: window.extensionMenuY
        anchorTop: window.extensionMenuTop
        items: window.extensionMenuItems

        onDismissed: window.extensionMenuOpen = false
        onTriggered: function (index) {
            window.runExtensionMenu(index);
        }
    }

    ChromeMenu {
        id: spaceOverflowMenu
        objectName: "spaceOverflowMenu"
        anchors.fill: parent
        z: 56
        colors: window.colors
        iconFontFamily: materialSymbols.name
        open: window.spaceOverflowMenuOpen
        itemWidth: 200
        anchorX: window.spaceOverflowMenuX
        anchorY: window.spaceOverflowMenuY
        anchorTop: window.spaceOverflowMenuTop
        items: window.spaceOverflowMenuItems

        onDismissed: window.spaceOverflowMenuOpen = false
        onTriggered: function (index) {
            const item = window.spaceOverflowMenuItems[index];
            window.spaceOverflowMenuOpen = false;
            if (item)
                window.windowBrowser.switchSpace(item.spaceId);
        }
    }

    TextMetrics {
        id: pageMenuSearchMetrics
        font.family: Style.font.family
        font.pixelSize: Style.font.body
        text: {
            const row = window.pageMenuActions.find(function (action) {
                return action.run === "search-selection";
            });
            return row ? row.label : "";
        }
    }

    ChromeMenu {
        id: pageMenu
        objectName: "pageMenu"
        anchors.fill: parent
        z: 56
        colors: window.colors
        open: window.pageMenuOpen
        fromPointer: true
        // The menu keeps its width unless the Search row's label is wider, and
        // then grows to fit it, measured in the type the rows are set in, so
        // it holds at the reader's text size. The row's inset is 14 on each
        // side, and the panel's border one. It stays inside the window.
        itemWidth: Math.min(window.width - 16, Math.max(248, Math.ceil(
                                                            pageMenuSearchMetrics.advanceWidth)
                                                        + 30))
        anchorX: window.pageMenuX
        anchorY: window.pageMenuY
        items: window.pageMenuActions

        onDismissed: {
            window.pageMenuOpen = false;
            window.focusPage();
        }
        onTriggered: function (index) {
            window.runPageMenu(index);
        }
    }

    // Site information, over the page edge from the address it reports on.
    // A layer of its own above the window's chrome and below its dialogs, so
    // the card is never clipped to the outline it floats from.
    Item {
        id: siteInformationLayer
        anchors.fill: parent
        z: 55

        // Under the address, which is where the card unfolds from. Placed when
        // it opens and again whenever the sidebar moves or is resized under it.
        property point anchor: Qt.point(16, 64)

        function place() {
            const address = sidebar.addressItem;
            if (address)
                siteInformationLayer.anchor = address.mapToItem(siteInformationLayer, 0,
                                                                address.height + 8);
        }

        Connections {
            target: sidebar
            enabled: window.siteInformationOpen
            function onXChanged() {
                siteInformationLayer.place();
            }
            function onYChanged() {
                siteInformationLayer.place();
            }
            function onWidthChanged() {
                siteInformationLayer.place();
            }
        }

        SiteInformationCard {
            id: siteInformationCard
            x: Math.max(8, Math.min(siteInformationLayer.anchor.x, siteInformationLayer.width - width
                                    - 8))
            y: siteInformationLayer.anchor.y
            transform: SheetLift {
                id: siteLift
                shown: window.siteInformationOpen
                ease: window.chromeEase
                distance: -8
            }
            opacity: siteLift.progress
            visible: siteLift.showing
            colors: window.colors
            iconFontFamily: materialSymbols.name
            browser: window.windowBrowser
            blocker: contentBlocker
            cookiePolicy: engineCookiePolicy
            activeUrl: window.windowBrowser.activeUrl
            blank: sidebar.blank
            privateWindow: window.privateWindow
            connectionState: window.connectionState
            lookupFailedBy: window.lookupFailedBy
            upgradedByHttpsOnly: !!engineLoader.item
                                 && engineLoader.item.arrivedThroughHttpsUpgrade === true
            certificateChain: window.siteInformationFromQuestion ? window.refusedCertificateChain :
                                                                   window.certificateChain
            certificateOrigin: window.siteInformationFromQuestion ? window.refusedCertificateOrigin :
                                                                    siteInformationCard.originLabel
            certificateVerified: !window.siteInformationFromQuestion && window.connectionState
                                 === "secure"
            thirdPartyCookieControlAvailable: window.thirdPartyCookieControlAvailable
            pageDarkening: window.pageDarkeningSetting
            pageDarkeningAvailable: window.pageDarkeningAvailable
            siteDataOnDisk: window.siteDataOnDisk
            siteDataEntries: window.spaceProfileHost ? window.spaceProfileHost.siteDataEntries : []
            retainedDataEntries: window.spaceProfileHost
                                 ? window.spaceProfileHost.retainedDataEntries : []
            siteDataGeneration: window.siteDataGeneration
            askedPermission: window.permissionOpen ? window.pendingPermissionType : ""
            cardFills: engineLoader.item && engineLoader.item.paymentCardFills
                       ? engineLoader.item.paymentCardFills : []
            open: window.siteInformationOpen

            onCloseRequested: window.dismissSiteInformation()
            // The card states; the window asks. Opening the dialog puts the
            // card away, so there is one surface holding the question.
            onActionRequested: function (action) {
                window.closeSiteInformation();
                if (action === "third-party")
                    window.refreshThirdPartyRows();
                window.dialogMode = action;
            }
        }
    }

    CommandDialog {
        id: spaceDialog
        objectName: "spaceDialog"
        anchors.fill: parent
        z: 60
        colors: window.colors
        open: window.dialogMode.length > 0
        destructive: window.dialogMode === "delete" || window.dialogMode === "confirm-move"
                     || window.dialogMode === "confirm-move-folder" || window.dialogMode
                     === "close-folder" || window.dialogMode === "site-storage"
        inputVisible: window.dialogMode === "new" || window.dialogMode === "rename"
                      || window.dialogMode === "delete" || window.dialogMode === "new-folder"
                      || window.dialogMode === "rename-folder"
        selectPreset: window.dialogMode === "rename" || window.dialogMode === "rename-folder"
        presetText: window.dialogMode === "rename" ? window.dialogSpaceName : window.dialogMode
                                                     === "rename-folder" ? window.dialogFolderName :
                                                                           ""

        label: {
            switch (window.dialogMode) {
            case "new":
                return qsTr("new space");
            case "rename":
                return qsTr("rename space");
            case "delete":
                return qsTr("delete space");
            case "move":
                return qsTr("move tab to a space");
            case "split":
                return qsTr("add split view");
            case "new-folder":
                return qsTr("new folder");
            case "rename-folder":
                return qsTr("rename folder");
            case "close-folder":
                return qsTr("close folder");
            case "move-folder":
                return qsTr("move folder to a space");
            case "confirm-move":
            case "confirm-move-folder":
                return qsTr("discard edited form state");
            case "site-storage":
                return qsTr("clear this site's storage");
            case "reset-permissions":
                return qsTr("reset this site's permissions");
            case "third-party":
                return qsTr("third parties on this page");
            }
            return "";
        }

        placeholder: {
            switch (window.dialogMode) {
            case "new":
                return qsTr("name the Space");
            case "rename":
                return window.dialogSpaceName;
            case "delete":
                return qsTr("type %1 to delete it").arg(window.dialogSpaceName);
            case "new-folder":
                return qsTr("name the Folder");
            case "rename-folder":
                return window.dialogFolderName;
            }
            return "";
        }

        message: {
            if (window.dialogMode === "delete") {
                const message = qsTr(
                          "%1 keeps its tabs, its session, its logins and its engine data. "
                          + "Deleting it cannot be undone.").arg(window.dialogSpaceName);
                const rules = window.windowBrowser.linkRulesNaming(window.dialogSpaceId);
                if (rules === 0)
                    return message;
                // English has no catalogue, so its plural is two strings.
                const named = rules === 1 ? qsTr(
                                                "1 link rule names this Space, and is deleted with it.") :
                                            qsTr("%1 link rules name this Space, and are deleted with it.").arg(
                                                rules);
                return message + " " + named;
            }
            if (window.dialogMode === "close-folder") {
                // English has no catalogue, so its plural is two strings.
                return window.dialogFolderTabs === 1 ? qsTr(
                                                           "Closing %1 closes its 1 tab and removes the Folder.").arg(
                                                           window.dialogFolderName) : qsTr(
                                                           "Closing %1 closes its %2 tabs and removes the Folder.").arg(
                                                           window.dialogFolderName).arg(
                                                           window.dialogFolderTabs);
            }
            if (window.dialogMode === "confirm-move" || window.dialogMode
                    === "confirm-move-folder") {
                return qsTr(
                            "This page has edited form state. Moving it reloads the page under the "
                            + "destination identity and discards those edits.");
            }
            // Each of these names its own scope, because the two of them are
            // different sizes and only the wording tells them apart.
            if (window.dialogMode === "site-storage") {
                return qsTr(
                            "%1 loses the local storage, databases, caches and service workers it kept in this Space. Its cookies are not included: the engine can only take those for every site at once. The page may misbehave until it is reloaded, and this cannot be undone.").arg(
                            siteInformationCard.originLabel);
            }
            if (window.dialogMode === "reset-permissions") {
                return qsTr(
                            "%1 loses every decision made for it in this Space, and is asked again the next time it wants one. A page already holding a capability keeps it until the site is opened again — reloading is not enough.").arg(
                            siteInformationCard.originLabel);
            }
            if (window.dialogMode === "third-party") {
                return qsTr(
                            "Sites embedded in this page are refused cookies and storage. Allow one only when a sign-in or a payment on this page is not working; an embedded image or script host does not need it. Nothing allowed here outlives this session.");
            }
            return "";
        }

        confirmHint: {
            switch (window.dialogMode) {
            case "new":
                return qsTr("⏎ create the Space");
            case "rename":
                return qsTr("⏎ rename the Space");
            case "delete":
                return qsTr("⏎ delete %1").arg(window.dialogSpaceName);
            case "move":
                return qsTr("↑↓ choose      ⏎ move the tab");
            case "split":
                return qsTr("↑↓ choose      ⏎ show it beside this tab");
            case "new-folder":
                return qsTr("⏎ create the Folder");
            case "rename-folder":
                return qsTr("⏎ rename the Folder");
            case "close-folder":
                return qsTr("⏎ close %1").arg(window.dialogFolderName);
            case "move-folder":
                return qsTr("↑↓ choose      ⏎ move the Folder");
            case "confirm-move":
            case "confirm-move-folder":
                return qsTr("⏎ discard the edits and move");
            case "site-storage":
                return qsTr("⏎ clear %1's storage").arg(siteInformationCard.originLabel);
            case "reset-permissions":
                return qsTr("⏎ reset %1's permissions").arg(siteInformationCard.originLabel);
            case "third-party":
                return qsTr("↑↓ choose      ⏎ answer for that site");
            }
            return "";
        }

        rows: {
            switch (window.dialogMode) {
            case "move":
            case "move-folder":
                return window.moveTargets;
            case "split":
                return window.splitTargets;
            case "third-party":
                return window.thirdPartyRows;
            }
            return [];
        }

        onDismissed: window.dialogMode = ""

        onAccepted: function (text) {
            switch (window.dialogMode) {
            case "new":
                const spaceId = window.windowBrowser.createSpace(text);
                if (spaceId.length > 0)
                    window.windowBrowser.switchSpace(spaceId);
                break;
            case "rename":
                window.windowBrowser.renameSpace(window.dialogSpaceId, text);
                break;
            case "delete":
                window.windowBrowser.deleteSpace(window.dialogSpaceId, text);
                break;
            case "confirm-move":
                window.windowBrowser.confirmTabMoveToSpace(window.pendingMoveTabId,
                                                           window.pendingMoveSpaceId);
                break;
            case "new-folder":
                // An empty name is refused, and the dialog waits for one.
                if (window.windowBrowser.createFolder(text, window.pendingFolderTabs).length === 0)
                    return;
                sidebar.marks.clear();
                break;
            case "rename-folder":
                if (!window.windowBrowser.renameFolder(window.dialogFolderId, text))
                    return;
                break;
            case "close-folder":
                window.windowBrowser.closeFolder(window.dialogFolderId);
                break;
            case "confirm-move-folder":
                window.windowBrowser.confirmFolderMoveToSpace(window.dialogFolderId,
                                                              window.pendingMoveSpaceId);
                break;
            case "site-storage":
                engineLoader.clearPageSiteData();
                break;
            case "reset-permissions":
                window.resetSitePermissions();
                break;
            }
            window.dialogMode = "";
        }

        onRowActivated: function (index) {
            if (window.dialogMode === "third-party") {
                window.dialogMode = "";
                window.answerThirdPartyRow(index);
                return;
            }
            if (window.dialogMode === "split") {
                const chosen = window.splitTargets[index];
                window.dialogMode = "";
                if (chosen)
                    window.windowBrowser.addSplit(chosen.id);
                return;
            }
            const target = window.moveTargets[index];
            if (!target)
                return;
            if (window.dialogMode === "move-folder")
                window.moveFolderToSpace(window.dialogFolderId, target.id);
            else
                window.requestMoveToSpace(target.id);
            window.dialogMode = "";
        }
    }

    PageBackdrop {
        id: floatingSidebarBackdrop
        objectName: "sidebarBackdrop"
        x: sidebar.x
        y: sidebar.y
        width: sidebar.width
        height: sidebar.height
        z: 9
        visible: sidebar.floating
        clip: true
        // Qt WebEngine can provide a texture through the composed shell. The
        // floating outline is reparented above this item, so it is absent from
        // the sample and the effect cannot recurse.
        source: shell
        // In the shell's coordinates, which start under a diagnostic run's
        // strip.
        sourceRect: Qt.rect(x, y - shell.y, width, height)
        textureScale: 0.5
        readonly property color overlayTint: window.colors.sheet
        tint: Qt.rgba(overlayTint.r, overlayTint.g, overlayTint.b, Math.min(overlayTint.a, 0.8))
    }

    Omnibar {
        id: omnibar
        anchors.fill: parent
        z: 50
        colors: window.colors
        commands: browserCommands
        keymap: keymap
        browser: window.windowBrowser
        agentSpaceIds: window.agentSpaceIds
        agentActivity: window.agentTabActivity
        spaceColours: window.spaceColours
        iconFontFamily: materialSymbols.name
        useFavicons: window.useFavicons
        tintFavicons: window.tintFavicons
        // The window content behind the overlay, not the overlay's own parent,
        // so the blur never samples itself.
        backdropSource: shell
        road: startPage.visible ? startPage.scene : null
        // The Start page stands in the viewport, which a Space arriving slides
        // by `pageArrival`.
        roadOrigin: startPage.scene ? Qt.point(chromeRow.pageX + chromeRow.pageArrival + startPage.x
                                               + startPage.scene.x, startPage.y
                                               + startPage.scene.y) : Qt.point(0, 0)
        ease: window.chromeEase
        open: window.omnibarShown
        // Under the Shortcut sheet the Omnibar at rest steps aside, so the
        // sheet owns the keyboard until it closes.
        // Nor does it take the pointer as it leaves: the page it gives way to
        // has the first click.
        enabled: window.omnibarShown && !window.shortcutsOpen && !window.startPageDriving
        // The Omnibar is drawn over the whole window and the Shortcut sheet
        // over the page area, so at rest the Omnibar would stand on the sheet.
        // It stays open underneath, keeping what is typed.
        opacity: window.shortcutsOpen && omnibar.shownResting ? 0 : 1
        resting: window.startPageShown && !window.omnibarOpen
        restArea: Qt.rect(chromeRow.pageX + startPage.x, startPage.y, startPage.width,
                          startPage.height)
        horizonY: startPage.horizonY
        suggestions: window.omnibarSuggestions
        engineSuggestions: window.omnibarEngineSuggestions

        onDismissed: {
            if (omnibar.resting)
                window.dismissStartPage();
            else
                window.closeOmnibar();
        }
        onShortcutsRequested: window.requestShortcuts()
        onQueryChanged: function (text) {
            // Command scope asks nothing of anyone, and a keystroke that
            // entered it may still have a request waiting on the pause.
            if (omnibar.commandScope) {
                window.omnibarEngineSuggestions = ({});
                window.windowBrowser.cancelEngineSuggestions();
                return;
            }
            if (window.privateWindow) {
                window.forgetOmnibarSuggestions();
                return;
            }
            // The rows on show stay until the answer to this keystroke
            // arrives: emptying them first would flicker the panel on every
            // character.
            window.windowBrowser.requestHistorySuggestions(text);
            // Asked of what Return would search, keyword and all. The browser
            // answers with nothing while the setting is off.
            window.windowBrowser.requestEngineSuggestions(omnibar.typed());
        }
        onCommitted: function (text) {
            if (omnibar.resting) {
                window.commitFromStartPage(text);
                return;
            }
            window.windowBrowser.openInput(text, omnibar.newTabIntent);
            window.closeOmnibar();
        }
    }

    MouseArea {
        width: 5
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        cursorShape: Qt.SizeHorCursor
        onPressed: window.startSystemResize(Qt.LeftEdge)
        z: 100
    }

    MouseArea {
        width: 5
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        cursorShape: Qt.SizeHorCursor
        onPressed: window.startSystemResize(Qt.RightEdge)
        z: 100
    }

    MouseArea {
        height: 5
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        cursorShape: Qt.SizeVerCursor
        onPressed: window.startSystemResize(Qt.TopEdge)
        z: 100
    }

    MouseArea {
        height: 5
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        cursorShape: Qt.SizeVerCursor
        onPressed: window.startSystemResize(Qt.BottomEdge)
        z: 100
    }
}
