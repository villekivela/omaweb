import QtQuick
import Omaweb
import "DevicePixels.mjs" as DevicePixels
import "SiteStyleRule.mjs" as SiteStyleRule

Item {
    id: root
    objectName: "engineLoader"

    required property var browserController
    required property url engineSource
    // The table of Space profiles, which the window owns because it routes what
    // comes out of them. This host asks it for the profile a retained tab's
    // Space runs in, and for any Space a data-clearing command names.
    required property var spaceProfiles
    required property string profilePath
    required property var sharedProfile
    required property var permissionController
    required property var blocker
    required property var engineBlocker
    required property var cookiePolicy
    required property var keyboardManager
    // The Agent socket's rules (ADR 0051), which name the Agent tabs and hand
    // this host the page verbs to answer. Null in a Private window, which no
    // Agent reaches.
    property var agentControl: null
    // The size every page here is drawn at beneath its tab's zoom, the
    // `PageScale` the browser keeps (ADR 0067). Without one, pages are drawn
    // at their zoom alone.
    property var pageScale: null
    // Whether pages with no dark theme are darkened (`PageDarkening`). Without
    // one, no page is.
    property var pageDarkening: null
    // The reader's site styles (`SiteStyles`), which every page here takes
    // unless its Space is an Agent's. Without them, no page is styled.
    property var siteStyles: null
    // The window's Problem recording, which a Private window has none of.
    property var problemRecording: null
    readonly property real pageScaleValue: root.pageScale ? root.pageScale.value : 1
    property bool pageFocusAllowed: true
    property var hintTheme: ({})
    // The palette the engine draws its inspector in, so a docked inspector is
    // the same window as the chrome around it rather than the engine's own idea
    // of a colour scheme.
    property var developerToolsColors: ({})
    // The window's palette, for the divider between a split's panes.
    property var colors: null
    property color pageBackgroundColor: "#16151d"
    // The accent a page's own controls are drawn in, which differs per window:
    // a Private window's chrome carries its own, and so should the controls on
    // its pages.
    property color pageControlAccent: "transparent"
    // The palette a page that asks for it is drawn in: the roles a page with
    // one ground spends, under the names the website's own tokens use. The
    // opaque grounds, since what a page draws is flat, and the muted text as
    // the theme named it rather than as Omaweb floored it for its own six
    // grounds, on one of which the floor lands near white.
    readonly property var pagePalette: root.colors ? {
                                                         "bg": root.colors.windowOpaque,
                                                         "sidebar": root.colors.sidebarOpaque,
                                                         "fg": root.colors.text,
                                                         "accent": root.colors.accent,
                                                         "urgent": root.colors.urgent,
                                                         "muted": root.colors.pageMutedText
                                                     } : null
    property string spaceId: ""
    // The Space the window's own profile belongs to, which is not the Space on
    // show in a Private window: that session is shared and has no Space of its
    // own. The core answers it, so the rule is not written out again here.
    readonly property string sessionSpaceId: root.browserController
                                             ? root.browserController.sessionSpaceId : ""

    readonly property alias item: root.activeEngine
    // The inspector of the tab the core says is being inspected, for the dock
    // to take as a child. Null whenever nothing is attached.
    property var developerToolsView: null
    readonly property string inspectedTabId: root.browserController
                                             ? root.browserController.developerToolsTabId : ""
    readonly property bool hintModeActive: root.activeEngine
                                           ? root.activeEngine.keyboardNavigationHintModeActive :
                                             false
    property var activeEngine: null
    // The engine of the tab beside, while a split is on show. It is drawn and
    // runs, and that is all: every command and answer above is the active
    // engine's.
    property var besideEngine: null
    // Whether the chrome moves at all, which is the reader's one switch.
    property bool ease: true
    // How far from its place the page on show stands while it arrives, in
    // pixels right and down. Measured by the sidebar, where the rows are; applied here
    // to the arriving engine and to nothing else, so the page it replaces and
    // the ground under both stay where they are.
    property real tabNudgeX: 0
    property real tabNudgeY: 0
    // The tabs whose engines came on screen in the latest turn, which are the
    // ones the nudge belongs to: a page already on show when a pane arrives
    // beside it stays where it is. A focus move between the halves shows
    // nothing new, and the sidebar starts no nudge for it.
    property var arrivals: []
    property bool arrivalsOpen: false
    function noteArrival(tabId) {
        if (!root.arrivalsOpen) {
            root.arrivals = [];
            root.arrivalsOpen = true;
            Qt.callLater(function () {
                root.arrivalsOpen = false;
            });
        }
        root.arrivals = root.arrivals.concat([tabId]);
    }
    Component {
        id: tabSlideComponent
        Translate {
            objectName: "tabSlide"
            property var engine: null
            property string tabId: ""
            readonly property bool arriving: engine !== null && root.onShow(engine)
                                             && root.arrivals.indexOf(tabId) >= 0
            // The leaving pane's own travel, run by `departure` below.
            property real departureX: 0
            x: (arriving ? root.tabNudgeX : 0) + departureX
            y: arriving ? root.tabNudgeY : 0
        }
    }
    // A pane that leaves goes back the way it came, the arrival reversed and
    // quicker: to the side its row is on, and hidden once it has gone. One
    // pane leaves at a time; a second departure finishes the first.
    NumberAnimation {
        id: departure
        property string tabId: ""
        property: "departureX"
        duration: 120
        easing.type: Easing.InCubic
        onFinished: root.settleDeparture()
    }
    // The pane keeps the place and size it had for the length of the move,
    // over the page that has already taken the whole width, and is laid out
    // by the panes again once it is hidden.
    function departEngine(tabId, pane, direction) {
        const engine = root.engines[tabId];
        if (!engine || root.lent(tabId) || !root.ease || !root.onShow(engine) || direction === 0) {
            root.setEngineVisible(tabId, false);
            return;
        }
        if (departure.running) {
            departure.stop();
            root.settleDeparture();
        }
        engine.x = pane.x;
        engine.width = pane.width;
        engine.z = 2;
        departure.tabId = tabId;
        departure.target = engine.transform[0];
        departure.from = 0;
        departure.to = 10 * direction;
        departure.start();
    }
    function settleDeparture() {
        const tabId = departure.tabId;
        departure.tabId = "";
        const engine = root.engines[tabId];
        if (!engine || root.lent(tabId))
            return;
        engine.transform[0].departureX = 0;
        engine.z = 0;
        root.bindPane(tabId, engine);
        // Hidden only if nothing has shown it again on the way out.
        if (!root.shownTabIds[tabId])
            root.setEngineVisible(tabId, false);
    }
    // Which tabs the rows say are on show, kept here so a departure can tell
    // a pane that has left from one that was called back.
    readonly property var shownTabIds: ({})
    property bool suspended: true

    // The split on show, as the core answers it. The page area lays the two
    // panes out left and right of one divider; everything else about the
    // window keeps reading the active tab.
    readonly property string splitLeftTabId: root.browserController
                                             ? root.browserController.splitLeftTabId : ""
    readonly property string splitRightTabId: root.browserController
                                              ? root.browserController.splitRightTabId : ""
    readonly property string tabBesideId: root.browserController
                                          ? root.browserController.tabBesideId : ""
    readonly property bool splitOnShow: root.splitLeftTabId.length > 0
    // Where the divider stands, as the left pane's share of the width. Held
    // per split for as long as the window lives, and never written down: a
    // restart puts every divider back in the middle.
    property real dividerFraction: 0.5
    readonly property var dividerFractions: ({})
    readonly property real paneMinimumWidth: 120
    readonly property real leftPaneWidth: Math.round(root.width * root.dividerFraction)
    // What the panes and the divider are drawn at: the left pane's width on
    // the display's pixel grid, and a divider one logical pixel wide rounded
    // to whole pixels of the display, so the pane right of it starts on one.
    readonly property real pixelRatio: Window.window ? Window.window.devicePixelRatio : 1
    readonly property real leftPaneDrawnWidth: DevicePixels.snap(root.leftPaneWidth,
                                                                 root.pixelRatio)
    readonly property real dividerWidth: DevicePixels.snap(1, root.pixelRatio)
    // The engine is told which tab is active, so an extension asking for the
    // active tab is answered with it rather than with whichever page is on
    // show (#961). A split shows two pages, and two windows show one
    // each: only the window the reader is in says, and it says again when the
    // reader comes back to it. A Glance the window holds over the tab is the
    // page the reader is using, a sign-in page as often as not, so it is the
    // one told while it is open. An extension's own page, its popup or a
    // popout it opened, is never a tab to the engine, which passes over it and
    // goes back to guessing, so the tab beneath stays the one told. Read off
    // the page's address as it settles, since a Glance opened for a request
    // starts blank.
    property var glanceEngine: null
    readonly property bool windowActive: Window.window ? Window.window.active : false
    readonly property var activeTab: root.glanceEngine && !root.isExtensionPage(root.glanceEngine)
                                     ? root.glanceEngine : root.activeEngine
    onActiveTabChanged: root.showAsActiveTab()
    onWindowActiveChanged: root.showAsActiveTab()
    function showAsActiveTab() {
        if (root.windowActive && root.activeTab)
            root.activeTab.showAsActiveTab();
    }
    function isExtensionPage(engine) {
        return String(engine.currentUrl).startsWith("chrome-extension:");
    }
    onSplitLeftTabIdChanged: root.restoreDivider()
    onSplitRightTabIdChanged: root.restoreDivider()
    function splitKey() {
        return root.splitLeftTabId + "|" + root.splitRightTabId;
    }
    function restoreDivider() {
        if (!root.splitOnShow)
            return;
        const kept = root.dividerFractions[root.splitKey()];
        root.dividerFraction = kept !== undefined ? kept : 0.5;
    }
    function setLeftPaneWidth(width) {
        if (!root.splitOnShow || root.width <= 0)
            return;
        const clamped = Math.max(root.paneMinimumWidth, Math.min(root.width - root.paneMinimumWidth,
                                                                 width));
        root.dividerFraction = clamped / root.width;
        root.dividerFractions[root.splitKey()] = root.dividerFraction;
    }
    // Which pane a tab's engine is drawn in. A page that has the screen takes
    // the whole host whichever pane it sits in, and a tab in no split takes
    // it as before.
    function paneX(tabId, engine) {
        if (!root.splitOnShow || engine.siteFullscreenActive || tabId !== root.splitRightTabId)
            return 0;
        return root.leftPaneDrawnWidth + root.dividerWidth;
    }
    function paneWidth(tabId, engine) {
        if (!root.splitOnShow || engine.siteFullscreenActive)
            return root.width;
        if (tabId === root.splitLeftTabId)
            return root.leftPaneDrawnWidth;
        if (tabId === root.splitRightTabId)
            return root.width - root.leftPaneDrawnWidth - root.dividerWidth;
        return root.width;
    }
    readonly property real activePaneX: root.splitOnShow && root.tabBesideId
                                        === root.splitLeftTabId ? root.leftPaneDrawnWidth
                                                                  + root.dividerWidth : 0
    readonly property real activePaneWidth: !root.splitOnShow ? root.width : (root.tabBesideId
                                                                              === root.splitLeftTabId
                                                                              ? root.width
                                                                                - root.leftPaneDrawnWidth
                                                                                - root.dividerWidth :
                                                                                root.leftPaneDrawnWidth)
    readonly property real besidePaneX: root.tabBesideId === root.splitLeftTabId ? 0 :
                                                                                   root.leftPaneDrawnWidth
                                                                                   + root.dividerWidth
    readonly property real besidePaneWidth: !root.splitOnShow ? 0 : root.width
                                                                - root.activePaneWidth
                                                                - root.dividerWidth
    // The same two panes as they stand, left and right rather than focused and
    // beside, which is how the keyboard crosses them.
    readonly property real rightPaneX: root.leftPaneDrawnWidth + root.dividerWidth
    readonly property real rightPaneWidth: root.width - root.leftPaneDrawnWidth - root.dividerWidth

    // What the page the reader is looking at is doing with the whole screen,
    // read off the engine that draws it rather than kept beside it. Either
    // pane of a split may take the window.
    readonly property var fullscreenEngine: root.activeEngine
                                            && root.activeEngine.siteFullscreenActive
                                            ? root.activeEngine : (root.besideEngine
                                                                   && root.besideEngine.siteFullscreenActive
                                                                   ? root.besideEngine : null)
    // The origin stands before the flag: bindings answer a change in the
    // order they are declared, and the window reads the origin from the
    // flag's change handler.
    readonly property string siteFullscreenOrigin: root.fullscreenEngine
                                                   ? root.fullscreenEngine.siteFullscreenOrigin : ""
    readonly property bool siteFullscreenActive: root.fullscreenEngine !== null

    // What a swipe over a page does and how far it goes, which every page is
    // handed from Settings.
    property string pageSwipeAction: "back-and-forward"
    property real swipeDistance: 120
    signal printFinished(string destination, bool succeeded)
    signal pageCaptured(string destination, bool succeeded, string reason)
    // What a tab's page asks to open, from every engine this window answers
    // for: the Space on show's, and a retained or Agent tab's in a Space that
    // is away, which has no row here to pass it on. The Space is the page's.
    signal auxiliaryWindowRequested(var engine, var request, url requestedUrl)
    signal newTabRequested(var engine, var request, url requestedUrl, string spaceId)
    signal backgroundTabRequested(url requestedUrl, string spaceId)
    signal sitePermissionRequested(var engine, string requestId, string origin, string permission)
    signal certificateErrorRaised(var engine, string requestId, var failure)
    signal pageSiteDataCleared(string origin, var cleared, string error)
    signal pageContextRequested(var engine, var context)
    signal pageTooltipRequested(var engine, var tooltip)
    // A sideways swipe over a page committed; the window runs what Settings
    // chose for it.
    signal pageSwiped(var engine, int direction)
    signal browserPromptRequested(var engine, string requestId, var prompt)
    signal securityKeyRequested(var engine, string requestId, var step)
    signal fileSelectionRequested(var engine, string requestId, var selection)
    // A card the reader typed and submitted in a tab's page.
    signal paymentCardSubmitted(var engine, var card, string tabId)
    // A tab's engine was taken down. A Tab window drawing it builds the page
    // again, as the tab's row would.
    signal engineDiscarded(string tabId)

    function keyboardConfiguration(url) {
        const configuration = Object.assign({}, root.keyboardManager.configurationForUrl(url));
        configuration.hintTheme = root.hintTheme;
        return configuration;
    }

    // Engines belong to the host, not to the tab row that shows them.
    // Switching Space replaces the whole tab model, so a delegate-owned engine
    // would be torn down and every page reloaded on the way back. These outlive
    // their delegate and are handed back when the Space returns.
    readonly property var engines: ({})
    // The Space each engine was opened in, so deleting a Space takes its pages
    // with it.
    readonly property var engineSpaces: ({})
    // Set while a Space is being put away: a delegate disappearing then means
    // the Space changed, not that the user closed the tab.
    property bool preservingEngines: false
    // While Sync rebuilds the rows of the Space on show, the tabs whose row
    // comes back on the address it had, by id. Their delegates disappear and
    // come back, and their pages stay. Any other row going is a tab closed or
    // taken elsewhere, and its page goes as it would for the reader's own.
    property var keptThroughReplacement: ({})
    property var engineComponent: null

    // A page that opens a window completes the request against the engine of
    // the tab that window becomes. That tab starts blank and a blank tab is
    // given no engine, so it is named here: naming it builds the engine, and
    // the request then reaches that tab rather than whichever page was showing
    // when the window was asked for.
    property string adoptingTabId: ""

    // A tab with no address to load. `about:blank` is what a tab holds before
    // the reader commits a destination, what the last tab in a Space falls back
    // to, and what a page's new window starts as, so it is the one address that
    // is never worth an engine.
    function blankAddress(url) {
        const value = String(url);
        return value.length === 0 || value === "about:blank";
    }

    // An address no engine loads: a blank one, or a page the interface draws
    // itself, such as the Agent activity page.
    function pagelessAddress(url) {
        return root.blankAddress(url) || String(url) === String(
                    root.browserController.agentActivityAddress);
    }

    function adoptNewWindowRequest(tabId, request) {
        root.adoptingTabId = tabId;
        const engine = root.engines[tabId];
        if (engine) {
            root.adoptingTabId = "";
            root.takeRequestAsTab(engine, request);
            return;
        }
        Qt.callLater(function () {
            const late = root.engines[tabId];
            if (!late)
                return;
            root.adoptingTabId = "";
            root.takeRequestAsTab(late, request);
        });
    }

    // A tab's engine takes a page's request, and the page is a tab from then
    // on. A page an extension opened as a window of its own is the reader's
    // tab now, which the engine is told once the engine holds it (#694).
    function takeRequestAsTab(engine, request) {
        engine.acceptNewWindowRequest(request);
        engine.showAsTab();
    }

    // A tab of a Space that is not on show, opened for a page of that Space,
    // the way a Tab window opens one: at the end of the Space's list, holding
    // a page that has taken the request, and frozen there until the reader
    // goes to it. The window stays where it is.
    function openRequestInSpace(spaceId, request, requestedUrl) {
        const destination = String(requestedUrl).length > 0 ? String(requestedUrl) : "about:blank";
        const tabId = root.browserController.openTabInSpace(spaceId, destination);
        if (tabId.length > 0 && request && root.adoptRequestInTab(tabId, spaceId, request))
            root.setEngineVisible(tabId, false);
    }

    // Builds a page on the Space's profile for a tab just opened for a request,
    // and hands it the request. The tab has no row here to build that page,
    // and the request has to be taken now, or the page that asked is told it
    // was refused.
    function adoptRequestInTab(tabId, spaceId, request) {
        const engine = root.createDetachedEngineIn(null, "about:blank", spaceId);
        if (!engine)
            return false;
        root.adoptTabWindowEngine(tabId, engine, spaceId);
        root.takeRequestAsTab(engine, request);
        return true;
    }

    function focusPage() {
        if (activeEngine)
            activeEngine.focusPage();
    }

    function requestPageContextMenu() {
        if (activeEngine)
            activeEngine.requestPageContextMenu();
    }

    // The everyday page operations, each one addressed to the engine of the tab
    // on show. A tab with no engine has no page to navigate, find in, print or
    // hand the screen back, so nothing is asked of one. The shell has already
    // said so.
    function goBack() {
        if (root.activeEngine)
            root.activeEngine.goBack();
    }

    function goForward() {
        if (root.activeEngine)
            root.activeEngine.goForward();
    }

    function reloadPage() {
        if (root.activeEngine)
            root.activeEngine.reloadPage();
    }

    function reloadPageBypassingCache() {
        if (root.activeEngine)
            root.activeEngine.reloadPageBypassingCache();
    }

    function stopLoading() {
        if (root.activeEngine)
            root.activeEngine.stopLoading();
    }

    function findText(query, forward) {
        if (root.activeEngine)
            root.activeEngine.findText(query, forward);
    }

    function printPage(destination) {
        if (root.activeEngine)
            root.activeEngine.printPage(destination);
        else
            root.printFinished(destination, false);
    }

    // In a split the active tab is the one captured: it is the one the reader
    // is working in, and the command names no other.
    function capturePage(destination) {
        if (root.activeEngine)
            root.activeEngine.capturePage(destination);
        else
            root.pageCaptured(destination, false, "");
    }

    function capturePageFully(destination) {
        if (root.activeEngine)
            root.activeEngine.capturePageFully(destination);
        else
            root.pageCaptured(destination, false, "");
    }

    function exitSiteFullscreen() {
        if (root.fullscreenEngine)
            root.fullscreenEngine.exitSiteFullscreen();
    }

    // The core owns which tab is inspected; the engines are told about it here.
    // One inspector at a time, so every engine that is not the named one gives
    // its own up — including a tab that had the inspector before this one.
    function syncDeveloperTools() {
        const wanted = root.inspectedTabId;
        for (const tabId in root.engines) {
            const engine = root.engines[tabId];
            if (tabId !== wanted && engine.developerToolsAttached)
                engine.detachDeveloperTools();
        }
        const inspected = wanted.length > 0 ? root.engines[wanted] : null;
        if (inspected && !inspected.developerToolsAttached)
            inspected.attachDeveloperTools();
        root.developerToolsView = inspected ? inspected.developerToolsView : null;
    }

    onInspectedTabIdChanged: {
        root.syncDeveloperTools();
        // The inspector is one of the two reasons a hidden page goes on
        // running, and it moves between tabs: the tab that had it has lost its
        // exemption, and the tab that takes it gains one.
        root.applyEveryPageLifecycle();
    }

    // The tabs the core retains: a Pinned tab the reader marked Keep active, and
    // the tab an inspector is attached to. Which of the two answers depends on
    // where the tab is, because the core holds one Space's tabs at a time:
    // `retainedEngines` was told at the moment its Space was put away, and the
    // core itself answers for the Space on show.
    function retains(tabId) {
        if (retainedEngines.keeps(tabId))
            return true;
        const retained = root.browserController ? root.browserController.retainedTabIds() : [];
        return retained.indexOf(tabId) >= 0;
    }

    // A page the reader cannot see has no reason to go on running. Freezing it
    // keeps the document, the process and everything the page holds, and stops
    // the timers, animations and script behind the tab that replaced it, so
    // selecting the tab continues the page rather than loading it again.
    //
    // Four hidden pages are exceptions. One is being watched through the
    // inspector, which is the whole reason it was kept running; the engine
    // refuses to freeze it in any case. One is being heard, and a page the
    // reader is listening to is not one they have finished with. The third is a
    // Pinned tab marked Keep active, which is the reader asking in as many words
    // for a page to go on running while they are looking at something else: a
    // stopped page cannot tell them that a message arrived, and this build has
    // no push service to tell them in its place. The fourth is an Agent tab,
    // which an Agent is working in wherever its Space is (ADR 0051).
    function applyPageLifecycle(tabId) {
        const engine = root.engines[tabId];
        if (!engine)
            return;
        const runsUnwatched = tabId === root.inspectedTabId || engine.pageAudible || root.retains(
                  tabId) || root.agentAttached(tabId);
        engine.pageFrozen = !engine.visible && !runsUnwatched;
        // A stopped page answers no key. The desktop hears that it has left
        // rather than being offered controls that reach nothing.
        if (engine.pageFrozen)
            SoundingTabs.forget(tabId);
    }

    function applyEveryPageLifecycle() {
        for (const tabId in root.engines)
            root.applyPageLifecycle(tabId);
    }

    // Putting a page on screen or taking it off is the same act as deciding
    // whether it runs, so the two are written together: nothing hides an engine
    // without answering for what it goes on spending behind whatever replaced
    // it.
    //
    // An Agent tab the reader is not looking at stays visible to the engine,
    // at the page area's size and drawn at no opacity under the page on show
    // (#376). A hidden view tells Chromium it was hidden, and then it draws no
    // frames, throttles its timers and cannot be captured, which is no page
    // for an Agent to work in. Being on show is therefore the opacity as well
    // as the visibility.
    function setEngineVisible(tabId, visible) {
        const engine = root.engines[tabId];
        if (!engine)
            return;
        // A page lent to a Tab window is on show there, whatever this window
        // shows.
        if (root.lent(tabId)) {
            engine.visible = true;
            engine.opacity = 1;
            root.applyPageLifecycle(tabId);
            return;
        }
        if (visible && !root.onShow(engine))
            root.noteArrival(tabId);
        engine.visible = visible || root.agentAttached(tabId);
        engine.opacity = visible ? 1 : 0;
        // Under the item that keeps the reader's pointer off it.
        if (!visible && root.agentAttached(tabId))
            engine.z = -1;
        root.keepKeyboardOff(engine);
        root.applyPageLifecycle(tabId);
    }

    function onShow(engine) {
        return engine.visible && engine.opacity > 0;
    }

    // A page the reader cannot see never holds their keyboard. A view takes
    // focus when it is made, and an Agent tab's is made while it is not on
    // show.
    function keepKeyboardOff(engine) {
        if (engine.pageHasFocus && !root.onShow(engine) && engine.releasePageFocus)
            engine.releasePageFocus();
    }

    // Asking to inspect the page is asking for the dock as well, so the core
    // hears about the attachment first and the engine is told which node to
    // select only once the core has accepted it. A tab the core refuses — a
    // blank one, which has no page — must not be handed an inspector the core
    // does not know about and would never take away again.
    function inspectElement() {
        if (!root.activeEngine)
            return;
        root.browserController.openDeveloperTools();
        if (root.inspectedTabId !== root.browserController.activeTabId)
            return;
        root.activeEngine.inspectElement();
    }

    function checkForEditedFormState(callback) {
        if (activeEngine)
            activeEngine.checkForEditedFormState(callback);
        else
            callback(false);
    }

    // Profile-wide data removal is an engine operation, and it reaches Spaces
    // that are not on show — including ones with no profile open, which the
    // table builds on being asked.
    // Returns the categories the engine could not take, so the browser can say
    // what stayed rather than claim everything went.
    function clearBrowsingData(spaceIds, dataTypes, since) {
        const untouched = [];
        for (let index = 0; index < spaceIds.length; ++index) {
            const host = root.spaceProfiles.hostFor(spaceIds[index]);
            if (!host)
                continue;
            const stayed = host.clearBrowsingData(dataTypes, since) || [];
            for (let named = 0; named < stayed.length; ++named) {
                if (untouched.indexOf(stayed[named]) === -1)
                    untouched.push(stayed[named]);
            }
        }
        return untouched;
    }

    // An origin's decisions are the browser's to keep, so the engine's own
    // record of them is dropped when the reader takes them back.
    // The page empties its own storage, which is the only removal that is
    // about one origin rather than a whole Space.
    function clearPageSiteData() {
        if (root.activeEngine)
            root.activeEngine.clearPageSiteData();
    }

    function resetOriginPermissions(spaceId, origin) {
        const host = root.spaceProfiles.hostFor(spaceId);
        if (host)
            host.resetOriginPermissions(origin);
    }

    // Putting a Space away stops its pages rather than taking them. A page the
    // reader cannot see spends nothing once it is frozen, and coming back to a
    // Space is ordinary enough that reloading every page in it is the wrong
    // trade: what the reader left open is what they expect to find.
    //
    // What this costs is a renderer per tab the reader actually opened in that
    // Space, held until the tab or the Space is closed. Tabs of a restored
    // Space that were never selected have no engine to keep, so a Space the
    // reader has read three pages in holds three.
    //
    // The tabs the core names are still retained, which is a different
    // question: retention is what keeps a page identified, listed with its
    // cost, and started again in a Space that has never been selected.
    function suspend(spaceId, retainedTabIds) {
        preservingEngines = true;
        suspended = true;
        activeEngine = null;
        const retained = retainedTabIds || [];
        for (const tabId in root.engineSpaces) {
            if (root.engineSpaces[tabId] !== spaceId)
                continue;
            if (retained.indexOf(tabId) >= 0)
                retainedEngines.keep(tabId, spaceId);
            // Retention decided that a page is identified and answered for, not
            // what it runs at: every page of a Space that is not on show
            // freezes, and the ones being watched or heard are exempt wherever
            // they are. None of them is on show any more, so an Agent letting
            // go of one, or a Tab window giving one back, hides it (#996).
            root.shownTabIds[tabId] = false;
            root.setEngineVisible(tabId, false);
        }
    }

    function resume() {
        suspended = false;
        preservingEngines = false;
        retainedEngines.releaseVisibleSpace();
        // Retained tabs come back after the visible Space, not with it: the
        // reader is waiting for the page in front of them, and a renderer
        // started for a Space they cannot see must not be in the way of it.
        Qt.callLater(root.restoreRetainedTabs);
    }

    function restoreRetainedTabs() {
        if (root.suspended)
            return;
        retainedEngines.reconcile();
    }

    // A tab of the Space on show takes that Space's profile, which is what the
    // window handed down. A retained tab of another Space names its own: its
    // pages are that Space's browsing identity and nothing else's.
    function createEngine(tabId, tabUrl, spaceId, profilePath, sharedProfile) {
        // An Agent tab's page is made while the reader is looking at another,
        // and never takes their keyboard. Showing it gives it the keyboard.
        const unseen = root.agentAttached(tabId) && root.shownTabIds[tabId] !== true;
        const engine = root.buildEngine(root, tabUrl, spaceId, profilePath, sharedProfile, !unseen);
        if (!engine)
            return null;
        root.registerEngine(tabId, engine, spaceId);
        // A page lent to a Tab window has no tab or Space there to switch, so
        // it keeps a swipe only for Back and forward and leaves any other to
        // the page, as a pop-up window does. Back here, it takes the reader's
        // action again.
        engine.swipeAction = Qt.binding(function () {
            return root.lent(tabId) && root.pageSwipeAction !== "back-and-forward" ? "nothing" :
                                                                                     root.pageSwipeAction;
        });
        return engine;
    }

    // An engine that answers for no tab: a Glance's page, drawn where the
    // Glance puts it. It is built the way a tab's engine is, on the same
    // profile and with the same configuration, so the page it shows is a
    // page of the Space on show. Nothing here keeps it: whoever asked for it
    // destroys it, or hands it to a tab with `adoptEngine`.
    function createDetachedEngine(parent, tabUrl) {
        return root.buildEngine(parent, tabUrl, undefined, undefined, undefined);
    }

    // The same, on a named Space's profile: a Tab window's Glance is a page of
    // the Tab window's Space, which is not always the one on show.
    function createDetachedEngineIn(parent, tabUrl, spaceId) {
        const profile = root.spaceProfiles ? root.spaceProfiles.hostFor(spaceId) : null;
        if (!profile)
            return null;
        return root.buildEngine(parent, tabUrl, spaceId,
                                root.browserController.prepareProfileForSpace(spaceId),
                                profile.profile);
    }

    // An engine that answered for no tab, a Tab window's Glance or one built
    // for a page's request, becomes the page of a tab that has no row here: a
    // new popped-out tab's, or a new tab's in a Space that is away. Nothing is
    // reported now. An engine still blank while a request is handed to it
    // would read as the tab losing its address, and the tab's Tab window or
    // row reports the page once it has one.
    function adoptTabWindowEngine(tabId, engine, spaceId) {
        engine.visible = false;
        root.registerEngine(tabId, engine, spaceId);
    }

    function buildEngine(parent, tabUrl, spaceId, profilePath, sharedProfile, takesFocus) {
        if (!engineComponent)
            engineComponent = Qt.createComponent(root.engineSource);
        // The extension belongs to the profile, and the profile is there
        // first; but its packages arrive a moment after it, and a document
        // created in that moment runs none of their scripts. The rules the
        // browser started with are still compiling for a moment after the
        // window is up too, and a request made in that moment is let
        // through unchecked. So a page asked for while either is pending
        // starts blank and is pointed at its address when the wait ends.
        const engineSpaceId = spaceId !== undefined ? spaceId : root.sessionSpaceId;
        const host = root.spaceProfiles ? root.spaceProfiles.hostFor(engineSpaceId) : null;
        const held = root.pageWaits(host) && !root.pagelessAddress(tabUrl);
        // Every engine is this host's to destroy, wherever it is drawn: a
        // Glance's page kept as a tab outlives the window the Glance was in,
        // and an item's `parent` moves only where it is drawn.
        const engine = engineComponent.createObject(root, {
                                                        "profilePath": profilePath !== undefined
                                                                       ? profilePath :
                                                                         root.profilePath,
                                                        "currentUrl": held ? "" : tabUrl,
                                                        "sharedProfile": sharedProfile
                                                                         !== undefined
                                                                         ? sharedProfile :
                                                                           root.sharedProfile,
                                                        "permissionController":
                                                        root.permissionController,
                                                        "contentBlocker": root.blocker,
                                                        "engineContentBlocker": root.engineBlocker,
                                                        "engineCookiePolicy": root.cookiePolicy,
                                                        // The Space of the profile
                                                        // this view runs on, which is
                                                        // what Content blocking keys
                                                        // its Refusal tally by.
                                                        "spaceId": engineSpaceId,
                                                        // Styled from the first document.
                                                        "siteStyles": SiteStyleRule.stylesFor(
                                                                          root.siteStyles,
                                                                          root.browserController,
                                                                          engineSpaceId),
                                                        "keyboardNavigationConfiguration":
                                                        root.keyboardConfiguration(tabUrl),
                                                        "keyboardNavigationScriptSource":
                                                        root.keyboardManager.pageScript,
                                                        "pageBackgroundColor":
                                                        root.pageBackgroundColor,
                                                        "pageControlAccent": root.pageControlAccent,
                                                        "pagePalette": root.pagePalette,
                                                        "developerToolsColors":
                                                        root.developerToolsColors,
                                                        "pageTakesFocus": takesFocus !== false,
                                                        "visible": false
                                                    });
        if (engine && parent && parent !== root)
            engine.parent = parent;
        if (held)
            root.releaseWhenReady(engine, host, tabUrl);
        root.giveScrollbar(engine);
        if (engine)
            darkeningComponent.createObject(engine, {
                                                "engine": engine,
                                                "setting": root.pageDarkening,
                                                "browser": root.browserController
                                            });
        if (engine)
            siteStyleComponent.createObject(engine, {
                                                "engine": engine,
                                                "styles": root.siteStyles,
                                                "browser": root.browserController
                                            });
        if (engine)
            untiedZoomComponent.createObject(engine, {
                                                 "engine": engine
                                             });
        if (engine) {
            historyFeedbackComponent.createObject(engine, {
                                                      "engine": engine
                                                  });
            engine.swipeAction = Qt.binding(function () {
                return root.pageSwipeAction;
            });
            engine.swipeDistance = Qt.binding(function () {
                return root.swipeDistance;
            });
        }
        return engine;
    }

    Component {
        id: historyFeedbackComponent
        HistorySwipeFeedback {}
    }

    // Whether a page built now waits before it is pointed at its address.
    function pageWaits(host) {
        return Boolean(host && host.extensionLoadsPending > 0) || Boolean(root.blocker
                                                                          && root.blocker.rulesPending);
    }

    function releaseWhenReady(engine, host, tabUrl) {
        let alive = true;
        const blocker = root.blocker;
        // A profile host that hosts no extensions, as the UI lab's does, has
        // no count to wait on.
        const extensions = host && host.extensionLoadsPendingChanged ? host : null;
        const stopWaiting = function () {
            if (extensions)
                extensions.extensionLoadsPendingChanged.disconnect(release);
            if (blocker)
                blocker.rulesPendingChanged.disconnect(release);
        };
        const release = function () {
            if (root.pageWaits(host))
                return;
            stopWaiting();
            if (alive && String(engine.currentUrl).length === 0)
                engine.currentUrl = tabUrl;
        };
        engine.Component.destruction.connect(function () {
            alive = false;
            stopWaiting();
        });
        if (extensions)
            extensions.extensionLoadsPendingChanged.connect(release);
        if (blocker)
            blocker.rulesPendingChanged.connect(release);
    }

    // The bar the page scrolls in, drawn by the chrome rather than the engine.
    //
    // Parented into the engine, so it travels with the page wherever the page
    // is put — a pane of a split, a Glance over the tab it came from, a window
    // of its own — and is taken away when the engine is. That is also what
    // keeps the engine adapter free of chrome: the adapter reports where the
    // page stands and hides the engine's own bar; what is drawn for it is the
    // shell's, and is the same component the sidebar and Settings scroll in.
    Component {
        id: pageScrollbarComponent

        ChromeScrollBar {
            id: pageBar
            objectName: "pageScrollBar"

            required property var engine

            view: engine
            colors: root.colors
            // Derived here rather than asked of the adapter: the three numbers
            // it reports already say it, and a fourth property would be one
            // more thing every engine has to answer for to say nothing new.
            visible: engine.pageScrollLength > engine.pageViewportLength + 1
            size: engine.pageScrollLength > 0 ? engine.pageViewportLength / engine.pageScrollLength :
                                                1
            position: pageBar.pageRange > 0 ? engine.pageScrollOffset / pageBar.pageRange * (1
                                                                                             - pageBar.size) :
                                              0

            readonly property real pageRange: Math.max(engine.pageScrollLength
                                                       - engine.pageViewportLength, 0)

            // The page is driven only while the reader is driving the bar.
            // `position` is bound to what the page reported, and a drag writes
            // over that binding; asking the page to scroll whenever it changed
            // would send the page's own scrolling straight back to it.
            onPositionChanged: {
                if (!pageBar.pressed || pageBar.pageRange <= 0)
                    return;
                const travel = Math.max(1 - pageBar.size, 0.0001);
                engine.scrollPageTo(Math.max(0, Math.min(1, pageBar.position / travel))
                                    * pageBar.pageRange);

            }
        }
    }

    // The factor an engine is handed for a page at `zoom`: the Page scale
    // times the zoom, held within what the engine draws. A zoom the scale
    // pushes past that is drawn at the limit and stays the tab's. A binding
    // that calls this follows the Page scale.
    function drawnZoom(zoom) {
        return root.pageScale ? root.pageScale.drawnAt(root.pageScale.value, zoom) : zoom;
    }

    // An Agent tab's page in a Space that is away has no row to follow the
    // Page scale for it, and the Agent may read or shoot it before the reader
    // looks, so it is told here. A row that has the page tells it the same.
    onPageScaleValueChanged: {
        if (!root.agentControl)
            return;
        for (const tabId in root.agentTabIds) {
            const engine = root.engines[tabId];
            if (!engine)
                continue;
            const tab = root.agentControl.agentTab(tabId);
            engine.setZoomFactor(root.drawnZoom(tab.zoom !== undefined ? tab.zoom : 1.0));
        }
    }

    // A page that answers for no tab, a Glance's or an extension's popup, is
    // drawn at the Page scale and follows it. Once a tab takes the engine,
    // the tab's zoom is what it is drawn at, and whoever shows the tab says
    // so; this leaves it alone from then on.
    Component {
        id: untiedZoomComponent

        Connections {
            required property var engine

            function apply() {
                for (const tabId in root.engines)
                    if (root.engines[tabId] === engine)
                        return;
                engine.setZoomFactor(root.drawnZoom(1));
            }

            target: root
            function onPageScaleValueChanged() {
                apply();
            }
            Component.onCompleted: apply()
        }
    }

    Component {
        id: darkeningComponent

        DarkeningFollow {}
    }

    Component {
        id: siteStyleComponent

        SiteStyleFollow {}
    }

    function giveScrollbar(engine) {
        if (!engine || !root.colors)
            return;
        pageScrollbarComponent.createObject(engine, {
                                                "engine": engine
                                            });
    }

    function bindPane(tabId, engine) {
        engine.x = Qt.binding(function () {
            return root.paneX(tabId, engine);
        });
        engine.width = Qt.binding(function () {
            return root.paneWidth(tabId, engine);
        });
    }

    // Where an engine is drawn in the host: the full height, in its pane, and
    // nudged as it arrives.
    function placeEngine(tabId, engine) {
        engine.parent = root;
        engine.anchors.fill = undefined;
        engine.anchors.top = root.top;
        engine.anchors.bottom = root.bottom;
        root.bindPane(tabId, engine);
        root.dropSlides(engine);
        engine.transform = [tabSlideComponent.createObject(engine, {
                                                               "engine": engine,
                                                               "tabId": tabId
                                                           })];
    }

    // A slide is the engine's child, and taking it out of `transform` leaves
    // it there, so the one an engine has is destroyed before it goes. The
    // list is copied first, since `transform` reads live.
    function dropSlides(engine) {
        const slides = [];
        for (let index = 0; index < engine.transform.length; ++index)
            slides.push(engine.transform[index]);
        engine.transform = [];
        for (let index = 0; index < slides.length; ++index)
            slides[index].destroy();
    }

    // The engine becomes the named tab's: drawn in the host, keyed to the tab,
    // and from here on shown, hidden and taken away with it.
    function registerEngine(tabId, engine, spaceId) {
        root.placeEngine(tabId, engine);
        root.engines[tabId] = engine;
        root.engineSpaces[tabId] = spaceId !== undefined ? spaceId : root.spaceId;
        root.markAgentEngine(tabId, engine);
        engine.pageHasFocusChanged.connect(function () {
            root.keepKeyboardOff(engine);
        });
        // A page lent to a Tab window asks that window instead. A page being
        // taken down is no longer its tab's, and what it asks for in the turn
        // before it goes is dropped.
        if (engine.newTabRequested) {
            const relays = function () {
                return root.engines[tabId] === engine && !root.lent(tabId);
            };
            engine.auxiliaryWindowRequested.connect(function (request, requestedUrl) {
                if (relays())
                    root.auxiliaryWindowRequested(engine, request, requestedUrl);
            });
            engine.newTabRequested.connect(function (request, requestedUrl) {
                if (relays())
                    root.newTabRequested(engine, request, requestedUrl, root.engineSpaces[tabId]);
            });
            engine.backgroundTabRequested.connect(function (requestedUrl) {
                if (relays())
                    root.backgroundTabRequested(requestedUrl, root.engineSpaces[tabId]);
            });
        }
        // Passed on only for an Agent tab, so a reader's page costs no call
        // a line. The core checks again, since Allow agents may have gone off
        // since the page area last heard. An engine numbers its documents from
        // the start, so a tab's page built again is told apart from the one
        // before by a number for the engine too. A new document is announced
        // even when it says nothing, so the last page's lines are not read as
        // its own.
        if (engine.pageConsoleMessage) {
            const engineSerial = ++root.consoleEngineSerial;
            engine.pageConsoleMessage.connect(function (level, message, lineNumber, sourceId,
                                                        document) {
                if (root.agentControl && root.agentAttached(tabId))
                    root.agentControl.recordConsoleMessage(tabId, engineSerial + ":" + document,
                                                           level, message, sourceId, lineNumber);
            });
            engine.pageGenerationChanged.connect(function () {
                if (root.agentControl && root.agentAttached(tabId))
                    root.agentControl.startConsoleDocument(tabId, engineSerial + ":"
                                                           + engine.pageGeneration);
            });
            // A request is the page's as a console line is, and its document
            // is named the same way.
            if (engine.pageNetworkRequest) {
                engine.pageNetworkRequest.connect(function (report) {
                    if (root.agentControl && root.agentAttached(tabId))
                        root.agentControl.recordNetworkRequest(tabId, root.networkReport(report,
                                                                                         engineSerial));
                });
            }
        }
        if (engine.agentVerbAnswered) {
            engine.agentVerbAnswered.connect(function (requestId, answer) {
                delete root.pendingAgentRequests[requestId];
                root.endAgentStep(requestId);
                root.keepAgentLabels(tabId, engine);
                if (root.agentControl)
                    root.agentControl.answerPage(requestId, answer);
            });
        }
        // A tab can be named as the inspected one before it has an engine to
        // attach to — a Space coming back, or the tab being selected for the
        // first time — so the attachment is made as soon as there is one.
        if (tabId === root.inspectedTabId)
            root.syncDeveloperTools();
    }

    // A detached engine becomes a tab's, page and all: what the Glance was
    // showing, with its history, scroll and form state, rather than a fresh
    // load of the same address. The tab starts blank, so it is named for
    // adoption the way a new-window request's tab is, and finds the engine
    // already keyed to it rather than building one. The engine's page state is
    // reported once by hand: the tab reads the address off reports, and an
    // engine that is not navigating has none to make.
    function adoptEngine(tabId, engine) {
        engine.visible = false;
        root.registerEngine(tabId, engine, undefined);
        engine.showAsTab();
        root.adoptingTabId = tabId;
        root.browserController.reportTabPageState(tabId, engine.currentUrl, engine.pageTitle,
                                                  engine.pageIconUrl, engine.loading,
                                                  engine.pageAudible);
        root.adoptingTabId = "";
    }

    // The tabs whose pages are lent to a Tab window (ADR 0062). The host still
    // owns each engine, keyed to its tab, and the Tab window only draws it: so
    // the page outlives a Space switch, the window closing and a restart the
    // way any retained page does. A lent page answers to its Tab window, and
    // nothing in this window shows, hides, lays out or relays it.
    property var lentTabIds: []

    function lent(tabId) {
        return root.lentTabIds.indexOf(tabId) >= 0;
    }

    function forgetLent(tabId) {
        if (root.lent(tabId)) {
            root.lentTabIds = root.lentTabIds.filter(function (lentId) {
                return lentId !== tabId;
            });
        }
    }

    // The engine a Tab window draws for its tab: the one the tab already has,
    // which moves with its page, or one built on the tab's own Space, as a
    // retained tab's is after a restart.
    function tabWindowEngine(entry) {
        const existing = root.engines[entry.tabId];
        if (existing)
            return existing;
        if (root.pagelessAddress(entry.url))
            return null;
        const profile = root.spaceProfiles ? root.spaceProfiles.hostFor(entry.spaceId) : null;
        if (!profile)
            return null;
        const engine = root.createEngine(entry.tabId, entry.url, entry.spaceId,
                                         root.browserController.prepareProfileForSpace(
                                             entry.spaceId), profile.profile);
        if (!engine)
            return null;
        engine.audioMuted = entry.muted === true;
        engine.setZoomFactor(root.drawnZoom(entry.zoom !== undefined ? entry.zoom : 1.0));
        return engine;
    }

    // Moves the live page into the Tab window's `host`, with nothing reloaded.
    function lendEngine(entry, host) {
        const engine = root.tabWindowEngine(entry);
        if (!engine)
            return null;
        const tabId = entry.tabId;
        if (root.activeEngine === engine)
            root.activeEngine = null;
        if (root.besideEngine === engine)
            root.besideEngine = null;
        if (departure.tabId === tabId) {
            departure.stop();
            departure.tabId = "";
        }
        if (!root.lent(tabId))
            root.lentTabIds = root.lentTabIds.concat([tabId]);
        engine.anchors.top = undefined;
        engine.anchors.bottom = undefined;
        root.dropSlides(engine);
        // The pane's bindings are broken, not left to the anchors: a binding
        // still set would resize the page each time this window's width
        // changed, before the anchors put it back. `placeEngine` binds them
        // again when the page comes back.
        engine.x = 0;
        engine.width = host.width;
        engine.z = 0;
        engine.parent = host;
        engine.anchors.fill = host;
        root.setEngineVisible(tabId, true);
        return engine;
    }

    // The page comes back to this window, live, and is shown here again when
    // its row is: a Space not on show keeps it frozen, as any page of its own.
    function reclaimEngine(tabId) {
        if (!root.lent(tabId))
            return;
        root.forgetLent(tabId);
        const engine = root.engines[tabId];
        if (!engine)
            return;
        // A page put back in a Space that is away waits there with that
        // Space's other pages rather than being retained.
        retainedEngines.forget(tabId);
        root.placeEngine(tabId, engine);
        root.setEngineVisible(tabId, root.shownTabIds[tabId] === true);
    }

    // The desktop's media key, for the tab the core says it is for. A window
    // that does not hold that tab leaves it to the one that does.
    function invokeMediaAction(tabId, command) {
        const engine = root.engines[tabId];
        if (engine)
            engine.invokeMediaAction(command);
    }

    function discardEngine(tabId) {
        const engine = root.engines[tabId];
        if (!engine)
            return;
        // The page is going. Nothing left to play, and nothing left for a
        // media key to reach.
        SoundingTabs.forget(tabId);
        // The inspector is the engine's to destroy, and nothing else holds it:
        // the dock only borrowed it.
        if (engine.developerToolsAttached) {
            engine.detachDeveloperTools();
            if (tabId === root.inspectedTabId)
                root.developerToolsView = null;
        }
        if (root.activeEngine === engine)
            root.activeEngine = null;
        if (root.besideEngine === engine)
            root.besideEngine = null;
        if (departure.tabId === tabId) {
            departure.stop();
            departure.tabId = "";
        }
        root.forgetLent(tabId);
        root.keepAgentLabels(tabId, engine);
        delete root.engines[tabId];
        delete root.engineSpaces[tabId];
        delete root.shownTabIds[tabId];
        engine.destroy();
        root.abandonAgentRequests(tabId);
        root.engineDiscarded(tabId);
        // An Agent tab whose page was taken, because its address changed in a
        // Space not on show, is built again on the address it has now.
        if (root.agentAttached(tabId))
            Qt.callLater(root.ensureAgentEngine, tabId);
    }

    // The tab keeps its row and loses its page, which loads again the next time
    // the tab comes on show, as a restored tab's does. A hidden page is frozen
    // already, so it is only by dropping the engine that anything is freed.
    function releasePage(tabId) {
        for (let index = 0; index < tabSlots.count; ++index) {
            const slot = tabSlots.itemAt(index);
            if (slot && slot.tabId === tabId) {
                slot.everActive = false;
                slot.engine = null;
            }
        }
        root.discardEngine(tabId);
    }

    function discardEnginesForSpace(spaceId) {
        for (const tabId in root.engineSpaces) {
            if (root.engineSpaces[tabId] !== spaceId)
                continue;
            retainedEngines.forget(tabId);
            discardEngine(tabId);
        }
    }

    // A retained tab keeps its engine when its delegate goes away with the
    // Space, and takes it away for good when the tab itself is closed or the
    // core stops retaining it.
    function keepsEngineFor(tabId) {
        return retainedEngines.keeps(tabId);
    }

    // Which pages outlive their Space is a policy of its own, kept beside the
    // engines rather than inside them: this host builds and destroys engines,
    // and that decides which ones ought to exist.
    property RetainedEngines retainedEngines: RetainedEngines {
        host: root
        browser: root.browserController
        spaceProfiles: root.spaceProfiles
        visibleSpaceId: root.spaceId
    }

    function retainedTabReport() {
        return retainedEngines.report();
    }

    Connections {
        target: root.browserController

        function onRetainedTabsChanged() {
            if (!root.suspended)
                Qt.callLater(root.restoreRetainedTabs);
        }

        function onTabPagesReleased(tabIds) {
            for (const tabId of tabIds)
                root.releasePage(tabId);
        }

        function onTabsReplacing(keptTabIds) {
            const kept = {};
            for (const tabId of keptTabIds)
                kept[tabId] = true;
            root.keptThroughReplacement = kept;
        }

        function onTabsReplaced() {
            root.keptThroughReplacement = {};
            // Rows built again while the pages are put away show nothing, so
            // no page answers for the window until they come back, as after
            // a suspension's own rows are taken.
            if (root.suspended) {
                root.activeEngine = null;
                root.besideEngine = null;
            }
        }
    }

    // The Agent tabs, by id, as the core last named them.
    property var agentTabIds: ({})
    // Numbers every engine the page area builds, for telling a tab's documents
    // apart across a page built again.
    property int consoleEngineSerial: 0
    property int agentTabCount: 0
    // The page verbs asked of an engine and not yet answered, by request, so
    // a page that goes away answers for them rather than leaving the Agent to
    // wait out the core's deadline.
    readonly property var pendingAgentRequests: ({})
    // The next label each tab has not given out, kept beside the engines so a
    // new view of the same tab, built when its address changed in a Space not
    // on show, never gives a label an Agent still holds to another element.
    readonly property var agentLabels: ({})

    function keepAgentLabels(tabId, engine) {
        if (engine.agentNextLabel !== undefined)
            root.agentLabels[tabId] = Math.max(root.agentLabels[tabId] || 1, engine.agentNextLabel);
    }

    // A tab the page area builds and answers for but does not show, whose
    // engine reports to the sidebar through its row.
    signal agentEngineWanted(string tabId)

    function agentAttached(tabId) {
        return root.agentTabIds[tabId] === true;
    }

    // The `do` requests running now, by request, and the tab each acts in. A
    // step types with real keys, which the page hears as the reader's own, so
    // the shell rather than the page knows a step is running.
    property var agentStepRequests: ({})

    // A step that has ended is still held for a moment: a submit it made is
    // heard after its answer, once the page has been asked for the card. Its
    // page forgets what it typed.
    property var endedAgentSteps: []

    function endAgentStep(requestId) {
        const tabId = root.agentStepRequests[requestId];
        if (tabId === undefined)
            return;
        if (root.engines[tabId] && root.engines[tabId].forgetTypedInput)
            root.engines[tabId].forgetTypedInput();
        root.endedAgentSteps = root.endedAgentSteps.concat([requestId]);
        agentStepGrace.restart();
    }

    Timer {
        id: agentStepGrace
        interval: 1000
        onTriggered: {
            const running = Object.assign({}, root.agentStepRequests);
            for (const requestId of root.endedAgentSteps) {
                if (root.engines[running[requestId]]
                        && root.engines[running[requestId]].forgetTypedInput)
                    root.engines[running[requestId]].forgetTypedInput();
                delete running[requestId];
            }
            root.endedAgentSteps = [];
            root.agentStepRequests = running;
        }
    }

    // Whether what the tab's page reports typed may be an Agent's: the tab is
    // an Agent's, or an Agent's step is running in it. Nothing of it is kept
    // or offered as the reader's: no form history, no address or card list,
    // no offer to save a card.
    function agentTyping(tabId) {
        if (root.agentAttached(tabId))
            return true;
        for (const requestId in root.agentStepRequests) {
            if (root.agentStepRequests[requestId] === tabId)
                return true;
        }
        return false;
    }

    function agentTypingIn(engine) {
        if (!engine)
            return false;
        for (const tabId in root.engines) {
            if (root.engines[tabId] === engine)
                return root.agentTyping(tabId);
        }
        return false;
    }

    // The tab an engine is the page of, when an Agent holds it, or nothing.
    function agentTabIdOf(engine) {
        for (const tabId in root.engines) {
            if (root.engines[tabId] === engine)
                return root.agentAttached(tabId) ? tabId : "";
        }
        return "";
    }

    // Whose the page's dialogs, file choosers and downloads are: the Agent's
    // while it holds the tab, and the reader's again once it does not.
    function markAgentEngine(tabId, engine) {
        if (engine.agentOwned === undefined)
            return;
        const attached = root.agentAttached(tabId) && root.agentControl !== null;
        engine.agentOwned = attached;
        engine.agentDownloadDirectory = attached ? String(root.agentControl.agentTab(
                                                              tabId).downloadDirectory || "") : "";
    }

    // A request's report with its document named by the engine as well.
    function networkReport(report, engineSerial) {
        const named = Object.assign({}, report);
        named.document = engineSerial + ":" + report.document;
        return named;
    }

    function syncAgentTabs() {
        const named = root.agentControl ? root.agentControl.agentTabIds : [];
        const previous = root.agentTabIds;
        const next = ({});
        for (let index = 0; index < named.length; ++index)
            next[named[index]] = true;
        root.agentTabIds = next;
        root.agentTabCount = named.length;
        for (const tabId in next) {
            if (previous[tabId] !== true)
                root.ensureAgentEngine(tabId);
            else if (root.engines[tabId])
                root.markAgentEngine(tabId, root.engines[tabId]);
        }
        // A tab that stopped being an Agent's goes back to what any page the
        // reader cannot see is: hidden and frozen. The Agent lets go first:
        // Chromium decides whether a hidden page may stop as it is hidden, and
        // the Agent's session still open then would keep it running (#996).
        for (const tabId in previous) {
            if (next[tabId] !== true && root.engines[tabId]) {
                root.markAgentEngine(tabId, root.engines[tabId]);
                root.setEngineVisible(tabId, root.shownTabIds[tabId] === true);
            }
        }
    }

    // The Agent tab's engine, built if it has none: through its row in the
    // Space on show, and as a retained tab's is in a Space that is away.
    function ensureAgentEngine(tabId) {
        if (!root.agentAttached(tabId) || !root.agentControl)
            return null;
        if (root.engines[tabId]) {
            root.setEngineVisible(tabId, root.shownTabIds[tabId] === true);
            root.markAgentEngine(tabId, root.engines[tabId]);
            return root.engines[tabId];
        }
        const tab = root.agentControl.agentTab(tabId);
        if (!tab.tabId || root.pagelessAddress(tab.url))
            return null;
        if (!root.suspended && tab.spaceId === root.spaceId) {
            root.agentEngineWanted(tabId);
            return root.engines[tabId] || null;
        }
        const profile = root.spaceProfiles ? root.spaceProfiles.hostFor(tab.spaceId) : null;
        if (!profile)
            return null;
        const engine = root.createEngine(tabId, tab.url, tab.spaceId, root.browserController.prepareProfileForSpace(
                                             tab.spaceId), profile.profile);
        if (!engine)
            return null;
        engine.audioMuted = tab.muted === true;
        engine.setZoomFactor(root.drawnZoom(tab.zoom !== undefined ? tab.zoom : 1.0));
        root.setEngineVisible(tabId, false);
        return engine;
    }

    function answerAgentRequest(requestId, request) {
        // An Auxiliary window answers for itself.
        if (request.window === true)
            return;
        const engine = root.ensureAgentEngine(request.tabId);
        if (!engine) {
            root.agentControl.answerPage(requestId, {
                                             "ok": false,
                                             "code": "no-page",
                                             "error": "The tab has no page. Open an address in it first."
                                         });
            return;
        }
        root.pendingAgentRequests[requestId] = request.tabId;
        if (request.verb === "do") {
            const running = Object.assign({}, root.agentStepRequests);
            running[requestId] = request.tabId;
            root.agentStepRequests = running;
        }
        engine.agentNextLabel = Math.max(engine.agentNextLabel, root.agentLabels[request.tabId]
                                         || 1);


        // The connection asking now is the one its downloads go to.
        if (engine.agentDownloadDirectory !== undefined)
            engine.agentDownloadDirectory = String(request.downloadDirectory || "");
        engine.answerAgentVerb(requestId, request.verb, request.arguments);
    }

    function abandonAgentRequests(tabId) {
        for (const requestId in root.pendingAgentRequests) {
            if (root.pendingAgentRequests[requestId] !== tabId)
                continue;
            delete root.pendingAgentRequests[requestId];
            root.endAgentStep(requestId);
            if (root.agentControl) {
                root.agentControl.answerPage(Number(requestId), {
                                                 "ok": false,
                                                 "code": "gone",
                                                 "error": "The tab's page went away before it answered."
                                             });
            }
        }
    }

    Connections {
        target: root.agentControl

        function onAgentTabsChanged() {
            root.syncAgentTabs();
        }

        function onPageRequested(requestId, request) {
            root.answerAgentRequest(requestId, request);
        }

        // The core has refused them already, so the pages only stop.
        function onPageRequestsCancelled() {
            for (const requestId in root.pendingAgentRequests)
                delete root.pendingAgentRequests[requestId];
            root.agentStepRequests = {};
            for (const tabId in root.engines) {
                if (root.engines[tabId].cancelAgentVerbs)
                    root.engines[tabId].cancelAgentVerbs();
            }
        }

        // The same, for the pages of a Space whose grant was revoked.
        function onPageRequestsCancelledIn(targetIds) {
            for (let index = 0; index < targetIds.length; ++index) {
                const tabId = targetIds[index];
                for (const requestId in root.pendingAgentRequests) {
                    if (root.pendingAgentRequests[requestId] === tabId) {
                        delete root.pendingAgentRequests[requestId];
                        root.endAgentStep(requestId);
                    }
                }
                if (root.engines[tabId] && root.engines[tabId].cancelAgentVerbs)
                    root.engines[tabId].cancelAgentVerbs();
            }
        }
    }

    onAgentControlChanged: root.syncAgentTabs()

    // An Agent tab nobody is looking at is drawn at no opacity under the page
    // on show, and where no page covers it the reader's pointer would reach it.
    // This takes the pointer first. It is under every page on show, so it is
    // in the way of nothing the reader can see.
    MouseArea {
        objectName: "agentTabShield"
        anchors.fill: parent
        z: -0.5
        visible: root.agentTabCount > 0
        acceptedButtons: Qt.AllButtons
        hoverEnabled: true
        onWheel: function (wheel) {
            wheel.accepted = true;
        }
    }

    Repeater {
        id: tabSlots
        model: root.browserController ? root.browserController.tabs : null

        Item {
            id: tabSlot

            required property string tabId
            required property url tabUrl
            required property bool active
            // On show beside the active tab. The page is drawn and runs, and
            // nothing else here is asked of it: the active tab answers for
            // the window.
            required property bool tabBeside
            required property string splitPartnerId
            // The partner this tab last had, since a separation clears the
            // pairing in the same announcement that hides the pane.
            property string lastPartnerId: ""
            onSplitPartnerIdChanged: if (splitPartnerId.length > 0)
                                         lastPartnerId = splitPartnerId
            readonly property bool shown: active || tabBeside
            // The reader's standing decision about this tab's sound. The
            // engine holds it while the tab has one, and is told again
            // whenever it changes or a new engine takes the tab over.
            required property bool tabMuted
            // Whether this tab's sound is being held back until the reader has
            // dealt with its origin. The core owns it and says so for every tab
            // on that origin at once, so a gesture in one page answers for the
            // next tab showing the same site.
            required property bool tabSoundSuppressed
            // How large this tab's page is drawn over the Page scale. The core
            // owns it and keeps it in the session; the engine is told the
            // size the two come to whenever either changes and whenever a new
            // engine takes the tab over.
            required property real tabZoom
            readonly property real drawnZoom: root.drawnZoom(tabSlot.tabZoom)
            // Whether the reader marked this Pinned tab Keep active. The
            // freezing rule reads the core rather than this, but the setting
            // has to be watched from here: taking it away is the moment a tab
            // becomes an ordinary background page and stops.
            required property bool tabKeepActive

            // A restored Space can hold many tabs, and each engine costs a
            // renderer process and a page load. Only a tab the user has
            // actually looked at gets one; the rest keep their saved title and
            // address until they are first selected, or first shown beside.
            property bool everActive: shown
            property var engine: null

            // A blank tab has no page, and the Start page stands in for it.
            // An engine here would spend a renderer process on an empty
            // document nobody can see, so a tab gets one once it has an address
            // to load — or once it is the tab a page's new-window request has to
            // be handed to.
            //
            // Asked as a function as well as a binding, because a change
            // handler for `tabUrl` cannot trust a binding that depends on
            // `tabUrl` to have been re-evaluated yet: QML does not order a
            // property's change handlers against the bindings that read it.
            //
            // A delegate is built before it is told which tab it stands for,
            // and an unnamed one stands for none: with no tab named for
            // adoption either, it would match the tab being adopted and be
            // given an engine of its own — one keyed to no tab, so no tab ever
            // shows it, hides it or takes it away, left on top of the page the
            // reader came back to.
            //
            // A page opened for a request while its Space was away is keyed to
            // its tab before the tab has a row, and may still be blank. The
            // row takes it as it is.
            function needsEngine() {
                if (tabSlot.tabId.length === 0)
                    return false;
                return !root.pagelessAddress(tabSlot.tabUrl) || root.adoptingTabId
                        === tabSlot.tabId || (!tabSlot.engine && root.engines[tabSlot.tabId]
                                              !== undefined);
            }

            readonly property bool wantsEngine: tabId.length > 0 && (!root.pagelessAddress(tabUrl)
                                                                     || root.adoptingTabId
                                                                     === tabId)

            // Whether this engine is on show as the tab beside, as of the last
            // time it was shown or hidden.
            property bool besideSeen: false

            function showEngine() {
                if (!engine)
                    return;
                // Read rather than taken from `shown`, which a handler for
                // `active` can run ahead of: a row built again for a page on
                // show would hide that page, and stop it, for a moment.
                const onShow = tabSlot.active || tabSlot.tabBeside;
                root.shownTabIds[tabSlot.tabId] = onShow;
                root.setEngineVisible(tabSlot.tabId, onShow);
                engine.z = tabSlot.active ? 1 : (onShow || !root.agentAttached(tabSlot.tabId) ? 0 :
                                                                                                -1);
                if (tabSlot.active) {
                    root.activeEngine = engine;
                    Qt.callLater(function () {
                        if (root.pageFocusAllowed)
                            root.focusPage();
                    });
                }
                besideSeen = tabSlot.tabBeside;
                if (tabSlot.tabBeside)
                    root.besideEngine = engine;
                else if (root.besideEngine === engine)
                    root.besideEngine = null;
            }

            // The pane goes off screen. A tab beside that has been separated
            // leaves towards its row, over the page that stays; anything else
            // is hidden where it stands. Which of the two it is can only be
            // read once the core has finished announcing the change, so the
            // pane's place is noted now and the decision waits a turn.
            function hideEngine() {
                root.shownTabIds[tabSlot.tabId] = false;
                if (root.besideEngine === engine)
                    root.besideEngine = null;
                const wasBeside = besideSeen;
                besideSeen = false;
                if (!engine)
                    return;
                if (!wasBeside || !root.ease || !root.onShow(engine)) {
                    root.setEngineVisible(tabSlot.tabId, false);
                    return;
                }
                const leaving = tabSlot.tabId;
                const partnerId = tabSlot.lastPartnerId;
                const pane = Qt.rect(engine.x, 0, engine.width, engine.height);
                const direction = pane.x > 0 ? 1 : -1;
                Qt.callLater(function () {
                    if (root.shownTabIds[leaving])
                        return;
                    const separated = !root.splitOnShow && root.activeEngine && root.onShow(
                              root.activeEngine) && root.browserController
                          && root.browserController.activeTabId === partnerId;
                    if (separated)
                        root.departEngine(leaving, pane, direction);
                    else
                        root.setEngineVisible(leaving, false);
                });
            }

            function loadEngine() {
                if (root.suspended || !everActive || !needsEngine())
                    return;
                const kept = root.engines[tabId];
                engine = kept || root.createEngine(tabId, tabSlot.tabUrl);
                if (engine) {
                    engine.setZoomFactor(tabSlot.drawnZoom);
                    tabSlot.applySoundPolicy();
                }
                // A page that went on while no row answered for it says where
                // it is now.
                if (kept && !root.blankAddress(kept.currentUrl) && String(kept.currentUrl)
                        !== String(tabSlot.tabUrl))
                    root.browserController.reportTabPageState(tabId, kept.currentUrl, kept.pageTitle,
                                                              kept.pageIconUrl, kept.loading,
                                                              kept.pageAudible);
                showEngine();
            }

            // A page may start playing on its own: a silent video interrupts
            // nobody, and refusing playback outright costs the reader pages
            // that work in every other browser. What waits is the sound — the
            // reader's own muting, and the origin they have not dealt with yet.
            function applySoundPolicy() {
                if (!tabSlot.engine)
                    return;
                tabSlot.engine.autoplayAllowed = true;
                tabSlot.engine.audioMuted = tabSlot.tabMuted || tabSlot.tabSoundSuppressed;
            }

            // What the desktop is told about this tab: whether it is making
            // sound, the title to fall back on when the page declares none,
            // and whatever the page does declare. A Private window sends the
            // sound and nothing that says what it is (ADR 0012).
            function reportSound() {
                if (!tabSlot.engine || tabSlot.engine.pageFrozen)
                    return;
                SoundingTabs.reportSound(tabSlot.tabId, tabSlot.engine.pageAudible,
                                         tabSlot.engine.pageTitle,
                                         root.browserController.privateBrowsing,
                                         tabSlot.engine.pageMediaSession);
            }

            onTabKeepActiveChanged: root.applyPageLifecycle(tabId)
            onTabMutedChanged: tabSlot.applySoundPolicy()
            onTabSoundSuppressedChanged: tabSlot.applySoundPolicy()
            onDrawnZoomChanged: if (engine)
                                    engine.setZoomFactor(tabSlot.drawnZoom)

            onTabUrlChanged: {
                // A tab that has lost its address has lost its page, and the
                // renderer that drew it goes too rather than idling behind the
                // sheet that stands in for it.
                if (!needsEngine()) {
                    if (engine) {
                        root.discardEngine(tabId);
                        engine = null;
                    }
                    return;
                }
                if (!engine)
                    loadEngine();
                else if (engine.currentUrl !== tabUrl)
                    engine.currentUrl = tabUrl;
            }

            onWantsEngineChanged: if (wantsEngine)
                                      loadEngine()

            onShownChanged: {
                if (shown) {
                    everActive = true;
                    loadEngine();
                } else {
                    hideEngine();
                }
            }

            onActiveChanged: {
                if (active) {
                    everActive = true;
                    loadEngine();
                    // A tab with no engine is showing nothing, and the host has
                    // to say so. Leaving the last tab's engine as the active one
                    // would have the window believe a page is up: the sheet that
                    // stands in for a blank tab would stay away, and back and
                    // forward would answer for another tab's history.
                    if (!engine)
                        root.activeEngine = null;
                } else if (engine && shown) {
                    // Focus left for the other half: this page stays on show
                    // and stops answering.
                    if (root.activeEngine === engine)
                        root.activeEngine = null;
                    showEngine();
                }
            }

            // Becoming the tab beside, with an engine already: shown as such.
            // Ceasing to be it is heard through `shown` or `active`, and read
            // there rather than here, since `shown` may not have followed
            // this change yet when this handler runs.
            onTabBesideChanged: if (engine && tabBeside)
                                    showEngine()

            Component.onCompleted: {
                lastPartnerId = splitPartnerId;
                // A row Sync built again takes the page its tab kept, shown or
                // not, so that page still has a row to tell where it goes.
                if (root.keptThroughReplacement[tabId] && root.engines[tabId])
                    everActive = true;
                loadEngine();
            }

            // A retained tab's engine survives the Space switch that takes its
            // delegate; every other engine of that Space has already been
            // discarded by the suspension, so there is nothing here to hide.
            // Outside a suspension a disappearing delegate means the tab was
            // closed, and the page goes with it. A row Sync is building again
            // keeps its page on show for the row built in its place.
            Component.onDestruction: {
                if (root.keptThroughReplacement[tabId])
                    return;
                if (root.preservingEngines) {
                    root.setEngineVisible(tabId, false);
                    if (root.activeEngine === engine)
                        root.activeEngine = null;
                    if (root.besideEngine === engine)
                        root.besideEngine = null;
                } else {
                    root.discardEngine(tabId);
                }
            }

            Connections {
                target: root

                function onAgentEngineWanted(tabId) {
                    if (tabId !== tabSlot.tabId)
                        return;
                    tabSlot.everActive = true;
                    tabSlot.loadEngine();
                }

                function onSuspendedChanged() {
                    if (root.suspended) {
                        root.setEngineVisible(tabSlot.tabId, false);
                    } else {
                        tabSlot.loadEngine();
                    }
                }
            }

            // A page lent to a Tab window reports to that window, which
            // answers for it.
            Connections {
                target: root.lent(tabSlot.tabId) ? null : tabSlot.engine
                ignoreUnknownSignals: true

                function onCurrentUrlChanged() {
                    root.browserController.reportTabPageState(tabSlot.tabId,
                                                              tabSlot.engine.currentUrl,
                                                              tabSlot.engine.pageTitle,
                                                              tabSlot.engine.pageIconUrl,
                                                              tabSlot.engine.loading,
                                                              tabSlot.engine.pageAudible);
                    tabSlot.applySoundPolicy();
                    tabSlot.engine.configureKeyboardNavigation(root.keyboardConfiguration(
                                                                   tabSlot.engine.currentUrl));
                }

                // The reader dealt with the page themselves, which is what the
                // sound was waiting for. The core answers for every tab on that
                // origin, so the next tab showing the same site hears it too
                // without being touched.
                function onUserActivated() {
                    root.browserController.recordOriginInteraction(tabSlot.engine.currentUrl);
                }

                function onPageIconUrlChanged() {
                    root.browserController.reportTabPageState(tabSlot.tabId,
                                                              tabSlot.engine.currentUrl,
                                                              tabSlot.engine.pageTitle,
                                                              tabSlot.engine.pageIconUrl,
                                                              tabSlot.engine.loading,
                                                              tabSlot.engine.pageAudible);
                }

                function onPageTitleChanged() {
                    root.browserController.reportTabPageState(tabSlot.tabId,
                                                              tabSlot.engine.currentUrl,
                                                              tabSlot.engine.pageTitle,
                                                              tabSlot.engine.pageIconUrl,
                                                              tabSlot.engine.loading,
                                                              tabSlot.engine.pageAudible);
                    tabSlot.reportSound();
                }

                function onPageAudibleChanged() {
                    root.browserController.reportTabPageState(tabSlot.tabId,
                                                              tabSlot.engine.currentUrl,
                                                              tabSlot.engine.pageTitle,
                                                              tabSlot.engine.pageIconUrl,
                                                              tabSlot.engine.loading,
                                                              tabSlot.engine.pageAudible);
                    // Sound is the other reason a hidden page runs, and it
                    // starts and stops on the page's own account.
                    root.applyPageLifecycle(tabSlot.tabId);
                    tabSlot.reportSound();
                }

                function onPageMediaSessionChanged() {
                    tabSlot.reportSound();
                }

                // A page that stopped running was dropped from what the desktop
                // is told. Continuing it says so again: the page declares
                // nothing new on its own, because nothing about it changed
                // while it was stopped.
                function onPageFrozenChanged() {
                    tabSlot.reportSound();
                }

                function onLoadingChanged() {
                    root.browserController.reportTabPageState(tabSlot.tabId,
                                                              tabSlot.engine.currentUrl,
                                                              tabSlot.engine.pageTitle,
                                                              tabSlot.engine.pageIconUrl,
                                                              tabSlot.engine.loading,
                                                              tabSlot.engine.pageAudible);
                }

                function onRendererFailed(reason) {
                    root.browserController.reportTabRendererFailure(tabSlot.tabId, reason);
                }

                function onPageContextRequested(context) {
                    root.pageContextRequested(tabSlot.engine, context);
                }

                function onPageTooltipRequested(tooltip) {
                    root.pageTooltipRequested(tabSlot.engine, tooltip);
                }

                function onPageSwiped(direction) {
                    root.pageSwiped(tabSlot.engine, direction);
                }

                // Kept in the Space of the tab the form was in, which is not
                // always the Space on show. What an Agent typed is not the
                // reader's, so an Agent tab's forms are not kept at all.
                function onFormSubmitted(fields) {
                    if (!root.agentTyping(tabSlot.tabId))
                        root.browserController.rememberFormFields(tabSlot.engine.spaceId, fields);
                }

                // What an Agent typed is not the reader's card to save.
                function onPaymentCardSubmitted(card) {
                    if (!root.agentTyping(tabSlot.tabId))
                        root.paymentCardSubmitted(tabSlot.engine, card, tabSlot.tabId);
                }

                function onPrintFinished(destination, succeeded) {
                    root.printFinished(destination, succeeded);
                }

                function onPageCaptured(destination, succeeded, reason) {
                    root.pageCaptured(destination, succeeded, reason);
                }

                // The frontend's own close button, which is the reader saying
                // they are finished with it rather than the tab going away.
                function onDeveloperToolsClosed() {
                    root.browserController.closeDeveloperTools();
                }

                function onSitePermissionRequested(requestId, origin, permission) {
                    root.sitePermissionRequested(tabSlot.engine, requestId, origin, permission);
                }

                // While a Problem recording runs, what happens in each tab.
                function onProblemEvent(kind, address, detail) {
                    if (root.problemRecording)
                        root.problemRecording.record(kind, tabSlot.tabId, address, detail);
                }

                function onPageConsoleMessage(level, message, lineNumber, sourceId, document) {
                    if (root.problemRecording && level === 2)
                        root.problemRecording.record("console error", tabSlot.tabId, sourceId,
                                                     message);
                }

                function onCertificateErrorRaised(requestId, failure) {
                    root.certificateErrorRaised(tabSlot.engine, requestId, failure);
                }

                function onPageSiteDataCleared(origin, cleared, error) {
                    // Only the page the reader asked about answers to them.
                    if (tabSlot.engine !== root.activeEngine)
                        return;
                    root.pageSiteDataCleared(origin, cleared, error);
                }

                function onBrowserPromptRequested(requestId, prompt) {
                    root.browserPromptRequested(tabSlot.engine, requestId, prompt);
                }

                function onSecurityKeyRequested(requestId, step) {
                    root.securityKeyRequested(tabSlot.engine, requestId, step);
                }

                function onFileSelectionRequested(requestId, selection) {
                    root.fileSelectionRequested(tabSlot.engine, requestId, selection);
                }
            }
        }
    }

    // A press in the tab beside makes it the active tab. The handler is a
    // passive one, so the press reaches the page as well: focusing a pane is
    // not a click the page loses.
    Item {
        objectName: "tabBesidePane"
        visible: root.splitOnShow && root.besideEngine !== null
        x: root.besideEngine ? root.besideEngine.x : 0
        width: root.besideEngine ? root.besideEngine.width : 0
        height: root.height
        z: 5

        PointHandler {
            acceptedButtons: Qt.AllButtons
            onActiveChanged: {
                if (active && root.browserController)
                    root.browserController.activateTab(root.tabBesideId);
            }
        }
    }

    // The seam between the panes, drawn as the sidebar draws its own, and the
    // handle over it that moves it.
    Rectangle {
        objectName: "splitDivider"
        visible: root.splitOnShow && !root.siteFullscreenActive
        x: root.leftPaneDrawnWidth
        width: root.dividerWidth
        height: root.height
        z: 5
        color: root.colors && root.colors.separator !== undefined ? root.colors.separator :
                                                                    "transparent"

    }

    PanelResizer {
        id: splitResizer
        objectName: "splitResizer"
        visible: root.splitOnShow && !root.siteFullscreenActive
        enabled: visible
        height: parent.height
        x: DevicePixels.snap(root.leftPaneDrawnWidth + root.dividerWidth / 2 - width / 2,
                             root.pixelRatio)
        z: 6
        colors: root.colors
        panelName: qsTr("Left pane")
        currentWidth: root.leftPaneWidth
        minimumWidth: root.paneMinimumWidth
        maximumWidth: Math.max(root.paneMinimumWidth, root.width - root.paneMinimumWidth)
        defaultWidth: Math.round(root.width / 2)

        onWidthRequested: function (width) {
            root.setLeftPaneWidth(width);
        }
        onPageFocusRequested: root.focusPage()
    }

    Connections {
        target: root.browserController

        function onRendererRecoveryReloadRequested() {
            root.reloadPage();
        }
    }

    Connections {
        target: root.keyboardManager

        function onConfigurationChanged() {
            if (root.activeEngine) {
                root.activeEngine.configureKeyboardNavigation(root.keyboardConfiguration(
                                                                  root.activeEngine.currentUrl));
            }
        }
    }

    onPageControlAccentChanged: {
        for (const tabId in root.engines)
            root.engines[tabId].pageControlAccent = root.pageControlAccent;
    }

    onPagePaletteChanged: {
        for (const tabId in root.engines)
            root.engines[tabId].pagePalette = root.pagePalette;
    }

    // A theme the reader changes has to reach the pages already open, not only
    // the next one to load.
    onDeveloperToolsColorsChanged: {
        for (const tabId in root.engines)
            root.engines[tabId].developerToolsColors = root.developerToolsColors;
    }

    onHintThemeChanged: {
        for (const tabId in root.engines) {
            const engine = root.engines[tabId];
            engine.configureKeyboardNavigation(root.keyboardConfiguration(engine.currentUrl));
        }
    }
}
