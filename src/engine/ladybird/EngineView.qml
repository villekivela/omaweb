import QtQuick
import Omaweb.Engine.Ladybird

// Ladybird's engine view. It keeps the whole contract the shell reads
// (`EngineViewContract.cpp`) and carries out the part Ladybird can do: a page
// that navigates, with its title, icon and state. What it cannot do yet is
// reported through `capabilities` and answered as nothing, never as a control
// that appears to work. Each gap is turned on only by the change that makes
// the contract pass for it.
Item {
    id: root

    LadybirdPage {
        id: page

        profilePath: root.profilePath
        onRenderProcessGone: reason => root.rendererFailed(reason)
    }

    LadybirdPageItem {
        anchors.fill: parent
        page: page
    }

    property alias currentUrl: page.url
    readonly property string pageTitle: page.title
    readonly property url pageIconUrl: page.iconUrl
    readonly property bool loading: page.loading
    readonly property bool documentPainted: page.documentPainted
    readonly property bool canGoBack: page.canGoBack
    readonly property bool canGoForward: page.canGoForward
    readonly property int renderProcessPid: page.renderProcessPid
    readonly property int capabilities: page.capabilities
    readonly property bool pageHasFocus: root.activeFocus

    property var permissionController: null
    property var engineContentBlocker: null
    property var engineCookiePolicy: null
    property int pageGeneration: 0
    property real historySwipeProgress: 0
    property var previewedHidden: []
    property color pageBackgroundColor: "#16151d"
    property string certificateErrorOrigin: ""
    property bool lastLoadFailed: false
    readonly property var browserProfile: root.sharedProfile ? root.sharedProfile : root
    property bool pageAudible: false
    property var pageMediaSession: ({})
    property bool audioMuted: false
    property string swipeAction: "back-and-forward"
    property real swipeDistance: 120
    property string profilePath: ""
    property var sharedProfile: null
    property var contentBlocker: null
    property var siteStyles: null
    property bool picking: false
    property var pick: ({})
    property var hiddenCounts: ({})
    property string spaceId: ""
    property var keyboardNavigationConfiguration: ({})
    property bool keyboardNavigationHintModeActive: false
    property string keyboardNavigationScriptSource: ""
    property bool developerToolsAttached: false
    property var developerToolsView: null
    property var developerToolsColors: ({})
    property color pageControlAccent: "transparent"
    property var pagePalette: null
    property var httpsUpgradeFailure: ({})
    property bool arrivedThroughHttpsUpgrade: false
    property real pageScrollOffset: 0
    property real pageScrollLength: 0
    property real pageViewportLength: 0
    property string findQuery: ""
    property int findMatchCount: 0
    property int findActiveMatch: 0
    property real zoomFactor: 1.0
    property bool autoplayAllowed: false
    property bool pageFrozen: false
    property bool darkenPage: false
    property bool siteFullscreenActive: false
    property string siteFullscreenOrigin: ""
    property string connectionState: "unknown"
    property bool insecureContentBlocked: false
    property var certificateChain: []
    property rect pressOrigin: Qt.rect(0, 0, 0, 0)
    property var formField: null
    property var paymentCardFills: []
    property bool pageTakesFocus: true
    property int agentNextLabel: 1
    property bool agentOwned: false
    property string agentDownloadDirectory: ""
    property var securityKeyTransports: []

    function respondToPermission(requestId, decision) {
    }

    function goBack() {
        page.goBack();
    }
    function goForward() {
        page.goForward();
    }
    function reloadPage() {
        page.reload();
    }
    // Ladybird has no cache bypass to ask for, so this is an ordinary reload.
    function reloadPageBypassingCache() {
        page.reload();
    }
    function stopLoading() {
        page.stop();
    }

    // Not carried out yet: each is a no-op until its capability is on.
    function findText(text, backwards) {
    }
    function clearFind() {
    }
    function setZoomFactor(factor) {
    }
    function scrollPageTo(offset) {
    }
    function printPage(destination) {
    }
    function capturePage(destination) {
    }
    function capturePageFully(destination) {
    }
    function answerAgentVerb(requestId, verb, args) {
    }
    function releasePageFocus() {
    }
    function cancelAgentVerbs() {
    }
    function exitSiteFullscreen() {
    }
    function startPicking() {
    }
    function stopPicking() {
    }
    function movePick(direction) {
    }
    function widenPick(direction) {
    }
    function setPickSelector(selector) {
    }
    function hidePick() {
    }
    function countHidden(selectors) {
    }
    function previewHidden(selectors, hidden) {
    }
    function focusPage() {
    }
    function checkForEditedFormState(callback) {
    }
    function acceptNewWindowRequest(request) {
    }
    function showAsTab() {
    }
    function showAsActiveTab() {
    }
    function configureKeyboardNavigation(configuration) {
    }
    function invokeMediaAction(action) {
    }
    function attachDeveloperTools() {
    }
    function detachDeveloperTools() {
    }
    function inspectElement() {
    }
    function requestPageContextMenu() {
    }
    function respondToBrowserPrompt(requestId, accepted, response) {
    }
    function respondToCertificateError(requestId, accepted) {
    }
    function clearPageSiteData() {
    }
    function respondToFileSelection(requestId, files) {
    }
    function respondToSecurityKey(requestId, answer) {
    }
    function performPageContextAction(action, destination) {
    }
    function showFormSuggestions(shown, highlighted) {
    }
    function fillFormField(value) {
    }
    function fillAddress(address, serial) {
    }
    function fillPaymentCard(card, serial) {
    }
    function forgetTypedInput() {
    }

    signal developerToolsClosed
    signal printFinished(string destination, bool succeeded)
    signal pageCaptured(string destination, bool succeeded, string reason)
    signal pageContextRequested(var context)
    signal pageTooltipRequested(var tooltip)
    signal pageSwiped(int direction)
    signal formSubmitted(var fields)
    signal formKeyPressed(string key)
    signal paymentCardSubmitted(var card)
    signal browserPromptRequested(string requestId, var prompt)
    signal certificateErrorRaised(string requestId, var failure)
    signal pageSiteDataCleared(string origin, var cleared, string error)
    signal fileSelectionRequested(string requestId, var selection)
    signal securityKeyRequested(string requestId, var step)
    signal rendererFailed(string reason)
    signal newTabRequested(var request, url requestedUrl)
    signal auxiliaryWindowRequested(var request, url requestedUrl)
    signal windowCloseRequested
    signal backgroundTabRequested(url requestedUrl)
    signal pageConsoleMessage(int level, string message, int lineNumber, string sourceId,
                              int document)
    signal pageNetworkRequest(var report)
    signal problemEvent(string kind, url address, string detail)
    signal userActivated
    signal pickHidden(string selector)
    signal sitePermissionRequested(string requestId, string origin, string permission)
    signal agentVerbAnswered(int requestId, var answer)
}
