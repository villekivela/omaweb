import QtQuick
import QtWebEngine
import Omaweb
import Omaweb.Engine

Item {
    id: root

    property alias currentUrl: webView.url
    property alias pageTitle: webView.title
    property alias pageIconUrl: webView.icon
    property alias loading: webView.loading
    // Whether the page is making sound. Chromium calls a page audible for only
    // a moment after its last sound, about a quarter of a second, so a video
    // in a quiet scene would read as stopped, and the shell would take the
    // tab's speaker away, freeze the page if it is hidden and put the tab away.
    // So a page that has been heard stays audible while any of its frames
    // still has media playing that can be heard, and stops when the playing
    // does. Muted media, such as a video playing on its own, never counts,
    // even beside a sound the page made some other way.
    readonly property bool pageAudible: webView.recentlyAudible || (root.mediaHeard
                                                                    && root.mediaPlaying)
    // The frames with media playing that can be heard, by the identity each
    // reported, and whether the page has made a sound since that media last
    // stopped.
    property var playingMediaFrames: ({})
    readonly property bool mediaPlaying: Object.keys(root.playingMediaFrames).length > 0
    property bool mediaHeard: false
    function recordMediaPlaying(report) {
        const frames = Object.assign({}, root.playingMediaFrames);
        if (report.playing === true)
            frames[String(report.frame)] = true;
        else
            delete frames[String(report.frame)];
        root.playingMediaFrames = frames;
        root.refreshMediaHeard();
    }
    function refreshMediaHeard() {
        if (webView.recentlyAudible)
            root.mediaHeard = true;
        else if (!root.mediaPlaying)
            root.mediaHeard = false;
    }
    function forgetMediaFrames() {
        root.playingMediaFrames = {};
        root.mediaHeard = false;
    }
    // What the page declares about what it is playing, in the shape the shell
    // hands the desktop: "state" as one of "none", "playing" or "paused", and
    // the "title", "artist", "album", "artwork", "canGoNext" and
    // "canGoPrevious" the page named. Empty for a page that has declared
    // nothing yet, which a new document is until its script has run.
    property var pageMediaSession: ({})
    // Muting is the embedder's to set and survives navigation within the view,
    // so the tab keeps its decision across pages.
    property alias audioMuted: webView.audioMuted
    // Whether this page may start playing without a gesture of its own. It is
    // the shell's decision rather than the engine's default, and the shell
    // allows it: a silent video interrupts nobody. Whether it is heard is a
    // separate answer, given through the muting above, because the engine's own
    // gesture requirement cannot tell the two apart.
    property bool autoplayAllowed: false
    // The process drawing this page, so the shell can say what a retained tab
    // actually costs rather than only that it is running. Zero while the view
    // has no renderer, which is the honest answer for a page that is not up.
    //
    // Chromium announces the process when the page's frame host changes, which
    // for a page opening in a process of its own is before that process has
    // started, and it never announces the process again. So the announcement
    // alone reports zero for every page that is not sharing the view's first
    // process, and the pid is read back from the view again when a load ends,
    // when the process that drew it necessarily exists.
    readonly property int renderProcessPid: root.reportedRenderProcessPid
    property int reportedRenderProcessPid: 0
    function refreshRenderProcessPid() {
        root.reportedRenderProcessPid = webView.renderProcessPid;
    }
    // Whether this page may stop running while nobody is looking at it. The
    // shell decides that; Chromium decides whether it can be done. A frozen
    // page keeps its document, its process and everything it holds, and stops
    // running timers, animations and script, so clearing this continues the
    // page rather than loading it again. Discarding is never asked for: that
    // would take the page away, which is the shell's other policy and reaches
    // an engine as a destroyed adapter.
    property bool pageFrozen: false
    // The shell's wish: Chromium's forced dark mode for a page that has no dark
    // theme of its own. Each document starts darkened, so no white shows, and
    // the engine stops darkening one whose own ground reads dark (`darkened`).
    property bool darkenPage: false
    // What the page reported as its ground at the content's edge, as written.
    // A document that has not reported has none, and is darkened.
    property bool pageOwnGroundDark: false
    property color pageOwnGroundColor: "white"
    // Chromium leaves a background it finds at or below this brightness of 255
    // as written and inverts the foregrounds on it, which is what turns a dark
    // theme's own elements wrong, so a page that is drawn dark by its own
    // choice is left to the engine at this threshold and no other.
    readonly property real darkGroundBrightness: 205
    readonly property bool darkened: root.darkenPage && !root.pageOwnGroundDark
    // The colours a darkened page is drawn toward. Under a dark theme they are
    // the theme's own ground and text, so the page matches the chrome around
    // it; a light theme's ground is not dark, so its pages land on Dark
    // Reader's `#181a1b` and `#e8e6e3`. Dark is the rule Qt's colour scheme is
    // set by: a ground below half lightness.
    readonly property color darkeningGroundColor: {
        return root.themeDarkensPages ? root.themeColor("bg") : "#181a1b";
    }
    readonly property color darkeningTextColor: {
        return root.themeDarkensPages ? root.themeColor("fg") : "#e8e6e3";
    }
    readonly property bool themeDarkensPages: {
        const ground = root.themeColor("bg");
        return !!ground && !!root.themeColor("fg") && ground.hslLightness < 0.5;
    }
    function themeColor(role) {
        const palette = root.pagePalette;
        return palette && palette[role] ? Qt.color(palette[role]) : null;
    }
    // Whether the engine draws a darkened page by the role each colour plays,
    // toward the colours above: an engine from before
    // villekivela/omaweb-qtwebengine-patches#40 has no such settings and
    // inverts each colour's lightness. The algorithm itself is the process's,
    // asked for on the engine's command line.
    readonly property bool engineDarkensByRole: "forceDarkModeGroundColor" in webView.settings
    onDarkeningGroundColorChanged: root.applyDarkeningColors()
    onDarkeningTextColorChanged: root.applyDarkeningColors()
    // A change reaches the page on show, with no reload.
    function applyDarkeningColors() {
        if (!root.engineDarkensByRole)
            return;
        webView.settings.forceDarkModeGroundColor = root.darkeningGroundColor;
        webView.settings.forceDarkModeTextColor = root.darkeningTextColor;
    }
    // The colour scheme pages are told, by the rule Qt's is set by: dark under
    // a ground below half lightness, and Unknown, which defers to the
    // platform, when there is no palette. The engine takes it per view from patch 0036
    // of villekivela/omaweb-qtwebengine-patches, over whatever the platform
    // theme says, because a theme such as Omarchy 4.6's `qtengine` drops Qt's
    // request and pages were told light under a dark theme (#1003). An engine
    // from before has no such setting, and the scheme the shell asks Qt for is
    // all a page is told there.
    readonly property int pageColorScheme: {
        const ground = root.themeColor("bg");
        if (!ground)
            return Qt.ColorScheme.Unknown;
        return ground.hslLightness < 0.5 ? Qt.ColorScheme.Dark : Qt.ColorScheme.Light;
    }
    onPageColorSchemeChanged: {
        root.applyColorScheme(webView);
        root.applyColorScheme(root.developerToolsView);
    }
    readonly property bool engineSetsColorScheme: "preferredColorScheme" in webView.settings
    // A change reaches the page on show, with no reload.
    function applyColorScheme(view) {
        if (view && root.engineSetsColorScheme)
            view.settings.preferredColorScheme = root.pageColorScheme;
    }
    // Where a ground lands when it is darkened by role: Dark Reader's background
    // mapping, which the engine draws a page's ground with, as
    // `RoleAwareColorFilter::Background` in patch 0033 of
    // villekivela/omaweb-qtwebengine-patches; a change there is a change here.
    // Lightness 0 to 0.5 goes onto 0 to 0.4, and 0.5 to 1 onto 0.4 down to the
    // darkening ground's, so white is that ground exactly. A near grey takes the
    // ground's hue and saturation, a dark yellow is cut by a quarter so it does
    // not read as brown.
    function darkenedGround(colour) {
        const ground = root.darkeningGroundColor;
        const hue = Math.max(0, colour.hslHue) * 360;
        const saturation = colour.hslSaturation;
        const lightness = colour.hslLightness;
        const blue = hue > 200 && hue < 280;
        const neutral = saturation < 0.12 || (lightness > 0.8 && blue);
        const groundHue = Math.max(0, ground.hslHue);
        if (lightness < 0.5) {
            const dark = root.scaled(lightness, 0, 0.5, 0, 0.4);
            if (neutral)
                return Qt.hsla(groundHue, ground.hslSaturation, dark, 1);
            return Qt.hsla(hue / 360, saturation, dark, 1);
        }
        let light = root.scaled(lightness, 0.5, 1, 0.4, ground.hslLightness);
        if (neutral)
            return Qt.hsla(groundHue, ground.hslSaturation, light, 1);
        let moved = hue;
        if (hue > 120 && hue < 180)
            moved = root.scaled(hue, 120, 180, 135, 180);
        else if (hue > 60 && hue <= 120)
            moved = root.scaled(hue, 60, 120, 60, 105);
        if (moved > 40 && moved < 80)
            light *= 0.75;
        return Qt.hsla(moved / 360, saturation, light, 1);
    }
    // `value` moved from the range `fromLow` to `fromHigh` onto `toLow` to `toHigh`.
    function scaled(value, fromLow, fromHigh, toLow, toHigh) {
        return (value - fromLow) * (toHigh - toLow) / (fromHigh - fromLow) + toLow;
    }
    // Whether the document's script is watching its ground, which it does only
    // while darkening is wanted.
    property bool groundWatched: false
    onDarkenPageChanged: root.followGroundWatch()
    function followGroundWatch() {
        const call = root.darkenPage ? "__omawebWatchGround" : "__omawebUnwatchGround";
        if (!root.darkenPage)
            root.pageOwnGroundDark = false;
        if (!root.completed)
            return;
        webView.runJavaScript("globalThis." + call + " && globalThis." + call + "()",
                              WebEngineScript.ApplicationWorld);
    }
    onPageFrozenChanged: root.applyPageLifecycle()

    // Chromium refuses to freeze a page it is still drawing, and refuses
    // anything below Active while the inspector is attached. It reports both as
    // a recommendation of its own, and reports it after the fact rather than
    // when the shell decides, so the decision is applied again every time that
    // recommendation moves.
    function applyPageLifecycle() {
        const frozen = WebEngineView.LifecycleState.Frozen;
        const active = WebEngineView.LifecycleState.Active;
        const wanted = root.pageFrozen && webView.recommendedState !== active ? frozen : active;
        if (webView.lifecycleState !== wanted)
            webView.lifecycleState = wanted;
    }
    property alias canGoBack: webView.canGoBack
    property alias canGoForward: webView.canGoForward
    // What a sideways swipe over the page does, which the host hands every
    // page from Settings, and how far it goes. The fingers are read here and
    // `pageSwiped` says which way; the chrome runs the action.
    property string swipeAction: "back-and-forward"
    property real swipeDistance: 120
    signal pageSwiped(int direction)
    readonly property bool swipeGoesBack: swipeAction === "back-and-forward"
    QtHistorySwipe {
        id: historySwipe
        view: webView
        enabled: webView.visible && root.visible && root.opacity > 0 && root.swipeAction
                 !== "nothing"
        distance: root.swipeDistance
        // A page without history has nowhere for Back and forward to go, but a
        // tab or a Space is still there to switch to.
        canGoBack: !root.swipeGoesBack || webView.canGoBack
        canGoForward: !root.swipeGoesBack || webView.canGoForward
        onClaimed: QtPageGlide.cancelIn(webView)
        onQueryNeeded: function (request, position, direction) {
            const point = [position.x / webView.zoomFactor, position.y / webView.zoomFactor,
                           direction];


            const call = "typeof globalThis.__omawebHistorySwipeCanStart === 'function' && "
                  + "globalThis.__omawebHistorySwipeCanStart(" + point.join(",") + ")";
            webView.runJavaScript(call, WebEngineScript.ApplicationWorld, function (allowed) {
                historySwipe.resolve(request, allowed === true);
            });
        }
        onNavigate: function (direction) {
            root.pageSwiped(direction);
        }
    }

    readonly property real historySwipeProgress: historySwipe.progress
    property string profilePath: ""
    property var sharedProfile: null
    property var permissionController: null
    property var contentBlocker: null
    property var engineContentBlocker: null
    // The Qt cookie policy of the profile this view runs on, told which
    // document the view is showing. Null where no policy is attached, as in a
    // view on a profile of its own.
    property var engineCookiePolicy: null
    readonly property var browserProfile: webView.profile
    readonly property bool pageHasFocus: webView.activeFocus
    readonly property int capabilities: EngineCapabilities.Navigation
                                        | EngineCapabilities.PersistentProfiles
                                        | EngineCapabilities.PrivateProfiles
                                        | EngineCapabilities.ContentBlocking
                                        | EngineCapabilities.KeyboardPageCommands
                                        | EngineCapabilities.DeveloperTools
                                        | EngineCapabilities.RendererRecovery
                                        | EngineCapabilities.PageFind | EngineCapabilities.PageZoom
                                        | EngineCapabilities.Printing
                                        | EngineCapabilities.SiteFullscreen
                                        | EngineCapabilities.InlinePdfViewing
                                        | EngineCapabilities.CertificateDecisions
                                        | EngineCapabilities.ThirdPartyCookieControl | (
                                            EngineBuild.knownExtensions
                                            ? EngineCapabilities.KnownExtensions : 0) | (
                                            EngineBuild.cnameUncloaking
                                            ? EngineCapabilities.CnameUncloaking : 0) | (
                                            EngineBuild.proceduralCosmeticFiltering
                                            ? EngineCapabilities.ProceduralCosmeticFiltering : 0) | (
                                            QtCertificates.arrivedChainReported
                                            ? EngineCapabilities.PageCertificates : 0) | (
                                            agentNetwork.available
                                            ? EngineCapabilities.AgentNetwork : 0)
                                        | EngineCapabilities.PageDarkening
    // Which Space's browsing identity these pages belong to. Handed down with
    // the profile, because it is the profile that decides it: Content blocking
    // keys the Refusal tally by it, and its interception is attached per
    // profile (ADR 0037). Empty in a Private window, whose shared session has
    // no Space of its own.
    property string spaceId: ""
    // The colour the view holds under the page for its whole life: the theme's.
    // A page is written against the white canvas every browser gives it, and it
    // gets that white from its own script (the document painted script below),
    // in the frames it paints, because changing this colour after the page's
    // first frame was on show put a white frame on screen with nothing of the
    // page on it.
    property color pageBackgroundColor: "#16151d"
    property bool documentPainted: false
    // Whether the document being loaded has said it exists, which means its
    // paint will be reported too. The end of its load is then not the moment
    // it has painted: a load can end a frame or more before the first paint,
    // so the page is taken to have painted when it says so, for a second at
    // most after its load.
    property bool documentReported: false
    Timer {
        id: lateCanvas
        interval: 1000
        onTriggered: root.documentPainted = true
    }
    onDocumentPaintedChanged: lateCanvas.stop()
    // The colour a page's own controls are drawn in: the checked box, the
    // selected option, the filled track. Chromium draws them itself and has no
    // idea what the window around them looks like, so the shell says.
    property color pageControlAccent: "transparent"
    property var keyboardNavigationConfiguration: ({})
    property string keyboardNavigationScriptSource: ""
    property bool keyboardNavigationHintModeActive: false
    // Reported by the page in CSS pixels of its main frame and kept here in
    // the view's own, so the shell need not know the zoom. A press in a
    // subframe is not reported: its coordinates are the frame's, and the
    // view cannot place them.
    property rect pressOrigin: Qt.rect(0, 0, 0, 0)
    function recordPressOrigin(report) {
        const scale = webView.zoomFactor;
        root.pressOrigin = Qt.rect(Number(report.x) * scale, Number(report.y) * scale, Math.max(1,
                                                                                                Number(report.width)
                                                                                                * scale), Math.max(
                                       1, Number(report.height) * scale));
    }
    // The focused field, when form history may keep what is typed into it,
    // an address could fill it or a card be offered under it, or else null:
    // its name, what it holds (never for a card field), a number that changes
    // each time it is focused, the frame it is in, and where it is, in the
    // view's own units as the press origin is. The page decides which fields
    // qualify, because only the page knows how a field is marked.
    property var formField: null
    // The field as its frame last reported it, and where each frame below the
    // main one that has a card field stands in the main frame's view, by the
    // frame's identity. A field in such a frame is not reported until its
    // frame's place is known.
    property var formFieldReport: null
    property var frameOffsets: ({})
    // The frames the page's frames are, by identity, as found by asking each.
    property var identifiedFrames: ({})
    signal formSubmitted(var fields)
    // A card the reader typed and submitted: `number`, `name`, `expiryMonth`,
    // `expiryYear` and the `origin` of the frame it was typed in. Taken from
    // the frame with a call of the view's own rather than its console.
    signal paymentCardSubmitted(var card)
    // Every card filled into this document, for Site information: `last4`,
    // `brand`, `nickname` and the `origin` of the frame it went into. Nothing
    // about a fill is written anywhere.
    property var paymentCardFills: []
    // A key the suggestion list answers, taken from the page while the list
    // is shown: "down", "up", "escape", and with a row highlighted "accept"
    // and "forget".
    signal formKeyPressed(string key)
    function recordFormField(report) {
        if (!report || report.serial === undefined) {
            // A frame that lost its field clears only its own: the frame the
            // keyboard went to may have reported first.
            if (!report || !root.formFieldReport || String(report.frame) === String(
                        root.formFieldReport.frame)) {
                root.formFieldReport = null;
                root.formField = null;
            }
            return;
        }
        root.formFieldReport = report;
        if (!report.top)
            root.identifyFrame(String(report.frame));
        root.placeFormField();
    }
    function placeFormField() {
        const report = root.formFieldReport;
        if (!report) {
            root.formField = null;
            return;
        }
        const offset = report.top ? {
                                        "x": 0,
                                        "y": 0
                                    } : root.frameOffsets[String(report.frame)];
        if (!offset) {
            root.formField = null;
            return;
        }
        const scale = webView.zoomFactor;
        root.formField = {
            "serial": Number(report.serial),
            "frame": String(report.frame),
            "origin": String(report.origin || ""),
            "name": String(report.name),
            "address": String(report.address || ""),
            "card": String(report.card || ""),
            "empty": report.empty === true,
            "value": String(report.value),
            "x": (Number(report.x) + Number(offset.x)) * scale,
            "y": (Number(report.y) + Number(offset.y)) * scale,
            "width": Number(report.width) * scale,
            "height": Number(report.height) * scale
        };
    }
    function recordFrameOffset(report) {
        const offsets = Object.assign({}, root.frameOffsets);
        offsets[String(report.frame)] = {
            "x": Number(report.x) || 0,
            "y": Number(report.y) || 0
        };
        root.frameOffsets = offsets;
        if (root.formFieldReport && String(root.formFieldReport.frame) === String(report.frame))
            root.placeFormField();
    }
    // Finds which of the page's frames has this identity by asking each; only
    // the form script's own world can answer. `then`, when given, is handed
    // the frame once it is found.
    function identifyFrame(identity, then) {
        const known = root.identifiedFrames[identity];
        if (known && known.isValid) {
            if (then)
                then(known);
            return;
        }
        const generation = root.pageGeneration;
        root.forEachFrame(webView.mainFrame, function (frame) {
            if (frame.isMainFrame)
                return;
            frame.runJavaScript("globalThis.__omawebFormHistory ? "
                                + "globalThis.__omawebFormHistory.frame : ''",
                                WebEngineScript.ApplicationWorld, function (answered) {
                                    if (generation !== root.pageGeneration || String(answered)
                                            !== identity)
                                        return;
                                    const frames = Object.assign({}, root.identifiedFrames);
                                    frames[identity] = frame;
                                    root.identifiedFrames = frames;
                                    if (then)
                                        then(frame);
                                });
        });
    }
    // The frame the focused field is in, or null while it is not known: a
    // card goes into that frame and no other.
    function fieldFrame() {
        const report = root.formFieldReport;
        if (!report)
            return null;
        if (report.top)
            return webView.mainFrame;
        const frame = root.identifiedFrames[String(report.frame)];
        return frame && frame.isValid ? frame : null;
    }
    function forgetFormFrames() {
        root.frameOffsets = {};
        root.identifiedFrames = {};
        root.paymentCardFills = [];
    }
    // Which keys the page hands over: the list's keys while it is shown, and
    // Enter and Shift+Delete only while a row is highlighted. The values
    // themselves stay in the shell until one is accepted.
    function showFormSuggestions(shown, highlighted) {
        const frame = root.fieldFrame();
        if (!frame)
            return;
        frame.runJavaScript(
                    "globalThis.__omawebFormHistory && globalThis.__omawebFormHistory.show(" + (
                        shown ? "true" : "false") + "," + (highlighted ? "true" : "false") + ")",
                    WebEngineScript.ApplicationWorld, function () {});
    }
    // Fills the focused field's form from a saved card, the reader having
    // picked it, in the focused field's frame and no other. Only the number,
    // the name and the expiry are sent. A fill the frame made is listed for
    // Site information by the card's last four digits.
    function fillPaymentCard(card, serial) {
        const frame = root.fieldFrame();
        if (!frame || !card)
            return;
        const sent = {
            "number": String(card.number || ""),
            "name": String(card.name || ""),
            "expiryMonth": Number(card.expiryMonth) || 0,
            "expiryYear": Number(card.expiryYear) || 0
        };
        const listed = {
            "last4": String(card.last4 || ""),
            "brand": String(card.brand || ""),
            "nickname": String(card.nickname || "")
        };
        const generation = root.pageGeneration;
        frame.runJavaScript(
                    "globalThis.__omawebFormHistory ? globalThis.__omawebFormHistory.fillCard("
                    + JSON.stringify(sent) + "," + Number(serial) + ") : null",
                    WebEngineScript.ApplicationWorld, function (filled) {
                        if (!filled || generation !== root.pageGeneration)
                            return;
                        listed.origin = String(filled.origin || "");
                        root.paymentCardFills = root.paymentCardFills.concat([listed]);
                    });
    }
    // Tells every frame to forget what was typed into its forms, which the
    // shell asks when an Agent's step has ended.
    function forgetTypedInput() {
        root.forEachFrame(webView.mainFrame, function (frame) {
            frame.runJavaScript("globalThis.__omawebFormHistory && "
                                + "globalThis.__omawebFormHistory.forgetTyped()",
                                WebEngineScript.ApplicationWorld, function () {});
        });
    }
    // Takes the card a frame says was submitted, at once: a form that leaves
    // its page leaves after this call reaches it.
    function takeSubmittedCard(report) {
        if (report.top)
            root.takeCardFrom(webView.mainFrame);
        else
            root.identifyFrame(String(report.frame), root.takeCardFrom);
    }
    function takeCardFrom(frame) {
        if (!frame || !frame.isValid)
            return;
        frame.runJavaScript("globalThis.__omawebFormHistory ? "
                            + "globalThis.__omawebFormHistory.takeCard() : null",
                            WebEngineScript.ApplicationWorld, function (card) {
                                if (!card || typeof card.number !== "string")
                                    return;
                                root.paymentCardSubmitted({
                                                              "number": String(card.number),
                                                              "name": String(card.name || ""),
                                                              "expiryMonth": Number(
                                                                                 card.expiryMonth)
                                                                             || 0,
                                                              "expiryYear": Number(card.expiryYear)
                                                                            || 0,
                                                              "origin": root.originOf(frame.url)
                                                          });
                            });
    }
    function originOf(url) {
        const address = String(url);
        const match = /^([a-z][a-z0-9+.-]*:\/\/[^\/?#]*)/i.exec(address);
        return match ? match[1] : "";
    }
    function fillFormField(value) {
        webView.runJavaScript(
                    "globalThis.__omawebFormHistory && globalThis.__omawebFormHistory.fill("
                    + JSON.stringify(String(value)) + ")", WebEngineScript.ApplicationWorld);
    }
    // Fills the focused field's form from a saved address, the reader having
    // picked it. Only the fields an address has are sent.
    function fillAddress(address, serial) {
        const fields = {};
        for (const key of ["name", "street", "postalCode", "city", "country", "phone", "email"])
            fields[key] = address && address[key] !== undefined ? String(address[key]) : "";
        webView.runJavaScript(
                    "globalThis.__omawebFormHistory && globalThis.__omawebFormHistory.fillAddress("
                    + JSON.stringify(fields) + "," + Number(serial) + ")",
                    WebEngineScript.ApplicationWorld);
    }
    // A page's typing reaches every world, so the flag is kept where the page
    // cannot read or set it.
    property var editedStateScript: {
        const script = WebEngine.script();
        script.name = "Omaweb edited form state";
        script.injectionPoint = WebEngineScript.DocumentReady;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = "globalThis.__omawebContentEditableEdited = false;"
                + "document.addEventListener('input', event => {"
                + "if (event.target && event.target.isContentEditable) "
                + "globalThis.__omawebContentEditableEdited = true;" + "}, true);";
        return script;
    }

    // The inspector Chromium supplies, and the palette it is drawn in. The
    // view is the adapter's to build and destroy; where it sits is the shell's,
    // so the shell takes it as a child once it exists.
    property bool developerToolsAttached: false
    property var developerToolsView: null
    property var developerToolsColors: ({})
    // Whether Chromium is holding a node from a context menu. `InspectElement`
    // reads that node and dereferences it without checking first, so asking for
    // it when no menu has been opened takes the whole browser down. A keyboard
    // request never has one, which is exactly the case that has to be caught.
    property bool contextMenuTargetKnown: false
    // The reader asked to point at something before the inspector had loaded.
    property bool elementPickPending: false
    property int pageGeneration: 0
    property string lastContextMediaType: "none"

    // What the reader is looking for in this page, and where the search has
    // reached. One adapter draws one tab, so this is find belonging to a tab
    // without anything keeping a table of tabs: hiding the interface leaves
    // both standing, and only a navigation takes the matches away.
    property string findQuery: ""
    property int findMatchCount: 0
    property int findActiveMatch: 0
    // The page the outstanding search was issued against. Chromium answers a
    // search asynchronously, and the answer can arrive after a navigation has
    // already taken the matches away, so a result is only the current page's
    // if the page has not turned over since the search was asked.
    property int findGeneration: -1

    // How large this tab's page is drawn. The shell owns the value — it is the
    // tab's, and outlives the page in it — and the view is told what it is.
    property alias zoomFactor: webView.zoomFactor

    // Fullscreen the site asked for, which is not the reader asking for the
    // window. The origin is named so the shell can say who took the screen, and
    // the page is told when the reader takes it back.
    property bool siteFullscreenActive: false
    property string siteFullscreenOrigin: ""

    // What the reader pointed at, as plain values rather than as the engine's
    // own request object: a position, the addresses under the pointer, the
    // selection, and whether the target takes typing. Omaweb draws the menu, so
    // the engine's own never appears and nothing about Chromium's menu model
    // crosses this line.
    signal pageContextRequested(var context)
    // The text a page wants shown beside a point of its own, and whether it is
    // raising one or taking it back. The shell draws it, on the same terms as
    // the menu above: the engine reports the ask and keeps no tooltip of its
    // own. A withdrawal carries no text and no point, because the page is
    // saying only that what it raised is over.
    signal pageTooltipRequested(var tooltip)
    signal developerToolsClosed
    signal rendererFailed(string reason)
    signal newTabRequested(var request, url requestedUrl)
    signal auxiliaryWindowRequested(var request, url requestedUrl)
    signal windowCloseRequested
    signal backgroundTabRequested(url requestedUrl)
    signal sitePermissionRequested(string requestId, string origin, string permission)
    // What a Problem recording keeps of this view (ADR 0068): a navigation,
    // a redirect, a failed load, a hand-off to another application and a
    // permission asked or answered, as it happens. The shell records it only
    // while a recording runs.
    signal problemEvent(string kind, url address, string detail)
    signal browserPromptRequested(string requestId, var prompt)
    signal fileSelectionRequested(string requestId, var selection)
    signal securityKeyRequested(string requestId, var step)
    // The page has been rendered, or it has not. Either way the shell hears
    // about it: a print that produced nothing is not a print that quietly
    // didn't happen.
    signal printFinished(string destination, bool succeeded)
    signal pageCaptured(string destination, bool succeeded, string reason)
    // The reader dealt with this page themselves. What that earns the origin is
    // the shell's to decide and remember; the adapter only reports it.
    signal userActivated
    // The origin whose certificate failed, and whether the reader let the load
    // through anyway. Both are kept because the address trigger has to keep
    // saying so: an exception the reader granted is still a certificate error,
    // and there is nothing else on the page to tell them the check was waived.
    property string certificateErrorOrigin: ""
    // Whether the load now in flight has had a failure reported for it, which
    // is what tells a page reached over a waived certificate from one whose
    // certificate has since been fixed.
    property bool certificateErrorRaisedForLoad: false
    // The chain the page on show arrived over, or the one its load was refused
    // for. A failure carries its chain on stock Qt; a finished load carries one
    // only on the engine that reports it, and there it replaces the failure's.
    property var certificateChain: []
    // Whether the last committed load ended in a failure. Chromium draws its
    // own error page in place of the document, and there is no connection to
    // the address to report anything about.
    property bool lastLoadFailed: false
    // Whether that failure was a name that could not be looked up, which with
    // Secure DNS on is the reader's resolver's answer rather than the system's.
    property bool lastLoadNameUnresolved: false
    // HTTPS-only mode's account of the load. A load it upgraded that failed,
    // or one it refused, is named here for the shell to draw its own page
    // over the engine's error: the plain address asked for, its host, why,
    // and the engine's words for the failure. Empty otherwise.
    property var httpsUpgradeFailure: ({})
    // Whether the page on show arrived over HTTPS because the mode sent it
    // there, which Site information says.
    property bool arrivedThroughHttpsUpgrade: false
    readonly property var httpsOnlyPolicy: root.engineContentBlocker
                                           ? root.engineContentBlocker.httpsOnly : null
    // What the connection to the page on show is, from what the engine
    // committed and what it reported about the certificate — never from an
    // address the shell parsed for itself.
    readonly property string connectionState: {
        const address = String(webView.url);
        const separator = address.indexOf("://");
        const scheme = separator === -1 ? "" : address.substring(0, separator).toLowerCase();
        if (root.certificateErrorOrigin.length > 0 && root.certificateErrorOrigin
                === root.originLabel(webView.url))
            return "certificate-error";
        // A page that never arrived is not a page reached over an unencrypted
        // connection: there is no connection to report either way.
        if (root.lastLoadFailed)
            return "internal";
        if (scheme !== "http" && scheme !== "https")
            return "internal";
        return scheme === "https" ? "secure" : "insecure";
    }
    // Chromium refuses active mixed content unless the embedder turns the
    // refusal off. Omaweb never does, and reports the setting rather than the
    // intention so the claim is checkable.
    readonly property bool insecureContentBlocked: !webView.settings.allowRunningInsecureContent
    signal certificateErrorRaised(string requestId, var failure)
    // The origin whose data was asked for, what the page managed to empty, and
    // why it could not — one of the three is always the useful one.
    signal pageSiteDataCleared(string origin, var cleared, string error)
    property var pendingCertificateErrors: ({})
    property int nextCertificateErrorId: 0
    // The failures Chromium never offers an override for, whatever else it
    // says about them: a pinned key, an interception it recognised, a
    // revocation, and the transparency and legacy-authority refusals. They are
    // named here because classifying an engine's own error codes is the
    // adapter's work, and the shell's refusal is written in its own terms.
    function fatalCertificateError(type) {
        switch (Number(type)) {
        case WebEngineCertificateError.SslPinnedKeyNotInCertificateChain:
        case WebEngineCertificateError.CertificateKnownInterceptionBlocked:
        case WebEngineCertificateError.CertificateRevoked:
        case WebEngineCertificateError.CertificateTransparencyRequired:
        case WebEngineCertificateError.CertificateSymantecLegacy:
            return true;
        default:
            return false;
        }
    }

    // The reader's answer to one failure. Accepting it lets this load through
    // and nothing else: Chromium is told about this certificate for this host,
    // and the adapter keeps saying the connection is in error.
    // A page emptying its own storage, which is the only per-origin removal
    // there is: engines expose none at the embedding boundary, and everything
    // here is reachable from inside the document. Cookies are not — the ones
    // that matter are unreadable from script — so they stay the Space-wide
    // action's to take.
    //
    // The work is asynchronous and `runJavaScript` does not wait for a promise,
    // so the page reports back through the console the way the rest of this
    // adapter's page reports do, from the world they report from.
    function clearPageSiteData() {
        const address = String(webView.url);
        if (address.length === 0 || address.startsWith("about:")) {
            root.pageSiteDataCleared("", [], "there is no page to clear");
            return;
        }
        webView.runJavaScript(root.reporting(`(async () => {
            const cleared = [];
            const refused = [];
            const attempt = async (name, work) => {
                try { if (await work()) cleared.push(name) }
                catch (error) { refused.push(name) }
            };
            await attempt("local storage", () => {
                const had = localStorage.length > 0 || sessionStorage.length > 0;
                localStorage.clear();
                sessionStorage.clear();
                return had;
            });
            await attempt("databases", async () => {
                if (!indexedDB.databases) throw new Error("no database listing");
                const named = await indexedDB.databases();
                await Promise.all(named.map(one => new Promise(done => {
                    const request = indexedDB.deleteDatabase(one.name);
                    request.onsuccess = request.onerror = request.onblocked = done;
                })));
                return named.length > 0;
            });
            await attempt("caches", async () => {
                if (!window.caches) return false;
                const keys = await caches.keys();
                await Promise.all(keys.map(key => caches.delete(key)));
                return keys.length > 0;
            });
            await attempt("service workers", async () => {
                if (!navigator.serviceWorker) return false;
                const registered = await navigator.serviceWorker.getRegistrations();
                await Promise.all(registered.map(one => one.unregister()));
                return registered.length > 0;
            });
            report('site_data_cleared', {
                origin: location.origin, cleared: cleared, refused: refused
            });
        })()`), WebEngineScript.ApplicationWorld,
                              // The overload with a world needs the callback to pick it.
                              function () {});
    }

    function respondToCertificateError(requestId, accepted) {
        const error = root.pendingCertificateErrors[requestId];
        if (!error)
            return;
        delete root.pendingCertificateErrors[requestId];
        if (accepted)
            error.acceptCertificate();
        else
            error.rejectCertificate();
    }
    property var pendingPermissions: ({})
    property int nextPermissionRequestId: 0
    property var pendingBrowserPrompts: ({})
    property int nextBrowserPromptId: 0
    property bool javaScriptDialogsBlocked: false
    property var pendingFileSelections: ({})
    property var externalProtocolReports: ({})
    // QtWebEngine is built without Bluetooth (`use_bluez=false`), so a phone
    // cannot answer over hybrid transport, and Chromium has no platform
    // authenticator on Linux. A security key over USB is what reaches Omaweb.
    readonly property var securityKeyTransports: ["usb"]
    property var pendingSecurityKeys: ({})
    property int nextSecurityKeyId: 0

    // Qt's steps in Omaweb's words. Qt raises a request only once it has
    // something to ask, so a key that needs no PIN and holds one account is
    // touched and answers before any step reaches the shell; "touch" is the
    // touch Qt asks for after a PIN.
    function securityKeyStep(request) {
        switch (request.state) {
        case WebEngineWebAuthUxRequest.WebAuthUxState.SelectAccount:
        {
            // Qt reports the name the site stored for each account, and
            // nothing else about it.
            const accounts = [];
            const names = request.userNames;
            for (let index = 0; index < names.length; ++index)
                accounts.push({
                                  "name": String(names[index])
                              });
            return {
                "state": "accounts",
                "accounts": accounts
            };
        }
        case WebEngineWebAuthUxRequest.WebAuthUxState.CollectPin:
        {
            const pin = request.pinRequest;
            const purpose = root.securityKeyPinPurpose(pin.reason);
            return {
                "state": "pin",
                "pin": {
                    "purpose": purpose,
                    "error": root.securityKeyPinError(pin.error),
                    // The engine counts attempts only for a PIN that
                    // unlocks the key.
                    "attemptsLeft": purpose === "unlock" ? pin.remainingAttempts : -1,
                    "minimumLength": pin.minPinLength
                }
            };
        }
        case WebEngineWebAuthUxRequest.WebAuthUxState.FinishTokenCollection:
            return {
                "state": "touch"
            };
        case WebEngineWebAuthUxRequest.WebAuthUxState.RequestFailed:
            return {
                "state": "failed",
                "failure": root.securityKeyFailure(request.requestFailureReason)
            };
        case WebEngineWebAuthUxRequest.WebAuthUxState.Cancelled:
        case WebEngineWebAuthUxRequest.WebAuthUxState.Completed:
            return {
                "state": "closed"
            };
        }
        return {
            "state": ""
        };
    }

    function securityKeyPinPurpose(reason) {
        switch (reason) {
        case WebEngineWebAuthUxRequest.PinEntryReason.Set:
            return "set";
        case WebEngineWebAuthUxRequest.PinEntryReason.Change:
            return "change";
        }
        return "unlock";
    }

    function securityKeyPinError(error) {
        switch (error) {
        case WebEngineWebAuthUxRequest.PinEntryError.WrongPin:
            return "wrong";
        case WebEngineWebAuthUxRequest.PinEntryError.TooShort:
            return "too-short";
        case WebEngineWebAuthUxRequest.PinEntryError.InvalidCharacters:
            return "invalid-characters";
        case WebEngineWebAuthUxRequest.PinEntryError.SameAsCurrentPin:
            return "same-as-current";
        case WebEngineWebAuthUxRequest.PinEntryError.InternalUvLocked:
            return "built-in-check-locked";
        }
        return "";
    }

    function securityKeyFailure(reason) {
        switch (reason) {
        case WebEngineWebAuthUxRequest.RequestFailureReason.Timeout:
            return "timed-out";
        case WebEngineWebAuthUxRequest.RequestFailureReason.KeyNotRegistered:
            return "no-key";
        case WebEngineWebAuthUxRequest.RequestFailureReason.KeyAlreadyRegistered:
            return "already-registered";
        case WebEngineWebAuthUxRequest.RequestFailureReason.SoftPinBlock:
            return "too-many-attempts";
        case WebEngineWebAuthUxRequest.RequestFailureReason.HardPinBlock:
            return "locked";
        case WebEngineWebAuthUxRequest.RequestFailureReason.AuthenticatorRemovedDuringPinEntry:
            return "key-removed";
        case WebEngineWebAuthUxRequest.RequestFailureReason.AuthenticatorMissingResidentKeys:
        case WebEngineWebAuthUxRequest.RequestFailureReason.AuthenticatorMissingUserVerification:
        case WebEngineWebAuthUxRequest.RequestFailureReason.AuthenticatorMissingLargeBlob:
        case WebEngineWebAuthUxRequest.RequestFailureReason.NoCommonAlgorithms:
            return "not-supported";
        case WebEngineWebAuthUxRequest.RequestFailureReason.StorageFull:
            return "key-full";
        case WebEngineWebAuthUxRequest.RequestFailureReason.UserConsentDenied:
        case WebEngineWebAuthUxRequest.RequestFailureReason.WinUserCancelled:
            return "declined";
        }
        return "";
    }

    function presentSecurityKey(requestId) {
        const request = root.pendingSecurityKeys[requestId];
        if (!request)
            return;
        const step = root.securityKeyStep(request);
        if (step.state.length === 0)
            return;
        // The reader turned the key down on the key itself, which is their
        // answer already: the request ends as a decline, without a failure to
        // close.
        if (step.state === "failed" && step.failure === "declined") {
            root.cancelSecurityKey(requestId);
            return;
        }
        // The engine deletes a request once it has closed, so nothing calls
        // into one after that.
        if (step.state === "closed")
            delete root.pendingSecurityKeys[requestId];
        // The relying party is the site the key signs in to, which a frame
        // inside the page may name rather than the page itself.
        const site = String(request.relyingPartyId || "");
        step.site = site.length > 0 ? site : root.originAddress(webView.url);
        root.securityKeyRequested(requestId, step);
    }

    // Qt marks a request's prompt as shown only once the signal handing it
    // over has returned, and a cancel made inside that signal starts a second
    // prompt for the same request. The decline waits for the next turn of the
    // event loop, where the engine is ready for it.
    function cancelSecurityKey(requestId) {
        Qt.callLater(function () {
            const request = root.pendingSecurityKeys[requestId];
            if (request)
                request.cancel();
        });
    }

    function respondToSecurityKey(requestId, answer) {
        const request = root.pendingSecurityKeys[requestId];
        if (!request)
            return;
        if (answer.action === "pin")
            request.setPin(String(answer.pin || ""));
        else if (answer.action === "account")
            request.setSelectedAccount(String(answer.name || ""));
        else
            root.cancelSecurityKey(requestId);
    }

    // Chromium's own permission numbers, in the words the shell's policy is
    // written in. Translating an engine's events into the common contract is
    // the adapter's work: the shell decides what may be remembered about a
    // capability, and it cannot do that about an integer whose meaning is
    // Chromium's. A capability with no name here is one this build has no
    // policy for, and the shell refuses what it cannot name.
    function permissionName(permissionType) {
        switch (permissionType) {
        case WebEnginePermission.PermissionType.MediaAudioCapture:
            return "microphone";
        case WebEnginePermission.PermissionType.MediaVideoCapture:
            return "camera";
        case WebEnginePermission.PermissionType.MediaAudioVideoCapture:
            return "camera-and-microphone";
            // Chromium tells the two desktop captures apart by whether the sound
            // comes with the screen. Omaweb does not: either one hands over
            // whatever is on the screen at that instant, and is asked every time.
        case WebEnginePermission.PermissionType.DesktopVideoCapture:
        case WebEnginePermission.PermissionType.DesktopAudioVideoCapture:
            return "screen-sharing";
        case WebEnginePermission.PermissionType.MouseLock:
            return "pointer-lock";
        case WebEnginePermission.PermissionType.Notifications:
            return "notifications";
        case WebEnginePermission.PermissionType.Geolocation:
            return "geolocation";
        case WebEnginePermission.PermissionType.ClipboardReadWrite:
            return "clipboard-read";
        case WebEnginePermission.PermissionType.LocalFontsAccess:
            return "local-fonts";
        default:
            return "";
        }
    }

    // An answer to a permission prompt, as a Problem recording says it.
    function decisionWord(decision) {
        switch (decision) {
        case 1:
            return "allowed once";
        case 2:
            return "allowed";
        case 3:
            return "blocked";
        default:
            return "dismissed";
        }
    }
    function respondToPermission(requestId, decision) {
        const request = pendingPermissions[requestId];
        if (!request)
            return;
        delete pendingPermissions[requestId];
        root.problemEvent("permission answered", request.origin, root.permissionName(
                              request.permissionType) + ": " + root.decisionWord(decision));
        if (decision === 1 || decision === 2)
            request.grant();
        else
            request.deny();
    }

    function respondToBrowserPrompt(requestId, accepted, response) {
        const pending = root.pendingBrowserPrompts[requestId];
        if (!pending)
            return;
        delete root.pendingBrowserPrompts[requestId];
        if (pending.kind.startsWith("javascript-") && response.stopPrompts === true)
            root.javaScriptDialogsBlocked = true;
        if (pending.kind === "external-protocol") {
            root.problemEvent(accepted ? "handed off" : "hand-off refused", pending.destination,
                              "");
            if (accepted) {
                if (response.remember === true && root.permissionController)
                    root.permissionController.rememberExternalProtocolDecision(pending.origin,
                                                                               pending.scheme);
                ExternalProtocolHandler.open(pending.destination);
            }
        } else if (!accepted) {
            pending.request.dialogReject();
        } else if (pending.kind === "http-authentication") {
            pending.request.dialogAccept(String(response.user || ""), String(response.password
                                                                             || ""));
        } else {
            pending.request.dialogAccept(String(response.text || ""));
        }
    }

    function originAddress(url) {
        const match = String(url).match(/^([a-z][a-z0-9+.-]*:\/\/[^/]+)/i);
        return match ? match[1] : String(url);
    }

    // A frame's request is named by what the frame reported of it, under the
    // address folded to lower case, which is how Qt hands it over.
    function externalProtocolKey(address) {
        return String(address).toLowerCase();
    }

    function requestExternalProtocol(destination, mainFrame) {
        const key = root.externalProtocolKey(destination);
        const named = root.externalProtocolReports[key];
        delete root.externalProtocolReports[key];
        // A server's redirect is seen by no script, so only Qt's reading of
        // its address is left.
        const address = named ? named.destination : String(destination);
        const separator = address.indexOf(":");
        const scheme = separator > 0 ? address.substring(0, separator).toLowerCase() : "";
        if (scheme.length === 0)
            return;
        const pageOrigin = root.originAddress(webView.url);
        // A frame hands over for the page's own site, or when the reader asked
        // for it there, as Chrome allows. A frame from another site, such as
        // an advert, would otherwise put a prompt in front of the reader for
        // an app the page never meant to open, and a frame that reported
        // nothing is from a site Omaweb cannot name.
        if (!mainFrame && (!named || (!named.userInitiated && named.origin !== pageOrigin)))
            return;
        const origin = mainFrame ? pageOrigin : named.origin;
        if (root.permissionController && origin.length > 0
                && root.permissionController.externalProtocolAllowed(origin, scheme)) {
            root.problemEvent("handed off", address, "remembered for the site");
            ExternalProtocolHandler.open(address);
            return;
        }
        // A page that keeps sending the address while the reader decides,
        // as one with a retry timer does, gets no second prompt over the
        // first. The shell answers every prompt it puts away, so this one
        // stands only while the reader can see it.
        for (const id in root.pendingBrowserPrompts) {
            if (root.pendingBrowserPrompts[id].kind === "external-protocol")
                return;
        }
        root.problemEvent("hand-off asked", address, "");
        const requestId = String(++root.nextBrowserPromptId);
        const application = ExternalProtocolHandler.applicationName(address);
        root.pendingBrowserPrompts[requestId] = {
            "kind": "external-protocol",
            "origin": origin,
            "scheme": scheme,
            "destination": address
        };
        root.browserPromptRequested(requestId, {
                                        "kind": "external-protocol",
                                        "application": application,
                                        "scheme": scheme,
                                        "origin": origin,
                                        "destination": address,
                                        "rememberable": origin.length > 0,
                                        "message": qsTr("Open %1?").arg(application),
                                        "detail": scheme + " · " + origin + " · " + address
                                    });
    }

    function respondToFileSelection(requestId, files) {
        const request = root.pendingFileSelections[requestId];
        if (!request)
            return;
        delete root.pendingFileSelections[requestId];
        if (files.length === 0) {
            request.dialogReject();
            return;
        }
        const paths = [];
        for (let index = 0; index < files.length; ++index)
            paths.push(root.localPath(files[index]));
        request.dialogAccept(paths);
    }

    function localPath(fileUrl) {
        let path = decodeURIComponent(String(fileUrl).replace(/^file:\/\//, ""));
        if (Qt.platform.os === "windows" && path.startsWith("/"))
            path = path.substring(1);
        return path;
    }

    function performPageContextAction(action, destination) {
        if (action === "copy-image") {
            webView.triggerWebAction(WebEngineView.CopyImageToClipboard);
            return;
        }
        const path = root.localPath(destination);
        if (path.length === 0)
            return;
        // Only a Space or Private profile answers downloads; one this view
        // built for itself has no one to hand the destination to.
        if (!root.sharedProfile)
            return;
        webView.preparedDownloadPath = path;
        if (action === "save-link")
            webView.triggerWebAction(WebEngineView.DownloadLinkToDisk);
        else if (action === "save-media") {
            const webAction = root.lastContextMediaType === "image"
                  ? WebEngineView.DownloadImageToDisk : WebEngineView.DownloadMediaToDisk;
            webView.triggerWebAction(webAction);
        }
    }

    // Chromium's inspector is a webpage of its own, and it runs in the profile
    // of the page it inspects: a Private tab's inspector keeps its state in the
    // temporary Private profile and loses it with the session, as the page
    // does. It is built when it is first asked for rather than with the tab —
    // one inspector costs a second renderer process.
    property Component developerToolsComponent: Component {
        WebEngineView {
            objectName: "qtDeveloperToolsView"
            profile: root.resolvedProfile()
            backgroundColor: root.developerToolsBackgroundColor()
            userScripts.collection: [root.developerToolsThemeScript]

            // The frontend's own close button asks its window to close, which
            // is the reader saying they are finished with it.
            onWindowCloseRequested: root.developerToolsClosed()

            onLoadingChanged: function (loadRequest) {
                if (loadRequest.status !== WebEngineView.LoadSucceededStatus)
                    return;
                root.applyDeveloperToolsTheme();
                root.pickElement();
            }
        }
    }

    function attachDeveloperTools() {
        if (root.developerToolsAttached)
            return;
        const view = root.developerToolsComponent.createObject(root);
        if (!view)
            return;
        root.applyColorScheme(view);
        root.developerToolsView = view;
        webView.devToolsView = view;
        root.developerToolsAttached = true;
    }

    function detachDeveloperTools() {
        if (!root.developerToolsAttached)
            return;
        root.developerToolsAttached = false;
        root.elementPickPending = false;
        webView.devToolsView = null;
        const view = root.developerToolsView;
        root.developerToolsView = null;
        // The shell has taken the view as a child by now, so nothing else
        // would ever take it away.
        if (view)
            view.destroy();
    }

    // Two ways to name what to inspect, and the reader has already chosen
    // between them. Opening a context menu over a node is Chromium naming it,
    // and `InspectElement` is the action that reads it back. Asking from the
    // keyboard names nothing, so the inspector's own element picker is what
    // answers: the reader points at what they meant, which is what the key does
    // in every other browser.
    function inspectElement() {
        const alreadyOpen = root.developerToolsAttached;
        root.attachDeveloperTools();
        if (!root.developerToolsAttached)
            return;
        if (!root.contextMenuTargetKnown) {
            root.elementPickPending = true;
            if (alreadyOpen)
                root.pickElement();
            return;
        }
        if (alreadyOpen) {
            webView.triggerWebAction(WebEngineView.InspectElement);
            return;
        }
        // The inspector has to exist before the page can be told to reveal a
        // node in it.
        Qt.callLater(function () {
            if (root.developerToolsAttached && root.contextMenuTargetKnown)
                webView.triggerWebAction(WebEngineView.InspectElement);
        });
    }

    // The frontend's own picker, asked for the way its host asks for it. It
    // waits for the frontend to finish loading, because a page that has not run
    // its scripts has no picker to enter.
    function pickElement() {
        if (!root.elementPickPending || !root.developerToolsView)
            return;
        if (root.developerToolsView.loading)
            return;
        root.elementPickPending = false;
        root.developerToolsView.runJavaScript(
                    "globalThis.DevToolsAPI && globalThis.DevToolsAPI.enterInspectElementMode();");
    }

    // The engine's own enumeration never leaves the adapter; the shell reads a
    // name, and an engine with a kind Omaweb has no name for reports none.
    function mediaTypeName(mediaType) {
        switch (mediaType) {
        case ContextMenuRequest.MediaTypeImage:
            return "image";
        case ContextMenuRequest.MediaTypeVideo:
            return "video";
        case ContextMenuRequest.MediaTypeAudio:
            return "audio";
        case ContextMenuRequest.MediaTypeCanvas:
            return "canvas";
        case ContextMenuRequest.MediaTypeFile:
            return "file";
        }
        return "none";
    }

    function requestContextFromFrame(frame, generation) {
        frame.runJavaScript(`(() => {
            if (!document.hasFocus()) return null;
            const target = document.activeElement || document.body;
            const link = target && target.closest ? target.closest('a[href]') : null;
            const media = target && target.closest
                ? target.closest('img[src],video[src],audio[src]') : null;
            const rect = target && target.getBoundingClientRect
                ? target.getBoundingClientRect() : {left: innerWidth / 2, top: innerHeight / 2,
                    width: 0, height: 0};
            return {
                x: Math.round(rect.left + rect.width / 2),
                y: Math.round(rect.top + rect.height / 2),
                selectedText: String(getSelection() || ''),
                linkText: link ? String(link.textContent || '') : '',
                linkUrl: link ? link.href : '',
                mediaUrl: media ? (media.currentSrc || media.src || '') : '',
                mediaType: media ? media.tagName.toLowerCase().replace('img', 'image') : 'none',
                editable: Boolean(target && (target.isContentEditable
                    || /^(INPUT|TEXTAREA|SELECT)$/.test(target.tagName)))
            };
        })()`, function (context) {
    if (!context || generation !== root.pageGeneration)
        return;
    context.pageGeneration = generation;
    root.pageContextRequested(context);
});
        for (let index = 0; index < frame.children.length; ++index)
            root.requestContextFromFrame(frame.children[index], generation);
    }

    // Qt runs the query inside each frame, so a focused element keeps its own
    // origin's DOM even when the embedding page cannot read it.
    function requestPageContextMenu() {
        root.contextMenuTargetKnown = false;
        root.requestContextFromFrame(webView.mainFrame, root.pageGeneration);
    }

    function goBack() {
        webView.goBack();
    }
    function goForward() {
        webView.goForward();
    }
    function focusPage() {
        webView.forceActiveFocus();
    }
    // Whether Content blocking's rules have changed since this document
    // started loading. A reload hands the new document the images, scripts and
    // stylesheets the renderer still holds from the old one without a request,
    // so the request interceptor would never be asked about them under the new
    // rules. The first reload after a change reads the page from the network
    // instead, and the next load of any kind clears this (#393).
    property bool blockingRulesChangedSinceLoad: false

    function reloadPage() {
        if (root.blockingRulesChangedSinceLoad)
            webView.triggerWebAction(WebEngineView.ReloadAndBypassCache);
        else
            webView.reload();
    }
    // Reading the page again and reading it again from the network are two
    // different asks, and so is stopping: a stopped load leaves the page and
    // everything typed into it exactly where it was.
    function reloadPageBypassingCache() {
        webView.triggerWebAction(WebEngineView.ReloadAndBypassCache);
    }
    function stopLoading() {
        webView.stop();
    }

    // The matches, and not the query: a navigation invalidates where the search
    // had reached, but not what the reader was looking for.
    function forgetFindMatches() {
        root.findMatchCount = 0;
        root.findActiveMatch = 0;
    }

    function findText(query, forward) {
        root.findQuery = String(query);
        root.findGeneration = root.pageGeneration;
        if (root.findQuery.length === 0) {
            root.forgetFindMatches();
            webView.findText("");
            return;
        }
        webView.findText(root.findQuery, forward ? 0 : WebEngineView.FindBackward);
    }

    function clearFind() {
        root.findQuery = "";
        root.findGeneration = root.pageGeneration;
        root.forgetFindMatches();
        webView.findText("");
    }

    function setZoomFactor(factor) {
        const wanted = Number(factor);
        if (!(wanted > 0))
            return;
        webView.zoomFactor = wanted;
    }

    function printPage(destination) {
        const path = String(destination);
        if (path.length === 0) {
            root.printFinished("", false);
            return;
        }
        webView.printToPdf(path);
    }

    // The engine's own render of the page area, grabbed from the scene the
    // view is drawn in: the web view alone, so nothing Omaweb draws over the
    // page is in it, at the pixel density the reader sees it at.
    function capturePage(destination) {
        const path = String(destination);
        // Grabbed at the item's own size, which the scene renders at the
        // window's pixel density.
        const grabbing = path.length > 0 && webView.width > 0 && webView.height > 0
              && webView.grabToImage(function (result) {
                  root.pageCaptured(path, result.saveToFile(path), "");
              });
        if (!grabbing)
            root.pageCaptured(path, false, "");
    }

    // The whole page, a screenful at a time. A view draws only what fits in
    // it, so the page is scrolled to each part in turn, the part grabbed, and
    // the parts joined. What the page fixes to the viewport would be in every
    // part, so after the first it is hidden. What it makes sticky would stick
    // to every part it is scrolled past, and is laid out where it sits in the
    // page instead, which takes the same room. Both are put back, and the page
    // scrolled to where the reader left it, once the last part is in.
    // The page's own scripts see the scroll, as they would the reader's. The
    // bookkeeping lives in the application world, where the page cannot reach
    // it. A page taller than a screenshot holds is refused before anything
    // moves, rather than cut short.
    property var fullCapture: null
    readonly property string fullCaptureMeasureSnippet: `(() => {
        const state = { x: scrollX, y: scrollY, hidden: [], unstuck: [] };
        globalThis.__omawebFullCapture = state;
        for (const element of document.querySelectorAll("body *")) {
            if (getComputedStyle(element).position !== "sticky") continue;
            state.unstuck.push([element, element.style.getPropertyValue("position"),
                                element.style.getPropertyPriority("position")]);
            element.style.setProperty("position", "static", "important");
        }
        const root = document.scrollingElement || document.documentElement;
        return { height: root.scrollHeight, viewport: innerHeight };
    })()`
    function fullCaptureStepSnippet(top, hideFixed) {
        return `(() => {
            const state = globalThis.__omawebFullCapture;
            if (${hideFixed} && state.hidden.length === 0) {
                for (const element of document.querySelectorAll("body *")) {
                    const position = getComputedStyle(element).position;
                    if (position !== "fixed") continue;
                    state.hidden.push([element, element.style.getPropertyValue("visibility"),
                                       element.style.getPropertyPriority("visibility")]);
                    element.style.setProperty("visibility", "hidden", "important");
                }
            }
            scrollTo(state.x, ${top});
            return scrollY;
        })()`;
    }
    readonly property string fullCaptureRestoreSnippet: `(() => {
        const state = globalThis.__omawebFullCapture;
        if (!state) return;
        for (const [element, value, priority] of state.hidden)
            element.style.setProperty("visibility", value, priority);
        for (const [element, value, priority] of state.unstuck)
            element.style.setProperty("position", value, priority);
        scrollTo(state.x, state.y);
        delete globalThis.__omawebFullCapture;
    })()`

    // The page's frame for a scroll reaches the window's scene a little after
    // the page has scrolled, so each part waits this long before it is grabbed.
    Timer {
        id: fullCaptureSettle

        property var next: null

        interval: 150
        onTriggered: {
            const next = fullCaptureSettle.next;
            fullCaptureSettle.next = null;
            if (next)
                next();
        }
    }

    function capturePageFully(destination) {
        root.captureWholePage(destination, null);
    }
    function windowPixelRatio() {
        const window = webView.Window.window;
        return window && window.devicePixelRatio > 0 ? window.devicePixelRatio : 1;
    }
    // `answer` hears how it went instead of the shell, for a capture an Agent
    // asked for, which the reader is not told about.
    function captureWholePage(destination, answer) {
        const path = String(destination);
        if (path.length === 0 || root.fullCapture || !(webView.width > 0 && webView.height > 0)) {
            if (answer)
                answer(path, false, "");
            else
                root.pageCaptured(path, false, "");
            return;
        }
        root.fullCapture = {
            "path": path,
            "strips": [],
            "scrolled": [],
            "tops": [],
            "answer": answer
        };
        webView.runJavaScript(root.fullCaptureMeasureSnippet, WebEngineScript.ApplicationWorld,
                              function (page) {
                                  if (!page || !(page.viewport > 0)) {
                                      root.finishFullCapture(false, "");
                                      return;
                                  }
                                  const capture = root.fullCapture;
                                  capture.height = page.height;
                                  capture.viewport = page.viewport;
                                  // Image pixels to a CSS pixel, zoom and density both.
                                  // The density is the window's, which a grab is drawn
                                  // at and which fractional scaling sets apart from
                                  // the screen's.
                                  const ratio = webView.zoomFactor * root.windowPixelRatio();
                                  const refusal = PageImages.heightRefusal(page.height, ratio);
                                  if (refusal.length > 0) {
                                      root.finishFullCapture(false, refusal);
                                      return;
                                  }
                                  capture.tops = PageImages.stripTops(page.height, page.viewport);
                                  root.captureFullStrip(0);
                              });
    }
    function captureFullStrip(index) {
        const capture = root.fullCapture;
        if (!capture)
            return;
        if (index >= capture.tops.length) {
            root.joinFullCapture();
            return;
        }
        webView.runJavaScript(root.fullCaptureStepSnippet(capture.tops[index], index > 0),
                              WebEngineScript.ApplicationWorld, function (scrolled) {
                                  fullCaptureSettle.next = function () {
                                      const strip = PageImages.reserveStrip();
                                      const grabbing = webView.grabToImage(function (result) {
                                          capture.strips.push(strip);
                                          capture.scrolled.push(Number(scrolled));
                                          if (result.saveToFile(strip))
                                              root.captureFullStrip(index + 1);
                                          else
                                              root.finishFullCapture(false, "");
                                      });
                                      if (!grabbing)
                                          root.finishFullCapture(false, "");
                                  };
                                  fullCaptureSettle.restart();
                              });
    }
    function joinFullCapture() {
        const capture = root.fullCapture;
        root.finishFullCapture(PageImages.join(capture.strips, capture.scrolled, capture.height,
                                               capture.viewport, capture.path), "");
    }
    function finishFullCapture(succeeded, reason) {
        const path = root.fullCapture ? root.fullCapture.path : "";
        const answer = root.fullCapture ? root.fullCapture.answer : null;
        // A capture that stopped part way leaves its strips behind; joining
        // nothing removes them.
        if (!succeeded && root.fullCapture && root.fullCapture.strips.length > 0)
            PageImages.join(root.fullCapture.strips, [], 0, 0, "");
        root.fullCapture = null;
        webView.runJavaScript(root.fullCaptureRestoreSnippet, WebEngineScript.ApplicationWorld,
                              function () {});
        if (answer)
            answer(path, succeeded, reason);
        else
            root.pageCaptured(path, succeeded, reason);
    }

    // Who a request came from, as the reader would recognise them. The engine
    // names the origin as a url, which JavaScript sees as a plain string with
    // no host to read off it, so the authority is taken from the string — the
    // host, and the port where there is one, because two development servers
    // on one host are two different sites.
    function originLabel(origin) {
        const address = String(origin);
        const scheme = address.indexOf("://");
        const authority = (scheme === -1 ? address : address.substring(scheme + 3)).split("/")[0];
        return authority.length > 0 ? authority : address;
    }

    function exitSiteFullscreen() {
        if (!root.siteFullscreenActive)
            return;
        root.siteFullscreenActive = false;
        root.siteFullscreenOrigin = "";
        webView.fullScreenCancelled();
    }
    // The desktop's media key, handed to the page. One of "play", "pause",
    // "playpause", "stop", "next" or "previous".
    function invokeMediaAction(command) {
        if (!webView)
            return;
        webView.runJavaScript("document.dispatchEvent(new Event(" + JSON.stringify(
                                  root.mediaKeyToken + String(command)) + "));",
                              WebEngineScript.ApplicationWorld);
    }

    function configureKeyboardNavigation(configuration) {
        keyboardNavigationHintModeActive = false;
        keyboardNavigationConfiguration = configuration;
        applyKeyboardNavigationConfiguration();
    }
    function applyKeyboardNavigationConfiguration() {
        if (!webView || !keyboardNavigationConfiguration.version)
            return;
        webView.runJavaScript("globalThis.__omawebKeyboardNavigation && "
                              + "globalThis.__omawebKeyboardNavigation.configure(" + JSON.stringify(
                                  root.pageKeyboardNavigationConfiguration()) + ");",
                              WebEngineScript.ApplicationWorld);
    }
    // Content blocking owns the Refusal tally for the document on show, so
    // this view says which document that is and keeps no count of its own.
    // Said again when the address changes without a load of its own: a load
    // that resolves to a redirect arrives somewhere else and the tally goes
    // with it, while a jump inside the document is the same document and
    // Content blocking carries its tally on.
    function announcePage(pageAddress) {
        if (root.contentBlocker)
            root.contentBlocker.showPage(root, root.spaceId, pageAddress, root.pageGeneration);
    }
    // The address the load on show set out from. The engine names a
    // document's first party by this address rather than by the one the load
    // arrived at, so the cookie policy is told both (ADR 0046). The address
    // the load asks for at its start, kept while it redirects and while the
    // document moves inside itself, and replaced by the next load's.
    property url loadSetOutFrom: root.currentUrl
    // Said when a load starts, and again for each redirect the load resolves
    // to, with the address it is arriving at.
    function announceDocument(arrivedAt) {
        if (root.engineCookiePolicy)
            root.engineCookiePolicy.showDocument(root, root.loadSetOutFrom, arrivedAt);
    }
    property bool cosmeticRulesInjected: false
    property int cosmeticRuleGeneration: 0
    property int cosmeticSurveyGeneration: 0
    // Whether the main frame has surveyed itself since the load started. The
    // engine hands a frame the view's scripts when the frame is created, and
    // the first main frame of a renderer process it has just started is
    // sometimes handed them only once its document has parsed, so the survey
    // script in it has run in nothing: seen in about one first navigation of
    // a view in three here, a cross-site redirect into a cold process, with
    // the subframe of the same document surveyed. An error page and the engine's
    // own viewers run none either. A document that has not reported by load
    // success is asked.
    property bool documentSurveyed: false
    // Whether any frame of this document has been given generic rules, so a
    // frame that is no longer to carry them can be cleared without asking
    // every frame every time. Set at the first injection and reset by the
    // next document.
    property bool genericCosmeticRulesInjected: false
    readonly property string controlAccentSheetId: "__omaweb_control_accent"

    // `accent-color` is inherited, so naming it once on the root element
    // reaches every control on the page.
    //
    // `:where()` is what keeps this a fallback rather than an override. An
    // adopted sheet is ordered after every sheet the document carries of its
    // own, so it would win every tie on order. `:where(html)` has no
    // specificity at all, so a page naming an accent — on `html`, on `:root`,
    // or on the control itself — outranks this whatever the order turns out to
    // be.
    //
    // The colour is written out as components rather than as Qt's hex, which
    // puts alpha at the front where CSS reads it last.
    readonly property string controlAccentStyleSheet: {
        const accent = root.pageControlAccent;
        if (!accent || accent.a === 0)
            return "";
        const channel = value => Math.round(value * 255);
        const rgb = channel(accent.r) + " " + channel(accent.g) + " " + channel(accent.b);
        return ":where(html) { accent-color: rgb(" + rgb + "); }";
    }

    property var controlAccentScript: {
        const script = WebEngine.script();
        script.name = "Omaweb control accent";
        // Before the page paints, so no control is ever seen in the engine's
        // blue first. Subframes draw controls of their own and are their own
        // documents, so they need it too.
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.styleSheetSnippet(root.controlAccentSheetId,
                                                   root.controlAccentStyleSheet);
        return script;
    }

    onControlAccentScriptChanged: root.installUserScript(root.controlAccentScript.name,
                                                         root.controlAccentScript)

    // A theme the reader changes has to reach what is already open. The script
    // above answers for the next load; this answers for the page on show, and
    // the snippet replaces the rules in the sheet the document already adopted
    // rather than adopting a second one.
    onControlAccentStyleSheetChanged: {
        if (!root.completed)
            return;
        webView.runJavaScript(root.styleSheetSnippet(root.controlAccentSheetId,
                                                     root.controlAccentStyleSheet),
                              WebEngineScript.ApplicationWorld);
    }

    // The collection is written whole once, by its binding, while the view is
    // built, and edited a script at a time from then on. The engine takes a
    // whole assignment in as a clearing and one insertion per script, each a
    // message of its own to the renderer, and a document created between the
    // clearing and the last insertion runs none of the view's scripts. It
    // also keeps one observer of the view per assignment, each resending
    // every script to every new frame. Editing takes one script out and puts
    // its successor in, so the rest are never gone, and a script equal to the
    // one installed is left alone.
    //
    // The scripts' own change handlers are also fired while the component is
    // being built, for any sheet a creation property gives a value to, when
    // the collection's binding has not been evaluated yet. Until completion
    // the binding answers, and nothing here.
    property bool completed: false

    function installUserScript(name, script) {
        if (root.completed)
            root.replaceScript(webView.userScripts, name, script);
    }
    // One script by name, in the view's collection or the Engine profile's:
    // whatever carries the name goes, and `script`, if any, takes its place.
    function replaceScript(collection, name, script) {
        if (script && collection.contains(script))
            return;
        for (const installed of collection.find(name))
            collection.remove(installed);
        if (script)
            collection.insert(script);
    }

    // ---- the palette a page may follow ---------------------------------------
    //
    // A page that says so is given the shell's palette as custom properties on
    // its root element, so a site can be drawn in the reader's own theme rather
    // than in one it guessed at. Saying so is a `<meta name="omaweb-palette">`
    // in the document: the palette is the reader's to reveal, and which theme
    // they run is a fact about them a page has no other way to learn, so a
    // page learns nothing unless it asks in its markup where the reader can
    // see the asking.
    //
    // `:where(html)` as the accent above: no specificity, so the page's own
    // definition of any of these names outranks the shell's.
    readonly property string pagePaletteSheetId: "__omaweb_palette"
    property var pagePalette: null

    readonly property string pagePaletteStyleSheet: {
        const palette = root.pagePalette;
        if (!palette)
            return "";
        const rgb = colour => Math.round(colour.r * 255) + " " + Math.round(colour.g * 255) + " "
                              + Math.round(colour.b * 255);
        // The shell's palette names its colours as strings; a colour either way.
        let rules = "";
        for (const role of ["bg", "sidebar", "fg", "accent", "urgent", "muted"]) {
            if (!palette[role])
                continue;
            const colour = Qt.color(palette[role]);
            if (colour.valid && colour.a > 0)
                rules += "--omaweb-" + role + ": rgb(" + rgb(colour) + "); ";
        }
        return rules.length === 0 ? "" : ":where(html) { " + rules + "}";
    }

    // The sheet is adopted the moment the meta is parsed, which is before the
    // body exists, so the page never paints in a palette it did not want. A
    // document keeps nothing of the palette while nobody has asked, and the
    // watch ends with the parse: the ask is markup, so a page that has not
    // made it by then is one that is not making it.
    function pagePaletteSnippet(css) {
        return "(() => {" + "const asked = () => document.head"
                + " && document.head.querySelector('meta[name=\"omaweb-palette\"]') !== null;"
                + "const apply = () => " + root.styleSheetSnippet(root.pagePaletteSheetId, css)
                + ";" + "if (asked()) { apply(); return; }"
                + "if (document.readyState !== 'loading') return;"
                + "const watch = new MutationObserver(() => {" + "if (!asked()) return;"
                + "watch.disconnect();" + "apply();" + "});"
                + "watch.observe(document, { childList: true, subtree: true });"
                + "document.addEventListener('DOMContentLoaded', () => watch.disconnect(),"
                + " { once: true });" + "})()";
    }

    property var pagePaletteScript: {
        const script = WebEngine.script();
        script.name = "Omaweb page palette";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.pagePaletteSnippet(root.pagePaletteStyleSheet);
        return script;
    }

    onPagePaletteScriptChanged: root.installUserScript(root.pagePaletteScript.name,
                                                       root.pagePaletteScript)

    onPagePaletteStyleSheetChanged: {
        if (!root.completed)
            return;
        webView.runJavaScript(root.pagePaletteSnippet(root.pagePaletteStyleSheet),
                              WebEngineScript.ApplicationWorld);
    }

    // ---- the page's own scrollbar ------------------------------------------
    //
    // The engine's scrollbar answers to nothing the theme says, so Omaweb hides
    // the one the document itself scrolls in and draws that bar for the shell
    // to place. What is hidden is only the viewport's: `scrollbar-width` on the
    // root element reaches the document's own scroller and is not inherited, so
    // every box inside the page keeps the bar the page gave it. Nothing here
    // colours those bars either: `scrollbar-color` is inherited, and Chromium
    // ignores a box's `::-webkit-scrollbar` rules once it has one, so a theme
    // colour on the root would replace the bars a site such as Jira draws for
    // its own panels.
    //
    // `:where(html)` for the same reason the accent uses it: no specificity, so
    // a page that names the property outranks Omaweb and keeps the bar it drew
    // for itself.
    readonly property string pageScrollbarSheetId: "__omaweb_scrollbars"
    readonly property string pageScrollbarStyleSheet: ":where(html) { scrollbar-width: none; }"

    property var pageScrollbarScript: {
        const script = WebEngine.script();
        script.name = "Omaweb page scrollbar";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        // The document's own scroller only. A subframe is its own document with
        // its own scroller, and the shell draws one bar for the page it is
        // showing rather than one per frame.
        script.runsOnSubFrames = false;
        script.sourceCode = root.styleSheetSnippet(root.pageScrollbarSheetId,
                                                   root.pageScrollbarStyleSheet);
        return script;
    }

    property var pageScrollReportScript: {
        const script = WebEngine.script();
        script.name = "Omaweb page scroll";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = root.pageScrollReportSource;
        return script;
    }

    onPageScrollbarScriptChanged: root.installUserScript(root.pageScrollbarScript.name,
                                                         root.pageScrollbarScript)

    // How a page reports a fact to the shell. The engine hands out no channel
    // of its own, so the report goes over the console, and the console is the
    // page's: anything written there in the page's world the page can read,
    // patch, or write itself. So the scripts that report run in the
    // application world, where the page's `console` is not theirs, and the
    // one that has to run in the page's world binds the console before the
    // page runs. Each report is sealed with a name drawn once per view that
    // the page never sees, so a page shouting the shell's prefix into its own
    // console is not believed. The level is the one an inspector hides by
    // default, so a reader debugging their own page does not read the shell's
    // traffic between their own lines. The keyboard navigation script's hint
    // mode report is the one line still sent unsealed, from the shared script
    // in `src/engine/api`.
    readonly property string reportHead: "__omaweb_"
    readonly property string reportToken: root.drawnToken()
    // A name no page can guess. It starts with a letter, so it can be an
    // element's id and a selector for one.
    function drawnToken() {
        let drawn = String.fromCharCode(97 + Math.floor(Math.random() * 26));
        for (let part = 0; part < 3; ++part)
            drawn += Math.random().toString(36).slice(2);
        return drawn;
    }
    readonly property string reportSeal: "__" + root.reportToken

    // `report` is declared for the source that follows, in a scope of its own:
    // scripts in one world share a global scope, and a second declaration
    // there would be a syntax error that took the script with it.
    function reportSnippet() {
        return "const report = (() => {" + "const say = console.debug.bind(console);"
                + "const head = " + JSON.stringify(root.reportHead) + ";" + "const seal = "
                + JSON.stringify(root.reportSeal) + ";"
                + "return (channel, payload) => say(head + channel + seal"
                + " + (payload === undefined ? '' : JSON.stringify(payload)));" + "})();";
    }

    function reporting(source) {
        return "(() => {" + root.reportSnippet() + source + "})();";
    }

    // The report a console message carries, or null for a line that is the
    // page's own.
    function pageReport(message) {
        if (!message.startsWith(root.reportHead))
            return null;
        const end = message.indexOf(root.reportSeal, root.reportHead.length);
        if (end < 0)
            return null;
        return {
            "channel": message.substring(root.reportHead.length, end),
            "body": message.substring(end + root.reportSeal.length)
        };
    }

    // Where the page stands in its own length, reported by the document rather
    // than measured from outside: the engine draws the page and only the page
    // knows how far it runs. Zero until a document says otherwise, which is the
    // honest answer for a view with nothing in it.
    property real pageScrollOffset: 0
    property real pageScrollLength: 0
    property real pageViewportLength: 0

    // Measured on the page's own scroll and resize, and once more on a timer
    // slow enough to cost nothing: a page that changes its own length without
    // scrolling or resizing — anything that loads in below the fold — would
    // otherwise leave the bar drawn for a length the document no longer has.
    // Reported only when the measurement moved, so the timer costs a page
    // that stands still nothing but the measuring.
    readonly property string pageScrollReportSource: "(() => {"
                                                     + "if (globalThis.__omawebScrollReport) return;"
                                                     + root.reportSnippet() + "let last = '';"
                                                     + "const send = () => {"
                                                     + "const root = document.documentElement;"
                                                     + "if (!root) return;" + "const measured = {"
                                                     + "offset: window.scrollY, length: root.scrollHeight, viewport: window.innerHeight};"
                                                     + "const encoded = JSON.stringify(measured);"
                                                     + "if (encoded === last) return;"
                                                     + "last = encoded;"
                                                     + "report('page_scroll', measured);" + "};"
                                                     + "globalThis.__omawebScrollReport = send;"
                                                     + "addEventListener('scroll', send, { passive: true });"
                                                     + "addEventListener('resize', send, { passive: true });"
                                                     + "addEventListener('load', send);"
                                                     + "setInterval(send, 1000);" + "send();"
                                                     + "})()"

    // The shell drives the page from the bar it drew. Asked for in the
    // document's own units, which are what it reported.
    function scrollPageTo(offset) {
        webView.runJavaScript("window.scrollTo(0," + Math.round(offset) + ")");
    }

    function readPageScroll(text) {
        try {
            const report = JSON.parse(text);
            root.pageScrollOffset = Number(report.offset) || 0;
            root.pageScrollLength = Number(report.length) || 0;
            root.pageViewportLength = Number(report.viewport) || 0;
        } catch (error) {
            root.pageScrollOffset = 0;
            root.pageScrollLength = 0;
            root.pageViewportLength = 0;
        }
    }

    // A page that goes away takes its measurements with it, so the bar is not
    // drawn for the length of the document before it while the next one loads.
    function forgetPageScroll() {
        root.pageScrollOffset = 0;
        root.pageScrollLength = 0;
        root.pageViewportLength = 0;
    }

    readonly property string cosmeticSheetId: "__omaweb_content_blocking"
    readonly property string genericCosmeticSheetId: "__omaweb_content_blocking_generic"

    // The browser's own styling is not the page's inline style, but a <style>
    // element carrying it is indistinguishable from one: a page that sends
    // `default-src 'self'` refuses the element's content, and the scrollbar
    // stays drawn twice, the controls stay Chromium blue and the hiding rules
    // hide nothing. So the sheet is constructed rather than written into the
    // document, which is the same route an extension takes and is outside what
    // a page's policy governs.
    //
    // A constructed sheet also needs no element to hang from, so there is
    // nothing to wait for: the document exists before the parser has produced
    // even an <html> element, which is where this runs. Re-application into a
    // document that is already open finds the sheet it adopted before and
    // replaces the rules in it, rather than adopting a second one.
    //
    // The sheet is found by a mark on the sheet itself because a document
    // keeps no names for the sheets it adopts. Every snippet here runs in
    // Omaweb's world, and a mark set there is a property of that world's
    // object for the sheet: the page shares the sheet and its rules, but its
    // own object for it carries no mark. An empty sheet is not worth
    // adopting, so nothing is adopted until there are rules to carry, and a
    // page that drops the sheet from the list gets it back on the next
    // application. The rules are written every time rather than only when they
    // differ from what was sent last: what a sheet carries is the page's to
    // change, and the value last sent is no answer to what it carries now.
    function styleSheetSnippet(sheetId, css) {
        return root.sheetSnippet(sheetId, css, "if (css.length === 0) return;",
                                 "sheet.replaceSync(css);");
    }

    // A late survey adds to what the sheet carries rather than replacing it:
    // what the first survey hid stays hidden. The rules are parsed apart
    // first, because a sheet takes one rule per insertion.
    function appendStyleSheetSnippet(sheetId, css) {
        return root.sheetSnippet(sheetId, css, "", "const parsed = new CSSStyleSheet();"
                                 + "parsed.replaceSync(css);"
                                 + "for (const rule of parsed.cssRules) "
                                 + "sheet.insertRule(rule.cssText, sheet.cssRules.length);");
    }

    // The sheet found or adopted, `withoutSheet` run before one would be
    // adopted, and `withSheet` run on it.
    function sheetSnippet(sheetId, css, withoutSheet, withSheet) {
        return "(() => {" + "const id = " + JSON.stringify(sheetId) + ";" + "const css = "
                + JSON.stringify(css) + ";" + "const adopted = document.adoptedStyleSheets;"
                + "let sheet = adopted.find(candidate => candidate.omawebSheetId === id);"
                + "if (!sheet) {" + withoutSheet + "sheet = new CSSStyleSheet();"
                + "sheet.omawebSheetId = id;"
                + "document.adoptedStyleSheets = [...adopted, sheet];" + "}" + withSheet + "})()";
    }

    // A scriptlet is a function from the vendored uBlock Origin library that a
    // `##+js(...)` rule names and supplies arguments for; the engine returns
    // the library's source for it together with the call. It runs in the
    // page's own world because that is the point — the code it neutralises is
    // the page's — but in a scope of its own, so the names it declares are not
    // the page's to see.
    //
    // `scriptletGlobals` is the one name the library expects its host to
    // supply: uBlock Origin passes its own extension's origin, a logging
    // channel, and a cache of the sandbox it builds. Omaweb passes an empty
    // object, which is what says "no web-accessible resources, no logging
    // channel" — the library reads it defensively and builds the rest itself.
    function scriptletSnippet(source) {
        if (source.length === 0)
            return "";
        return "(() => {\nconst scriptletGlobals = {};\n" + source + "\n})();\n";
    }

    // Hiding rules have to be in the document before its own markup renders,
    // or the ads they cover appear and then vanish; a scriptlet has to be
    // there before the page's first script, or the anti-adblock check it
    // neutralises has already run. Document creation is the only injection
    // point early enough for either, and the scripts have to be rebuilt for each
    // navigation because both depend on the host being loaded.
    //
    // It is installed on the Engine profile, not on the view, and matched to
    // its origin by the metadata header the engine reads (ADR 0048): a
    // navigation to another site creates its frame before the view hears of
    // the navigation, and a frame is handed the view's scripts only as it is
    // created, whereas the Engine profile's reach every renderer process
    // ahead of any document. Installed at the navigation request, which is
    // raised for a redirect with the address the load is arriving at and for
    // a reload the load-started report is not raised for. The origins
    // installed longest ago go once there are more than the limit; one left
    // stale by a rule or site change is replaced by the next navigation to
    // it, before any document there is created.
    //
    // The stylesheet and the scriptlets are two scripts, because the sheet is
    // adopted in Omaweb's world and a scriptlet runs in the page's.
    readonly property string blockingScriptNamePrefix: "Omaweb content blocking "
    readonly property string blockingSheetNamePrefix: "Omaweb cosmetic sheet "
    readonly property int originScriptLimit: 16
    // The pattern the engine matches against the document's address, which
    // it spells without the scheme's default port.
    function originScriptPattern(url) {
        return root.originAddress(url).replace(/^(http:\/\/.*):80$/, "$1").replace(
                    /^(https:\/\/.*):443$/, "$1") + "/*";
    }
    function installBlockingScript(url) {
        if (!contentBlocker)
            return;
        const css = contentBlocker.cosmeticStyleSheet(url);
        const scriptlets = contentBlocker.scriptletSource(url);
        const pattern = root.originScriptPattern(url);
        // The stylesheet is a script of its own and goes first: hiding what
        // the page is about to render does not depend on a scriptlet, and a
        // scriptlet that throws cannot take the hiding with it.
        root.installOriginScript(root.blockingSheetNamePrefix, pattern,
                                 WebEngineScript.ApplicationWorld, css.length > 0
                                 ? root.styleSheetSnippet(root.cosmeticSheetId, css) : "");
        root.installOriginScript(root.blockingScriptNamePrefix, pattern, WebEngineScript.MainWorld,
                                 root.scriptletSnippet(scriptlets));
        // The document about to be created carries whatever these scripts add
        // and nothing else, so what the last one had is no longer there.
        root.cosmeticRulesInjected = css.length > 0;
    }
    function installOriginScript(prefix, pattern, world, source) {
        const name = prefix + pattern;
        const scripts = webView.profile.userScripts;
        let script = null;
        if (source.length > 0) {
            script = WebEngine.script();
            script.name = name;
            script.injectionPoint = WebEngineScript.DocumentCreation;
            script.worldId = world;
            script.runsOnSubFrames = false;
            script.sourceCode = "// ==UserScript==\n// @include " + pattern
                    + "\n// ==/UserScript==\n" + source;
        }
        root.replaceScript(scripts, name, script);
        const installed = scripts.collection.filter(each => each.name.startsWith(prefix));
        while (installed.length > root.originScriptLimit)
            scripts.remove(installed.shift());
    }

    // Re-application into a document that is already open, for a rule set or a
    // per-site decision that changed under it. A fresh load takes the document
    // creation path above instead. Only the stylesheet is re-applied: a
    // scriptlet that missed the page's own scripts has nothing left to
    // intercept, and one already run cannot be taken back, so both directions
    // wait for the next navigation.
    function applyCosmeticRules() {
        if (!contentBlocker || loading)
            return;
        const css = contentBlocker.cosmeticStyleSheet(currentUrl);
        // With no cosmetic rules for this site there is nothing to add and, if
        // nothing was ever added, nothing to clear either — so skip the script.
        if (css.length === 0 && !cosmeticRulesInjected)
            return;
        cosmeticRulesInjected = css.length > 0;
        webView.runJavaScript(root.styleSheetSnippet(root.cosmeticSheetId, css),
                              WebEngineScript.ApplicationWorld);
    }

    // ---- the reader's own styles ------------------------------------------
    //
    // The reader's CSS for a site (`SiteStyles`), or null where their styles
    // do not apply, as in an Agent Space. A style is the reader's, not Content
    // blocking's, so it rides a sheet and a script of its own, which no
    // per-site blocking decision reaches. It goes in as the cosmetic sheet
    // does, and for the same reasons: constructed rather than written into the
    // document, so a page's policy cannot refuse it, and installed on the
    // Engine profile for the page's origin at the navigation request, so it is
    // in the document before the page renders.
    property var siteStyles: null
    readonly property string siteStyleSheetId: "__omaweb_site_style"
    readonly property string siteStyleScriptNamePrefix: "Omaweb site style "
    // Whether the document on show may carry a sheet, so a style removed
    // while it is open is cleared from it, and a page that never had one is
    // not sent a script to clear nothing. It is set before the document
    // exists, and only cleared once a clearing has been sent, since a
    // navigation that turns out to be a download leaves the page on show.
    property bool siteStyleInjected: false
    // The address the main frame is navigating to, until its load ends, so a
    // style saved while the load runs reaches the document being made.
    property url siteStyleNavigation: ""

    function isWebAddress(url) {
        const scheme = String(url).split(":")[0].toLowerCase();
        return scheme === "http" || scheme === "https";
    }

    function siteStyleSheet(url) {
        return root.siteStyles ? root.siteStyles.styleSheetShowing(url, root.previewedHidden) : "";
    }
    function installSiteStyleScript(url) {
        const css = root.siteStyleSheet(url);
        root.installOriginScript(root.siteStyleScriptNamePrefix, root.originScriptPattern(url),
                                 WebEngineScript.ApplicationWorld, css.length > 0
                                 ? root.styleSheetSnippet(root.siteStyleSheetId, css) : "");
        return css;
    }
    // The open document takes the sheet as it stands.
    function applySiteStyle() {
        const css = root.siteStyleSheet(root.currentUrl);
        if (css.length === 0 && !root.siteStyleInjected)
            return;
        root.siteStyleInjected = css.length > 0;
        webView.runJavaScript(root.styleSheetSnippet(root.siteStyleSheetId, css),
                              WebEngineScript.ApplicationWorld);
    }
    // A changed sheet reaches the open document, the next one the page's
    // origin creates, and the one a load under way is making.
    function restyleSite() {
        // A navigation that became a download ended no load, so its address
        // counts only while one runs.
        for (const url of [root.currentUrl, root.loading ? root.siteStyleNavigation : ""]) {
            if (root.isWebAddress(url))
                root.installSiteStyleScript(url);
        }
        root.applySiteStyle();
    }
    onSiteStylesChanged: root.restyleSite()

    Connections {
        target: root.siteStyles
        ignoreUnknownSignals: true
        function onChanged() {
            root.restyleSite();
        }
    }

    // ---- the Site style picker ----------------------------------------------
    //
    // The Site style panel's picker (`site-style-picker.js`), run in the
    // application world while the reader picks. It reports what is picked as
    // `pick`: its `selector`, how many elements it matches (`count`), how far
    // it is widened (`level`, of `levels`) and whether a typed selector parses
    // (`valid`). Enter in the page, or `hidePick`, hands the selector over as
    // `pickHidden`; Escape, a navigation or `stopPicking` ends it.
    property bool picking: false
    property var pick: ({})
    // The colour the highlight is drawn in: the window's accent, which a page's
    // own controls take too.
    readonly property color siteStylePickerAccent: root.pageControlAccent.a > 0
                                                   ? root.pageControlAccent : "#7c6cff"
    signal pickHidden(string selector)

    function pickerCall(call) {
        webView.runJavaScript(
                    "globalThis.__omawebSiteStylePicker && globalThis.__omawebSiteStylePicker."
                    + call + ";", WebEngineScript.ApplicationWorld);
    }
    function startPicking() {
        root.pick = ({});
        root.picking = true;
        webView.runJavaScript(root.reporting("globalThis.__omawebSiteStyleAccent = "
                                             + JSON.stringify(String(root.siteStylePickerAccent))
                                             + ";" + QtPageScripts.siteStylePicker),
                              WebEngineScript.ApplicationWorld);
    }
    // Told to the page whatever `picking` says, so a picker the shell lost
    // track of is never left taking the page's clicks.
    function stopPicking() {
        root.picking = false;
        root.pickerCall("stop(false)");
    }
    function movePick(direction) {
        root.pickerCall("move(" + JSON.stringify(String(direction)) + ")");
    }
    function widenPick(level) {
        root.pickerCall("widen(" + Number(level) + ")");
    }
    function setPickSelector(text) {
        root.pickerCall("select(" + JSON.stringify(String(text)) + ")");
    }
    function hidePick() {
        root.pickerCall("hide()");
    }
    // How many elements each selector the panel lists matches on the page, by
    // selector, as of the last `countHidden`. One that does not parse
    // matches none.
    property var hiddenCounts: ({})
    function countHidden(selectors) {
        const list = Array.from(selectors, String);
        webView.runJavaScript("(" + JSON.stringify(list) + ").reduce((counts, selector) => {"
                              + "try { counts[selector] = document.querySelectorAll(selector).length; }"
                              + "catch (error) { counts[selector] = 0; } return counts; }, {})",
                              WebEngineScript.ApplicationWorld, function (counts) {
                                  root.hiddenCounts = counts || ({});
                              });
    }
    // The hides the reader is previewing: the page is drawn without them, and
    // what they hide is outlined.
    property var previewedHidden: []
    readonly property string siteStylePreviewSheetId: "__omaweb_site_style_preview"
    function previewHidden(selector, on) {
        const others = root.previewedHidden.filter(each => each !== String(selector));
        root.previewedHidden = on ? others.concat([String(selector)]) : others;
        root.applySiteStyle();
        const outline = root.previewedHidden.map(each => each + " { outline: 2px dashed " + String(
                                                             root.siteStylePickerAccent)
                                                         + " !important; outline-offset: 2px !important; }");
        webView.runJavaScript(root.styleSheetSnippet(root.siteStylePreviewSheetId, outline.join(
                                                         "\n")), WebEngineScript.ApplicationWorld);
    }
    function pickerReported(channel, body) {
        if (!root.picking)
            return;
        if (channel === "site_style_pick") {
            try {
                root.pick = JSON.parse(body);
            } catch (error) {
                root.pick = ({});
            }
        } else if (channel === "site_style_hide") {
            root.picking = false;
            try {
                root.pickHidden(String(JSON.parse(body).selector));
            } catch (error) {}
        } else if (channel === "site_style_stop") {
            root.picking = false;
        }
    }
    // The generic rules are the ones written against no particular site, and
    // sending all of them cost a 617 KB stylesheet on every page. Each frame
    // reports the classes and ids it actually carries, and only the generic
    // rules those could trigger come back. A frame with a $generichide
    // exception is answered with nothing and told to stop reporting.
    //
    // A frame surveys itself as soon as its DOM is parsed, from a script of
    // its own, rather than being asked once its load is over: a detection
    // page inserts its bait during the load and measures it as soon as the
    // bait's own images have settled, which is before the load event, and a
    // survey that waits for the load loses to it. The survey goes on
    // watching the document afterwards, because an ad slot a script fills in
    // later carries a class no survey has seen. The watch reports only names
    // the frame has not been asked about, and stops after the limit below.
    // The first new names go out on the next task, for the same detection
    // page; whatever appears within the interval after a report is held for
    // one more, so a page that churns its DOM pays at most one round trip per
    // interval and a page that adds nothing new pays nothing. The reports
    // come back as page reports do, and each names the frame's address,
    // because a report says nothing about which frame spoke; two frames at
    // one address get the same answer, which is the answer either would have
    // got.
    //
    // The survey and its watch run in the application world, as the
    // reporting scripts do, so a page that replaces `MutationObserver` in its
    // own world, as a page hiding from a content blocker does, takes nothing
    // away from them. The stylesheets are adopted from there too: the page
    // sees the sheets and their rules, and not Omaweb's mark on them.
    property int lateCosmeticSurveyLimit: 32
    property int lateCosmeticSurveyInterval: 100

    function forEachFrame(frame, act) {
        act(frame);
        for (let index = 0; index < frame.children.length; ++index)
            root.forEachFrame(frame.children[index], act);
    }
    // A frame's runJavaScript is overloaded and needs the callback to pick one.
    function runInFrameApplicationWorld(frame, script) {
        frame.runJavaScript(script, WebEngineScript.ApplicationWorld, function () {});
    }
    // The survey of the whole document, either posted to the adapter or
    // returned to a caller, and the watch that follows it. A survey that runs
    // again, for rules that changed under the document, starts the watch over:
    // every name is fresh again to the new rules.
    function cosmeticSurveySnippet(post) {
        const deliver = post ? "report('cosmetic_survey', survey);" : "return survey;";
        const survey = "const classes = new Set(), ids = new Set();"
              + "for (const element of document.querySelectorAll('[class], [id]')) {"
              + "if (element.id) ids.add(element.id);"
              + "for (const name of element.classList) classes.add(name);" + "}"
              + "const watch = globalThis.__omawebCosmeticWatch ??= {};"
              + "watch.seen = new Set([...Array.from(classes, name => '.' + name),"
              + " ...Array.from(ids, name => '#' + name)]);"
              + "watch.fresh = { classes: [], ids: [] };" + "watch.surveys = 0;"
              + "watch.asked = -Infinity;" + "clearTimeout(watch.timer);" + "watch.timer = 0;"
              + "if (!watch.observer) {" + "const note = element => {"
              + "if (element.id && !watch.seen.has('#' + element.id)) {"
              + "watch.seen.add('#' + element.id);" + "watch.fresh.ids.push(element.id);" + "}"
              + "for (const name of element.classList) {"
              + "if (watch.seen.has('.' + name)) continue;" + "watch.seen.add('.' + name);"
              + "watch.fresh.classes.push(name);" + "}" + "};" + "const ask = () => {"
              + "watch.timer = 0;" + "watch.asked = performance.now();"
              + "const fresh = watch.fresh;" + "watch.fresh = { classes: [], ids: [] };"
              + "if (++watch.surveys >= " + root.lateCosmeticSurveyLimit
              + ") watch.observer.disconnect();" + "report('cosmetic_survey', {"
              + "url: location.href, classes: fresh.classes, ids: fresh.ids });" + "};"
              + "watch.observer = new MutationObserver(records => {"
              + "for (const record of records) {"
              + "if (record.type === 'attributes') { note(record.target); continue; }"
              + "for (const node of record.addedNodes) {"
              + "if (node.nodeType !== Node.ELEMENT_NODE) continue;" + "note(node);"
              + "for (const element of node.querySelectorAll('[class], [id]')) note(element);"
              + "}" + "}"
              + "if (watch.timer || !(watch.fresh.classes.length || watch.fresh.ids.length))"
              + " return;" + "watch.timer = setTimeout(ask, Math.max(0, watch.asked + "
              + root.lateCosmeticSurveyInterval + " - performance.now()));" + "});" + "}"
              + "if (document.documentElement) "
              + "watch.observer.observe(document.documentElement, { childList: true,"
              + " subtree: true, attributes: true, attributeFilter: ['class', 'id'] });"
              + "const survey = { url: location.href, whole: true,"
              + " classes: Array.from(classes), ids: Array.from(ids) };" + deliver;
        return root.reporting("return (() => {" + survey + "})();");
    }
    readonly property string stopCosmeticWatchSnippet:
        "globalThis.__omawebCosmeticWatch?.observer?.disconnect()"

    property var cosmeticSurveyScript: {
        const script = WebEngine.script();
        script.name = "Omaweb cosmetic survey";
        script.injectionPoint = WebEngineScript.DocumentReady;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.cosmeticSurveySnippet(true);
        return script;
    }

    // Procedural cosmetic rules (ADR 0052). Every frame asks for the rules of its own address as
    // its document is created, so a subframe from another site gets that site's rules, and the
    // answer loads the vendored matcher into the frame's application world only when there are
    // any. The matcher needs a DOM to search, so a rule applies as the document parses rather than
    // before it, and goes on applying for the life of the page.
    property var proceduralFiltersScript: {
        const script = WebEngine.script();
        script.name = "Omaweb procedural filters";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.reporting("report('procedural_filters', { url: location.href });");
        return script;
    }
    // Starts this frame's rules. `restart` replaces rules already running, for rules or a site
    // decision that changed under the document; without it a frame that already has its rules keeps
    // them. A frame left with none is told to stop, which undoes everything but what `:remove()`
    // took out. The page's site decides whether the frame's rules apply, as it decides for the
    // frame's requests.
    function applyProceduralRules(frame, restart) {
        const blocker = root.contentBlocker;
        const actions = blocker ? blocker.proceduralActions(frame.url, webView.url) : "[]";
        if (actions === "[]") {
            if (restart)
                root.runInFrameApplicationWorld(frame, "globalThis.__omawebProcedural?.stop();");
            return;
        }
        root.runInFrameApplicationWorld(frame, "if (!globalThis.__omawebProcedural) {\n"
                                        + blocker.proceduralFilterSource()
                                        + "\n}\nglobalThis.__omawebProcedural.start(" + actions
                                        + ", " + !restart + ");");
    }
    function readProceduralFilters(text) {
        let asked;
        try {
            asked = JSON.parse(text);
        } catch (error) {
            return;
        }
        if (!asked || !root.contentBlocker)
            return;
        const reported = String(Qt.resolvedUrl(String(asked.url)));
        root.forEachFrame(webView.mainFrame, function (frame) {
            if (String(frame.url) === reported)
                root.applyProceduralRules(frame, false);
        });
    }

    // The site stylesheet is verified in the survey's round trip. The page may
    // have dropped the sheet from `adoptedStyleSheets` since document creation.
    // Only the main frame has one: the site rules go in at document creation,
    // and that script runs in no subframe.
    function siteRepairSnippet(frame) {
        if (!frame.isMainFrame)
            return "";
        const css = root.contentBlocker.cosmeticStyleSheet(frame.url);
        const repair = css.length > 0 || cosmeticRulesInjected ? root.styleSheetSnippet(
                                                                     root.cosmeticSheetId, css)
                                                                 + ";" : "";
        root.cosmeticRulesInjected = css.length > 0;
        return repair;
    }
    // What takes a frame's generic rules back, and its watch with them.
    function clearGenericCosmeticRules(frame, siteRepair) {
        const clear = genericCosmeticRulesInjected ? root.styleSheetSnippet(
                                                         root.genericCosmeticSheetId, "") : "";
        if (siteRepair.length > 0 || clear.length > 0)
            root.runInFrameApplicationWorld(frame, siteRepair + clear);
        root.runInFrameApplicationWorld(frame, root.stopCosmeticWatchSnippet);
    }
    // What a frame reported: the whole document, which replaces what the frame
    // was given before, or the names that appeared since, which add to it.
    function answerCosmeticSurvey(frame, survey) {
        const blocker = root.contentBlocker;
        if (survey.whole && frame.isMainFrame)
            root.documentSurveyed = true;
        // A frame whose document was created before the view's scripts reached
        // it never asked for its procedural rules, so the survey asks for it.
        if (survey.whole)
            root.applyProceduralRules(frame, false);
        if (!blocker.cosmeticSurveyWanted(frame.url, webView.url)) {
            if (survey.whole)
                root.clearGenericCosmeticRules(frame, root.siteRepairSnippet(frame));
            return;
        }
        const css = blocker.genericCosmeticStyleSheet(frame.url, webView.url, survey.classes,
                                                      survey.ids);
        if (!survey.whole) {
            if (css.length > 0) {
                root.genericCosmeticRulesInjected = true;
                root.runInFrameApplicationWorld(frame, root.appendStyleSheetSnippet(
                                                    root.genericCosmeticSheetId, css));
            }
            return;
        }
        // An empty answer takes back what an earlier one gave, if any did.
        const repair = root.siteRepairSnippet(frame);
        const sheet = css.length > 0 || genericCosmeticRulesInjected ? root.styleSheetSnippet(
                                                                           root.genericCosmeticSheetId,
                                                                           css) : "";
        if (css.length > 0)
            root.genericCosmeticRulesInjected = true;
        if (repair.length > 0 || sheet.length > 0)
            root.runInFrameApplicationWorld(frame, repair + sheet);
    }
    function readCosmeticSurvey(text) {
        let survey;
        try {
            survey = JSON.parse(text);
        } catch (error) {
            return;
        }
        if (!survey || !root.contentBlocker || !Array.isArray(survey.classes) || !Array.isArray(
                    survey.ids))
            return;
        survey.classes = survey.classes.map(String);
        survey.ids = survey.ids.map(String);
        // The page writes its address the way the platform does, escaped, and
        // the view writes a URL the way Qt does; resolving the page's through
        // Qt gives the two one spelling. The main frame's is also held to the
        // address being loaded, because a document that replaces itself
        // reports after the next load has started and before its frame has
        // let go of its address.
        const reported = String(Qt.resolvedUrl(String(survey.url)));
        root.forEachFrame(webView.mainFrame, function (frame) {
            if (String(frame.url) !== reported)
                return;
            if (frame.isMainFrame && String(root.currentUrl) !== reported)
                return;
            root.answerCosmeticSurvey(frame, survey);
        });
    }
    // Rules or a site's own decision that changed under an open document: every
    // frame is surveyed again, because what it was given answers to rules that
    // are gone. Turning blocking off for a site has to take back what the
    // survey hid.
    function surveyGenericCosmeticRules() {
        const surveyGeneration = ++root.cosmeticSurveyGeneration;
        if (loading)
            return;
        if (!contentBlocker) {
            root.forEachFrame(webView.mainFrame, function (frame) {
                root.clearGenericCosmeticRules(frame, "");
            });
            return;
        }
        root.forEachFrame(webView.mainFrame, function (frame) {
            root.surveyFrameForGenericCosmeticRules(frame, surveyGeneration);
        });
    }
    function surveyFrameForGenericCosmeticRules(frame, surveyGeneration) {
        const blocker = root.contentBlocker;
        const surveyed = String(frame.url);
        const documentGeneration = root.pageGeneration;
        const ruleGeneration = root.cosmeticRuleGeneration;
        frame.runJavaScript(root.cosmeticSurveySnippet(false), WebEngineScript.ApplicationWorld,
                            function (survey) {
                                // The page can navigate away while the survey is in flight, and
                                // its classes say nothing about where the frame landed. A survey
                                // asked before the next change answers to rules that are gone.
                                const obsolete = root.loading || blocker !== root.contentBlocker
                                      || documentGeneration !== root.pageGeneration
                                      || ruleGeneration !== root.cosmeticRuleGeneration
                                      || surveyGeneration !== root.cosmeticSurveyGeneration ||
                                      !frame.isValid || surveyed !== String(frame.url);
                                if (!survey || obsolete)
                                    return;
                                root.answerCosmeticSurvey(frame, survey);
                            });
    }
    function checkForEditedFormState(callback) {
        webView.runJavaScript("(() => {"
                              + "for (const field of document.querySelectorAll('input, textarea')) {"
                              + "if (field.type === 'checkbox' || field.type === 'radio') {"
                              + "if (field.checked !== field.defaultChecked) return true;"
                              + "} else if (field.value !== field.defaultValue) return true;" + "}"
                              + "for (const option of document.querySelectorAll('select option')) {"
                              + "if (option.selected !== option.defaultSelected) return true;"
                              + "}" + "return Boolean(globalThis.__omawebContentEditableEdited);"
                              + "})()", WebEngineScript.ApplicationWorld, callback);
    }
    function acceptNewWindowRequest(request) {
        if (request)
            request.openIn(webView);
    }
    // The profile's extension manager, which the calls below are made on. A
    // test puts one with or without a call in its place, so a call the view
    // stops making shows whatever engine runs the test.
    property var extensionManager: webView.profile ? webView.profile.extensionManager : null
    // The engine moves a page an extension opened as a window of its own into
    // the browser's window (#694). The call is looked for when it is made rather
    // than probed at build time, since it is invokable and nothing here compiles
    // against it. Without it, the extension keeps a window that is now a tab.
    function showAsTab() {
        const extensions = root.extensionManager;
        if (extensions && typeof extensions.setPageIsTab === "function")
            extensions.setPageIsTab(webView);
    }
    // The engine answers an extension asking for the active tab with this page
    // from now on, rather than with the last page on show, which in a split or
    // a second window may be another (#961). Looked for when called, as
    // setPageIsTab is. Without it, the engine goes on guessing.
    function showAsActiveTab() {
        const extensions = root.extensionManager;
        if (extensions && typeof extensions.setSelectedPage === "function")
            extensions.setSelectedPage(webView);
    }
    function isAuxiliaryDestination(destination) {
        return destination === WebEngineNewWindowRequest.InNewDialog;
    }

    // A $popup rule is written against the windows a page opens, which is most
    // of them: a link that asks for a new tab counts, because that is how an
    // ad link opens. A background tab does not, because it takes a middle- or
    // ctrl-click to produce one and that is the user asking, not the page.
    function popupRefused(destination, requestedUrl) {
        return destination !== WebEngineNewWindowRequest.InNewBackgroundTab && root.contentBlocker
                && root.contentBlocker.shouldBlockPopup(requestedUrl, root.currentUrl,
                                                        root.spaceId);
    }

    // A Chromium profile is expensive and owns the Space's cache and cookie
    // store on disk. One per Space is correct; one per tab would have every
    // view contending for the same files. The window hands its Space profile
    // down as sharedProfile, so this one is built only for a view opened
    // without one, and only at the moment the view asks for it. It is built
    // from a prototype for the reason EngineProfile.qml gives.
    property Component ownProfileComponent: Component {
        WebEngineProfilePrototype {
            storageName: "omaweb-space"
            persistentStoragePath: root.profilePath
            cachePath: root.profilePath + "/cache"
            persistentCookiesPolicy: WebEngineProfile.ForcePersistentCookies
            httpCacheType: WebEngineProfile.DiskHttpCache
        }
    }
    // A plain object rather than a property: the view reads the profile from
    // here while creating it, and a QML property would make that read a
    // dependency of the write and report a binding loop.
    readonly property var ownProfileHolder: ({
                                                 instance: null
                                             })

    function resolvedProfile() {
        if (root.sharedProfile)
            return root.sharedProfile;
        const holder = root.ownProfileHolder;
        if (!holder.instance) {
            holder.instance = root.ownProfileComponent.createObject(root).instance();
            if (root.engineContentBlocker)
                root.engineContentBlocker.attachToProfile(holder.instance, root.spaceId);
        }
        return holder.instance;
    }

    Component.onCompleted: {
        root.completed = true;
        root.applyDarkeningColors();
        root.applyColorScheme(webView);
        // Written once more with what it already holds, which takes the
        // binding off it: a script that changes from here on is put in by
        // installUserScript, and the binding must not write the collection
        // whole again for it.
        webView.userScripts.collection = root.userScriptList();
        Qt.callLater(root.applyKeyboardNavigationConfiguration);
        root.announcePage(root.currentUrl);
    }

    onCurrentUrlChanged: root.announcePage(root.currentUrl)

    function takeChangedBlockingRules() {
        root.blockingRulesChangedSinceLoad = true;
        root.cosmeticRuleGeneration += 1;
        root.reapplyBlockingRules();
    }
    // Every frame surveyed again and its procedural rules restarted. During a
    // load neither happens, and the load's end does both.
    function reapplyBlockingRules() {
        root.surveyGenericCosmeticRules();
        if (!loading)
            root.forEachFrame(webView.mainFrame, function (frame) {
                root.applyProceduralRules(frame, true);
            });
    }

    Rectangle {
        objectName: "pageGround"
        anchors.fill: parent
        z: 1
        visible: root.awaitingPageFrame
        color: root.documentPainted ? root.coverGroundColor : root.pageBackgroundColor
    }
    // Over the colour while the page is awaited: the page as the window last
    // showed it.
    PageSnapshot {
        id: pageAsLeft
        anchors.fill: parent
        z: 2
        visible: root.awaitingPageFrame && held
    }

    Connections {
        target: root.contentBlocker
        ignoreUnknownSignals: true

        // Cosmetic rules change when the compiled rule set or a site's own
        // decision changes, so those are the only two that re-inject a
        // stylesheet. A refused request changes neither: doing it per refusal
        // cost a rule lookup and a script round trip hundreds of times over a
        // single page load, in every open tab at once.
        function onConfigurationChanged() {
            root.takeChangedBlockingRules();
        }

        function onRulesChanged() {
            root.takeChangedBlockingRules();
        }

        // Delivered to the view showing the page, so a batch for another view
        // is another view's.
        function onElementsRefused(view, addresses) {
            if (view === root)
                root.collapseRefusedElements(webView.mainFrame, addresses);
        }
    }

    // ---- the element a refusal leaves behind ----------------------------------
    //
    // Chromium draws an image whose request failed as a broken-image icon, so
    // a refusal on its own leaves a hole where the ad was, and a page measuring
    // its own bait reads the bait as shown. Content blocking delivers the
    // addresses it refused for the page on show, and this takes the elements
    // that asked for them out of the layout. The script only hides: what was
    // refused was decided in the core, and a request that failed any other way
    // is left as the engine draws it.
    //
    // Every frame, because the address says nothing about which frame's
    // element asked for it, and the page cannot reach into a frame of another
    // origin. In the application world, so a page that redefines what the
    // script leans on in its own world takes nothing away from it.
    //
    // The refused addresses stay with the document, because a request can be
    // made before its element is in the document: the preload scanner asks
    // for an image the parser has not reached yet. An element that settles
    // after the batch is checked against what was refused before it, on the
    // error a refusal fires and the load a substitute does. An element's own
    // addresses are the one it settled on and the one it was given, and a
    // media element's tracks besides; a substitute answers under the address
    // that was asked for, so the element still names it.
    function collapseSnippet(addresses) {
        return "(() => {" + "const first = !globalThis.__omawebRefused;"
                + "const refused = globalThis.__omawebRefused ??= new Set();"
                + "const asked = element => {"
                + "const addresses = [element.currentSrc, element.src, element.data];"
                + "for (const source of element.querySelectorAll('source')) "
                + "addresses.push(source.src);" + "return addresses;" + "};"
                + "const collapse = element => {"
                + "if (asked(element).some(address => address && refused.has(address))) "
                + "element.style.setProperty('display', 'none', 'important');" + "};"
                + "if (first) {"
                + "const settled = event => { if (event.target instanceof Element "
                + "&& event.target.matches('img, iframe, object, embed, video, audio')) "
                + "collapse(event.target); };" + "addEventListener('error', settled, true);"
                + "addEventListener('load', settled, true);" + "}" + "for (const address of "
                + JSON.stringify(addresses) + ") {"
                + "try { refused.add(new URL(address).href); } catch (error) {}" + "}"
                + "for (const element of document.querySelectorAll("
                + "'img, iframe, object, embed, video, audio')) collapse(element);" + "})()";
    }
    // A frame's runJavaScript is overloaded and needs the callback to pick one.
    function collapseRefusedElements(frame, addresses) {
        frame.runJavaScript(root.collapseSnippet(addresses), WebEngineScript.ApplicationWorld,
                            function () {});
        for (let index = 0; index < frame.children.length; ++index)
            root.collapseRefusedElements(frame.children[index], addresses);
    }

    readonly property string developerToolsSheetId: "__omaweb_developer_tools"

    // The palette arrives from the shell and may be empty until the theme has
    // loaded, so every colour read here names what to draw with instead.
    function paletteColor(source, name, fallback) {
        const value = source ? source[name] : undefined;
        return (value === undefined || String(value).length === 0) ? fallback : String(value);
    }

    function developerToolsColor(name, fallback) {
        return root.paletteColor(root.developerToolsColors, name, fallback);
    }

    function developerToolsSyntaxColor(name, fallback) {
        return root.paletteColor(root.developerToolsColors ? root.developerToolsColors.syntax : null,
                                 name, fallback);
    }

    // Qt writes a translucent colour's alpha first and CSS reads it last, so the
    // colour is handed to the frontend spelled out as rgba().
    function developerToolsCssColor(value) {
        const colour = Qt.color(value);
        return "rgba(" + Math.round(colour.r * 255) + ", " + Math.round(colour.g * 255) + ", "
                + Math.round(colour.b * 255) + ", " + colour.a + ")";
    }

    function developerToolsBackgroundColor() {
        return root.developerToolsColor("windowOpaque", String(root.pageBackgroundColor));
    }

    // The frontend ships a light face and a dark one and picks between them
    // from a setting Omaweb does not own. Which one is right here is a question
    // about Omaweb's own window, so it is answered from the window's colour and
    // the answer is written onto the frontend's root element.
    function developerToolsDark() {
        const surface = Qt.color(root.developerToolsBackgroundColor());
        return (0.2126 * surface.r + 0.7152 * surface.g + 0.0722 * surface.b) < 0.5;
    }

    // Chromium's inspector is a webpage, and its whole design system is custom
    // properties declared on that page's `:root`. Naming them again, later and
    // marked important, is the whole of the theming: no patched frontend, no
    // debugging protocol, and nothing that breaks when the frontend adds a
    // token Omaweb has never heard of.
    //
    // The theme names nine syntax colours and the frontend has twenty-odd
    // tokens, so several tokens share one: they are the constructs that read
    // alike, and a terminal palette has no more hues to tell them apart with.
    // An attribute's value is drawn as the string it is, which is what every
    // editor does and what keeps the inspector reading like the one beside it.
    function developerToolsTokens() {
        const text = root.developerToolsColor("text", "#f3f1fa");
        const muted = root.developerToolsColor("mutedText", "#aaa5b7");
        const body = root.developerToolsBackgroundColor();
        const panel = root.developerToolsColor("sidebarOpaque", body);
        const surface = root.developerToolsColor("surface", "#302e3d");
        const hover = root.developerToolsColor("surfaceHover", "#3d394e");
        const border = root.developerToolsColor("border", "#4a4658");
        const hairline = root.developerToolsCssColor(root.developerToolsColor("separator", border));
        const accent = root.developerToolsColor("accent", "#9b87ff");
        const urgent = root.developerToolsColor("urgent", "#e06c75");
        const keyword = root.developerToolsSyntaxColor("keyword", accent);
        const string = root.developerToolsSyntaxColor("string", text);
        const number = root.developerToolsSyntaxColor("number", text);
        const comment = root.developerToolsSyntaxColor("comment", muted);
        const tag = root.developerToolsSyntaxColor("tag", text);
        const attribute = root.developerToolsSyntaxColor("attribute", text);
        const variable = root.developerToolsSyntaxColor("variable", text);
        const method = root.developerToolsSyntaxColor("function", accent);
        const type = root.developerToolsSyntaxColor("type", text);
        const punctuation = root.developerToolsSyntaxColor("punctuation", muted);
        return {
            // The panel bodies, the toolbars above them, and the raised
            // surfaces the frontend stacks on top.
            "--sys-color-cdt-base-container": body,
            "--sys-color-cdt-base": panel,
            "--sys-color-base": panel,
            "--sys-color-base-container": panel,
            "--sys-color-header-container": panel,
            "--sys-color-base-container-elevated": surface,
            // Chromium's surface ladder is not a ladder of raised surfaces: it
            // is the panel's ground, tinted a little more at each step. Its
            // tables, headers and stripes are laid on the low rungs, so those
            // take the ground; the high rungs are cards, popovers and menus,
            // which the theme's surface raises.
            "--sys-color-surface": body,
            "--sys-color-surface1": body,
            "--sys-color-surface2": body,
            "--sys-color-surface3": surface,
            "--sys-color-surface4": surface,
            "--sys-color-surface5": surface,
            // A menu is raised on either face, but on its light one the
            // frontend takes it from `--sys-color-surface`, the ground.
            "--app-color-menu-background": surface,
            "--sys-color-surface-variant": hover,
            "--sys-color-neutral-container": surface,
            "--sys-color-omnibox-container": surface,
            "--sys-color-tonal-container": hover,
            // Type on all of them.
            "--sys-color-on-surface": text,
            "--sys-color-on-base": text,
            "--sys-color-on-tonal-container": text,
            "--sys-color-on-surface-subtle": muted,
            "--sys-color-on-surface-secondary": muted,
            "--sys-color-on-surface-primary": accent,
            // The rules inside a panel are Omaweb's own hairlines. The border
            // colour is a frame's, and between a table's columns it boxes
            // each one in.
            "--sys-color-divider": hairline,
            "--sys-color-divider-prominent": hairline,
            "--sys-color-divider-on-tonal-container": hairline,
            "--sys-color-on-base-divider": hairline,
            // The edges of controls are frames.
            "--sys-color-outline": border,
            "--sys-color-neutral-outline": border,
            "--sys-color-tonal-outline": border,
            // What the frontend picks out, and what it warns with.
            "--sys-color-primary": accent,
            "--sys-color-primary-bright": accent,
            "--sys-color-state-focus-ring": accent,
            "--sys-color-state-text-highlight": accent,
            "--sys-color-state-on-text-highlight": body,
            "--sys-color-state-hover-on-subtle": hover,
            "--sys-color-state-header-hover": hover,
            "--sys-color-inverse-surface": text,
            "--sys-color-inverse-on-surface": body,
            "--sys-color-error": urgent,
            "--sys-color-error-bright": urgent,
            "--sys-color-error-outline": urgent,
            "--sys-color-on-surface-error": urgent,
            "--sys-color-token-deleted": urgent,
            // Source, markup and stylesheets.
            "--sys-color-token-keyword": keyword,
            "--sys-color-token-atom": number,
            "--sys-color-token-pseudo-element": keyword,
            "--sys-color-token-string": string,
            "--sys-color-token-inserted": string,
            "--sys-color-token-number": number,
            "--sys-color-token-comment": comment,
            "--sys-color-token-meta": comment,
            "--sys-color-token-subtle": punctuation,
            "--sys-color-token-tag": tag,
            "--sys-color-token-attribute": attribute,
            "--sys-color-token-property": method,
            "--sys-color-token-attribute-value": string,
            "--sys-color-token-string-special": string,
            "--sys-color-token-variable": variable,
            "--sys-color-token-property-special": method,
            "--sys-color-token-definition": method,
            // A builtin is the language's own name rather than one the
            // document invented, so it reads with the keywords and not with
            // the identifiers around it.
            "--sys-color-token-builtin": keyword,
            "--sys-color-token-variable-special": method,
            "--sys-color-token-type": type
        };
    }

    // Chromium themes its own inspector through the palette underneath the
    // tokens rather than through the tokens themselves: the frontend links
    // `devtools://theme/colors.css`, which is the browser's own UI theme
    // rendered as a Material tonal ramp, and every one of its two hundred-odd
    // design tokens is a tone of that ramp. Naming only the tokens Omaweb knows
    // about leaves everything else — buttons, badges, selections, the panels
    // Omaweb has never heard of — in Chrome's blues and greys. So the ramp is
    // named too, and the tokens on top of it are the exceptions Omaweb is sure
    // about rather than the whole of the theming.
    //
    // A tone is a lightness: tone 0 is black and tone 100 is white, whatever
    // hue the family carries. So each family keeps its colour's hue and
    // saturation and takes its lightness from the tone.
    readonly property var developerToolsToneLadder: [0, 10, 15, 20, 25, 30, 35, 40, 50, 60, 70, 80,
        90, 94, 95, 98, 99, 100]

    function developerToolsTone(base, tone, saturationCeiling) {
        const colour = Qt.color(base);
        // A grey has no hue to keep, and Qt reports it as none rather than as
        // zero. Asking for a tone of it can only mean a grey of that lightness.
        const achromatic = colour.hslHue < 0;
        const hue = achromatic ? 0 : colour.hslHue;
        const saturation = achromatic ? 0 : Math.min(colour.hslSaturation, saturationCeiling === undefined
                                                     ? 1 : saturationCeiling);
        return String(Qt.hsla(hue, saturation, tone / 100, 1));
    }

    // Which of Omaweb's colours each of the frontend's palette families is a
    // ramp of. The neutrals carry the window's own tint and little more of it
    // than that, or every surface in the inspector would be tinted twice.
    function developerToolsRamps() {
        const accent = root.developerToolsColor("accent", "#9b87ff");
        const keyword = root.developerToolsSyntaxColor("keyword", accent);
        const window = root.developerToolsBackgroundColor();
        return {
            "neutral": [window, 0.08],
            "neutral-variant": [window, 0.12],
            "primary": [accent, undefined],
            "secondary": [accent, undefined],
            "tertiary": [keyword, undefined],
            "error": [root.developerToolsColor("urgent", "#e06c75"), undefined],
            "blue": [root.developerToolsSyntaxColor("function", accent), undefined],
            "green": [root.developerToolsSyntaxColor("string", accent), undefined],
            "yellow": [root.developerToolsSyntaxColor("number", accent), undefined],
            "orange": [root.developerToolsSyntaxColor("number", accent), undefined],
            "pink": [root.developerToolsSyntaxColor("tag", accent), undefined],
            "purple": [keyword, undefined],
            "indigo": [keyword, undefined],
            "cyan": [root.developerToolsSyntaxColor("type", accent), undefined]
        };
    }

    function developerToolsPaletteDeclarations() {
        const ramps = root.developerToolsRamps();
        let declarations = "";
        for (const family in ramps) {
            const base = ramps[family][0];
            const ceiling = ramps[family][1];
            for (const tone of root.developerToolsToneLadder) {
                declarations += "--ref-palette-" + family + tone + ":" + root.developerToolsTone(
                            base, tone, ceiling) + " !important;";
            }
        }
        return declarations;
    }

    function developerToolsStyleSheet() {
        const tokens = root.developerToolsTokens();
        let declarations = root.developerToolsPaletteDeclarations();
        for (const name in tokens)
            declarations += name + ":" + tokens[name] + " !important;";
        // The frontend names its type per platform, at a selector of its own
        // that an ordinary `:root` rule would lose to, so these are marked as
        // the rest are. Omaweb's whole interface is drawn in one family, and the
        // inspector docked inside it is part of that window: its panel labels
        // take the family too, not only the source it lists. The sizes stay the
        // frontend's own above, because its layout is built around them.
        const font = (root.developerToolsColors && root.developerToolsColors.font) || ({});
        const family = String(font.family || "");
        if (family.length > 0) {
            const quoted = JSON.stringify(family) + ", monospace";
            for (const name of ["--default-font-family", "--monospace-font-family",
                                "--source-code-font-family", "--report-font-family",
                                "--report-font-family-monospace"]) {
                declarations += name + ":" + quoted + " !important;";
            }
        }
        const size = parseInt(font.size, 10);
        if (!isNaN(size) && size > 0) {
            declarations += "--monospace-font-size:" + size + "px !important;";
            declarations += "--source-code-font-size:" + size + "px !important;";
        }
        return ":root{" + declarations + "}";
    }

    // The frontend's DOM tree draws every bracket, equals sign and quote in the
    // same colour as a tag's name, because one class carries both: the name is
    // a span inside the `<...>` the class wraps. An editor separates them, and
    // no design token can — only a rule can.
    //
    // Markup's delimiters take the type colour, which is where an editor puts
    // them: they are structure rather than content, but structure the language
    // itself defines, and drawn in the interface's quiet grey instead they
    // leave a tree of grey punctuation with a few coloured names floating in
    // it. Elsewhere in the frontend — source, stylesheets, the console — the
    // quiet grey is right and `--sys-color-token-subtle` still carries it.
    //
    // Those spans live in shadow trees, where a rule in the document cannot
    // reach them. So the frontend's own `attachShadow` is wrapped before any of
    // its scripts run, and every tree it opens from then on adopts one more
    // stylesheet. Nothing is rewritten and nothing is read back: the frontend
    // builds exactly what it would have built, in Omaweb's colours. The same
    // sheet carries the one rule about stacking that those trees need.
    function developerToolsShadowStyleSheet() {
        const delimiter = root.developerToolsSyntaxColor("type", root.developerToolsColor(
                                                             "mutedText", "#aaa5b7"));
        const tag = root.developerToolsSyntaxColor("tag", root.developerToolsColor("text",
                                                                                   "#f3f1fa"));
        return ".webkit-html-tag{color:" + delimiter + " !important}"
                + ".webkit-html-tag-name,.webkit-html-close-tag-name{color:" + tag + " !important}"
                + root.developerToolsHoverLayerRule();
    }

    // A button's hover is a layer the frontend draws over it, in a colour that
    // Chromium makes a tenth of white so the glyph shows through. The theme's
    // hover colour is solid, and over the glyph it leaves a bare disc where the
    // icon was. So the layer goes under what the button holds: the button
    // becomes a stacking context of its own, and the layer sits at its bottom.
    // Only the toolbar and icon buttons, where the layer is the whole fill:
    // another button's `::after` may be a badge or a ring that has to stay on top.
    function developerToolsHoverLayerRule() {
        const layered = "button.icon,button.only-icon,button.toolbar";
        return layered.split(",").map(selector => selector + "{isolation:isolate}" + selector
                                                  + "::after{z-index:-1}").join("");
    }

    function developerToolsShadowSnippet() {
        return "(() => {" + "const css = " + JSON.stringify(root.developerToolsShadowStyleSheet())
                + ";" + "const host = globalThis.__omawebDeveloperToolsShadow;"
                + "if (host) { host.sheet.replaceSync(css); return; }"
                + "if (typeof CSSStyleSheet !== 'function') return;" + "let sheet;"
                + "try { sheet = new CSSStyleSheet(); sheet.replaceSync(css); }"
                + "catch (error) { return; }"
                + "globalThis.__omawebDeveloperToolsShadow = { sheet: sheet };"
                + "const attachShadow = Element.prototype.attachShadow;"
                + "Element.prototype.attachShadow = function(options) {"
                + "const shadow = attachShadow.call(this, options);"
                + "try { shadow.adoptedStyleSheets = [...shadow.adoptedStyleSheets, sheet]; }"
                + "catch (error) {}" + "return shadow;" + "};" + "})();\n";
    }

    function developerToolsThemeSnippet() {
        return "(() => {" + "const element = document.documentElement;"
                + "if (element) element.classList.toggle('theme-with-dark-background', " + (
                    root.developerToolsDark() ? "true" : "false") + ");" + "})();\n"
                + root.developerToolsShadowSnippet() + root.styleSheetSnippet(
                    root.developerToolsSheetId, root.developerToolsStyleSheet());
    }

    // The frontend has to open in Omaweb's colours rather than arrive in
    // Chromium's and change, so the sheet is in the document before the
    // frontend's own scripts run. It is re-applied on a live theme change,
    // which is the only time the colours move under an open inspector.
    property var developerToolsThemeScript: {
        const script = WebEngine.script();
        script.name = "Omaweb developer tools theme";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.MainWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.developerToolsThemeSnippet();
        return script;
    }

    function applyDeveloperToolsTheme() {
        if (!root.developerToolsView)
            return;
        root.developerToolsView.runJavaScript(root.developerToolsThemeSnippet());
    }

    onDeveloperToolsColorsChanged: root.applyDeveloperToolsTheme()

    // Keys, clicks and focus are the document's in every world, so link hints
    // run in Omaweb's own, where the page cannot find their handle. What they
    // draw in the page is named by a token of this view's, not by Omaweb.
    // Not read-only: a test that drives the hints from the page names it.
    property string keyboardHintToken: root.drawnToken()
    function pageKeyboardNavigationConfiguration() {
        return Object.assign({}, root.keyboardNavigationConfiguration, {
                                 "elementToken": root.keyboardHintToken
                             });
    }
    property var keyboardNavigationScript: {
        const script = WebEngine.script();
        script.name = "Omaweb Keyboard navigation";
        script.injectionPoint = WebEngineScript.DocumentReady;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = root.keyboardNavigationScriptSource
                + "\nglobalThis.__omawebKeyboardNavigation && "
                + "globalThis.__omawebKeyboardNavigation.configure(" + JSON.stringify(
                    root.pageKeyboardNavigationConfiguration()) + ");";
        return script;
    }
    onKeyboardNavigationScriptChanged: root.installUserScript(root.keyboardNavigationScript.name,
                                                              root.keyboardNavigationScript)

    // When the document exists and when it has first painted. Chromium keeps
    // the outgoing page on show until the next one's first paint, so the
    // canvas matters from the moment that page's frames are the ones shown:
    // theme until the page has drawn something of its own, white after. The
    // engine does not hand either moment out, so the page reports them, the
    // paint through the timing entry Chromium records for it.
    property var documentPaintedScript: {
        const script = WebEngine.script();
        script.name = "Omaweb document painted";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = root.reporting(`
            report('document_created');
            // The white a page without a ground is written against. A page
            // that set none, html and body both transparent and no canvas of
            // its own choosing, gets it as a rule no page rule can lose to, so
            // it arrives in the page's own frames. A body that sets a ground
            // keeps spreading it to the canvas, and a root that sets one is
            // left alone. The page is asked again whenever an attribute of its
            // root or body changes, or a style sheet in its head does,
            // with the white taken off while it answers, so a ground the page
            // drops once it has drawn is given the white and one it sets later
            // is its own. A rule inserted through the CSSOM alone is not seen.
            const rule = document.createElement('style');
            rule.textContent = ':where(html) { background-color: white; }';
            const followGround = () => {
                const root = document.documentElement;
                const body = document.body;
                if (!root || !body) return;
                const white = rule.sheet && !rule.sheet.disabled;
                if (white) rule.sheet.disabled = true;
                const clear = (element) => {
                    const style = getComputedStyle(element);
                    return style.backgroundColor === 'rgba(0, 0, 0, 0)'
                        && style.backgroundImage === 'none';
                };
                const bare = clear(root) && clear(body)
                    && !getComputedStyle(root).colorScheme.includes('dark');
                if (bare && !rule.isConnected) (document.head || root).appendChild(rule);
                if (rule.sheet) rule.sheet.disabled = !bare;
            };
            document.addEventListener('DOMContentLoaded', () => {
                followGround();
                const watch = new MutationObserver(followGround);
                for (const element of [document.documentElement, document.body])
                    if (element) watch.observe(element, {attributes: true});
                // And whenever its style sheets change, which a sheet that
                // arrives over the network does only once it has loaded.
                if (document.head)
                    watch.observe(document.head, {childList: true, subtree: true,
                                                  characterData: true});
                document.addEventListener('load', (event) => {
                    if (event.target instanceof HTMLLinkElement) followGround();
                }, true);
            });
            let painted = false;
            // Any CSS colour as its red, green, blue and alpha, each of 255, by
            // having a canvas draw it: getComputedStyle hands back a modern
            // colour in its own space, oklch(0.21 0.006 285.9), lab(...),
            // color(srgb ...) and what color-mix() makes, space separated,
            // which Tailwind v4's palette writes. The canvas is a single pixel,
            // cleared each time so that the alpha is the colour's, made when the
            // first such colour is read, and a colour is resolved once. One it
            // cannot read is nothing, and never an error.
            let swatch = null;
            const resolved = new Map();
            const rgbaOf = (css) => {
                if (resolved.has(css)) return resolved.get(css);
                let rgba = null;
                try {
                    if (css.startsWith('rgb')) {
                        const parts = css.slice(css.indexOf('(') + 1, css.lastIndexOf(')'))
                                         .split(',').map(Number);
                        if (parts.length >= 3 && !parts.some(Number.isNaN))
                            rgba = [parts[0], parts[1], parts[2],
                                    parts.length > 3 ? parts[3] * 255 : 255];
                    }
                    if (!rgba) {
                        if (!swatch) {
                            const canvas = document.createElement('canvas');
                            canvas.width = canvas.height = 1;
                            swatch = canvas.getContext('2d', {willReadFrequently: true});
                        }
                        swatch.clearRect(0, 0, 1, 1);
                        // A colour the canvas does not understand leaves this standing.
                        swatch.fillStyle = '#010203';
                        swatch.fillStyle = css;
                        if (swatch.fillStyle !== '#010203') {
                            swatch.fillRect(0, 0, 1, 1);
                            const data = swatch.getImageData(0, 0, 1, 1).data;
                            rgba = [data[0], data[1], data[2], data[3]];
                        }
                    }
                } catch (error) {
                    rgba = null;
                }
                if (resolved.size > 500) resolved.clear();
                resolved.set(css, rgba);
                return rgba;
            };
            // The colour the page sits on, its root's or its body's, or the
            // canvas when neither has one of its own, as rgb() whatever space
            // the page wrote it in.
            const ground = () => {
                for (const element of [document.documentElement, document.body]) {
                    if (!element) continue;
                    const rgba = rgbaOf(getComputedStyle(element).backgroundColor);
                    if (rgba && rgba[3] > 0)
                        return 'rgb(' + rgba.slice(0, 3).map(Math.round).join(', ') + ')';
                }
                const scheme = getComputedStyle(document.documentElement).colorScheme;
                return /dark/.test(scheme) && !/light/.test(scheme) ? 'rgb(18, 18, 18)'
                                                                     : 'rgb(255, 255, 255)';
            };
            // The ground as the reader sees it, which is what decides whether
            // the page brings a dark theme of its own: the colour that most of
            // the window is drawn on. A grid of 5 by 5 points across the window
            // is read, each the first opaque background at or above whatever is
            // drawn there, or the canvas where there is none, and the middle
            // one by lightness is the ground. A translucent background, such as
            // a modal's backdrop, is see-through and is not the ground, and a
            // header, a footer or a rail that is dark on a white page, or a
            // card or a sidebar that is light on a dark one, is a few points of
            // the 25 and does not decide it. A theme on a wrapper element with
            // the root and the body transparent is found as well as one on the
            // body, which the ground function does not see. It reads colours as
            // written, so it does not read what the engine's darkening draws.
            const rgbOf = (css) => {
                const rgba = rgbaOf(css);
                return rgba && rgba[3] >= 252 ? rgba.slice(0, 3) : null;
            };
            const lumaOf = (rgb) => 0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2];
            const seenGround = () => {
                const behind = new Map();
                const backgroundOf = (el) => {
                    if (!behind.has(el))
                        behind.set(el, rgbOf(getComputedStyle(el).backgroundColor));
                    return behind.get(el);
                };
                const canvas = rgbOf(ground()) || [255, 255, 255];
                const samples = [];
                for (let row = 0; row < 5; row++) {
                    for (let column = 0; column < 5; column++) {
                        let found = null;
                        for (let el = document.elementFromPoint((column + 0.5) * innerWidth / 5,
                                                                (row + 0.5) * innerHeight / 5);
                             el && !found; el = el.parentElement)
                            found = backgroundOf(el);
                        samples.push(found || canvas);
                    }
                }
                samples.sort((a, b) => lumaOf(a) - lumaOf(b));
                return 'rgb(' + samples[12].join(', ') + ')';
            };
            // Watched only while the shell asks for it, which is while it is
            // darkening, so a reader who has the setting off pays for none of
            // it: no observer, no timer and no reading of styles. The shell
            // asks when a document is made with darkening on and when it goes
            // on for an open page, and says when it goes off. Said when the
            // ground changes, which a theme set by script after load, a style
            // sheet that arrives late and a switch in either direction all do.
            // A change to any attribute or to the tree asks again after a
            // short wait, since a page can set its theme with any of them.
            let watching = false;
            let lastOwnGround = '';
            let ownGroundTimer = 0;
            let ownGroundObserver = null;
            const reportOwnGround = () => {
                if (!watching || !document.documentElement) return;
                try {
                    const css = seenGround();
                    if (css === lastOwnGround) return;
                    lastOwnGround = css;
                    report('own_ground', css);
                } catch (error) {
                    // A page this cannot read stays darkened, as it was.
                }
            };
            const askOwnGround = () => {
                if (!watching || ownGroundTimer) return;
                ownGroundTimer = setTimeout(() => {
                    ownGroundTimer = 0;
                    requestAnimationFrame(reportOwnGround);
                }, 100);
            };
            const showAgain = (event) => {
                if (event.persisted) lastOwnGround = '';
                askOwnGround();
            };
            const beginWatching = () => {
                if (!watching) return;
                ownGroundObserver = new MutationObserver(askOwnGround);
                ownGroundObserver.observe(document, {
                    attributes: true, childList: true, subtree: true, characterData: true});
                askOwnGround();
            };
            globalThis.__omawebWatchGround = () => {
                if (watching) return;
                watching = true;
                lastOwnGround = '';
                document.addEventListener('load', askOwnGround, true);
                addEventListener('pageshow', showAgain);
                if (document.readyState === 'loading')
                    document.addEventListener('DOMContentLoaded', beginWatching, {once: true});
                else
                    beginWatching();
                report('ground_watch', 'on');
            };
            globalThis.__omawebUnwatchGround = () => {
                if (!watching) return;
                watching = false;
                clearTimeout(ownGroundTimer);
                ownGroundTimer = 0;
                if (ownGroundObserver) ownGroundObserver.disconnect();
                ownGroundObserver = null;
                document.removeEventListener('load', askOwnGround, true);
                removeEventListener('pageshow', showAgain);
                report('ground_watch', 'off');
            };
            // Asked for after a return of the window: says when the page has
            // made two frames, the second being one made after the call.
            globalThis.__omawebAfterFrame = () => requestAnimationFrame(
                () => requestAnimationFrame(() => report('frame_after_return')));
            const paint = () => {
                if (painted) return;
                painted = true;
                followGround();
                report('document_painted');
                report('page_ground', ground());
                askOwnGround();
            };
            // Said when the page is parsed and loaded as well, because a view
            // that is not drawing makes no paint to hang it on.
            document.addEventListener('DOMContentLoaded', () => report('page_ground', ground()));
            addEventListener('load', () => report('page_ground', ground()), {once: true});
            try {
                new PerformanceObserver(paint).observe({type: 'paint', buffered: true});
            } catch (error) {
                paint();
            }`);

        return script;
    }

    // A first-hand gesture on the page, reported once per document. Chromium
    // has its own record of user activation but does not hand it out, and the
    // shell needs it per origin rather than per page, so the page says so.
    property var userActivationScript: {
        const script = WebEngine.script();
        script.name = "Omaweb user activation";
        script.injectionPoint = WebEngineScript.DocumentReady;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = root.reporting(`
            let reported = false;
            const activated = () => {
                if (reported) return;
                reported = true;
                report('user_activation');
            };
            for (const name of ['pointerdown', 'keydown', 'touchstart'])
                document.addEventListener(name, activated, {capture: true, passive: true});`);

        return script;
    }

    // Whether media that can be heard is playing in a frame, for
    // `pageAudible`: an element playing, not muted and not at no volume. Every
    // frame reports for itself, an embedded video's included, under a random
    // identity, and a frame the page takes away reports that it stopped as it
    // goes. One whose process dies says nothing, and counts as playing until
    // the next document. Media events do not bubble, so the document hears an
    // element start in the capture phase and the element itself is asked
    // about every change after: one taken out of the document stops there,
    // out of the document's hearing.
    property var mediaPlayingScript: {
        const script = WebEngine.script();
        script.name = "Omaweb media playing";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.reporting(`
            const frame = Array.from(crypto.getRandomValues(new Uint32Array(4)),
                part => part.toString(36)).join('');
            const playing = new Set();
            const heard = element =>
                !element.paused && !element.ended && !element.muted && element.volume > 0;
            let reported = false;
            const tell = () => {
                if ((playing.size > 0) === reported) return;
                reported = playing.size > 0;
                report('media_playing', {frame, playing: reported});
            };
            const changed = event => {
                if (heard(event.target)) playing.add(event.target);
                else playing.delete(event.target);
                tell();
            };
            document.addEventListener('play', event => {
                if (!(event.target instanceof HTMLMediaElement)) return;
                for (const name of ['pause', 'ended', 'emptied', 'volumechange'])
                    event.target.addEventListener(name, changed, {passive: true});
                changed(event);
            }, {capture: true, passive: true});
            addEventListener('pagehide', () => {
                playing.clear();
                tell();
            });`);
        return script;
    }

    // What the page says it is playing, and the page's own answer to a media
    // key. The Media Session API is the page's statement about itself, and the
    // engine does not hand it out, so first-party script reads it and reports
    // it the way the other page facts here are reported.
    //
    // A page that registered its own handler for an action gets that handler
    // called, because the page knows what its next track is and Omaweb does
    // not. A page that registered none is answered by the element that is
    // sounding, which is what a video in a tab with no media session is.
    //
    // This one runs in the page's world, because the setters and the method
    // it wraps are the page's own and a wrapper in another world would see
    // none of the page's writes. It runs before the page does and keeps the
    // console it found.
    //
    // So it holds no global the page could find or call. A key arrives as an
    // event on the document whose type is drawn here and never given to the
    // page, and it is sent from Omaweb's own world, where a page that wraps
    // `dispatchEvent` or `Event` sees nothing of it.
    readonly property string mediaKeyToken: root.drawnToken()
    property var mediaSessionScript: {
        const script = WebEngine.script();
        script.name = "Omaweb media session";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.MainWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = `(() => {
            const session = navigator.mediaSession;
            // A session this script has already run on has a setActionHandler
            // that is not the engine's: the wrapper defined below.
            if (session && !Function.prototype.toString.call(
                    Object.getPrototypeOf(session).setActionHandler).includes('[native code]'))
                return;
            ` + root.reportSnippet() + `
            const handlers = new Map();
            let reported = '';
            const elements = () => Array.from(document.querySelectorAll('video, audio'));
            // The element the keys are for: the one that is running, or failing
            // that the one that has been played and stopped part way.
            const sounding = () => elements().find(element => !element.paused && !element.ended)
                || elements().find(element => element.currentTime > 0 && !element.ended)
                || null;
            const state = () => {
                const declared = session && session.playbackState;
                if (declared === 'playing' || declared === 'paused') return declared;
                const element = sounding();
                if (!element) return 'none';
                return element.paused ? 'paused' : 'playing';
            };
            // The largest picture the page named, as an address. Omaweb does
            // not fetch it: whoever draws it asks the site for it themselves.
            const artwork = metadata => {
                const pictures = (metadata && metadata.artwork) || [];
                let chosen = '';
                let widest = -1;
                for (const picture of pictures) {
                    const size = String(picture.sizes || '').split('x')[0];
                    const width = Number.parseInt(size, 10) || 0;
                    if (width >= widest) {
                        widest = width;
                        chosen = String(picture.src || '');
                    }
                }
                return chosen;
            };
            const declare = () => {
                const metadata = session ? session.metadata : null;
                const declaration = {
                    state: state(),
                    title: metadata ? String(metadata.title || '') : '',
                    artist: metadata ? String(metadata.artist || '') : '',
                    album: metadata ? String(metadata.album || '') : '',
                    artwork: artwork(metadata),
                    canGoNext: handlers.has('nexttrack'),
                    canGoPrevious: handlers.has('previoustrack'),
                };
                const encoded = JSON.stringify(declaration);
                if (encoded === reported) return;
                reported = encoded;
                report('media_session', declaration);
            };
            // The API reports no change of its own, so the two properties a
            // page writes, and the call that registers a handler, are wrapped
            // where Chromium defines them: on the prototype, with the flags it
            // gave them and the engine's own getters. Each wrapper is written
            // as a setter or a method, so its name and length are the
            // engine's and it has no prototype of its own. The page's own
            // write happens first and this reports what it left behind.
            if (session) {
                const prototype = Object.getPrototypeOf(session);
                const builtIn = {};
                const wrappers = Object.getOwnPropertyDescriptors({
                    set metadata(value) {
                        builtIn.metadata.set.call(this, value);
                        declare();
                    },
                    set playbackState(value) {
                        builtIn.playbackState.set.call(this, value);
                        declare();
                    },
                    setActionHandler(action, handler) {
                        builtIn.setActionHandler.value.call(this, action, handler);
                        if (handler) handlers.set(action, handler);
                        else handlers.delete(action);
                        declare();
                    },
                });
                for (const [name, wrapper] of Object.entries(wrappers)) {
                    const property = Object.getOwnPropertyDescriptor(prototype, name);
                    if (!property || (wrapper.set ? !property.set : !property.value)) continue;
                    builtIn[name] = property;
                    Object.defineProperty(prototype, name, wrapper.set
                        ? {...property, set: wrapper.set} : {...property, value: wrapper.value});
                }
            }
            // Media events do not bubble, so the document listens in the
            // capture phase: a page that plays without a media session is still
            // a page the desktop hears.
            for (const name of ['play', 'pause', 'ended', 'emptied', 'loadedmetadata'])
                document.addEventListener(name, declare, {capture: true, passive: true});
            const actions = {play: 'play', pause: 'pause', stop: 'stop',
                             next: 'nexttrack', previous: 'previoustrack'};
            const keys = {
                invoke(command) {
                    const wanted = command === 'playpause'
                        ? (state() === 'playing' ? 'pause' : 'play') : command;
                    const action = actions[wanted];
                    const handler = handlers.get(action);
                    if (handler) {
                        try {
                            handler({action: action});
                            declare();
                            return;
                        } catch (error) {
                            // The page's own handler threw. The element below it
                            // is still there, so the key does something.
                        }
                    }
                    const element = sounding() || elements()[0];
                    if (!element) return;
                    if (wanted === 'play') element.play();
                    else if (wanted === 'pause') element.pause();
                    else if (wanted === 'stop') {
                        element.pause();
                        element.currentTime = 0;
                    }
                    declare();
                },
            };
            const token = ` + JSON.stringify(root.mediaKeyToken) + `;
            for (const command of ['playpause', ...Object.keys(actions)])
                document.addEventListener(token + command, () => keys.invoke(command));
            declare();
        })();`;

        return script;
    }

    // What the reader pressed, reported as the click is dispatched and before
    // anything the press does reaches the browser, so a window the click asks
    // for can be placed by it. The link or control pressed is the element a
    // window would come from; a press on nothing in particular is the point.
    // A click the page synthesised, a link hint following a link say, has no
    // point, and names the element instead.
    property var pressOriginScript: {
        const script = WebEngine.script();
        script.name = "Omaweb press origin";
        script.injectionPoint = WebEngineScript.DocumentReady;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceCode = root.reporting(`document.addEventListener('click', event => {
            const target = event.target && event.target.closest
                ? event.target.closest('a[href], button, [role="button"], [role="link"]')
                : null;
            let origin;
            if (target) {
                const rect = target.getBoundingClientRect();
                origin = {x: rect.left, y: rect.top, width: rect.width, height: rect.height};
            } else if (event.isTrusted) {
                origin = {x: event.clientX, y: event.clientY, width: 1, height: 1};
            } else {
                return;
            }
            report('press_origin', origin);
        }, {capture: true, passive: true});`);
        return script;
    }

    // Form history's eyes in the page. A field qualifies when it is a text,
    // search, email, telephone or URL input with a name or an id, and neither
    // it nor the form it inherits from says `autocomplete=off`, nor marks it
    // as a card, password or one-time code. A name that reads as a card number
    // or security code is kept out too: a page that marks nothing is the
    // common case. A submit reports only the fields the reader typed into or
    // filled from the list. The application world keeps the listeners
    // out of the page's reach. The keys are taken in the capture phase at the
    // window by a listener added as the document is created, so it runs
    // before any the page or keyboard navigation adds there later.
    //
    // Payment cards (ADR 0053) are its too, in every frame: a processor's
    // payment frame is where most checkouts take the card. Form history and
    // addresses stay in the main frame. A frame names itself in what it reports
    // by a random identity only this world can read, and tells the frame above
    // where it stands, so the main frame can say where its field is in the
    // view. What is typed into a card field is never reported: a submitted card
    // is held here until the shell takes it with a call of its own.
    property var formHistoryScript: {
        const script = WebEngine.script();
        script.name = "Omaweb form history";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.reporting(`
            const top = window === window.top;
            // Drawn from getRandomValues, which unlike randomUUID a page that is
            // not a secure context has too.
            const frame = Array.from(crypto.getRandomValues(new Uint32Array(4)),
                part => part.toString(36)).join('');
            const textTypes = ['text', 'search', 'email', 'tel', 'url'];
            const unkeptTokens = ['off', 'current-password', 'new-password', 'one-time-code'];
            const cardName = /c(ard|c)[-_ ]?(num|no$|number)|credit.?card|cvc|cvv|csc|security.?code/i;
            const fieldName = element => element.name || element.id || '';
            const tokens = element => (element.getAttribute('autocomplete') || '')
                .toLowerCase().trim().split(/\\s+/).filter(Boolean);
            const keeps = element => {
                if (!top || !(element instanceof HTMLInputElement)) return false;
                if (!textTypes.includes(element.type) || element.readOnly || element.disabled)
                    return false;
                const name = fieldName(element);
                if (!name || cardName.test(name) || cardName.test(element.id)) return false;
                const own = tokens(element);
                if (own.some(token => unkeptTokens.includes(token) || token.startsWith('cc-')))
                    return false;
                if (own.length === 0 && element.form && tokens(element.form).includes('off'))
                    return false;
                return true;
            };
            // The tokens an address fills: a field's last token, after any
            // section, shipping or billing, and contact word before it.
            const addressTokens = ['name', 'given-name', 'family-name', 'street-address',
                'address-line1', 'postal-code', 'address-level2', 'country', 'country-name',
                'tel', 'email'];
            const addressToken = element => {
                const own = tokens(element).filter(token => token !== 'webauthn');
                const token = own.length ? own[own.length - 1] : '';
                return addressTokens.includes(token) ? token : '';
            };
            // A field the reader could type an address into, which offers the
            // saved addresses whether or not form history could keep it.
            // A 'country' token asks for a country code, which an address does not
            // hold, so only a select with that token takes one.
            const offersAddress = element => {
                if (!top) return false;
                const kind = element instanceof HTMLInputElement
                    ? textTypes.includes(element.type) : element instanceof HTMLTextAreaElement;
                const token = kind ? addressToken(element) : '';
                return token !== '' && token !== 'country' && !element.readOnly
                    && !element.disabled;
            };
            const addressValue = (address, token) => {
                const name = String(address.name || '').trim();
                const split = name.lastIndexOf(' ');
                switch (token) {
                case 'name': return name;
                case 'given-name': return split < 0 ? name : name.slice(0, split);
                case 'family-name': return split < 0 ? '' : name.slice(split + 1);
                case 'street-address': case 'address-line1': return address.street;
                case 'postal-code': return address.postalCode;
                case 'address-level2': return address.city;
                case 'country': case 'country-name': return address.country;
                case 'tel': return address.phone;
                case 'email': return address.email;
                }
                return '';
            };
            // A field an address may go into: one the reader could type into
            // and could see. A page that hides a field must not be handed what
            // the reader did not see go into it, so a field that is not drawn,
            // is transparent, is too small to read or sits before the page's
            // start, where no scrolling reaches it, is left out. A field
            // clipped away or covered by another element is not caught.
            const fillable = (element, token) => {
                const kind = element instanceof HTMLInputElement
                    ? textTypes.includes(element.type) && token !== 'country'
                    : element instanceof HTMLSelectElement || element instanceof HTMLTextAreaElement;
                if (!kind || element.disabled || element.readOnly) return false;
                if (!element.checkVisibility({checkOpacity: true, checkVisibilityCSS: true}))
                    return false;
                const rect = element.getBoundingClientRect();
                return rect.width >= 4 && rect.height >= 4 && rect.right + scrollX > 0
                    && rect.bottom + scrollY > 0;
            };
            // A field's card token: its last one, after any section and
            // shipping or billing word. The security code has one too, so it
            // is known never to be read.
            const cardTokens = ['cc-number', 'cc-name', 'cc-given-name', 'cc-family-name',
                'cc-exp', 'cc-exp-month', 'cc-exp-year'];
            const cardToken = element => {
                const own = tokens(element).filter(token => token !== 'webauthn');
                const token = own.length ? own[own.length - 1] : '';
                return cardTokens.includes(token) || token === 'cc-csc' ? token : '';
            };
            // A text field a saved card is offered under: one marked with a
            // card token other than the security code, in a secure context.
            // The shell holds the page to the stricter rule, a certificate the
            // engine accepted without an exception.
            const offersCard = element => element instanceof HTMLInputElement
                && textTypes.includes(element.type) && cardTokens.includes(cardToken(element))
                && !element.readOnly && !element.disabled && isSecureContext;
            const cardDigits = text => String(text || '').replace(/[\\s-]/g, '');
            const twoDigits = number => String(number).padStart(2, '0');
            // What a card puts in a field with this token, as text a field of
            // that shape takes; a select is offered each spelling in turn.
            const cardValues = (card, token, element) => {
                const name = String(card.name || '').trim();
                const split = name.lastIndexOf(' ');
                const month = Number(card.expiryMonth) || 0;
                const year = Number(card.expiryYear) || 0;
                switch (token) {
                case 'cc-number': return [cardDigits(card.number)];
                case 'cc-name': return [name];
                case 'cc-given-name': return [split < 0 ? name : name.slice(0, split)];
                case 'cc-family-name': return [split < 0 ? '' : name.slice(split + 1)];
                case 'cc-exp':
                    if (!month || !year) return [''];
                    return [twoDigits(month) + '/'
                        + (element.maxLength === 7 || /yyyy/i.test(element.placeholder)
                            ? String(year) : twoDigits(year % 100))];
                case 'cc-exp-month':
                    return month ? [twoDigits(month), String(month)] : [''];
                case 'cc-exp-year':
                    if (!year) return [''];
                    return element.maxLength === 2 ? [twoDigits(year % 100)]
                        : [String(year), twoDigits(year % 100)];
                }
                return [''];
            };
            // The value the reader last typed into each card field, which is
            // the only value that makes a card theirs to save. The security
            // code is never kept here.
            let cardTyped = new WeakMap();
            // Card fields that held text the reader did not type when they
            // started typing into them: a page could prefill all but a digit.
            // Typing into it empty makes it the reader's again.
            let cardTainted = new WeakSet();
            let heldCard = null;
            let heldTimer = 0;
            // The frames below that told this one where their card field is,
            // by identity, and the frame element each one is drawn in.
            const below = new Map();
            // The fields the reader typed into, or filled from the list. A
            // value the page wrote or sent prefilled is not the reader's.
            let typed = new WeakSet();
            let current = null;
            // The field the reader last pressed, and whether the field with
            // the keyboard is one they pressed or typed into. Addresses are
            // offered only then: a field the page focused itself, under the
            // pointer perhaps, offers none until the reader takes it up.
            let pressed = null;
            let taken = false;
            let serial = 0;
            let last = '';
            let shown = false;
            let highlighted = false;
            // Where the frame element showing the frame below stands in this
            // frame's view, passed up to the main frame, which reports it.
            const place = identity => {
                const child = below.get(identity);
                if (!child) return;
                if (!child.host.isConnected) {
                    below.delete(identity);
                    return;
                }
                const rect = child.host.getBoundingClientRect();
                const style = getComputedStyle(child.host);
                const x = rect.left + child.host.clientLeft + parseFloat(style.paddingLeft) + child.x;
                const y = rect.top + child.host.clientTop + parseFloat(style.paddingTop) + child.y;
                if (top) report('frame_offset', {frame: identity, x, y});
                else parent.postMessage({omawebFrame: identity, x, y}, '*');
            };
            addEventListener('message', event => {
                const data = event.data;
                if (!data || typeof data !== 'object' || typeof data.omawebFrame !== 'string')
                    return;
                // Not the page's business, and the page's own listeners come
                // after this one, which was added as the document was created.
                event.stopImmediatePropagation();
                const host = [...document.querySelectorAll('iframe, frame')]
                    .find(element => element.contentWindow === event.source);
                if (!host) return;
                below.set(data.omawebFrame,
                    {host, x: Number(data.x) || 0, y: Number(data.y) || 0});
                place(data.omawebFrame);
            }, true);
            const placeBelow = () => {
                for (const identity of below.keys()) place(identity);
            };
            const send = () => {
                if (!current) return;
                const rect = current.getBoundingClientRect();
                const card = cardToken(current) !== '';
                const field = {frame, top, origin: location.origin, serial,
                    name: keeps(current) ? fieldName(current) : '',
                    address: taken && offersAddress(current) ? addressToken(current) : '',
                    card: taken && offersCard(current) ? cardToken(current) : '',
                    value: card ? '' : current.value, empty: current.value === '',
                    x: rect.left, y: rect.top, width: rect.width, height: rect.height};
                const encoded = JSON.stringify(field);
                if (encoded === last) return;
                last = encoded;
                if (!top && field.card) parent.postMessage({omawebFrame: frame, x: 0, y: 0}, '*');
                report('form_field', field);
            };
            const closeList = () => {
                last = '';
                shown = false;
                highlighted = false;
            };
            const adopt = element => {
                current = element;
                taken = pressed === element;
                serial += 1;
                closeList();
                send();
            };
            // A frame that loses its field says which frame it is, so a report
            // from the frame the keyboard went to is not undone by it.
            const leave = () => {
                if (!current) return;
                current = null;
                closeList();
                report('form_field', {frame});
            };
            document.addEventListener('focusin', event => {
                if (keeps(event.target) || offersAddress(event.target) || offersCard(event.target))
                    adopt(event.target);
                else leave();
            }, true);
            document.addEventListener('focusout', event => {
                if (event.target === current) leave();
            }, true);
            document.addEventListener('beforeinput', event => {
                const token = cardToken(event.target);
                if (!event.isTrusted || !token || token === 'cc-csc') return;
                if (event.target.value === '') cardTainted.delete(event.target);
                else if (cardTyped.get(event.target) !== event.target.value)
                    cardTainted.add(event.target);
            }, true);
            document.addEventListener('input', event => {
                if (event.isTrusted) typed.add(event.target);
                const token = cardToken(event.target);
                if (event.isTrusted && token && token !== 'cc-csc') {
                    cardTyped.set(event.target, event.target.value);
                    if (event.target.value === '') cardTainted.delete(event.target);
                }
                if (event.target === current && event.isTrusted) taken = true;
                if (event.target === current) send();
            }, true);
            addEventListener('pointerdown', event => {
                if (!event.isTrusted) return;
                pressed = event.target;
                if (pressed === current && !taken) {
                    taken = true;
                    send();
                }
            }, {capture: true, passive: true});
            addEventListener('scroll', () => {
                send();
                placeBelow();
            }, {capture: true, passive: true});
            addEventListener('resize', () => {
                send();
                placeBelow();
            }, {passive: true});
            // The card in a submitted form, when the reader typed its number
            // and the field still holds what they typed. The security code is
            // not read.
            const submittedCard = form => {
                const elements = [...(form.elements || [])];
                const of = token => elements.find(element => cardToken(element) === token);
                const number = of('cc-number');
                if (!number || !number.value || cardTyped.get(number) !== number.value
                    || cardTainted.has(number))
                    return null;
                const digits = cardDigits(number.value);
                if (!/^\\d{12,19}$/.test(digits)) return null;
                const given = of('cc-given-name');
                const family = of('cc-family-name');
                const name = of('cc-name') ? of('cc-name').value
                    : [given ? given.value : '', family ? family.value : ''].join(' ');
                let month = 0;
                let year = 0;
                const expiry = of('cc-exp');
                const parts = expiry ? /^\\s*(\\d{1,2})\\s*[\\/-]?\\s*(\\d{2}|\\d{4})\\s*$/
                    .exec(expiry.value) : null;
                if (parts) {
                    month = Number(parts[1]);
                    year = Number(parts[2]);
                } else {
                    month = Number(of('cc-exp-month') ? of('cc-exp-month').value : 0) || 0;
                    year = Number(of('cc-exp-year') ? of('cc-exp-year').value : 0) || 0;
                }
                if (year > 0 && year < 100) year += 2000;
                return {number: digits, name: name.trim(), expiryMonth: month, expiryYear: year};
            };
            document.addEventListener('submit', event => {
                const fields = [];
                for (const element of event.target.elements || []) {
                    if (keeps(element) && element.value && typed.has(element))
                        fields.push({name: fieldName(element), value: element.value});
                }
                if (fields.length) report('form_submit', fields);
                // A submit the page made up is not the reader's, and neither is
                // one the page made with no input of the reader's behind it,
                // as requestSubmit() makes one. The report says only that there
                // is a card; the shell takes it at once, before a form that
                // leaves its page has left it.
                const card = event.isTrusted && isSecureContext && navigator.userActivation.isActive
                    ? submittedCard(event.target) : null;
                if (!card) return;
                heldCard = card;
                clearTimeout(heldTimer);
                heldTimer = setTimeout(() => {
                    heldCard = null;
                }, 10000);
                report('card_submit', {frame, top});
            }, true);
            addEventListener('keydown', event => {
                // A key the page dispatched itself could walk the list and
                // accept a row, then read the reader's value from the field.
                if (!event.isTrusted || !shown || event.target !== current || event.isComposing)
                    return;
                if (event.ctrlKey || event.metaKey || event.altKey) return;
                let key = '';
                if (event.shiftKey)
                    key = event.key === 'Delete' && highlighted ? 'forget' : '';
                else if (event.key === 'ArrowDown') key = 'down';
                else if (event.key === 'ArrowUp') key = 'up';
                else if (event.key === 'Escape') key = 'escape';
                else if (event.key === 'Enter' && highlighted) key = 'accept';
                if (!key) return;
                event.preventDefault();
                event.stopImmediatePropagation();
                // Both close the list, and the next key may come before the
                // shell says so: an Escape the page then took would be lost.
                if (key === 'escape' || key === 'accept') closeList();
                report('form_key', key);
            }, true);
            // Through the element's own setter, with the events typing would
            // raise. A select takes the option whose value or text the
            // address names, and is left alone when it has none.
            const writeValue = (element, text) => {
                let value = text;
                if (element instanceof HTMLSelectElement) {
                    const wanted = text.toLowerCase();
                    const option = [...element.options].find(option =>
                        option.value.toLowerCase() === wanted
                        || option.text.trim().toLowerCase() === wanted);
                    if (!option) return;
                    value = option.value;
                }
                const prototype = element instanceof HTMLSelectElement
                    ? HTMLSelectElement.prototype
                    : element instanceof HTMLTextAreaElement
                        ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
                Object.getOwnPropertyDescriptor(prototype, 'value').set.call(element, value);
                element.dispatchEvent(new Event('input', {bubbles: true}));
                element.dispatchEvent(new Event('change', {bubbles: true}));
            };
            globalThis.__omawebFormHistory = {
                frame,
                show(isShown, isHighlighted) {
                    shown = isShown && current !== null;
                    highlighted = shown && isHighlighted;
                },
                // Through the input's own setter, with the events typing
                // would raise, so a page that keeps its own copy of the
                // value hears of the change.
                fill(value) {
                    if (!current) return;
                    typed.add(current);
                    writeValue(current, value);
                    send();
                },
                // The focused field, and every empty address field of its
                // form, or of the page outside any form when it has none. A
                // field that already holds a value keeps it. What an address
                // filled is the address's, not typed, so form history does
                // not keep a second copy of it.
                // Only for the focus of the field the list was drawn for: a
                // page that moved the keyboard since gets nothing.
                fillAddress(address, forSerial) {
                    if (!current || forSerial !== serial || !taken || !offersAddress(current))
                        return;
                    const fields = current.form ? [...current.form.elements]
                        : [...document.querySelectorAll('input, select, textarea')]
                            .filter(element => !element.form);
                    for (const element of fields) {
                        const token = addressToken(element);
                        const value = token ? String(addressValue(address, token) || '') : '';
                        if (!value || !fillable(element, token)) continue;
                        if (element !== current && element.value !== '') continue;
                        typed.delete(element);
                        writeValue(element, value);
                    }
                    send();
                },
                // The focused field, and every empty card field of its form,
                // or of the frame outside any form when it has none, for the
                // focus of the field the list was drawn for. The security code
                // is left for the reader. What a card filled is not typed, so
                // it is never offered for saving. Answers the frame's origin
                // for Site information, or null when nothing was filled.
                fillCard(card, forSerial) {
                    if (!current || forSerial !== serial || !taken || !offersCard(current))
                        return null;
                    const fields = current.form ? [...current.form.elements]
                        : [...document.querySelectorAll('input, select')]
                            .filter(element => !element.form);
                    for (const element of fields) {
                        const token = cardToken(element);
                        if (!token || token === 'cc-csc' || !fillable(element, token)) continue;
                        if (element !== current && element.value !== '') continue;
                        const values = cardValues(card, token, element).filter(Boolean);
                        if (!values.length) continue;
                        typed.delete(element);
                        cardTyped.delete(element);
                        if (element instanceof HTMLSelectElement) {
                            const value = values.find(wanted => [...element.options]
                                .some(option => option.value === wanted
                                    || option.text.trim() === wanted));
                            if (value) writeValue(element, value);
                        } else {
                            writeValue(element, values[0]);
                        }
                    }
                    send();
                    return {origin: location.origin};
                },
                // What an Agent's step typed, which arrives as trusted keys, is
                // forgotten when the step ends: none of it is the reader's.
                forgetTyped() {
                    typed = new WeakSet();
                    cardTyped = new WeakMap();
                    cardTainted = new WeakSet();
                    heldCard = null;
                },
                // The submitted card, once: whoever takes it is the last to.
                takeCard() {
                    const card = heldCard;
                    heldCard = null;
                    clearTimeout(heldTimer);
                    return card;
                }
            };
`);
        return script;
    }

    // Every script the view runs in a page, in one place: the collection is
    // written whole from this list while the view is built, and a list kept in
    // two places lost the scripts added to only one of them on the first page
    // load. A script that changes afterwards, a sheet with the theme or the
    // keyboard navigation with its configuration, goes in by installUserScript.
    // The Content blocking scripts are the Engine profile's, not the view's.
    function userScriptList() {
        return [root.editedStateScript, root.keyboardNavigationScript,
                root.externalProtocolReportScript, root.documentPaintedScript,
                root.userActivationScript, root.pressOriginScript, root.formHistoryScript,
                root.controlAccentScript, root.pagePaletteScript, root.pageScrollbarScript,
                root.pageScrollReportScript, root.mediaSessionScript, root.mediaPlayingScript,
                root.cosmeticSurveyScript, root.proceduralFiltersScript, root.historySwipeScript];
    }

    property var historySwipeScript: {
        const script = WebEngine.script();
        script.name = "Omaweb history swipe boundary";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = false;
        script.sourceUrl = Qt.resolvedUrl("history-swipe.js");
        return script;
    }

    // What a frame knows of an address in another app's scheme before Qt
    // hears of it: the address as the page wrote it, since Qt lowercases the
    // part after the scheme as it parses it, the frame's own site, and whether
    // the reader asked for it. The Navigation API hears every way a document
    // sends itself there, a click, a script or a refresh, and only a click
    // of the reader's own counts as asking. Installed as the document is
    // made, so a script that sends the page on before it has finished is
    // heard too.
    property var externalProtocolReportScript: {
        const script = WebEngine.script();
        script.name = "Omaweb external protocol report";
        script.injectionPoint = WebEngineScript.DocumentCreation;
        script.worldId = WebEngineScript.ApplicationWorld;
        script.runsOnSubFrames = true;
        script.sourceCode = root.reporting(`
            const web = ['http', 'https', 'file', 'about', 'data', 'omaweb'];
            const reportAddress = (destination, userInitiated) => {
                const scheme = String(destination).split(':')[0].toLowerCase();
                if (web.includes(scheme)) return;
                report('external_protocol',
                    {destination: String(destination), origin: location.origin, userInitiated});
            };
            if (window.navigation)
                navigation.addEventListener('navigate',
                    event => reportAddress(event.destination.url, event.userInitiated));`);

        return script;
    }

    // The page verbs (ADR 0051): `look`, `read`, `do`, `shot` and `eval`, asked
    // by the shell for an Agent and answered through `agentVerbAnswered`. The
    // page's half is `agent-page.js`, run in the application world, where the
    // page cannot see it. Input is Qt events sent to the view, which the page
    // sees as trusted, and never takes the reader's focus (#376).
    signal agentVerbAnswered(int requestId, var answer)
    // A line the page wrote to its console, at the engine's level, for the
    // document `document` numbers. Omaweb's own markers and sealed reports are
    // read above and never reach this.
    signal pageConsoleMessage(int level, string message, int lineNumber, string sourceId,
                              int document)
    // What the page's own debugging session learnt of one request while an
    // Agent holds the page, for `network` and `request`: the report
    // `AgentControl.recordNetworkRequest` takes, with `document` this view's
    // own count. Nothing comes on an engine without the session.
    signal pageNetworkRequest(var report)
    // Whether the view takes the keyboard when it is made, which a page made
    // for an Agent while the reader is looking at another must not.
    property bool pageTakesFocus: true
    // An Agent is attached to this page (ADR 0051). Its JS dialogs are the
    // Agent's to answer and never reach the reader, a file chooser takes only
    // the files an `upload` step names, and its downloads land in
    // `agentDownloadDirectory`, the connection's own.
    property bool agentOwned: false
    property string agentDownloadDirectory: ""
    // The dialog the page is stopped on, as `look` reports it, or null. The
    // page runs no script until it is answered, the Agent's included.
    property var agentDialog: null
    property var agentDialogRequest: null
    // The files the `upload` step under way offers the next file chooser.
    property var agentUpload: null
    // Downloads the page started for the Agent that no answer has reported.
    property var agentDownloads: []
    // The Agent's scripts sent to the page and not yet answered, which a
    // dialog answers at once, since the page will not until it has gone.
    property var agentWaiting: ({})
    property int agentNextRun: 0
    // The `request` bodies asked of the engine and not yet answered.
    property var agentBodies: ({})
    property int agentNextBody: 0
    // The `eval --main-world` expressions sent to the page's session and not
    // yet answered.
    property var agentEvaluations: ({})
    property int agentNextEvaluation: 0

    // The page's network while an Agent holds it. The session opens when the
    // Agent attaches and closes, with every body the engine kept for it, when
    // it detaches or the view goes.
    QtAgentNetwork {
        id: agentNetwork

        view: webView
        active: root.agentOwned
        onRequestReported: function (report) {
            root.pageNetworkRequest(report);
        }
        onBodyFetched: function (ticket, answer) {
            const waiting = root.agentBodies[ticket];
            if (!waiting)
                return;
            delete root.agentBodies[ticket];
            waiting(answer);
        }
        onEvaluated: function (ticket, answer) {
            root.answerAgentEvaluation(ticket, answer);
        }
        onAttachedChanged: {
            if (attached)
                return;
            // Nobody will answer what was asked of the session that ended.
            const waiting = root.agentBodies;
            root.agentBodies = ({});
            for (const ticket in waiting)
                waiting[ticket](root.agentFailure("not-found",
                                                  "The page's session has ended, and its bodies with it."));
            root.answerAgentEvaluations(root.agentFailure("failed",
                                                          "The page's session has ended."));
        }
    }
    onAgentOwnedChanged: {
        if (root.agentOwned)
            return;
        // Nobody is left to answer, so the page goes on as if dismissed.
        root.answerAgentDialog(false, "");
        root.agentUpload = null;
        root.agentDownloads = [];
    }
    // The keyboard goes back to whatever else the window has, for a page the
    // reader is not looking at.
    function releasePageFocus() {
        webView.focus = false;
    }
    // The reader is using this page: it has their keyboard and they can see
    // it. A view drawn at no opacity is one they cannot.
    readonly property bool agentReaderInPage: root.pageHasFocus && root.visible && root.opacity > 0
    // The page's size is told to the engine when the view is laid out, which
    // Qt does not do for a view that is hidden. A page that arrived while its
    // view was hidden is given its size once the view is shown.
    onVisibleChanged: if (visible)
                          QtAgentInput.refreshGeometry(webView)
    // The next label this tab has not given out. A label is never used again
    // in the tab, so one kept from a page that has gone names nothing. The
    // shell keeps it for the tab and hands it to a new view of the same tab.
    property int agentNextLabel: 1
    // Counts the times the verbs under way were called off. A verb begun
    // before the last one sends the page nothing more and answers nothing.
    property int agentGeneration: 0
    function cancelAgentVerbs() {
        root.agentGeneration += 1;
        root.agentUpload = null;
        // A whole-page screenshot under way stops too, rather than writing
        // the file the core has let go.
        if (root.fullCapture && root.fullCapture.answer)
            root.finishFullCapture(false, "");
    }

    function agentDialogShown() {
        return root.agentFailure("dialog", "The page is showing a dialog. Answer it with "
                                 + "`dialog accept` or `dialog dismiss`.");
    }

    function holdAgentDialog(request, kind) {
        // The page is stopped on the first until it is answered.
        if (root.agentDialogRequest) {
            request.dialogReject();
            return;
        }
        const dialog = {
            "kind": kind,
            "message": String(request.message)
        };
        if (kind === "prompt")
            dialog.defaultText = String(request.defaultText);
        root.agentDialogRequest = request;
        root.agentDialog = dialog;
        const waiting = root.agentWaiting;
        root.agentWaiting = ({});
        for (const run in waiting)
            waiting[run](root.agentDialogShown());
        root.answerAgentEvaluations(root.agentDialogShown());
    }

    function forgetAgentDialog() {
        root.agentDialogRequest = null;
        root.agentDialog = null;
    }

    function answerAgentDialog(accept, text) {
        const request = root.agentDialogRequest;
        root.agentDialogRequest = null;
        root.agentDialog = null;
        if (!request)
            return false;
        if (accept)
            request.dialogAccept(String(text));
        else
            request.dialogReject();
        return true;
    }

    // A file chooser in an Agent tab. The reader working in the tab chooses
    // their own files in their own dialog; otherwise only the files an
    // `upload` step names are given, once, and every other chooser is refused.
    function answerAgentFileSelection(request) {
        const upload = root.agentUpload;
        if (!upload) {
            if (root.agentReaderInPage)
                return false;
            request.dialogReject();
            return true;
        }
        root.agentUpload = null;
        if (request.mode === FileDialogRequest.FileModeUploadFolder || request.mode
                === FileDialogRequest.FileModeSave)
            upload.refusal
                    = "The page asked for a folder or a place to save, and `upload` gives files.";
        else if (request.mode === FileDialogRequest.FileModeOpen && upload.files.length > 1)
            upload.refusal = "The page takes one file, and the step named " + upload.files.length
                    + ".";
        if (upload.refusal) {
            request.dialogReject();
            return true;
        }
        request.dialogAccept(upload.files);
        upload.taken = true;
        return true;
    }

    // Called by the Space's profile for a download this page started while
    // an Agent held it: `{ download, path }` once it has started, or
    // `{ held, fileName, risk }` while it waits for the reader.
    function noteAgentDownload(entry) {
        root.agentDownloads = root.agentDownloads.concat([entry]);
    }

    function agentDownloadState(download) {
        switch (download.state) {
        case WebEngineDownloadRequest.DownloadRequested:
            return "requested";
        case WebEngineDownloadRequest.DownloadInProgress:
            return "in-progress";
        case WebEngineDownloadRequest.DownloadCompleted:
            return "completed";
        case WebEngineDownloadRequest.DownloadCancelled:
            return "cancelled";
        case WebEngineDownloadRequest.DownloadInterrupted:
            return "interrupted";
        default:
            return "unknown";
        }
    }

    function agentDownloadRunning(entry) {
        if (entry.held || !entry.download)
            return false;
        const state = root.agentDownloadState(entry.download);
        return state === "requested" || state === "in-progress";
    }

    // Each download is reported once, in the next answer after it started.
    function reportAgentDownloads(look) {
        const reported = [];
        for (let index = 0; index < root.agentDownloads.length; ++index) {
            const entry = root.agentDownloads[index];
            if (entry.held)
                reported.push({
                                  "fileName": String(entry.fileName),
                                  "held": true,
                                  "risk": String(entry.risk)
                              });
            else
                reported.push({
                                  "path": String(entry.path),
                                  "state": entry.download ? root.agentDownloadState(entry.download) :
                                                            "unknown"
                              });
        }
        root.agentDownloads = [];
        if (reported.length > 0)
            look.downloads = reported;
        return look;
    }

    function agentDialogLook() {
        return root.reportAgentDownloads({
                                             "title": String(webView.title),
                                             "url": String(webView.url),
                                             "dialog": root.agentDialog
                                         });
    }
    // How long a page that is still arriving is waited for before a verb is
    // answered from what there is.
    readonly property int agentReadyMs: 10000
    // A plain screenshot is one frame, which a window that is drawing gives in
    // well under a second. A window that is not on screen draws none.
    readonly property int agentShotMs: 5000
    readonly property int agentFullShotMs: 60000
    readonly property int agentPromiseMs: 30000

    Component {
        id: agentTimerComponent

        Timer {}
    }

    function agentAfter(milliseconds, act) {
        const timer = agentTimerComponent.createObject(root, {
                                                           "interval": Math.max(0, milliseconds)
                                                       });
        timer.triggered.connect(function () {
            timer.destroy();
            act();
        });
        timer.start();
        return timer;
    }

    // The script is installed with every call. It installs itself once per
    // document, and a document that replaced the last one has none yet.
    // A page stopped on a dialog runs nothing until it is answered, so a
    // script is answered at once instead, with the dialog as the reason.
    function agentRun(source, callback) {
        if (root.agentDialog) {
            callback(root.agentDialogShown());
            return;
        }
        const run = ++root.agentNextRun;
        root.agentWaiting[run] = callback;
        webView.runJavaScript(QtAgentInput.pageScript + "\n;globalThis.__omawebAgent.begin("
                              + root.agentNextLabel + ");\n" + source,
                              WebEngineScript.ApplicationWorld, function (result) {
                                  const waiting = root.agentWaiting[run];
                                  if (!waiting)
                                      return;
                                  delete root.agentWaiting[run];
                                  waiting(result);
                              });
    }

    function agentFailure(code, error) {
        return {
            "ok": false,
            "code": code,
            "error": error
        };
    }

    function answerAgentVerb(requestId, verb, args) {
        const options = args || {};
        const generation = root.agentGeneration;
        const live = function () {
            return generation === root.agentGeneration;
        };
        const answer = function (result) {
            if (live())
                root.agentVerbAnswered(requestId, result);
        };
        // A body is the engine's, kept from a load already done, so it needs no
        // page to be ready.
        if (verb === "request") {
            const ticket = ++root.agentNextBody;
            root.agentBodies[ticket] = answer;
            agentNetwork.fetchBody(ticket, options.body || {}, String(options.part || ""), Number(
                                       options.limit || 0), Number(options.size || 0));
            return;
        }
        root.agentWhenReady(Date.now() + root.agentReadyMs, live, function () {
            if (verb === "look") {
                root.agentLook(options.all === true, function (look) {
                    answer(look ? {
                                      "ok": true,
                                      "look": look
                                  } : root.agentFailure("failed", "The page did not answer."));
                });
            } else if (verb === "read") {
                root.agentRead(String(options.selector || ""), answer);
            } else if (verb === "eval" && options.mainWorld === true) {
                root.agentEvalInMainWorld(String(options.expression || ""), answer);
            } else if (verb === "eval") {
                root.agentEval(String(options.expression || ""), live, answer);
            } else if (verb === "shot") {
                root.agentShot(String(options.destination || ""), options.full === true, live,
                               answer);
            } else if (verb === "do") {
                root.agentDo(options, live, answer);
            } else {
                answer(root.agentFailure("bad-request", "This page answers no verb \"" + verb
                                         + "\"."));
            }
        });
    }

    // A view is handed its address before it starts loading it, so a page is
    // ready once its load has come to an end, whichever way it ended.
    function agentWhenReady(deadline, live, act) {
        if (!live())
            return;
        const ready = root.agentDialog !== null || (!webView.loading && webView.loadProgress === 100
                                                    && String(webView.url).length > 0);
        if (ready || Date.now() >= deadline) {
            act();
            return;
        }
        root.agentAfter(50, function () {
            root.agentWhenReady(deadline, live, act);
        });
    }

    function agentLook(all, done) {
        if (root.agentDialog) {
            done(root.agentDialogLook());
            return;
        }
        root.agentRun("(() => { const agent = globalThis.__omawebAgent; const look = agent.look(" + (
                          all ? "true" : "false") + "); look.next = agent.next(); return look; })()",
                      function (look) {
                          if (look && look.code === "dialog") {
                              done(root.agentDialogLook());
                              return;
                          }
                          if (!look || typeof look !== "object") {
                              done(null);
                              return;
                          }
                          root.agentNextLabel = Math.max(root.agentNextLabel, Number(look.next)
                                                         || 0);
                          delete look.next;
                          done(root.reportAgentDownloads(look));
                      });
    }

    function agentRead(selector, answer) {
        root.agentRun("globalThis.__omawebAgent.read(" + JSON.stringify(selector) + ")", function (
            result) {
            if (!result || typeof result !== "object")
                answer(root.agentFailure("failed", "The page did not answer."));
            else if (result.code)
                answer(root.agentFailure(result.code, result.error));
            else
                answer({
                           "ok": true,
                           "markdown": result.markdown
                       });
        });
    }

    // The expression is written into the call rather than handed to the
    // page's `eval`, which a page's own content security policy may refuse.
    function agentEval(expression, live, answer) {
        const source
              = "(() => { const agent = globalThis.__omawebAgent; let value; try { value = (\n"
              + expression + "\n); } catch (error) { return agent.threw(error); } "
              + "return agent.evaluated(value); })()";
        const deadline = Date.now() + root.agentPromiseMs;
        const settled = function (result) {
            if (!result || typeof result !== "object") {
                answer(root.agentFailure("failed",
                                         "The expression could not be run. Is it JavaScript?"));
            } else if (result.waiting || result.pending !== undefined) {
                const id = result.pending !== undefined ? result.pending : result.id;
                // A promise nobody waits for any more is let go by the page.
                if (!live() || Date.now() >= deadline) {
                    root.agentRun("globalThis.__omawebAgent.forget(" + id + ")", function () {});
                    answer(root.agentFailure("timeout", "The promise did not settle in time."));
                    return;
                }
                root.agentAfter(50, function () {
                    root.agentRun("(() => { const entry = globalThis.__omawebAgent.collect(" + id
                                  + "); entry.id = " + id + "; return entry; })()", settled);
                });
            } else if (result.code) {
                answer(root.agentFailure(result.code, result.error));
            } else {
                answer({
                           "ok": true,
                           "value": JSON.parse(result.json)
                       });
            }
        };
        root.agentRun(source, settled);
    }

    // The page's own world, through its session. The core lets this through
    // in an Agent Space only. A page stopped on a dialog runs nothing until
    // it is answered, so the dialog answers at once instead, as it does for
    // the isolated world.
    function agentEvalInMainWorld(expression, answer) {
        if (!agentNetwork.available) {
            answer(root.agentFailure("unsupported",
                                     "This browser's engine cannot reach a page's own world."));
            return;
        }
        if (root.agentDialog) {
            answer(root.agentDialogShown());
            return;
        }
        const ticket = ++root.agentNextEvaluation;
        root.agentEvaluations[ticket] = answer;
        root.agentAfter(root.agentPromiseMs, function () {
            root.answerAgentEvaluation(ticket, root.agentFailure("timeout",
                                                                 "The promise did not settle in time."));
        });
        agentNetwork.evaluate(ticket, expression);
    }

    function answerAgentEvaluation(ticket, answer) {
        const waiting = root.agentEvaluations[ticket];
        if (!waiting)
            return;
        delete root.agentEvaluations[ticket];
        waiting(answer);
    }

    function answerAgentEvaluations(answer) {
        const waiting = root.agentEvaluations;
        root.agentEvaluations = ({});
        for (const ticket in waiting)
            waiting[ticket](answer);
    }

    function agentShot(destination, full, live, answer) {
        let finished = false;
        let guard = null;
        const finish = function (succeeded, code, error) {
            if (finished)
                return;
            finished = true;
            if (guard)
                guard.stop();
            answer(succeeded ? {
                                   "ok": true,
                                   "path": destination
                               } : root.agentFailure(code, error));
        };
        guard = root.agentAfter(full ? root.agentFullShotMs : root.agentShotMs, function () {
            finish(false, "not-drawing",
                   "Omaweb's window is not on screen, so the page cannot be captured now.");
            // Answered first: stopping the capture reports a failure of its own.
            if (full && root.fullCapture && root.fullCapture.path === destination)
                root.finishFullCapture(false, "");
        });
        if (destination.length === 0) {
            finish(false, "bad-request", "There is no file to write the screenshot to.");
            return;
        }
        if (full) {
            root.captureWholePage(destination, function (path, succeeded, reason) {
                finish(succeeded, "failed", reason || "The page could not be captured.");
            });
            return;
        }
        const grabbing = webView.width > 0 && webView.height > 0 && webView.grabToImage(function (
            result) {
            // Answered already, or called off: the core has let the file go,
            // and a picture written now would make it again.
            if (finished || !live())
                return;
            if (result.saveToFile(destination))
                finish(true, "", "");
            else
                finish(false, "failed", "The screenshot could not be written to " + destination
                       + ".");
        });
        if (!grabbing)
            finish(false, "failed", "The page has no size to capture.");
    }

    function agentStepText(step) {
        const quoted = function (text) {
            return JSON.stringify(String(text));
        };
        switch (step.action) {
        case "click":
        case "scroll":
            return step.action + " " + step.target;
        case "fill":
        case "select":
            return step.action + " " + step.target + " " + quoted(step.text);
        case "press":
            return "press " + step.key;
        case "dialog":
            return "dialog " + step.answer + (step.text !== undefined ? " " + quoted(step.text) :
                                                                        "");
        case "upload":
            return "upload " + step.target + " " + (step.files || []).map(quoted).join(" ");
        case "wait":
            return step.url !== undefined ? "wait url " + quoted(step.url) : "wait text " + quoted(
                                                step.text);

        default:
            return String(step.action);
        }
    }

    // A batch, one step at a time. It stops at the first step that fails and
    // answers with what the page is like now either way, so the Agent decides
    // its next move from one answer.
    function agentDo(options, live, answer) {
        const steps = options.steps || [];
        const settleMs = Number(options.settle);
        const timeoutMs = Number(options.timeout);
        const results = [];
        const readerUsing = root.agentFailure("reader-using",
                                              "The reader is using this tab, so the Agent waits.");
        const finish = function (failure) {
            root.agentWhenDownloadsDone(Date.now() + timeoutMs, live, function () {
                root.agentFinishBatch(failure, results, answer);
            });
        };

        // The reader's keyboard in the tab is the reader working in it, and
        // the reader wins.
        if (root.agentReaderInPage) {
            finish(readerUsing);
            return;
        }
        let index = 0;
        const runNext = function () {
            // Called off: nothing more is sent to the page.
            if (!live())
                return;
            if (index >= steps.length) {
                finish(null);
                return;
            }
            const step = steps[index];
            index += 1;
            if (root.agentReaderInPage) {
                results.push(Object.assign({
                                               "step": root.agentStepText(step)
                                           }, readerUsing));
                finish(readerUsing);
                return;
            }
            root.agentStep(step, settleMs, timeoutMs, live, function (result) {
                result.step = root.agentStepText(step);
                results.push(result);
                if (!result.ok) {
                    finish(root.agentFailure(result.code, "Step " + index + " (" + result.step
                                             + "): " + result.error));
                    return;
                }
                runNext();
            });
        };
        runNext();
    }

    function agentFinishBatch(failure, results, answer) {
        root.agentLook(false, function (look) {
            const result = {
                "ok": failure === null,
                "steps": results,
                "look": look || ({})
            };
            if (failure) {
                result.code = failure.code;
                result.error = failure.error;
                result.failedStep = results.length;
            }
            answer(result);
        });
    }

    // Calls `done` once `ready` says so or the deadline has passed, looking
    // again every `interval` ms, and never once the verb has been called off.
    function agentPollUntil(ready, interval, deadline, live, done) {
        if (!live())
            return;
        if (ready() || Date.now() >= deadline) {
            done();
            return;
        }
        root.agentAfter(interval, function () {
            root.agentPollUntil(ready, interval, deadline, live, done);
        });
    }

    // A batch that started a download answers once the file is there, or
    // once a step's time is up, so the path it reports is one to open.
    function agentWhenDownloadsDone(deadline, live, done) {
        root.agentPollUntil(function () {
            return !root.agentDownloads.some(root.agentDownloadRunning);
        }, 100, deadline, live, done);
    }

    function agentStep(step, settleMs, timeoutMs, live, done) {
        const deadline = Date.now() + timeoutMs;
        const startGeneration = root.pageGeneration;
        const startUrl = String(webView.url);
        const fail = function (code, error) {
            done(root.agentFailure(code, error));
        };
        // What the page names the element a step reached, so the reader is
        // told what the Agent did in the page's own words.
        let reached = "";
        const settle = function () {
            root.agentSettle(startGeneration, startUrl, settleMs, deadline, live, function (quiet) {
                const result = {
                    "ok": true,
                    "settled": quiet
                };
                if (reached.length > 0)
                    result.name = reached;
                done(result);
            });
        };
        const inPage = function (source, then) {
            root.agentRun(source, function (result) {
                if (!live())
                    return;
                if (!result || typeof result !== "object")
                    fail("failed", "The page did not answer.");
                else if (result.code)
                    fail(result.code, result.error);
                else {
                    reached = String(result.name || "");
                    then(result);
                }
            });
        };
        if (root.agentDialog && step.action !== "dialog") {
            const shown = root.agentDialogShown();
            fail(shown.code, shown.error);
            return;
        }
        const target = JSON.stringify(String(step.target));
        switch (step.action) {
        case "dialog":
            // A dialog may come a moment after the step that caused it.
            root.agentPollUntil(function () {
                return root.agentDialog !== null;
            }, 50, deadline, live, function () {
                if (root.agentDialog === null) {
                    fail("no-dialog", "The page showed no dialog to answer.");
                    return;
                }
                const text = step.text !== undefined ? step.text : (root.agentDialog.defaultText
                                                                    || "");
                root.answerAgentDialog(step.answer === "accept", text);
                settle();
            });
            return;
        case "upload":
            root.agentWhenInterfaceFree(deadline, live, function (free) {
                if (!free) {
                    fail("reader-in-interface",
                         "The reader is using Omaweb's own controls, and the click waited for them.");
                    return;
                }
                inPage("globalThis.__omawebAgent.point(" + target + ")", function (place) {
                    if (!live())
                        return;
                    const upload = {
                        "files": step.files || [],
                        "taken": false,
                        "refusal": ""
                    };
                    root.agentUpload = upload;
                    const zoom = webView.zoomFactor;
                    if (!QtAgentInput.click(webView, Qt.point(place.x * zoom, place.y * zoom))) {
                        root.agentUpload = null;
                        fail("failed", "The page has nothing to take a click.");
                        return;
                    }
                    root.agentPollUntil(function () {
                        return upload.taken || upload.refusal.length > 0;
                    }, 50, deadline, live, function () {
                        if (root.agentUpload === upload)
                            root.agentUpload = null;
                        if (upload.taken)
                            settle();
                        else if (upload.refusal)
                            fail("refused", upload.refusal);
                        else
                            fail("no-chooser", "The click opened no file chooser.");
                    });
                });
            });
            return;
        case "click":
            root.agentWhenInterfaceFree(deadline, live, function (free) {
                if (!free) {
                    fail("reader-in-interface",
                         "The reader is using Omaweb's own controls, and the click waited for them.");
                    return;
                }
                inPage("globalThis.__omawebAgent.point(" + target + ")", function (place) {
                    if (!live())
                        return;
                    const zoom = webView.zoomFactor;
                    if (QtAgentInput.click(webView, Qt.point(place.x * zoom, place.y * zoom)))
                        settle();
                    else
                        fail("failed", "The page has nothing to take a click.");
                });
            });
            return;
        case "fill":
            inPage("globalThis.__omawebAgent.focusField(" + target + ")", function () {
                if (!live())
                    return;
                const text = String(step.text);
                // The field's text is selected, so typing replaces it, and a
                // field filled with nothing is emptied with one key.
                const typed = text.length > 0 ? QtAgentInput.typeText(webView, text) : QtAgentInput.pressKey(
                                                    webView, "Backspace");
                if (typed)
                    settle();
                else
                    fail("failed", "The page has nothing to type into.");
            });
            return;
        case "press":
            if (QtAgentInput.pressKey(webView, String(step.key)))
                settle();
            else
                fail("bad-request", "Omaweb knows no key \"" + step.key + "\".");
            return;
        case "select":
            inPage("globalThis.__omawebAgent.choose(" + target + ", " + JSON.stringify(String(
                                                                                           step.text))
                   + ")", settle);
            return;
        case "scroll":
            inPage("globalThis.__omawebAgent.scroll(" + target + ")", settle);
            return;
        case "back":
            if (!webView.canGoBack) {
                fail("no-history", "There is no page to go back to.");
                return;
            }
            webView.goBack();
            settle();
            return;
        case "wait":
            root.agentWaitFor(step.url !== undefined ? "url" : "text", String(step.url !== undefined ? step.url :
                                                                                                       step.text),
                              deadline, live, function (found) {
                                  if (found)
                                      done({
                                               "ok": true
                                           });
                                  else if (root.agentDialog)
                                      fail("dialog", root.agentDialogShown().error);
                                  else
                                      fail("timeout", "It did not appear within " + timeoutMs
                                           + " ms.");
                              });
            return;
        default:
            fail("bad-request", "There is no step \"" + step.action + "\".");
        }
    }

    // A step has settled once a navigation it started has committed and the
    // page's document has not changed for `settleMs`, or once its time is up,
    // which is answered as not settled rather than as a failure.
    function agentSettle(startGeneration, startUrl, settleMs, deadline, live, done) {
        const waitQuiet = function () {
            if (!live())
                return;
            if (Date.now() >= deadline) {
                done(false);
                return;
            }
            root.agentRun("globalThis.__omawebAgent.quiet()", function (quiet) {
                // A page stopped on a dialog changes no more until it is
                // answered, which is the next step's to do.
                if (quiet && quiet.code === "dialog") {
                    done(true);
                    return;
                }
                const since = Number(quiet);
                if (since >= settleMs) {
                    done(true);
                    return;
                }
                const left = isFinite(since) ? settleMs - since : settleMs;
                root.agentAfter(Math.max(20, Math.min(100, left)), waitQuiet);
            });
        };
        const waitCommit = function () {
            if (!live())
                return;
            if (Date.now() >= deadline) {
                done(false);
                return;
            }
            if (root.agentDialog) {
                waitQuiet();
                return;
            }
            const navigating = root.pageGeneration !== startGeneration || webView.loading;
            const committed = String(webView.url) !== startUrl || !webView.loading;
            if (navigating && !committed) {
                root.agentAfter(50, waitCommit);
                return;
            }
            waitQuiet();
        };
        // A moment for a navigation the step started to begin at all.
        root.agentAfter(Math.min(100, Math.max(0, deadline - Date.now())), waitCommit);
    }

    function agentWaitFor(kind, value, deadline, live, done) {
        if (!live())
            return;
        if (root.agentDialog) {
            done(false);
            return;
        }
        root.agentRun("globalThis.__omawebAgent.present(" + JSON.stringify(kind) + ", "
                      + JSON.stringify(value) + ")", function (found) {
                          if (found === true) {
                              done(true);
                              return;
                          }
                          if (Date.now() >= deadline) {
                              done(false);
                              return;
                          }
                          root.agentAfter(100, function () {
                              root.agentWaitFor(kind, value, deadline, live, done);
                          });
                      });
    }

    // A click takes Qt's focus for a moment and gives it back, which the
    // window's own items hear. So it waits while the reader is in them.
    function agentWhenInterfaceFree(deadline, live, done) {
        if (!live())
            return;
        if (QtAgentInput.focusPlace(webView.Window.window) !== "interface") {
            done(true);
            return;
        }
        if (Date.now() >= deadline) {
            done(false);
            return;
        }
        root.agentAfter(100, function () {
            root.agentWhenInterfaceFree(deadline, live, done);
        });
    }

    // A workspace switch hides the window and shows it again, and a page that
    // is not drawing is black afterwards until Chromium makes a new frame,
    // which a page with nothing moving on it never does of its own (#352,
    // #517). Chromium draws on for a page that animates, and what a still page
    // lacks is the attachment to the compositor, which hiding and showing the
    // view makes anew, as switching tabs does. This is done as the window's
    // exposure returns, ahead of the window's first frame, because the page is
    // black from that frame on and every frame it waits is seen.
    //
    // Showing a view that is hidden for another reason would put a background
    // tab on screen, so only a view that is on screen is nudged. Hiding it
    // drops the keyboard the reader had in the page, so it is given back, and
    // only if the page had it: the nudge never moves focus to a page that did
    // not.
    WindowExposure {
        window: webView.Window.window
        onGoingAway: root.keepPageAsLeft()
        onExposedAgain: root.attachPageToCompositorAgain()
    }
    // Only the view on screen is in the window's picture.
    function keepPageAsLeft() {
        if (webView.visible)
            pageAsLeft.take();
    }
    function attachPageToCompositorAgain() {
        if (!webView.visible) {
            pageAsLeft.release();
            return;
        }
        const hadFocus = webView.activeFocus;
        webView.visible = false;
        webView.visible = true;
        root.coverUntilPageFrame();
        if (hadFocus)
            webView.forceActiveFocus();
    }

    // What the page area shows from the window's return until the page has
    // made its first new frame. The engine draws the frame it has as an opaque
    // texture, and after the window was away that texture is black, so a colour
    // behind the view would never be seen: the cover is over it. It is the
    // colour the page itself reported, so the wait is blank in the page's
    // colour instead of black; before the page has painted it is the theme's.
    // A page whose ground is dark and whose content is light would still come
    // back as a dark flash (#702), so the picture the window took of the page
    // as it went away is over the colour, when there is one that still fits:
    // the page has not been resized and has not moved on to another document.
    // It is up before the window's first frame, and it comes down shortly
    // after the page says its frame was made, or after a time that does not
    // depend on the page saying so: a page the script does not reach, such as
    // an error page, never will.
    property color pageGroundColor: "white"
    // The ground as it is drawn. `getComputedStyle` reads a darkened page's ground
    // as the white it is written in, so the cover would be white over a dark page.
    // The engine draws it through the role mapping above, so the cover is the
    // reported ground through the same mapping: white is the darkening ground.
    // An engine that inverts instead darkens only a background brighter than
    // 205 of 255, and the inverted lightness, floored at about 7%, is dark where
    // the page is but approximate (#936).
    readonly property color coverGroundColor: {
        // A page left as written is covered in the ground it reported, which on
        // a wrapper's theme is the wrapper's and not the canvas's.
        if (root.darkenPage && root.pageOwnGroundDark)
            return root.pageOwnGroundColor;
        const ground = root.pageGroundColor;
        if (root.darkened && root.engineDarkensByRole)
            return root.darkenedGround(ground);
        const brightness = 255 * (0.299 * ground.r + 0.587 * ground.g + 0.114 * ground.b);
        if (!root.darkened || brightness <= root.darkGroundBrightness)
            return ground;
        return Qt.hsla(Math.max(0, ground.hslHue), ground.hslSaturation, Math.max(0.07, 1 - ground.hslLightness),
                       1);
    }
    property bool awaitingPageFrame: false
    function readPageGround(body) {
        let css = "";
        try {
            css = JSON.parse(body);
        } catch (error) {
            return;
        }
        const channels = /^rgba?\(\s*(\d+)[,\s]+(\d+)[,\s]+(\d+)/.exec(css);
        if (channels)
            root.pageGroundColor = Qt.rgba(channels[1] / 255, channels[2] / 255, channels[3] / 255,
                                           1);
    }
    function readOwnGround(body) {
        let css = "";
        try {
            css = JSON.parse(body);
        } catch (error) {
            return;
        }
        const channels = /^rgba?\(\s*(\d+)[,\s]+(\d+)[,\s]+(\d+)/.exec(css);
        if (!channels)
            return;
        const colour = Qt.rgba(channels[1] / 255, channels[2] / 255, channels[3] / 255, 1);
        const brightness = 0.299 * channels[1] + 0.587 * channels[2] + 0.114 * channels[3];
        root.pageOwnGroundColor = colour;
        root.pageOwnGroundDark = brightness <= root.darkGroundBrightness;
    }
    function coverUntilPageFrame() {
        root.awaitingPageFrame = true;
        pageFrameArrival.stop();
        pageFrameGiveUp.restart();
        webView.runJavaScript("globalThis.__omawebAfterFrame && globalThis.__omawebAfterFrame()",
                              WebEngineScript.ApplicationWorld);
    }
    onAwaitingPageFrameChanged: {
        if (!root.awaitingPageFrame)
            pageAsLeft.release();
    }
    Timer {
        id: pageFrameGiveUp
        interval: 400
        onTriggered: root.awaitingPageFrame = false
    }
    // The frame the page made still has to reach the screen, which takes the
    // compositor a frame or two after the page has made it.
    Timer {
        id: pageFrameArrival
        interval: 50
        onTriggered: {
            pageFrameGiveUp.stop();
            root.awaitingPageFrame = false;
        }
    }

    WebEngineView {
        id: webView
        objectName: "qtWebView"
        anchors.fill: parent
        profile: root.resolvedProfile()
        // Where a save from the page's menu goes. The profile reads it from
        // the download's view and clears it once the download has started.
        property string preparedDownloadPath: ""
        // Where the Space's profile puts a download this page starts for an
        // Agent, and whom it tells.
        readonly property string agentDownloadDirectory: root.agentOwned
                                                         ? root.agentDownloadDirectory : ""
        function noteAgentDownload(entry) {
            root.noteAgentDownload(entry);
        }
        // Chromium draws a PDF in a sandboxed viewer of its own, with find,
        // zoom, print and download inside it. Without this the profile
        // downloads the document instead, which is what an engine with no such
        // viewer does.
        settings.pdfViewerEnabled: true
        // A site hands the reader to a desktop app with an address in the
        // app's own scheme, often from a script or a redirect rather than a
        // click, as Slack's sign-in does (#746). Qt's default lets only a
        // click through, and drops the rest before Omaweb hears of them;
        // here every one reaches `requestExternalProtocol`, which asks.
        settings.unknownUrlSchemePolicy: WebEngineSettings.AllowAllUnknownUrlSchemes
        // A page may ask for the screen. Omaweb answers the request rather than
        // the engine, so the shell can say whose page took it and hand it back.
        settings.fullScreenSupportEnabled: true
        // Opening one selected local document must not give that document a
        // directory-wide read capability. Related resources need a server or
        // an explicit file-selection grant of their own. Chromium withholds the
        // same capability by default, and grants the remote one below, so a
        // page written against a browser renders here as its author saw it.
        settings.localContentCanAccessFileUrls: false
        settings.localContentCanAccessRemoteUrls: true
        // Chromium paints this under the page for the page's whole life, and
        // it is held: the white a page without a ground is written against is
        // given by the page's own script, not by changing this.
        backgroundColor: root.pageBackgroundColor
        focus: root.pageTakesFocus
        userScripts.collection: root.userScriptList()
        // Chromium's autoplay policy is per view. Requiring a gesture blocks
        // muted autoplay along with audible autoplay, so the shell decides
        // instead: it turns the requirement off once the page has nothing left
        // to gain by starting — either the tab is muted or the reader has
        // already dealt with the origin.
        settings.playbackRequiresUserGesture: !root.autoplayAllowed
        settings.forceDarkMode: root.darkened

        onRecommendedStateChanged: root.applyPageLifecycle()

        onRenderProcessTerminated: function (terminationStatus, exitCode) {
            // Said in the log as well, so a crash is seen where nothing else
            // looks for one: the engine's contract tests fail on this text
            // (#994), so they have to change with it. It leaves the page's
            // address out, as every log of Omaweb's does, so a private
            // window's pages stay out of the journal.
            if (terminationStatus !== WebEngineView.NormalTerminationStatus)
                console.warn("A page's renderer ended: status " + terminationStatus
                             + ", exit code " + exitCode);
            // The dialog went with the page that showed it.
            root.forgetAgentDialog();
            // Nothing draws the page now, and the id may soon name another
            // process, so nothing is read of it (#997).
            root.reportedRenderProcessPid = 0;
            root.rendererFailed(qsTr("Renderer stopped with exit code %1").arg(exitCode));
        }

        // Deferred rather than answered: Chromium blocks the load while the
        // shell decides, which is what makes blocking the default. A failure
        // in a subresource or in a frame is reported with that fact attached
        // rather than filtered out here — refusing it is the shell's rule to
        // state, and the shell has to be able to say it refused one.
        onCertificateError: function (error) {
            error.defer();
            const chain = QtCertificates.refusedChain(error);
            if (error.isMainFrame) {
                root.certificateErrorRaisedForLoad = true;
                root.certificateErrorOrigin = root.originLabel(error.url);
                root.certificateChain = chain;
            }
            const requestId = String(++root.nextCertificateErrorId);
            root.pendingCertificateErrors[requestId] = error;
            root.certificateErrorRaised(requestId, {
                                            "url": String(error.url),
                                            "origin": root.originLabel(error.url),
                                            "description": error.description,
                                            "overridable": error.overridable,
                                            "mainFrame": error.isMainFrame,
                                            "fatal": root.fatalCertificateError(error.type),
                                            "certificateChain": chain
                                        });
        }

        // Chromium keeps the node the menu was opened over, and Omaweb has to
        // know that it has one: nothing on the view reports it, and the action
        // that reads it crashes when there is none. Accepting the request is
        // what stops the engine drawing a menu of its own over Omaweb's.
        onContextMenuRequested: function (request) {
            root.contextMenuTargetKnown = true;
            root.lastContextMediaType = root.mediaTypeName(request.mediaType);
            request.accepted = true;
            root.pageContextRequested({
                                          "x": request.position.x,
                                          "y": request.position.y,
                                          "selectedText": request.selectedText,
                                          "linkText": request.linkText,
                                          "linkUrl": request.linkUrl,
                                          "mediaUrl": request.mediaUrl,
                                          "mediaType": root.mediaTypeName(request.mediaType),
                                          "editable": request.isContentEditable,
                                          "pageGeneration": root.pageGeneration
                                      });
        }

        // Accepting the request is what stops the engine's own tooltip, in the
        // way the menu above is taken. Chromium reports the point in the view's
        // coordinates and leaves the text on a withdrawal, so the type decides
        // what is passed on rather than the text being tested for emptiness: a
        // page may raise a tooltip whose title really is empty.
        onTooltipRequested: function (request) {
            request.accepted = true;
            const showing = request.type === TooltipRequest.Show;
            root.pageTooltipRequested({
                                          "visible": showing,
                                          "text": showing ? request.text : "",
                                          "x": request.x,
                                          "y": request.y,
                                          "pageGeneration": root.pageGeneration
                                      });
        }

        onRenderProcessPidChanged: root.refreshRenderProcessPid()
        onRecentlyAudibleChanged: root.refreshMediaHeard()
        onLoadingChanged: function (loadRequest) {
            root.refreshRenderProcessPid();
            // A view made for an Agent has its page from its first load.
            agentNetwork.attachIfReady();
            if (loadRequest.status === WebEngineView.LoadStartedStatus) {
                historySwipe.cancel();
                // A new document leaves behind what the last one reported.
                // An attempt to open an app starts a load too, but its report
                // has been taken by then.
                if (/^(https?|file):/i.test(String(loadRequest.url)))
                    root.externalProtocolReports = ({});
                root.problemEvent("navigated", loadRequest.url, "");
                // A glide the reader's fingers gave the last document would scroll this one.
                QtPageGlide.stopIn(webView);
                root.pageGeneration += 1;
                root.documentReported = false;
                // The next document starts darkened, before it exists, so none
                // of it is drawn white: a report from the script comes after
                // its first paint. A route inside a document starts no load.
                root.pageOwnGroundDark = false;
                root.blockingRulesChangedSinceLoad = false;
                root.loadSetOutFrom = loadRequest.url;
                root.announceDocument(loadRequest.url);
                // The page being left takes its length with it, so the bar is
                // not drawn for the last document while the next one arrives.
                root.forgetPageScroll();
                // A press on the page being left says nothing about where a
                // window the next page asks for should come from.
                root.pressOrigin = Qt.rect(0, 0, 0, 0);
                root.formField = null;
                // The address being loaded, not the one still on show: a
                // refusal the outgoing document earned belongs to it.
                root.announcePage(loadRequest.url);
                root.javaScriptDialogsBlocked = false;
                // The document being left is still stopped on its dialog,
                // which holds the navigation back until it is answered, so
                // it is dismissed as the reader's own would be.
                root.answerAgentDialog(false, "");
                root.lastLoadFailed = false;
                root.lastLoadNameUnresolved = false;
                root.certificateErrorRaisedForLoad = false;
                root.certificateChain = [];
                root.httpsUpgradeFailure = ({});
                // The node Chromium is holding belonged to the page being
                // replaced. What is at those coordinates now is not what the
                // reader pointed at, so the next keyboard request picks again.
                root.contextMenuTargetKnown = false;
                // The matches were in the page being replaced. The query is the
                // reader's and stays, ready to run against what arrives.
                root.forgetFindMatches();
                // The document about to be created has been given nothing
                // yet, whatever the last one had.
                root.genericCosmeticRulesInjected = false;
                root.documentSurveyed = false;
                return;
            }
            // A style saved while the load ran may have reached the document
            // being left, or the script before the new one was installed.
            root.siteStyleNavigation = "";
            root.applySiteStyle();
            // A document that loaded surveyed itself when its DOM was parsed
            // and verified the site stylesheet with the answer, unless the
            // survey script never reached it. The DOM is often parsed before
            // the load is over, so a rule change in between came after the
            // survey and is put in here, for a document the reader stopped as
            // for one that finished. One that did not load gets the site
            // stylesheet verified here.
            if (root.blockingRulesChangedSinceLoad && loadRequest.status
                    !== WebEngineView.LoadFailedStatus)
                root.reapplyBlockingRules();
            else if (loadRequest.status !== WebEngineView.LoadSucceededStatus)
                root.applyCosmeticRules();
            else if (!root.documentSurveyed)
                root.surveyGenericCosmeticRules();
            if (loadRequest.status === WebEngineView.LoadSucceededStatus && root.httpsOnlyPolicy)
                root.arrivedThroughHttpsUpgrade = root.httpsOnlyPolicy.arrived(root.spaceId,
                                                                               loadRequest.url);
            if (loadRequest.status === WebEngineView.LoadFailedStatus && root.httpsOnlyPolicy) {
                // Every failure ends the load, so the policy hears of each.
                // A certificate the upgraded address could not prove is the
                // certificate interstitial's, as it is for any https page.
                const failure = root.httpsOnlyPolicy.failed(root.spaceId, loadRequest.url);
                if (failure.plainUrl !== undefined && loadRequest.errorDomain
                        !== WebEngineView.CertificateErrorDomain) {
                    failure.error = loadRequest.errorString;
                    root.httpsUpgradeFailure = failure;
                }
                root.arrivedThroughHttpsUpgrade = false;
            }
            if (loadRequest.status === WebEngineView.LoadFailedStatus) {
                root.problemEvent("load failed", loadRequest.url, loadRequest.errorString);
                root.lastLoadFailed = true;
                // Chromium reports a name it could not look up as a connection
                // error: ERR_NAME_NOT_RESOLVED, or ERR_NAME_RESOLUTION_FAILED
                // when the resolver itself failed. Qt's DNS domain is for the
                // resolver's own internal errors.
                root.lastLoadNameUnresolved = loadRequest.errorCode === -105
                        || loadRequest.errorCode === -137 || loadRequest.errorDomain
                        === WebEngineView.DnsErrorDomain;
            }
            // A document the script does not reach, a `data:` page, an error
            // page or a viewer of the engine's own, reports neither moment: it
            // keeps the canvas of the page before it, white after any page has
            // painted, and is on show once its load is over.
            if (!loading) {
                if (root.documentReported)
                    lateCanvas.restart();
                else
                    root.documentPainted = true;
            }
            // A load that arrived without a certificate failure clears the
            // report. The certificate that failed may since have been fixed,
            // and the adapter must not keep saying otherwise — the engine's
            // own memory of an accepted certificate is the shell's to carry,
            // because the adapter cannot tell a fixed certificate from a
            // waived one and must not guess.
            if (loadRequest.status === WebEngineView.LoadSucceededStatus &&
                    !root.certificateErrorRaisedForLoad) {
                root.certificateErrorOrigin = "";
            }
            // The chain the load ended on. A load stopped part way keeps what
            // it had; one the engine reports no chain for keeps the chain a
            // failure named.
            if (loadRequest.status === WebEngineView.LoadSucceededStatus || loadRequest.status
                    === WebEngineView.LoadFailedStatus) {
                const arrived = QtCertificates.arrivedChain(loadRequest);
                if (arrived.length > 0)
                    root.certificateChain = arrived;
            }
            if (!loading)
                root.applyKeyboardNavigationConfiguration();
        }

        onNewWindowRequested: function (request) {
            if (root.popupRefused(request.destination, request.requestedUrl))
                return;
            if (request.destination === WebEngineNewWindowRequest.InNewBackgroundTab)
                root.backgroundTabRequested(request.requestedUrl);
            else if (root.isAuxiliaryDestination(request.destination))
                root.auxiliaryWindowRequested(request, request.requestedUrl);
            else
                root.newTabRequested(request, request.requestedUrl);
        }

        onNavigationRequested: function (request) {
            // Qt sends a redirect's request before the interceptor can send
            // it elsewhere, so a redirect to a plain address HTTPS-only mode
            // would upgrade is stopped here, before it is fetched, and the
            // address loaded as a navigation of its own, which the interceptor
            // sends over HTTPS before it leaves.
            if (request.isMainFrame && request.navigationType
                    === WebEngineNavigationRequest.RedirectNavigation && root.httpsOnlyPolicy
                    && root.httpsOnlyPolicy.sendsOverHttps(root.spaceId, request.url)) {
                const plainUrl = request.url;
                request.reject();
                Qt.callLater(function () {
                    root.currentUrl = plainUrl;
                });
                return;
            }
            // A redirect is asked about here, before its destination is even
            // fetched, which is the last moment before the arriving document
            // runs its own scripts; the address property moves only once the
            // document has committed, when those scripts have run already.
            if (request.isMainFrame && request.navigationType
                    === WebEngineNavigationRequest.RedirectNavigation) {
                root.problemEvent("redirected", request.url, "");
                root.announceDocument(request.url);
            }
            const address = String(request.url);
            const scheme = address.substring(0, address.indexOf(":")).toLowerCase();
            // chrome-extension is the engine's own scheme for a Known
            // extension's pages, and it belongs to this browser as much as
            // omaweb does. Sending it down the external-protocol path would
            // ask the reader whether to hand their password manager's popup to
            // another application.
            if (scheme === "http" || scheme === "https" || scheme === "file" || scheme === "about"
                    || scheme === "data" || scheme === "omaweb" || scheme === "chrome-extension") {
                // What the last load said about its certificate belongs to that
                // load, and a new navigation is a new load even where Qt says
                // nothing of it: Qt raises no start for a navigation that
                // begins while another load is still running, a reload among
                // them, and the reset at the start alone carried a refused
                // chain over to a page that never raised a failure. A redirect
                // continues the navigation it came from.
                if (request.isMainFrame && request.navigationType
                        !== WebEngineNavigationRequest.RedirectNavigation) {
                    root.certificateErrorRaisedForLoad = false;
                    root.certificateChain = [];
                }
                // Site rules and scriptlets are named by host, which only a
                // web address has.
                if (request.isMainFrame && (scheme === "http" || scheme === "https")) {
                    root.installBlockingScript(request.url);
                    root.siteStyleNavigation = request.url;
                    if (root.installSiteStyleScript(request.url).length > 0)
                        root.siteStyleInjected = true;
                }
                return;
            }
            request.reject();
            root.requestExternalProtocol(request.url, request.isMainFrame);
        }

        onWindowCloseRequested: root.windowCloseRequested()

        onFindTextFinished: function (result) {
            // A result for the page being replaced would otherwise report
            // matches against the page that replaced it.
            if (root.findGeneration !== root.pageGeneration)
                return;
            root.findMatchCount = result.numberOfMatches;
            root.findActiveMatch = result.activeMatch;
        }

        onPdfPrintingFinished: function (filePath, success) {
            root.printFinished(filePath, success);
        }

        // Accepted here and reported to the shell, which is what makes site
        // fullscreen a state Omaweb is in rather than something the engine did
        // to the window behind its back.
        // Accepted last, once Omaweb is in the state it is accepting. Accepting
        // first would leave a page laid out for a screen it has been promised
        // and not given if anything here failed, and the reader looking at a
        // broken page in a window that never changed.
        onFullScreenRequested: function (request) {
            // The origin is named before the state changes: the shell reports
            // who took the screen the moment it hears that someone did.
            root.siteFullscreenOrigin = request.toggleOn ? root.originLabel(request.origin) : "";
            root.siteFullscreenActive = request.toggleOn;
            request.accept();
        }

        onJavaScriptConsoleMessage: function (level, message, lineNumber, sourceId) {
            const report = root.pageReport(message);
            if (!report) {
                if (message === "__omaweb_keyboard_hint_mode__:1")
                    root.keyboardNavigationHintModeActive = true;
                else if (message === "__omaweb_keyboard_hint_mode__:0")
                    root.keyboardNavigationHintModeActive = false;
                else
                    root.pageConsoleMessage(level, message, lineNumber, String(sourceId),
                                            root.pageGeneration);
                return;
            }
            if (report.channel.startsWith("site_style_")) {
                root.pickerReported(report.channel, report.body);
            } else if (report.channel === "site_data_cleared") {
                try {
                    const cleared = JSON.parse(report.body);
                    root.pageSiteDataCleared(String(cleared.origin), cleared.cleared,
                                             cleared.refused.length > 0 ? cleared.refused.join(
                                                                              " and ")
                                                                          + " could not be emptied" :
                                                                          "");
                } catch (error) {
                    root.pageSiteDataCleared("", [], "the page did not answer");
                }
            } else if (report.channel === "external_protocol") {
                try {
                    const named = JSON.parse(report.body);
                    root.externalProtocolReports[root.externalProtocolKey(named.destination)] = {
                        "destination": String(named.destination),
                        "origin": String(named.origin),
                        "userInitiated": named.userInitiated === true
                    };
                } catch (error) {
                    console.warn("Could not read external protocol origin: " + error);
                }
            } else if (report.channel === "press_origin") {
                try {
                    root.recordPressOrigin(JSON.parse(report.body));
                } catch (error) {
                    console.warn("Could not read the press origin: " + error);
                }
            } else if (report.channel === "form_field") {
                try {
                    root.recordFormField(JSON.parse(report.body));
                } catch (error) {
                    root.formField = null;
                }
            } else if (report.channel === "frame_offset") {
                try {
                    root.recordFrameOffset(JSON.parse(report.body));
                } catch (error) {
                    console.warn("Could not read where a frame stands: " + error);
                }
            } else if (report.channel === "card_submit") {
                try {
                    root.takeSubmittedCard(JSON.parse(report.body));
                } catch (error) {
                    console.warn("Could not read which frame submitted a card");
                }
            } else if (report.channel === "form_submit") {
                try {
                    const reported = JSON.parse(report.body);
                    const fields = [];
                    for (const field of Array.isArray(reported) ? reported : [])
                        fields.push({
                                        "name": String(field.name),
                                        "value": String(field.value)
                                    });
                    if (fields.length > 0)
                        root.formSubmitted(fields);
                } catch (error) {
                    console.warn("Could not read the submitted form: " + error);
                }
            } else if (report.channel === "form_key") {
                try {
                    root.formKeyPressed(String(JSON.parse(report.body)));
                } catch (error) {
                    console.warn("Could not read the suggestion key: " + error);
                }
            } else if (report.channel === "page_scroll") {
                root.readPageScroll(report.body);
            } else if (report.channel === "cosmetic_survey") {
                root.readCosmeticSurvey(report.body);
            } else if (report.channel === "procedural_filters") {
                root.readProceduralFilters(report.body);
            } else if (report.channel === "media_session") {
                try {
                    root.pageMediaSession = JSON.parse(report.body);
                } catch (error) {
                    // A page that cannot be read declares nothing, which is
                    // what a page with no media session declares too.
                    root.pageMediaSession = {};
                }
            } else if (report.channel === "media_playing") {
                try {
                    root.recordMediaPlaying(JSON.parse(report.body));
                } catch (error) {
                    console.warn("Could not read whether media is playing: " + error);
                }
            } else if (report.channel === "document_created") {
                // The picker and a preview are the document's, and go with
                // it. A load that leaves the document, as a download, another
                // app's address or an answer with nothing do, leaves them.
                root.picking = false;
                root.previewedHidden = [];
                root.forgetMediaFrames();
                root.forgetFormFrames();
                root.documentReported = true;
                root.groundWatched = false;
                root.followGroundWatch();
                lateCanvas.stop();
                root.documentPainted = false;
                pageAsLeft.release();
            } else if (report.channel === "document_painted") {
                root.documentPainted = true;
            } else if (report.channel === "frame_after_return") {
                if (root.awaitingPageFrame)
                    pageFrameArrival.restart();
            } else if (report.channel === "page_ground") {
                root.readPageGround(report.body);
            } else if (report.channel === "own_ground") {
                root.readOwnGround(report.body);
            } else if (report.channel === "ground_watch") {
                root.groundWatched = report.body === '"on"';
            } else if (report.channel === "user_activation") {
                root.userActivated();
            }
        }

        onPermissionRequested: function (request) {
            const permission = root.permissionName(request.permissionType);
            const decision = root.permissionController
                  ? root.permissionController.permissionDecision(request.origin, permission,
                                                                 root.spaceId) : 0;
            if (decision === 1 || decision === 2)
                request.grant();
            else if (decision === 3)
                request.deny();
            else {
                const requestId = String(++root.nextPermissionRequestId);
                root.pendingPermissions[requestId] = request;
                root.problemEvent("permission asked", request.origin, permission);
                root.sitePermissionRequested(requestId, request.origin.toString(), permission);
            }
        }

        onJavaScriptDialogRequested: function (request) {
            request.accepted = true;
            if (root.javaScriptDialogsBlocked) {
                request.dialogReject();
                return;
            }
            let suffix = "alert";
            if (request.type === JavaScriptDialogRequest.DialogTypeConfirm)
                suffix = "confirm";
            else if (request.type === JavaScriptDialogRequest.DialogTypePrompt)
                suffix = "prompt";
            else if (request.type === JavaScriptDialogRequest.DialogTypeBeforeUnload)
                suffix = "before-unload";
            if (root.agentOwned) {
                root.holdAgentDialog(request, suffix);
                return;
            }
            const requestId = String(++root.nextBrowserPromptId);
            const kind = "javascript-" + suffix;
            root.pendingBrowserPrompts[requestId] = {
                "request": request,
                "kind": kind
            };
            root.browserPromptRequested(requestId, {
                                            "kind": kind,
                                            "origin": request.securityOrigin.toString(),
                                            "message": request.message,
                                            "defaultText": request.defaultText
                                        });
        }

        onAuthenticationDialogRequested: function (request) {
            request.accepted = true;
            const requestId = String(++root.nextBrowserPromptId);
            root.pendingBrowserPrompts[requestId] = {
                "request": request,
                "kind": "http-authentication"
            };
            root.browserPromptRequested(requestId, {
                                            "kind": "http-authentication",
                                            "origin": request.url.toString(),
                                            "message": qsTr("Sign in to %1").arg(root.originLabel(
                                                                                     request.url)),
                                            "detail": request.realm
                                        });
        }

        // The first step is on the request when it arrives; each later one,
        // a wrong PIN's second ask included, comes as a state change.
        onWebAuthUxRequested: function (request) {
            const requestId = String(++root.nextSecurityKeyId);
            root.pendingSecurityKeys[requestId] = request;
            request.stateChanged.connect(function () {
                root.presentSecurityKey(requestId);
            });
            root.presentSecurityKey(requestId);
        }

        onFileDialogRequested: function (request) {
            request.accepted = true;
            if (root.agentOwned && root.answerAgentFileSelection(request))
                return;
            const requestId = String(++root.nextBrowserPromptId);
            let mode = "open";
            if (request.mode === FileDialogRequest.FileModeOpenMultiple)
                mode = "open-multiple";
            else if (request.mode === FileDialogRequest.FileModeUploadFolder)
                mode = "folder";
            else if (request.mode === FileDialogRequest.FileModeSave)
                mode = "save";
            root.pendingFileSelections[requestId] = request;
            root.fileSelectionRequested(requestId, {
                                            "mode": mode,
                                            "mimeTypes": request.acceptedMimeTypes,
                                            "suggestedName": request.defaultFileName
                                        });
        }
    }
}
