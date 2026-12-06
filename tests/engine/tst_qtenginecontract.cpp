#include "BrowserController.h"
#include "AgentCommand.h"
#include "AgentConsole.h"
#include "ContentBlocker.h"
#include "SiteStyles.h"
#include "QtCookiePolicy.h"
#include "QtDiagnosticOverrides.h"
#include "QtDrawnFavicons.h"
#include "EngineBuild.h"
#include "EngineCapabilities.h"
#include "PageDarkening.h"
#include "PageImages.h"
#include "EngineCapabilityExpectations.h"
#include "ExternalProtocolHandler.h"
#include "FontSettings.h"
#include "GlobalPrivacyControl.h"
#include "HttpsOnly.h"
#include "QtAgentInput.h"
#include "QtAgentNetwork.h"
#include "QtPageScripts.h"
#include "QtCertificates.h"
#include "QtContentBlocker.h"
#include "QtEnginePaths.h"
#include "QtExtensionWindows.h"
#include "QtHeldDownloads.h"
#include "QtPageFonts.h"
#include "QtPageGlide.h"
#include "QtHistorySwipe.h"
#include "QtPageInput.h"
#include "QtSecureDns.h"
#include "QtWebRtcPolicy.h"
#include "PageSnapshot.h"
#include "WindowExposure.h"
#include "ContentBlockerContract.h"
#include "EngineViewContract.h"
#include "PerformanceProbe.h"
#include "ProcessResources.h"
#include "SecureDns.h"
#include "Translations.h"
#include "WebRtcPolicy.h"

#if OMAWEB_CNAME_UNCLOAKING
#include <functional>
#include <optional>

// The patched engine's stand-in for DNS, exported for tests (ADR 0050). It is
// declared here rather than reached through Qt's private headers, which a
// development machine with another Qt beside the engine cannot compile.
namespace QtWebEngineCore {
using DnsAliasResolverForTesting = std::function<std::optional<QStringList>(const QString &host)>;
void setDnsAliasResolverForTesting(DnsAliasResolverForTesting resolver);
} // namespace QtWebEngineCore
#endif

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QBuffer>
#include <QClipboard>
#include <QColor>
#include <QDataStream>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSaveFile>
#include <QFile>
#include <QFontDatabase>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaMethod>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlProperty>
#include <QQuickImageProvider>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSslServer>
#include <QStyleHints>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QTimer>
#include <QTemporaryDir>
#include <QtMath>
#include <QUrlQuery>
#include <QtWebEngineQuick/qtwebenginequickglobal.h>
#include <QtWebEngineCore/QWebEngineCertificateError>
#include <QtWebEngineCore/QWebEngineClientHints>
#include <QtWebEngineCore/QWebEnginePermission>
#include <QtWebEngineCore/QWebEngineNewWindowRequest>
#include <QtWebEngineCore/QWebEnginePage>
#include <QtWebEngineCore/QWebEngineProfile>
#include <QtWebEngineCore/QWebEngineScript>
#include <QtWebEngineCore/QWebEngineWebAuthUxRequest>
#include <QtWebEngineQuick/QQuickWebEngineProfile>

#include <sys/resource.h>

#include <algorithm>
#include <csignal>
#include <memory>
#include <vector>

using omaweb::BrowserController;
using omaweb::EngineCapabilities;
using omaweb::SpaceStorage;
using omaweb::validateChromeBlockerContract;
using omaweb::validateEngineBlockerContract;
using omaweb::validateEngineViewContract;

// A stand-in for QtWebEngine's WebAuth UX request, whose constructor only the
// engine may call. It carries the properties the adapter reads and counts the
// answers it is given, so the adapter's translation can be checked step by
// step.
class FakeSecurityKeyRequest final : public QObject {
    Q_OBJECT
    Q_PROPERTY(int state MEMBER state CONSTANT)
    Q_PROPERTY(QStringList userNames MEMBER userNames CONSTANT)
    Q_PROPERTY(QString relyingPartyId MEMBER relyingPartyId CONSTANT)
    Q_PROPERTY(QVariantMap pinRequest MEMBER pinRequest CONSTANT)
    Q_PROPERTY(int requestFailureReason MEMBER requestFailureReason CONSTANT)

public:
    int state = 0;
    QStringList userNames;
    QString relyingPartyId;
    QVariantMap pinRequest;
    int requestFailureReason = 0;
    int cancels = 0;
    QString pin;
    QString account;

    Q_INVOKABLE void cancel() { ++cancels; }
    Q_INVOKABLE void setPin(const QString &value) { pin = value; }
    Q_INVOKABLE void setSelectedAccount(const QString &value) { account = value; }
};

// A blocker that answers everything a view asks and counts the cosmetic
// questions, so a test can tell a survey that ran from one that was skipped.
// Written out here rather than inside a test, because the contract test holds
// this very fake to the list the real blocker is held to.
// A blocker that records the page loads announced to it. Content blocking owns
// the Refusal tally, so an adapter that never says which document it is showing
// leaves all three panels reading zero and nothing else goes wrong to say so
// (#142).
class RecordingBlocker final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE void showPage(QObject *, const QString &spaceId, const QUrl &pageAddress, int)
    {
        m_announced.append({spaceId, pageAddress});
    }

    Q_INVOKABLE bool shouldBlockPopup(const QUrl &, const QUrl &, const QString &) const
    {
        return false;
    }
    Q_INVOKABLE QString cosmeticStyleSheet(const QUrl &) const { return {}; }
    Q_INVOKABLE QString scriptletSource(const QUrl &) const { return {}; }
    Q_INVOKABLE bool cosmeticSurveyWanted(const QUrl &, const QUrl &) const { return false; }
    Q_INVOKABLE QString genericCosmeticStyleSheet(
        const QUrl &, const QUrl &, const QStringList &, const QStringList &) const
    {
        return {};
    }
    Q_INVOKABLE QString proceduralActions(const QUrl &, const QUrl &) const
    {
        return QStringLiteral("[]");
    }
    Q_INVOKABLE QString proceduralFilterSource() const { return {}; }

    const QList<QPair<QString, QUrl>> &announced() const { return m_announced; }

signals:
    void rulesChanged();
    void configurationChanged();
    void elementsRefused(QObject *view, const QStringList &addresses);

private:
    QList<QPair<QString, QUrl>> m_announced;
};

static QByteArray blockerFakeSource()
{
    return QByteArrayLiteral(R"QML(
        import QtQml
        QtObject {
            property int genericRequests: 0
            // Every survey as it was asked, so a test can say what the page
            // reported and not only how often.
            property var surveys: []
            property bool surveyWanted: true
            signal rulesChanged()
            signal configurationChanged()
            signal elementsRefused(var view, var addresses)
            function showPage(view, spaceId, pageAddress, pageGeneration) {}
            function shouldBlockPopup(requestUrl, openerUrl, spaceId) { return false; }
            function cosmeticStyleSheet(url) { return ""; }
            function scriptletSource(url) { return ""; }
            function cosmeticSurveyWanted(url, pageUrl) { return surveyWanted; }
            function proceduralActions(url, pageUrl) { return "[]"; }
            function proceduralFilterSource() { return ""; }
            function genericCosmeticStyleSheet(url, pageUrl, classes, ids) {
                genericRequests += 1;
                surveys = surveys.concat([{ url: String(url), classes: Array.from(classes),
                                            ids: Array.from(ids) }]);
                return ".ad { display: none !important; }";
            }
        }
    )QML");
}

static QString keyboardNavigationPageScript()
{
    QFile file(QStringLiteral(OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH));
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return QString::fromUtf8(file.readAll());
}

class QtEngineContractTest final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void qtRefusesATrackerBehindACname();
    void qtLooksNothingUpForASiteWithBlockingOff();
    void qtReadsAPageAgainUnderTheRulesThatChangedSinceItLoaded();
    void qtTakesTheReadersSecureDnsResolver();
    void qtAsksTheEngineForSecureLookupsOnly();
    void qtFailsALookupTheResolverCannotAnswer();
    void qtReportsANameThatCouldNotBeLookedUp();
    void adaptersExposeSharedContract_data();
    void adaptersExposeSharedContract();
    void blockersExposeSharedContract();
    void adaptersAnnounceThePageTheyShow_data();
    void adaptersAnnounceThePageTheyShow();
    void mockReportsLifecycleEvents();
    void mockReportsNewWindowPurpose();
    void adaptersExposeKeyboardNavigationCommands_data();
    void adaptersExposeKeyboardNavigationCommands();
    void qtAdapterPropagatesPageState();
    void qtHistorySwipeNavigatesWithoutTakingPageScrolling();
    void qtNavigationDrivesPageLoadingIndicator();
    void qtPaintsThePageAgainWhenItsWindowIsExposedAgain();
    void qtKeepsTheKeyboardWhereItWasWhenItPaintsThePageAgain();
    void qtLeavesTheWindowsChordsToItFromATextField();
    void qtLeavesAHiddenPageHiddenWhenItsWindowIsExposedAgain();
    void qtShowsThePagesOwnColourWhereThePageDrawsNothing();
    void qtShowsThePageAsItWasUntilItDrawsAgain();
    void qtShowsAPageResizedWhileAwayInItsOwnColour();
    void qtShowsAPageThatMovedOnWhileAwayInItsOwnColour();
    void qtDarkensAPageWithNoDarkThemeAndLeavesADarkOneAlone();
    void qtDrawsADarkenedPageByColourRole();
    void qtDarkensAPageTowardTheThemesOwnColours();
    void qtAppliesDarkeningToTheOpenPageWithoutAReload();
    void qtLeavesAClassBasedDarkThemeAsWritten();
    void qtFollowsAStyleSheetThatArrivesLate();
    void qtLeavesAThemeOnAWrapperAsWritten();
    void qtStartsEachDocumentDarkenedAfterAPageLeftAlone();
    void qtKeepsAPagesOwnDarkThemeAfterBackAndForward();
    void qtRunsTheViewsScriptsAfterACrossSiteNavigation();
    void qtCoversAPageLeftAsWrittenInItsOwnGround();
    void qtKeepsAWhitePageDarkenedUnderADarkHeaderAndFooter();
    void qtKeepsAWhitePageDarkenedUnderAModalBackdrop();
    void qtKeepsAWhitePageDarkenedBesideADarkRail();
    void qtLeavesADarkThemeWithAWhiteCardAsWritten();
    void qtLeavesADarkPageWithALightSidebarAsWritten();
    void qtWatchesAPageOnlyWhileItIsDarkened();
    void qtReadsAGroundWrittenInAModernColourSpace();
    void qtDarkensAWhitePageWrittenInOklch();
    void qtCoversAPageWithAModernColourGroundInIt();
    void qtLeavesAPagesOwnDarkThemeAloneUnderADarkScheme();
    void qtTellsPagesThePalettesSchemeWhateverThePlatformSays();
    void qtCoversADarkenedPageInADarkColourWhenItsWindowReturns();
    void qtShowsNoWhiteFrameWhileADarkenedPageRedirects();
    void qtProfilesIsolateSiteStorage();
    void qtPrivateWindowsShareOneProfile();
    void qtSpaceProfilesKeepSiteStorageOnDisk();
    void qtDrawsAFaviconAfreshInEachRun();
    void qtRedrawsAFaviconWhenTheColourSchemeChanges();
    void qtShowsAnSvgFaviconOverARasterBesideIt();
    void qtSpaceProfilesAreBuiltInTheirOwnDirectories();
    void qtHostsAKnownExtensionThatMakesAnOffscreenDocument();
    void qtLooksUpTheActiveTabCallWhenItIsMade();
    void qtTellsAPageWhatItsPasskeysCanReach();
    void qtGivesAPageTheWindowAHiddenViewTakesAtOnce();
    void qtRunsAKnownExtensionsMainWorldScriptInAPage_data();
    void qtRunsAKnownExtensionsMainWorldScriptInAPage();
    void qtKeepsAKnownExtensionsRegisteredScriptAcrossARestart();
    void qtRoutesOnlyDialogDestinationsToAuxiliaryWindows();
    void qtTranslatesEachSecurityKeyStep_data();
    void qtTranslatesEachSecurityKeyStep();
    void qtAnswersASecurityKeyOutsideTheEnginesOwnCall();
    void qtKeyboardNavigationHonorsInputContracts_data();
    void qtKeyboardNavigationHonorsInputContracts();
    void qtLinkHintsOwnSingleKeyShortcuts();
    void qtHidesCosmeticRulesBeforeThePageRuns_data();
    void qtHidesCosmeticRulesBeforeThePageRuns();
    void qtScriptsEveryDocumentForItsOwnAddress();
    void qtStylesAPageWithTheReadersSiteStyle();
    void qtPicksAnElementToHide();
    void qtDrawsThePickerUnderAStrictContentSecurityPolicy();
    void qtCountsAndPreviewsWhatAStyleHides();
    void qtKeepsPickingThroughALoadThatLeavesTheDocument();
    void qtNamesATagThatIsNoIdentifierByItself();
    void qtRejectsObsoleteCosmeticSurveys_data();
    void qtRejectsObsoleteCosmeticSurveys();
    void qtSurveysAgainForAChangeWhileThePageLoads_data();
    void qtSurveysAgainForAChangeWhileThePageLoads();
    void qtHidesElementsAddedAfterLoad_data();
    void qtHidesElementsAddedAfterLoad();
    void qtSurveysOnlyWhatThePageAddsAnew();
    void qtSaysWhenAPagesRendererEnds();
    void qtKeepsThePageAliveAsItsSheetIsWrittenAgainAfterItReadOneRule();
    void qtSkipsTheLateSurveyOnAGenerichideSite();
    void qtStartsTheWatchOverOnNavigation();
    void qtRunsScriptletsBeforeThePageRuns();
    void qtMatchesWhatEveryProceduralOperatorNames_data();
    void qtMatchesWhatEveryProceduralOperatorNames();
    void qtAppliesEveryProceduralOperatorAndAction_data();
    void qtAppliesEveryProceduralOperatorAndAction();
    void qtAppliesProceduralRulesToWhatThePageAddsLater();
    void qtRerunsOnlyTheProceduralRulesAChangeCanAffect_data();
    void qtRerunsOnlyTheProceduralRulesAChangeCanAffect();
    void qtUndoesProceduralRulesWhenTheSiteIsSwitchedOff();
    void qtUndoesProceduralRulesSwitchedOffWhileThePageLoads_data();
    void qtUndoesProceduralRulesSwitchedOffWhileThePageLoads();
    void qtAppliesTheProceduralRulesOfEachFramesOwnAddress_data();
    void qtAppliesTheProceduralRulesOfEachFramesOwnAddress();
    void qtUndoesAFramesProceduralRulesWhenThePagesSiteIsSwitchedOff();
    void qtUndoesAFramesGenericCosmeticRulesWhenThePagesSiteIsSwitchedOff();
    void qtKeepsTheProceduralApplierOutOfThePagesReach();
    void qtHandsThePaletteOnlyToAPageThatAsks_data();
    void qtHandsThePaletteOnlyToAPageThatAsks();
    void qtLeavesTheBarsInsideAPageToThePage();
    void qtGivesAPageWithNoBackgroundAWhiteGroundOfItsOwn();
    void qtWaitsForThePaintReportAfterTheLoad();
    void qtRefusesTheWindowsTheListsNameAndNoOthers();
    void qtReportsWhereThePageWasPressed();
    void qtReportsOnlyAFieldFormHistoryMayKeep();
    void qtTakesTheSuggestionKeysOnlyWhileTheListIsShown();
    void qtTakesNoSuggestionKeyThePageDispatches();
    void qtFillsEveryAddressFieldOfTheFocusedForm();
    void qtFillsTheAddressFieldsAPartialFormHas();
    void qtReportsACardFieldButNeverWhatIsTypedIntoIt();
    void qtFillsTheCardFieldsOfTheFocusedFormButTheSecurityCode();
    void qtFillsACardOnlyIntoTheFrameItsFieldIsIn();
    void qtHandsOverATypedCardOnlyWhenTheShellAsksAfterASubmit();
    void qtOffersNoCardThePageWroteOrSubmitted();
    void qtKeepsItsPageReportsOutOfThePagesReach();
    void qtLeavesThePageNoOmawebGlobal();
    void qtHandsAMediaKeyToThePagesOwnHandler();
    void qtShapesTheMediaSessionAsChromiumDoes();
    void qtTellsAnEditedContentEditableFromAnUntouchedOne();
    void qtReconfiguresKeyboardNavigationOnAnOpenPage();
    void qtNamesTheLinkHintsByTheViewsOwnToken();
    void qtServesTheSubstitutesTheListsName();
    void qtCollapsesTheElementWhoseRequestItRefused();
    void qtStripsTheParametersTheListsName();
    void qtSendsAPagesPlainAddressOverHttps();
    void qtUpgradesOnlyWhatArrivesAtAPagesOwnAddress();
    void qtAttachesBlockingToTheProfileQmlCreates();
    void qtSendsNoEngineTokenInTheUserAgent_data();
    void qtSendsNoEngineTokenInTheUserAgent();
    void qtReportsTheHeaderUserAgentToThePage_data();
    void qtReportsTheHeaderUserAgentToThePage();
    void qtGivesAPageTheWindowChromeChromeDoes_data();
    void qtGivesAPageTheWindowChromeChromeDoes();
    void qtTellsEverySiteNotToSellTheReadersData_data();
    void qtTellsEverySiteNotToSellTheReadersData();
    void qtSendsTheReadersFirstLanguage_data();
    void qtSendsTheReadersFirstLanguage();
    void qtShowsPagesTheDiagnosticOverrides_data();
    void qtShowsPagesTheDiagnosticOverrides();
    void qtReportsTheNamedChromeAlone();
    void qtKeepsNoDiagnosticOverridePastItsRun();
    void adaptersNameTheColoursTheirInspectorIsDrawnIn_data();
    void adaptersNameTheColoursTheirInspectorIsDrawnIn();
    void qtDocksAnInspectorDrawnInOmawebsColours();
    void qtInspectorHoverFillLeavesTheToolbarGlyphVisible();
    void qtKeepsAnInspectedTabActiveOnlyWhileAttached();
    void qtFreezesAHiddenPageTheShellHasFinishedWith();
    void qtRefusesToFreezeAPageThatIsCapturing();
    void qtInspectsAPrivateTabInItsOwnTemporaryProfile();
    void qtPicksAnElementWhenNoContextMenuNamedOne();
    void qtDrawsMarkupDelimitersApartFromTheNamesBetweenThem();
    void qtReportsThePageContextAndDrawsNoMenuOfItsOwn();
    void qtReportsTargetsInsideCrossOriginFrames();
    void qtOwnsJavaScriptPromptsAndReturnsTheirAnswer();
    void qtAsksBeforeAPageHandsOverToAnApp_data();
    void qtAsksBeforeAPageHandsOverToAnApp();
    void qtAsksOnceAtATimeWhileAPageKeepsHandingOver();
    void qtAsksForAFrameOnlyOnItsOwnSitesBehalf();
    void qtOpensOneLocalFileWithoutDirectoryWideAccess();
    void qtLoadsTheRemoteResourcesALocalPageNames();
    void adaptersAnswerForEveryEverydayPageOperation_data();
    void adaptersAnswerForEveryEverydayPageOperation();
    void qtFindsInThePageAndKeepsTheQueryAcrossNavigation();
    void qtKeepsTheZoomItIsGivenAcrossNavigation();
    void qtAgentLooksAtAFormInFewTokens();
    void qtAgentKeepsALookWithinBounds();
    void qtAgentLabelsStayWithTheirElements();
    void qtAgentRunsEveryKindOfStep();
    void qtAgentFillsAndSubmitsAFormInOneBatch();
    void qtAgentStopsABatchAtTheFirstFailedStep();
    void qtAgentWaitsForThePageToSettle();
    void qtAgentWaitsWhileTheReaderIsInTheTab();
    void qtAgentEvaluatesInItsOwnWorld();
    void qtAgentEvaluatesInThePagesMainWorld();
    void qtFreezesAHiddenAgentPageOnceTheAgentLetsGo();
    void qtAgentReadsThePageAsMarkdown();
    void qtAgentCapturesThePage();
    void qtAgentStopsWhatIsUnderWayWhenCalledOff();
    void qtAgentAnswersThePagesDialogs();
    void qtAgentUploadsOnlyTheFilesItNames();
    void qtAgentDownloadsIntoItsOwnDirectory();
    void qtReadsAnAgentTabsNetwork();
    void qtLeavesAServiceWorkersRequestsOut();
    void qtReportsOnlyThePagesOwnConsole();
    void qtSeparatesReloadBypassingCacheFromReloadAndStop();
    void qtRendersAPageForPrintingAndDrawsPdfsInline();
    void qtCapturesThePageAreaAsTheEngineDrewIt();
    void qtCapturesTheWholePageAndLeavesTheReaderWhereTheyWere();
    void qtRefusesAPageTallerThanAScreenshotBeforeScrollingIt();
    void qtCapturesAStickyElementOnceWhereItSits();
    void qtReportsSiteFullscreenWithItsOrigin();
    void qtRefusesPictureInPictureWhereThePageCanSeeIt();
    void profileAdaptersHandOverNotifications_data();
    void profileAdaptersHandOverNotifications();
    void adaptersTakeTheShellsAutoplayDecision_data();
    void adaptersTakeTheShellsAutoplayDecision();
    void qtReportsTheProcessDrawingThePage();
    void qtNamesNoProcessForAPageWhoseRendererEnded();
    void qtKeepsAPlayingPageAudibleThroughASilence_data();
    void qtKeepsAPlayingPageAudibleThroughASilence();
    void qtLeavesMediaThatMakesNoSoundQuiet();
    void qtDecodesProprietaryCodecs_data();
    void qtDecodesProprietaryCodecs();
    void qtLetsASoundEndBesideMutedMedia();
    void qtKeepsAFrozenTabInsideItsMemoryBudget();
    void adaptersReportTheConnectionFromTheirOwnFacts_data();
    void adaptersReportTheConnectionFromTheirOwnFacts();
    void adaptersRefuseEveryInsecureContentOverride_data();
    void adaptersRefuseEveryInsecureContentOverride();
    void mockNamesTheFactsAboutACertificateFailure();
    void mockReportsNothingWhereTheEngineCannotAnswer();
    void qtDefersACertificateFailureWithTheEnginesOwnFacts();
    void qtRefusesThirdPartyCookiesUntilAnOriginIsAllowed();
    void qtCookiePolicyJudgesAnArrivalByItsOwnSite();
    void qtCookiePolicyCountsTheCookiesASiteHolds();
    void qtKeepsADocumentsOwnCookiesAcrossARedirect();
    void qtNamesEveryPermissionTheShellHasAPolicyFor();
    void qtAsksTheShellAboutEveryPermissionRequest();
    void qtAnswersAClipboardReadFromTheShellsStandingAnswer();
    void qtLetsAClickWriteToTheClipboardWithoutAsking();
    void qtAsksBeforeAWriteWithoutAGesture();
    void qtCopiesThroughExecCommandOnlyDuringAClick();
    void qtLetsAnExtensionWithClipboardWriteCopyFromItsOffscreenDocument();
    void qtLetsAnExtensionWithClipboardReadReadWithoutAsking();
    void qtRejectsAPushSubscriptionWithoutAsking_data();
    void qtRejectsAPushSubscriptionWithoutAsking();
    void qtAsksForNotificationsInAPrivateWindow();
    void qtEmptiesTheCacheItWasAskedToClear();
    void qtEmptiesOneOriginsStorageFromInsideItsPage();
    void qtHoldsARiskyDownloadUntilTheShellHasAnswered();
    void qtDrawsAPageInTheReadersFonts_data();
    void qtDrawsAPageInTheReadersFonts();
    void qtOffersACallThePublicInterfaceOnly_data();
    void qtOffersACallThePublicInterfaceOnly();
    void qtTellsAnExtensionWhereThePagesWindowIs();
    void qtTellsAnExtensionNoPositionWhereThePlatformHasNone();
    void qtKnowsWhichPlatformsSayWhereAWindowIs();
#if OMAWEB_KNOWN_EXTENSIONS && OMAWEB_EXTENSION_WINDOW_GEOMETRY
    void qtAnswersAKnownExtensionThroughItsProfile();
#endif
};

namespace {

// A palette with nothing in common with either Omaweb's own default or the
// frontend's, so a colour that arrives could only have come from here.
QVariantMap inspectorPalette()
{
    return {
        {QStringLiteral("windowOpaque"), QStringLiteral("#0b1a0b")},
        {QStringLiteral("sidebarOpaque"), QStringLiteral("#112b11")},
        {QStringLiteral("surface"), QStringLiteral("#1a3d1a")},
        {QStringLiteral("surfaceHover"), QStringLiteral("#245224")},
        {QStringLiteral("border"), QStringLiteral("#2f6b2f")},
        // The theme's text at 12%, in Qt's own notation, as the
        // ThemeController hands it over.
        {QStringLiteral("separator"), QStringLiteral("#1fe8ffe8")},
        {QStringLiteral("text"), QStringLiteral("#e8ffe8")},
        {QStringLiteral("mutedText"), QStringLiteral("#9dc79d")},
        {QStringLiteral("accent"), QStringLiteral("#00ff88")},
        {QStringLiteral("urgent"), QStringLiteral("#ff0044")},
        {QStringLiteral("syntax"),
            QVariantMap {
                {QStringLiteral("keyword"), QStringLiteral("#123456")},
                {QStringLiteral("string"), QStringLiteral("#654321")},
                {QStringLiteral("number"), QStringLiteral("#abcdef")},
                {QStringLiteral("comment"), QStringLiteral("#fedcba")},
                {QStringLiteral("tag"), QStringLiteral("#010203")},
                {QStringLiteral("attribute"), QStringLiteral("#040506")},
                {QStringLiteral("variable"), QStringLiteral("#0a0b0c")},
                {QStringLiteral("function"), QStringLiteral("#0d0e0f")},
                {QStringLiteral("type"), QStringLiteral("#101112")},
                {QStringLiteral("punctuation"), QStringLiteral("#778899")},
            }},
        {QStringLiteral("font"),
            QVariantMap {
                {QStringLiteral("family"), QStringLiteral("Menlo")},
                {QStringLiteral("size"), 12},
            }},
    };
}

} // namespace

// Every test fails when a page's renderer ends abnormally while the test
// runs, which a check of the page alone can miss: every full run on engine
// 6.140.0-4 crashed a renderer while all tests passed (#994). A crash after a
// test's last check is reported only once its view is gone, and so not at all;
// a test that has to rule one out waits for what would show it. The pattern
// matches the warning EngineView.qml writes.
void QtEngineContractTest::init()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral("^A page's renderer ended")));
}

void QtEngineContractTest::adaptersExposeSharedContract_data()
{
    QTest::addColumn<QString>("path");
    QTest::newRow("UI-lab mock") << QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH);
    QTest::newRow("QtWebEngine") << QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH);
}

void QtEngineContractTest::adaptersAnnounceThePageTheyShow_data()
{
    adaptersExposeSharedContract_data();
}

// The contract check above holds a blocker to its shape. This holds an adapter
// to using it: the tally the chrome states is the one the adapter announced a
// page load for, and an adapter that keeps quiet is indistinguishable from a
// page that refused nothing.
void QtEngineContractTest::adaptersAnnounceThePageTheyShow()
{
    QFETCH(QString, path);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    RecordingBlocker blocker;
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const QUrl page(QStringLiteral("https://site.example/article"));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("spaceId"), QStringLiteral("space-1")},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&blocker)},
        {QStringLiteral("currentUrl"), page},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    QTRY_VERIFY_WITH_TIMEOUT(!blocker.announced().isEmpty(), 5000);
    const auto announced = blocker.announced().constLast();
    QCOMPARE(announced.first, QStringLiteral("space-1"));
    // Keyed by the address, in the Space the view was told it runs in, which is
    // the pair the chrome asks with.
    QCOMPARE(announced.second, page);
}

void QtEngineContractTest::adaptersRefuseEveryInsecureContentOverride_data()
{
    adaptersExposeSharedContract_data();
}

// Active mixed content stays blocked, and the adapter reports the engine's own
// setting rather than an intention. There is nothing in the tree that turns it
// off, which is what "no release path" has to mean.
void QtEngineContractTest::adaptersRefuseEveryInsecureContentOverride()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QVERIFY(adapter->property("insecureContentBlocked").toBool());

    QFile source(path);
    QVERIFY(source.open(QIODevice::ReadOnly));
    const auto text = QString::fromUtf8(source.readAll());
    QVERIFY2(!text.contains(QStringLiteral("allowRunningInsecureContent: true")), qPrintable(path));
}

// The facts the shell decides on: the address, whether the engine would allow
// an override at all, whether the failure was in the frame the reader is
// looking at, and whether it is one no engine overrides.
void QtEngineContractTest::mockNamesTheFactsAboutACertificateFailure()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("https://localhost:8443/app"))));

    QSignalSpy raised(adapter.get(), SIGNAL(certificateErrorRaised(QString, QVariant)));
    QVERIFY(raised.isValid());
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "simulateCertificateError", Q_ARG(QVariant, QVariantMap {})));
    QCOMPARE(raised.count(), 1);
    const auto failure = raised.first().at(1).toMap();
    QCOMPARE(failure.value(QStringLiteral("origin")).toString(), QStringLiteral("localhost:8443"));
    QVERIFY(failure.value(QStringLiteral("overridable")).toBool());
    QVERIFY(failure.value(QStringLiteral("mainFrame")).toBool());
    QVERIFY(!failure.value(QStringLiteral("fatal")).toBool());
    QVERIFY(!failure.value(QStringLiteral("description")).toString().isEmpty());

    // The address trigger keeps saying so, whichever way the reader answered:
    // an exception is a certificate check that was waived, not one that passed.
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("certificate-error"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToCertificateError",
        Q_ARG(QVariant, raised.first().at(0)), Q_ARG(QVariant, true)));
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("certificate-error"));

    // Leaving takes the report with it, and nothing remembered it: coming back
    // is a failure to be reported again.
    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("https://example.com/"))));
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("secure"));

    // A failure inside a frame is reported as one. What the shell does with it
    // is the shell's, and it cannot refuse what it was never told about.
    const QVariantMap insideAFrame = {
        {QStringLiteral("url"), QStringLiteral("https://tracker.example/pixel")},
        {QStringLiteral("mainFrame"), false},
    };
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "simulateCertificateError", Q_ARG(QVariant, insideAFrame)));
    QCOMPARE(raised.count(), 2);
    const auto subresource = raised.at(1).at(1).toMap();
    QVERIFY(!subresource.value(QStringLiteral("mainFrame")).toBool());
    // A frame's failure is not the page's connection state.
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("secure"));

    const QVariantMap fatalFailure = {{QStringLiteral("fatal"), true}};
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "simulateCertificateError", Q_ARG(QVariant, fatalFailure)));
    QCOMPARE(raised.count(), 3);
    QVERIFY(raised.at(2).at(1).toMap().value(QStringLiteral("fatal")).toBool());
}

// The three gaps a site's security contract can have. An engine that cannot
// answer reports the capability off and stays silent, so the shell has to say
// the answer is unknown rather than draw a reassuring one.
void QtEngineContractTest::mockReportsNothingWhereTheEngineCannotAnswer()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("certificateDecisionsAvailable"), false},
        {QStringLiteral("thirdPartyCookieControlAvailable"), false},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const auto capabilities = adapter->property("capabilities").toInt();
    QVERIFY(!(capabilities & EngineCapabilities::CertificateDecisions));
    QVERIFY(!(capabilities & EngineCapabilities::ThirdPartyCookieControl));
    // The lab keeps nothing on disk either, so Site information has no size to
    // show for it — an engine's own claim, not a guess the shell makes.
    QVERIFY(!(capabilities & EngineCapabilities::PersistentProfiles));

    QSignalSpy raised(adapter.get(), SIGNAL(certificateErrorRaised(QString, QVariant)));
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "simulateCertificateError", Q_ARG(QVariant, QVariantMap {})));
    QCOMPARE(raised.count(), 0);
    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("https://example.com/"))));
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("secure"));

    // Every adapter answers for the connection and for mixed content: neither
    // is a capability, because neither has an honest unknown.
    const std::unique_ptr<QObject> complete(component.create());
    QVERIFY(complete);
    const auto full = complete->property("capabilities").toInt();
    QVERIFY(full & EngineCapabilities::CertificateDecisions);
    QVERIFY(full & EngineCapabilities::ThirdPartyCookieControl);
}

void QtEngineContractTest::adaptersExposeSharedContract()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    const auto missingContract = validateEngineViewContract(*adapter);
    QVERIFY2(missingContract.isEmpty(), qPrintable(missingContract.join(QStringLiteral("; "))));
    const auto expected = path == QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH)
        ? omaweb::test::expectedMockCapabilities()
        : omaweb::test::expectedQtCapabilities();
    QCOMPARE(adapter->property("capabilities").toInt(), expected);
}

// The blocker surface an adapter is handed, on the real blocker and on the fake
// this file stands in for it. A rename used to reach the real one and leave
// every fake answering nothing at all, and nothing said so (#142).
void QtEngineContractTest::blockersExposeSharedContract()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker blocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    const auto missingEngineHalf = validateEngineBlockerContract(blocker);
    QVERIFY2(missingEngineHalf.isEmpty(), qPrintable(missingEngineHalf.join(QStringLiteral("; "))));
    const auto missingChromeHalf = validateChromeBlockerContract(blocker);
    QVERIFY2(missingChromeHalf.isEmpty(), qPrintable(missingChromeHalf.join(QStringLiteral("; "))));

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(blockerFakeSource(), QUrl());
    const std::unique_ptr<QObject> fake(component.create());
    QVERIFY2(fake, qPrintable(component.errorString()));
    const auto missingFake = validateEngineBlockerContract(*fake);
    QVERIFY2(missingFake.isEmpty(), qPrintable(missingFake.join(QStringLiteral("; "))));
}

void QtEngineContractTest::mockReportsLifecycleEvents()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    QSignalSpy failureSpy(adapter.get(), SIGNAL(rendererFailed(QString)));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "simulateRendererFailure"));
    QCOMPARE(failureSpy.count(), 1);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QVERIFY(adapter->property("loading").toBool());
    QTRY_VERIFY(!adapter->property("loading").toBool());
}

void QtEngineContractTest::mockReportsNewWindowPurpose()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    QSignalSpy requestSpy(adapter.get(), SIGNAL(auxiliaryWindowRequested(QVariant, QUrl)));
    QVERIFY(requestSpy.isValid());
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "simulateNewWindowRequest",
        Q_ARG(QVariant, QVariant::fromValue(QUrl(QStringLiteral("https://example.com/popup")))),
        Q_ARG(QVariant, QVariant::fromValue(true))));
    QCOMPARE(requestSpy.count(), 1);
    QCOMPARE(requestSpy.first().at(1).toUrl(), QUrl(QStringLiteral("https://example.com/popup")));
}

void QtEngineContractTest::adaptersExposeKeyboardNavigationCommands_data()
{
    adaptersExposeSharedContract_data();
}

void QtEngineContractTest::adaptersExposeKeyboardNavigationCommands()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"),
            QVariantMap {
                {QStringLiteral("j"), QStringLiteral("scroll-down")},
                {QStringLiteral("f"), QStringLiteral("open-link")},
            }},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "configureKeyboardNavigation", Q_ARG(QVariant, configuration)));
    QCOMPARE(adapter->property("keyboardNavigationConfiguration").toMap(), configuration);
    QVERIFY(adapter->setProperty("keyboardNavigationScriptSource", keyboardNavigationPageScript()));
    QVERIFY(adapter->property("capabilities").toInt() & EngineCapabilities::KeyboardPageCommands);
}

void QtEngineContractTest::qtAdapterPropagatesPageState()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_VERIFY(adapter->property("pageHasFocus").toBool());

    QSignalSpy loadingSpy(adapter.get(), SIGNAL(loadingChanged()));
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>First page</title><p>first</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("First page"));
    QTRY_VERIFY(!adapter->property("loading").toBool());

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Second page</title><p>second</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Second page"));
    QTRY_VERIFY(adapter->property("canGoBack").toBool());
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "goBack"));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("First page"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "goForward"));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Second page"));

    loadingSpy.clear();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_VERIFY(loadingSpy.count() > 0);
    QTRY_VERIFY(!adapter->property("loading").toBool());
    QVERIFY(loadingSpy.count() > 0);

    QSignalSpy failureSpy(adapter.get(), SIGNAL(rendererFailed(QString)));
    QVERIFY(failureSpy.isValid());
    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    QMetaMethod terminationSignal;
    for (int index = 0; index < webView->metaObject()->methodCount(); ++index) {
        const auto method = webView->metaObject()->method(index);
        if (method.name() == "renderProcessTerminated") {
            terminationSignal = method;
            break;
        }
    }
    QVERIFY(terminationSignal.isValid());
    int terminationStatus = 0;
    const int exitCode = 17;
    QVERIFY(terminationSignal.invoke(webView, Qt::DirectConnection,
        QGenericArgument(terminationSignal.parameterMetaType(0).name(), &terminationStatus),
        QGenericArgument("int", &exitCode)));
    QCOMPARE(failureSpy.count(), 1);
    QVERIFY(failureSpy.takeFirst().first().toString().contains(QString::number(exitCode)));
}

void QtEngineContractTest::qtNavigationDrivesPageLoadingIndicator()
{
    QTcpServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTcpSocket *pageSocket = nullptr;
    const QByteArray body
        = QByteArrayLiteral("<!doctype html><title>Loading indicator</title><p>page</p>");
    const qsizetype bodySplitOffset
        = body.indexOf("</title>") + QByteArrayLiteral("</title>").size();
    connect(&server, &QTcpServer::newConnection, &server, [&] {
        pageSocket = server.nextPendingConnection();
        connect(pageSocket, &QTcpSocket::readyRead, pageSocket, [&, pageSocket] {
            pageSocket->readAll();
            pageSocket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: "
                + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n"
                + body.first(bodySplitOffset));
        });
    });

    QTemporaryDir profileRoot;
    QVERIFY(profileRoot.isValid());
    QQmlEngine engine;
    QQmlComponent adapterComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(adapterComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), profileRoot.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(adapterComponent.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QByteArray indicatorSource = QByteArrayLiteral(R"QML(
            import QtQuick
            import "." as Omaweb
            Omaweb.PageLoadingIndicator {
                property var page
                colors: ({ "accent": "#9b7cff" })
                active: page !== null && page.loading
            }
        )QML");
    QQmlComponent indicatorComponent(&engine);
    indicatorComponent.setData(indicatorSource,
        QUrl::fromLocalFile(QStringLiteral(OMAWEB_UI_DIRECTORY "/LoadingIndicatorHarness.qml")));
    const std::unique_ptr<QObject> indicator(indicatorComponent.createWithInitialProperties({
        {QStringLiteral("page"), QVariant::fromValue(adapter.get())},
    }));
    QVERIFY2(indicator, qPrintable(indicatorComponent.errorString()));
    auto *indicatorItem = qobject_cast<QQuickItem *>(indicator.get());
    QVERIFY(indicatorItem);
    indicatorItem->setParentItem(window.contentItem());
    QVERIFY(!indicator->property("visible").toBool());

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_VERIFY(pageSocket);
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Loading indicator"));
    QTRY_VERIFY(adapter->property("loading").toBool());
    QTRY_VERIFY(indicator->property("visible").toBool());

    pageSocket->write(body.sliced(bodySplitOffset));
    pageSocket->disconnectFromHost();
    QTRY_VERIFY(!adapter->property("loading").toBool());
    QTRY_VERIFY(!indicator->property("visible").toBool());
}

void QtEngineContractTest::qtProfilesIsolateSiteStorage()
{
    QTemporaryDir root;
    QFile page(root.filePath(QStringLiteral("storage.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    page.write(R"HTML(<!doctype html><title>loading</title><script>
        const value = new URLSearchParams(location.search).get('value');
        if (value) localStorage.setItem('login', value);
        document.title = localStorage.getItem('login') || 'none';
    </script>)HTML");
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> personal(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("personal"))},
    }));
    const std::unique_ptr<QObject> work(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("work"))},
    }));
    QVERIFY2(personal, qPrintable(component.errorString()));
    QVERIFY2(work, qPrintable(component.errorString()));

    QQuickWindow personalWindow;
    QQuickWindow workWindow;
    qobject_cast<QQuickItem *>(personal.get())->setParentItem(personalWindow.contentItem());
    qobject_cast<QQuickItem *>(work.get())->setParentItem(workWindow.contentItem());
    personalWindow.show();
    workWindow.show();

    auto personalUrl = QUrl::fromLocalFile(page.fileName());
    personalUrl.setQuery(QStringLiteral("value=personal"));
    QVERIFY(personal->setProperty("currentUrl", personalUrl));
    QTRY_COMPARE(personal->property("pageTitle").toString(), QStringLiteral("personal"));

    const auto readUrl = QUrl::fromLocalFile(page.fileName());
    QVERIFY(work->setProperty("currentUrl", readUrl));
    QTRY_COMPARE(work->property("pageTitle").toString(), QStringLiteral("none"));

    auto workUrl = readUrl;
    workUrl.setQuery(QStringLiteral("value=work"));
    QVERIFY(work->setProperty("currentUrl", workUrl));
    QTRY_COMPARE(work->property("pageTitle").toString(), QStringLiteral("work"));
    QVERIFY(personal->setProperty("currentUrl", readUrl));
    QTRY_COMPARE(personal->property("pageTitle").toString(), QStringLiteral("personal"));
}

void QtEngineContractTest::qtPrivateWindowsShareOneProfile()
{
    QTemporaryDir root;
    QFile page(root.filePath(QStringLiteral("private-storage.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    page.write(R"HTML(<!doctype html><title>loading</title><script>
        const value = new URLSearchParams(location.search).get('value');
        if (value) localStorage.setItem('private-login', value);
        document.title = localStorage.getItem('private-login') || 'none';
    </script>)HTML");
    page.close();

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> profileHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
    }));
    QVERIFY2(profileHost, qPrintable(profileComponent.errorString()));
    const auto sharedProfile = profileHost->property("profile");
    QVERIFY(sharedProfile.isValid());

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> first(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), sharedProfile},
    }));
    const std::unique_ptr<QObject> second(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), sharedProfile},
    }));
    QVERIFY2(first, qPrintable(viewComponent.errorString()));
    QVERIFY2(second, qPrintable(viewComponent.errorString()));
    QCOMPARE(first->property("browserProfile"), second->property("browserProfile"));

    QQuickWindow firstWindow;
    QQuickWindow secondWindow;
    qobject_cast<QQuickItem *>(first.get())->setParentItem(firstWindow.contentItem());
    qobject_cast<QQuickItem *>(second.get())->setParentItem(secondWindow.contentItem());
    firstWindow.show();
    secondWindow.show();

    auto loginUrl = QUrl::fromLocalFile(page.fileName());
    loginUrl.setQuery(QStringLiteral("value=private"));
    QVERIFY(first->setProperty("currentUrl", loginUrl));
    QTRY_COMPARE(first->property("pageTitle").toString(), QStringLiteral("private"));

    const auto readUrl = QUrl::fromLocalFile(page.fileName());
    QVERIFY(second->setProperty("currentUrl", readUrl));
    QTRY_COMPARE(second->property("pageTitle").toString(), QStringLiteral("private"));
}

// A profile with no storage name is off the record, and an off-the-record one
// keeps every cookie in memory however loudly the cookie policy asks for disk. Nothing about a
// Space profile looks wrong until the browser restarts and every login is gone, so the contract is
// checked where it shows: on the profile and on the directory.
void QtEngineContractTest::qtSpaceProfilesKeepSiteStorageOnDisk()
{
    QTemporaryDir root;
    const auto spacePath = root.filePath(QStringLiteral("space"));

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), spacePath},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    auto *spaceProfile = spaceHost->property("profile").value<QObject *>();
    QVERIFY(spaceProfile);
    QCOMPARE(spaceProfile->property("offTheRecord").toBool(), false);
    // Read back rather than trust the write: an off-the-record profile accepts
    // the assignment and reports NoPersistentCookies anyway.
    QCOMPARE(spaceProfile->property("persistentCookiesPolicy").toInt(),
        static_cast<int>(QQuickWebEngineProfile::ForcePersistentCookies));

    const std::unique_ptr<QObject> privateHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
    }));
    QVERIFY2(privateHost, qPrintable(profileComponent.errorString()));
    auto *privateProfile = privateHost->property("profile").value<QObject *>();
    QVERIFY(privateProfile);
    QCOMPARE(privateProfile->property("offTheRecord").toBool(), true);

    QFile page(root.filePath(QStringLiteral("persisted-storage.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    page.write(R"HTML(<!doctype html><title>loading</title><script>
        localStorage.setItem('login', 'kept');
        document.title = localStorage.getItem('login') || 'none';
    </script>)HTML");
    page.close();

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(view->setProperty("currentUrl", QUrl::fromLocalFile(page.fileName())));
    QTRY_COMPARE(view->property("pageTitle").toString(), QStringLiteral("kept"));
    QTRY_VERIFY(
        !QDir(spacePath).entryList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
}

namespace {

// A page with an SVG favicon in the colour it is given, at an address that
// never changes, and that no cache may keep.
class FaviconServer final : public QTcpServer {
public:
    FaviconServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const auto request = socket->readAll();
                const auto fields = request.split(' ');
                const auto path = fields.size() > 1 ? fields.at(1) : QByteArray();
                if (path == "/favicon.ico" && raster) {
                    const auto body = blackIcon();
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: image/x-icon"
                                  "\r\nCache-Control: no-store\r\nContent-Length: "
                        + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                    socket->flush();
                    socket->disconnectFromHost();
                    return;
                }
                const auto icon = path == "/icon.svg";
                const auto body = icon
                    ? R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32">)"
                        + (darkColour.isEmpty()
                                ? QByteArray()
                                : "<style>@media (prefers-color-scheme: dark) { rect { fill: "
                                    + darkColour + "; } }</style>")
                        + R"(<rect width="32" height="32" fill=")" + colour + R"("/></svg>)"
                    : QByteArray(R"(<!doctype html><title>icon</title>)")
                        + (raster ? R"(<link rel="icon" href="/favicon.ico" sizes="any">)" : "")
                        + R"(<link rel="icon" href="/icon.svg" type="image/svg+xml">)";
                const QByteArray type = icon ? "image/svg+xml" : "text/html";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + type
                    + "\r\nCache-Control: no-store\r\nContent-Length: "
                    + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->flush();
                socket->disconnectFromHost();
            });
        });
    }

    QByteArray colour = "#000";
    // The colour under a dark scheme, for an icon that follows it as
    // chatgpt.com's does. Empty for one that does not.
    QByteArray darkColour;
    // Whether the page also offers a black ICO, with a frame at each size a
    // tab draws, ahead of the SVG and for any size, as chatgpt.com does.
    bool raster = false;

private:
    // An ICO of black 16 and 32 pixel PNG frames.
    static QByteArray blackIcon()
    {
        QList<QByteArray> frames;
        for (const int size : {16, 32}) {
            QImage frame(size, size, QImage::Format_ARGB32);
            frame.fill(Qt::black);
            QBuffer buffer;
            buffer.open(QIODevice::WriteOnly);
            frame.save(&buffer, "PNG");
            frames.append(buffer.data());
        }
        QByteArray icon;
        QDataStream stream(&icon, QIODevice::WriteOnly);
        stream.setByteOrder(QDataStream::LittleEndian);
        stream << quint16(0) << quint16(1) << quint16(frames.size());
        quint32 offset = 6 + 16 * frames.size();
        for (int i = 0; i < frames.size(); ++i) {
            const quint8 size = i == 0 ? 16 : 32;
            stream << size << size << quint8(0) << quint8(0) << quint16(1) << quint16(32)
                   << quint32(frames.at(i).size()) << offset;
            offset += frames.at(i).size();
        }
        for (const auto &frame : frames) {
            stream.writeRawData(frame.constData(), frame.size());
        }
        return icon;
    }
};

// Every address a view reports for its page's icon, in order, so a test sees
// the empty one a view reports between two drawings at one address.
class IconReports final : public QObject {
    Q_OBJECT

public:
    explicit IconReports(QObject *view)
        : m_view(view)
    {
        QQmlProperty(view, QStringLiteral("pageIconUrl")).connectNotifySignal(this, SLOT(record()));
    }

    QList<QUrl> reported;

private slots:
    void record() { reported.append(m_view->property("pageIconUrl").toUrl()); }

private:
    QObject *m_view;
};

// How light the opaque part of the favicon at `iconUrl` is, from 0 to 255,
// as the engine's image provider hands it to the interface. -1 when nothing
// came back.
int faviconLightness(QQmlEngine &engine, const QUrl &iconUrl)
{
    auto *provider = static_cast<QQuickAsyncImageProvider *>(engine.imageProvider(iconUrl.host()));
    if (!provider) {
        return -1;
    }
    const auto identifier = iconUrl.toString(QUrl::RemoveScheme | QUrl::RemoveAuthority).mid(1);
    const std::unique_ptr<QQuickImageResponse> response(
        provider->requestImageResponse(identifier, QSize(32, 32)));
    QSignalSpy finished(response.get(), &QQuickImageResponse::finished);
    if (!finished.wait(5000)) {
        return -1;
    }
    const std::unique_ptr<QQuickTextureFactory> factory(response->textureFactory());
    const auto image = factory ? factory->image() : QImage();
    int opaque = 0;
    qint64 lightness = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const auto colour = image.pixelColor(x, y);
            if (colour.alpha() > 128) {
                ++opaque;
                lightness += colour.lightness();
            }
        }
    }
    return opaque ? int(lightness / opaque) : -1;
}

// Whether the engine's favicon database at `path` holds a drawing and can be
// read, which it cannot while an engine still has it open.
bool holdsADrawing(const QString &path)
{
    const auto connection = QStringLiteral("drawn-favicons");
    bool drawn = false;
    {
        auto database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        database.setDatabaseName(path);
        database.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        if (QFileInfo::exists(path) && database.open()) {
            QSqlQuery query(database);
            drawn = query.exec(QStringLiteral("SELECT COUNT(*) FROM favicon_bitmaps"))
                && query.next() && query.value(0).toInt() > 0;
        }
    }
    QSqlDatabase::removeDatabase(connection);
    return drawn;
}

} // namespace

// The engine keeps the favicon it drew for a page in the Space's profile and
// shows that drawing on every later visit, without asking the site again. A
// favicon that follows the colour scheme is drawn under the scheme of its first
// visit, so a Space that met chatgpt.com under a light theme went on showing
// its black mark under a dark one (#698). Each run starts its Spaces without
// the drawings an earlier run made. Under the offscreen platform the tests run
// on, a page is not told a dark scheme the application asks for, so the site
// changes its icon between runs instead, which is what a new scheme does to an
// icon that follows it.
void QtEngineContractTest::qtDrawsAFaviconAfreshInEachRun()
{
    FaviconServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QTemporaryDir root;
    const SpaceStorage storage(root.path(), QStringLiteral("qt"));
    const auto favicons = QDir(storage.profilePathFor(QStringLiteral("space")))
                              .filePath(QStringLiteral("Favicons"));

    // One run of the browser: a Space's profile and a view, gone again before
    // the next run builds its own over the same directory.
    const auto visit = [&] {
        QQmlEngine engine;
        QQmlComponent profileComponent(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
        std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), storage.profilePathFor(QStringLiteral("space"))},
            {QStringLiteral("privateBrowsing"), false},
        }));
        if (!spaceHost) {
            qWarning() << profileComponent.errorString();
            return -1;
        }
        QQmlComponent viewComponent(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
            {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
        }));
        if (!view) {
            qWarning() << viewComponent.errorString();
            return -1;
        }
        QQuickWindow window;
        qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
        window.show();
        view->setProperty("currentUrl", page);
        const auto iconUrl = [&view] { return view->property("pageIconUrl").toUrl(); };
        if (!QTest::qWaitFor([&] { return !iconUrl().isEmpty(); }, 10000)) {
            qWarning() << "The page reported no favicon";
            return -1;
        }
        const auto lightness = faviconLightness(engine, iconUrl());
        view.reset();
        spaceHost.reset();
        // The engine writes the drawing and lets go of the database on its own
        // threads, after the profile has gone. It holds the file locked until
        // then, so a read that finds the drawing is one the next run would.
        if (!QTest::qWaitFor([&] { return holdsADrawing(favicons); }, 10000)) {
            qWarning() << "The engine kept no drawing of the favicon";
            return -1;
        }
        return lightness;
    };

    const auto first = visit();
    QVERIFY(first >= 0);
    QCOMPARE_LT(first, 64);
    server.colour = "#fff";
    forgetDrawnFavicons(storage);
    QCOMPARE_GT(visit(), 192);
}

// A favicon that follows the colour scheme is drawn under the scheme the page
// is told. When the theme changes while Omaweb runs, the engine draws the icon
// of a page on show again under the new scheme, at the address it had (#700).
void QtEngineContractTest::qtRedrawsAFaviconWhenTheColourSchemeChanges()
{
    // The engine draws the icon again from patch 0025 of its series, which a
    // build against the distribution's QtWebEngine does not carry.
#if OMAWEB_KNOWN_EXTENSIONS
    FaviconServer server;
    server.darkColour = "#fff";
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QTemporaryDir root;
    const SpaceStorage storage(root.path(), QStringLiteral("qt"));
    // Omaweb asks Qt for its theme's scheme. The platform the tests run on may
    // not take the request, as the offscreen one in CI does not, and then the
    // test announces the change itself, as a platform does.
    auto *styleHints = QGuiApplication::styleHints();
    const auto useScheme = [styleHints](Qt::ColorScheme scheme) {
        styleHints->setColorScheme(scheme);
        if (styleHints->colorScheme() != scheme) {
            emit styleHints->colorSchemeChanged(scheme);
        }
    };
    const auto restoreScheme = qScopeGuard([styleHints] {
        styleHints->unsetColorScheme();
        emit styleHints->colorSchemeChanged(styleHints->colorScheme());
    });
    useScheme(Qt::ColorScheme::Light);

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), storage.profilePathFor(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    window.show();
    view->setProperty("currentUrl", page);
    const auto iconUrl = [&view] { return view->property("pageIconUrl").toUrl(); };
    QTRY_VERIFY_WITH_TIMEOUT(!iconUrl().isEmpty(), 10000);
    const auto drawnUrl = iconUrl();
    QCOMPARE_LT(faviconLightness(engine, drawnUrl), 64);

    // Omaweb's tab draws an icon again only when the address it is given
    // changes, so the view reports none before the redrawn icon's address.
    IconReports reports(view.get());
    useScheme(Qt::ColorScheme::Dark);
    QTRY_VERIFY_WITH_TIMEOUT(
        iconUrl() == drawnUrl && faviconLightness(engine, drawnUrl) > 192, 10000);
    QTRY_COMPARE(reports.reported, (QList<QUrl> {QUrl(), drawnUrl}));
#else
    QSKIP("Only Omaweb's own engine draws a favicon again when the colour scheme changes.");
#endif
}

// chatgpt.com offers a black ICO for any size ahead of an SVG that follows the
// colour scheme. Chromium ranks both as ideal before fetching them, and then
// prefers the ICO's exact 16 and 32 pixel frames over the one drawing it makes
// of the SVG, so a tab showed the black mark under a dark theme (#700). The
// engine ranks a page's SVG icon above its raster ones.
void QtEngineContractTest::qtShowsAnSvgFaviconOverARasterBesideIt()
{
    // The SVG wins from patch 0027 of the engine series, and turns light from
    // patch 0025.
#if OMAWEB_KNOWN_EXTENSIONS
    FaviconServer server;
    server.darkColour = "#fff";
    server.raster = true;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QTemporaryDir root;
    const SpaceStorage storage(root.path(), QStringLiteral("qt"));
    // A page made after a scheme is announced on a platform that does not take
    // it, as in CI, is told the platform's, so the page loads under the light
    // scheme and the dark one arrives while it is on show.
    auto *styleHints = QGuiApplication::styleHints();
    const auto useScheme = [styleHints](Qt::ColorScheme scheme) {
        styleHints->setColorScheme(scheme);
        if (styleHints->colorScheme() != scheme) {
            emit styleHints->colorSchemeChanged(scheme);
        }
    };
    const auto restoreScheme = qScopeGuard([styleHints] {
        styleHints->unsetColorScheme();
        emit styleHints->colorSchemeChanged(styleHints->colorScheme());
    });
    useScheme(Qt::ColorScheme::Light);

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), storage.profilePathFor(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    window.show();
    // Every icon the tab is given, so a black ICO shown for a moment before the
    // SVG counts as well.
    IconReports reports(view.get());
    view->setProperty("currentUrl", page);
    const auto iconUrl = [&view] { return view->property("pageIconUrl").toUrl(); };
    QTRY_VERIFY_WITH_TIMEOUT(!iconUrl().isEmpty(), 10000);
    const auto drawnUrl = iconUrl();
    // The engine's icon address carries the icon's own, so the path ends in it.
    QVERIFY2(
        drawnUrl.path().endsWith(QStringLiteral("/icon.svg")), qPrintable(drawnUrl.toString()));

    useScheme(Qt::ColorScheme::Dark);
    QTRY_VERIFY_WITH_TIMEOUT(
        iconUrl() == drawnUrl && faviconLightness(engine, drawnUrl) > 192, 10000);
    for (const auto &reported : std::as_const(reports.reported)) {
        QVERIFY2(reported.isEmpty() || reported.path().endsWith(QStringLiteral("/icon.svg")),
            qPrintable(reported.toString()));
    }
#else
    QSKIP("Only Omaweb's own engine draws a favicon again when the colour scheme changes.");
#endif
}

// The engine builds a profile's extension storage once, from the directory the
// profile has when it is constructed. A QML-declared profile is constructed off
// the record at QtWebEngine's shared default and only then moved, so every
// Space's extensions would share that one store and all but the first would
// find it locked. Qt says so when a profile is declared, which is why the
// warning is the test: no warning means no profile was built before its path
// was known.
void QtEngineContractTest::qtSpaceProfilesAreBuiltInTheirOwnDirectories()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral("WebEngineProfilePrototype")));
    QTemporaryDir root;
    const auto workPath = root.filePath(QStringLiteral("work"));
    const auto homePath = root.filePath(QStringLiteral("home"));

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const auto spaceProfile = [&profileComponent](const QString &path) {
        return std::unique_ptr<QObject>(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), path},
            {QStringLiteral("privateBrowsing"), false},
        }));
    };
    const auto work = spaceProfile(workPath);
    const auto home = spaceProfile(homePath);
    QVERIFY2(work && home, qPrintable(profileComponent.errorString()));
    auto *workProfile = work->property("profile").value<QObject *>();
    auto *homeProfile = home->property("profile").value<QObject *>();
    QVERIFY(workProfile && homeProfile);
    QVERIFY(workProfile != homeProfile);
    QCOMPARE(workProfile->property("persistentStoragePath").toString(), workPath);
    QCOMPARE(homeProfile->property("persistentStoragePath").toString(), homePath);
    QCOMPARE(workProfile->property("offTheRecord").toBool(), false);
    QCOMPARE(homeProfile->property("offTheRecord").toBool(), false);
    QCOMPARE(workProfile->property("cachePath").toString(), workPath + QStringLiteral("/cache"));
    QCOMPARE(workProfile->property("httpCacheType").toInt(),
        static_cast<int>(QQuickWebEngineProfile::DiskHttpCache));
    QCOMPARE(workProfile->property("persistentPermissionsPolicy").toInt(),
        static_cast<int>(QQuickWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime));

    // A Private window's profile keeps nothing on disk and hosts nothing.
    const std::unique_ptr<QObject> privateHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
        {QStringLiteral("privateBrowsing"), true},
    }));
    QVERIFY2(privateHost, qPrintable(profileComponent.errorString()));
    auto *privateProfile = privateHost->property("profile").value<QObject *>();
    QVERIFY(privateProfile);
    QCOMPARE(privateProfile->property("offTheRecord").toBool(), true);
    QCOMPARE(privateProfile->property("storageName").toString(), QString());
    QCOMPARE(privateProfile->property("httpCacheType").toInt(),
        static_cast<int>(QQuickWebEngineProfile::MemoryHttpCache));
    QCOMPARE(privateProfile->property("persistentCookiesPolicy").toInt(),
        static_cast<int>(QQuickWebEngineProfile::NoPersistentCookies));
    QVERIFY(privateHost->property("hostedExtensions").toList().isEmpty());

    // A view opened without a Space profile builds its own the same way.
    const auto ownPath = root.filePath(QStringLiteral("own"));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), ownPath},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));
    QVariant ownProfile;
    QVERIFY(QMetaObject::invokeMethod(
        view.get(), "resolvedProfile", Q_RETURN_ARG(QVariant, ownProfile)));
    auto *ownObject = ownProfile.value<QObject *>();
    QVERIFY(ownObject);
    QCOMPARE(ownObject->property("persistentStoragePath").toString(), ownPath);
    QCOMPARE(ownObject->property("offTheRecord").toBool(), false);
}

// Bitwarden makes an offscreen document, which the engine hosts in contents
// with no view delegate. Engine 6.11.2-5 dereferenced that missing delegate when
// it hid the document's first frame, so the browser died the moment a Known
// extension asked for one. The reader saw it as a crash on resume from suspend
// (#646). Only Omaweb's own engine hosts a Known extension, so a build against
// any other skips.
void QtEngineContractTest::qtHostsAKnownExtensionThatMakesAnOffscreenDocument()
{
#if OMAWEB_KNOWN_EXTENSIONS
    QTemporaryDir root;
    QDir extension(root.filePath(QStringLiteral("offscreen")));
    QVERIFY(extension.mkpath(QStringLiteral(".")));
    // Outside any macro: moc misreads a raw string with quotes in a macro's
    // arguments.
    const QList<std::pair<QString, QByteArray>> files {
        {QStringLiteral("manifest.json"),
            R"JSON({"manifest_version": 3, "name": "offscreen", "version": "1",
                "permissions": ["offscreen"]})JSON"},
        {QStringLiteral("page.html"),
            R"HTML(<!doctype html><title>waiting</title><script src="page.js"></script>)HTML"},
        {QStringLiteral("page.js"), R"JS(
            chrome.runtime.onMessage.addListener((message) => {
                if (message === "offscreen ready")
                    document.title = "offscreen ready";
            });
            chrome.offscreen.createDocument({
                url: "offscreen.html", reasons: ["CLIPBOARD"], justification: "test"
            }).catch((error) => document.title = "failed: " + error.message);
        )JS"},
        {QStringLiteral("offscreen.html"),
            R"HTML(<!doctype html><script src="offscreen.js"></script>)HTML"},
        {QStringLiteral("offscreen.js"), R"JS(chrome.runtime.sendMessage("offscreen ready");)JS"},
    };
    for (const auto &[name, contents] : files) {
        QFile file(extension.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("knownExtensions"),
            QVariantList {QVariantMap {
                {QStringLiteral("key"), QStringLiteral("offscreen")},
                {QStringLiteral("name"), QStringLiteral("offscreen")},
                {QStringLiteral("path"), extension.path()},
            }}},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    const auto hosted = [&spaceHost] { return spaceHost->property("hostedExtensions").toList(); };
    QTRY_COMPARE(hosted().size(), 1);
    const auto id = hosted().constFirst().toMap().value(QStringLiteral("id")).toString();
    QVERIFY(!id.isEmpty());

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(view->setProperty(
        "currentUrl", QUrl(QStringLiteral("chrome-extension://%1/page.html").arg(id))));
    QTRY_COMPARE(view->property("pageTitle").toString(), QStringLiteral("offscreen ready"));
#else
    QSKIP("Only Omaweb's own engine hosts a Known extension.");
#endif
}

void QtEngineContractTest::qtRoutesOnlyDialogDestinationsToAuxiliaryWindows()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const auto routesToAuxiliary = [&adapter](QWebEngineNewWindowRequest::DestinationType type) {
        QVariant result;
        const auto destination = QVariant::fromValue(static_cast<int>(type));
        const auto invoked = QMetaObject::invokeMethod(adapter.get(), "isAuxiliaryDestination",
            Q_RETURN_ARG(QVariant, result), Q_ARG(QVariant, destination));
        return invoked && result.toBool();
    };

    QVERIFY(!routesToAuxiliary(QWebEngineNewWindowRequest::InNewWindow));
    QVERIFY(!routesToAuxiliary(QWebEngineNewWindowRequest::InNewTab));
    QVERIFY(routesToAuxiliary(QWebEngineNewWindowRequest::InNewDialog));
    QVERIFY(!routesToAuxiliary(QWebEngineNewWindowRequest::InNewBackgroundTab));
}

using WebAuth = QWebEngineWebAuthUxRequest;

void QtEngineContractTest::qtTranslatesEachSecurityKeyStep_data()
{
    QTest::addColumn<int>("state");
    QTest::addColumn<QVariantMap>("pinRequest");
    QTest::addColumn<int>("failure");
    QTest::addColumn<QVariantMap>("expected");

    const auto pin = [](WebAuth::PinEntryReason reason, WebAuth::PinEntryError error,
                         int attempts) {
        return QVariantMap {{QStringLiteral("reason"), static_cast<int>(reason)},
            {QStringLiteral("error"), static_cast<int>(error)},
            {QStringLiteral("remainingAttempts"), attempts}, {QStringLiteral("minPinLength"), 6}};
    };
    const auto pinStep = [](const QString &purpose, const QString &error, int attemptsLeft) {
        return QVariantMap {{QStringLiteral("state"), QStringLiteral("pin")},
            {QStringLiteral("pin"),
                QVariantMap {{QStringLiteral("purpose"), purpose}, {QStringLiteral("error"), error},
                    {QStringLiteral("attemptsLeft"), attemptsLeft},
                    {QStringLiteral("minimumLength"), 6}}}};
    };
    const auto failed = [](const QString &failure) {
        return QVariantMap {{QStringLiteral("state"), QStringLiteral("failed")},
            {QStringLiteral("failure"), failure}};
    };
    const auto state = [](WebAuth::WebAuthUxState value) { return static_cast<int>(value); };
    const auto reason = [](WebAuth::RequestFailureReason value) { return static_cast<int>(value); };

    QTest::newRow("accounts") << state(WebAuth::WebAuthUxState::SelectAccount) << QVariantMap {}
                              << 0
                              << QVariantMap {{QStringLiteral("state"), QStringLiteral("accounts")},
                                     {QStringLiteral("accounts"),
                                         QVariantList {QVariantMap {{QStringLiteral("name"),
                                             QStringLiteral("reader@key.example")}}}}};
    QTest::newRow("a wrong PIN with attempts left")
        << state(WebAuth::WebAuthUxState::CollectPin)
        << pin(WebAuth::PinEntryReason::Challenge, WebAuth::PinEntryError::WrongPin, 5) << 0
        << pinStep(QStringLiteral("unlock"), QStringLiteral("wrong"), 5);
    QTest::newRow("a PIN to choose counts no attempts")
        << state(WebAuth::WebAuthUxState::CollectPin)
        << pin(WebAuth::PinEntryReason::Set, WebAuth::PinEntryError::NoError, 0) << 0
        << pinStep(QStringLiteral("set"), QString(), -1);
    QTest::newRow("a new PIN too short")
        << state(WebAuth::WebAuthUxState::CollectPin)
        << pin(WebAuth::PinEntryReason::Change, WebAuth::PinEntryError::TooShort, 0) << 0
        << pinStep(QStringLiteral("change"), QStringLiteral("too-short"), -1);
    QTest::newRow("touch") << state(WebAuth::WebAuthUxState::FinishTokenCollection)
                           << QVariantMap {} << 0
                           << QVariantMap {{QStringLiteral("state"), QStringLiteral("touch")}};
    QTest::newRow("timed out") << state(WebAuth::WebAuthUxState::RequestFailed) << QVariantMap {}
                               << reason(WebAuth::RequestFailureReason::Timeout)
                               << failed(QStringLiteral("timed-out"));
    QTest::newRow("no sign-in on the key")
        << state(WebAuth::WebAuthUxState::RequestFailed) << QVariantMap {}
        << reason(WebAuth::RequestFailureReason::KeyNotRegistered)
        << failed(QStringLiteral("no-key"));
    QTest::newRow("locked") << state(WebAuth::WebAuthUxState::RequestFailed) << QVariantMap {}
                            << reason(WebAuth::RequestFailureReason::HardPinBlock)
                            << failed(QStringLiteral("locked"));
    QTest::newRow("not supported")
        << state(WebAuth::WebAuthUxState::RequestFailed) << QVariantMap {}
        << reason(WebAuth::RequestFailureReason::NoCommonAlgorithms)
        << failed(QStringLiteral("not-supported"));
    QTest::newRow("completed") << state(WebAuth::WebAuthUxState::Completed) << QVariantMap {} << 0
                               << QVariantMap {{QStringLiteral("state"), QStringLiteral("closed")}};
}

// Each step Qt reports reaches the shell in the contract's words, naming the
// site the key would sign in to rather than the page around it.
void QtEngineContractTest::qtTranslatesEachSecurityKeyStep()
{
    QFETCH(int, state);
    QFETCH(QVariantMap, pinRequest);
    QFETCH(int, failure);
    QFETCH(QVariantMap, expected);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QCOMPARE(adapter->property("securityKeyTransports").toStringList(),
        QStringList {QStringLiteral("usb")});

    FakeSecurityKeyRequest request;
    request.state = state;
    request.userNames = {QStringLiteral("reader@key.example")};
    request.relyingPartyId = QStringLiteral("key.example");
    request.pinRequest = pinRequest;
    request.requestFailureReason = failure;
    adapter->setProperty("pendingSecurityKeys",
        QVariantMap {{QStringLiteral("1"), QVariant::fromValue<QObject *>(&request)}});

    QSignalSpy steps(adapter.get(), SIGNAL(securityKeyRequested(QString, QVariant)));
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "presentSecurityKey", Q_ARG(QVariant, QStringLiteral("1"))));
    QCOMPARE(steps.count(), 1);
    QCOMPARE(steps.at(0).at(0).toString(), QStringLiteral("1"));
    auto step = steps.at(0).at(1).toMap();
    QCOMPARE(step.take(QStringLiteral("site")).toString(), QStringLiteral("key.example"));
    QCOMPARE(QJsonDocument::fromVariant(step), QJsonDocument::fromVariant(expected));
}

// Qt marks a request's prompt as shown only after the signal that hands it
// over returns, so a cancel made inside it would start a second prompt for
// the same request. A decline reaches the engine on the next turn of the
// event loop instead, and so does the reader's own refusal on the key.
void QtEngineContractTest::qtAnswersASecurityKeyOutsideTheEnginesOwnCall()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    FakeSecurityKeyRequest request;
    request.state = static_cast<int>(WebAuth::WebAuthUxState::CollectPin);
    const auto present = [&adapter, &request] {
        adapter->setProperty("pendingSecurityKeys",
            QVariantMap {{QStringLiteral("1"), QVariant::fromValue<QObject *>(&request)}});
    };
    const auto answer = [&adapter](const QVariantMap &response) {
        return QMetaObject::invokeMethod(adapter.get(), "respondToSecurityKey",
            Q_ARG(QVariant, QStringLiteral("1")), Q_ARG(QVariant, response));
    };

    present();
    QVERIFY(answer({{QStringLiteral("action"), QStringLiteral("pin")},
        {QStringLiteral("pin"), QStringLiteral("1234")}}));
    QCOMPARE(request.pin, QStringLiteral("1234"));
    QVERIFY(answer({{QStringLiteral("action"), QStringLiteral("account")},
        {QStringLiteral("name"), QStringLiteral("reader@key.example")}}));
    QCOMPARE(request.account, QStringLiteral("reader@key.example"));

    QVERIFY(answer({{QStringLiteral("action"), QStringLiteral("cancel")}}));
    QCOMPARE(request.cancels, 0);
    QTRY_COMPARE(request.cancels, 1);

    request.state = static_cast<int>(WebAuth::WebAuthUxState::RequestFailed);
    request.requestFailureReason
        = static_cast<int>(WebAuth::RequestFailureReason::UserConsentDenied);
    present();
    QSignalSpy steps(adapter.get(), SIGNAL(securityKeyRequested(QString, QVariant)));
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "presentSecurityKey", Q_ARG(QVariant, QStringLiteral("1"))));
    QCOMPARE(steps.count(), 0);
    QCOMPARE(request.cancels, 1);
    QTRY_COMPARE(request.cancels, 2);
}

namespace {

// A page that presses `f` and then names, in the title, what the hint layer
// plated: the layer's state, then the text of each hinted element in document
// order. Whatever the page needs to set up goes in `body`, and `setup` runs
// before the key.
QByteArray hintsPage(const char *body, const char *setup = "")
{
    return QByteArrayLiteral("<!doctype html><title>ready</title>") + body
        + QByteArrayLiteral(R"HTML(<script>
            const press = key => dispatchEvent(new KeyboardEvent('keydown', {
                key, bubbles: true, cancelable: true
            }));
            let hinted = () => {
                const layer = document.getElementById('hintsh');
                if (!layer) return 'none';
                const names = [...layer.querySelectorAll(':scope > span')].map(plate =>
                    plate.getAttribute('aria-label').replace(/^Link hint \w+ for /, ''));
                return (layer.matches(':popover-open') ? 'top' : 'flat') + ':' + names.join(',');
            };
            )HTML")
        + setup + QByteArrayLiteral(R"HTML(
            setTimeout(() => {
                press('f');
                setTimeout(() => document.title = hinted(), 100);
            }, 300);
        </script>)HTML");
}

// A page that presses `f` and then types the hint of the element whose text is
// `name`, or names the title "no plate" when none has one. `setup` runs first
// and says in the title what the element did.
QByteArray pickHintPage(const char *body, const char *name, const char *setup)
{
    return QByteArrayLiteral("<!doctype html><title>ready</title>") + body
        + QByteArrayLiteral(R"HTML(<script>
            const press = key => dispatchEvent(new KeyboardEvent('keydown', {
                key, bubbles: true, cancelable: true
            }));
            )HTML")
        + setup + QByteArrayLiteral(R"HTML(
            setTimeout(() => {
                press('f');
                const plate = [...document.querySelectorAll('#hintsh > span')].find(plate =>
                    plate.getAttribute('aria-label').endsWith(' for )HTML")
        + name + QByteArrayLiteral(R"HTML('));
                if (!plate) {
                    document.title = 'no plate';
                    return;
                }
                for (const key of plate.textContent.toLowerCase()) press(key);
            }, 300);
        </script>)HTML");
}

} // namespace

void QtEngineContractTest::qtKeyboardNavigationHonorsInputContracts_data()
{
    QTest::addColumn<QByteArray>("html");
    QTest::addColumn<int>("key");
    QTest::addColumn<QString>("expectedTitle");
    QTest::addColumn<bool>("passthroughAll");
    QTest::addColumn<QStringList>("passthroughKeys");

    QTest::newRow("editable controls receive typing")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <input autofocus aria-label="Editor">
            <script>document.querySelector('input').addEventListener('input',
                event => document.title = event.target.value);</script>)HTML")
        << int(Qt::Key_J) << QStringLiteral("j") << false << QStringList {};
    QTest::newRow("IME composition passes through")
        << QByteArray(R"HTML(<!doctype html><title>ready</title><script>
            addEventListener('keydown', event => setTimeout(() =>
                document.title = event.defaultPrevented ? 'blocked' : 'composing-passed'));
            setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                key: 'j', isComposing: true, bubbles: true, cancelable: true
            })), 250);
        </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("composing-passed") << false << QStringList {};
    QTest::newRow("non-English keys pass through")
        << QByteArray(R"HTML(<!doctype html><title>ready</title><script>
            addEventListener('keydown', event => setTimeout(() =>
                document.title = event.defaultPrevented ? 'blocked' : event.key));
            setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                key: 'å', bubbles: true, cancelable: true
            })), 250);
        </script>)HTML")
        << int(Qt::Key_unknown) << QString::fromUtf8("å") << false << QStringList {};
    QTest::newRow("j scrolls down") << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div style="height:3000px"></div><script>
                addEventListener('scroll', () => {
                    if (scrollY > 0) document.title = 'down';
                });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'j', bubbles: true, cancelable: true
                })), 300);
            </script>)HTML") << int(Qt::Key_unknown)
                                    << QStringLiteral("down") << false << QStringList {};
    QTest::newRow("k scrolls up") << QByteArray(R"HTML(<!doctype html><title>loading</title>
            <div style="height:3000px"></div><script>
                scrollTo(0, 600); document.title = 'ready';
                addEventListener('scroll', () => {
                    if (scrollY < 550) document.title = 'up';
                });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'k', bubbles: true, cancelable: true
                })), 300);
            </script>)HTML") << int(Qt::Key_unknown)
                                  << QStringLiteral("up") << false << QStringList {};
    QTest::newRow("d scrolls down half a page")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div style="height:3000px"></div><script>
                addEventListener('scroll', () => {
                    if (scrollY >= innerHeight * .4) document.title = 'half-down';
                });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'd', bubbles: true, cancelable: true
                })), 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("half-down") << false << QStringList {};
    QTest::newRow("u scrolls up half a page")
        << QByteArray(R"HTML(<!doctype html><title>loading</title>
            <div style="height:3000px"></div><script>
                addEventListener('scroll', () => {
                    if (scrollY <= innerHeight * .6) document.title = 'half-up';
                });
                setTimeout(() => {
                    scrollTo(0, innerHeight);
                    document.title = 'ready';
                    setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                        key: 'u', bubbles: true, cancelable: true
                    })), 300);
                }, 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("half-up") << false << QStringList {};
    QTest::newRow("gg scrolls to the top")
        << QByteArray(R"HTML(<!doctype html><title>loading</title>
            <div style="height:3000px"></div><script>
                scrollTo(0, 600); document.title = 'ready';
                addEventListener('scroll', () => {
                    if (scrollY === 0) document.title = 'top';
                });
                setTimeout(() => {
                    dispatchEvent(new KeyboardEvent('keydown', { key: 'g', bubbles: true, cancelable: true }));
                    dispatchEvent(new KeyboardEvent('keydown', { key: 'g', bubbles: true, cancelable: true }));
                }, 1000);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top") << false << QStringList {};
    QTest::newRow("G scrolls to the bottom")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div style="height:3000px"></div><script>
                addEventListener('scroll', () => {
                    if (scrollY + innerHeight >= document.documentElement.scrollHeight - 1)
                        document.title = 'bottom';
                });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'G', shiftKey: true, bubbles: true, cancelable: true
                })), 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("bottom") << false << QStringList {};
    QTest::newRow("presses in flight add to one run")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div style="height:3000px"></div><script>
                addEventListener('scroll', () => {
                    if (scrollY >= 170) document.title = 'stacked';
                });
                setTimeout(() => {
                    for (let press = 0; press < 3; press++)
                        dispatchEvent(new KeyboardEvent('keydown', {
                            key: 'j', bubbles: true, cancelable: true
                        }));
                }, 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("stacked") << false << QStringList {};
    QTest::newRow("an end is reached in the same last stretch however long the page")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div style="height:200000px"></div><script>
                addEventListener('scroll', () => {
                    if (document.title === 'crawled') return;
                    const end = document.documentElement.scrollHeight - innerHeight;
                    if (scrollY < end - innerHeight * 3) document.title = 'crawled';
                    else if (scrollY >= end - 1) document.title = 'bottom';
                });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'G', shiftKey: true, bubbles: true, cancelable: true
                })), 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("bottom") << false << QStringList {};
    QTest::newRow("a scroll from elsewhere ends the run where it landed")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div style="height:30000px"></div><script>
                setTimeout(() => {
                    dispatchEvent(new KeyboardEvent('keydown', {
                        key: 'G', shiftKey: true, bubbles: true, cancelable: true
                    }));
                    setTimeout(() => {
                        scrollTo({ top: 120, behavior: 'instant' });
                        setTimeout(() => {
                            document.title = Math.abs(scrollY - 120) <= 2 ? 'held' : 'dragged';
                        }, 600);
                    }, 60);
                }, 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("held") << false << QStringList {};
    QTest::newRow("link hints expose readable screen-reader text")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <a href="#target" aria-label="Read documentation">Docs</a>
            <script>
                document.documentElement.style.zoom = '175%';
                new MutationObserver(() => {
                    const overlay = document.getElementById('hintsh');
                    const hint = overlay && overlay.querySelector('span');
                    if (overlay && overlay.getAttribute('role') === 'status'
                            && overlay.getAttribute('aria-live') === 'polite'
                            && hint && hint.getAttribute('role') === 'note'
                            && hint.getAttribute('aria-label').includes('Read documentation')
                            && parseFloat(getComputedStyle(hint).fontSize) >= 12
                            && hint.style.forcedColorAdjust === 'auto') document.title = 'accessible';
                }).observe(document.documentElement, { childList: true, subtree: true });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'f', bubbles: true, cancelable: true
                })), 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("accessible") << false << QStringList {};
    QTest::newRow("link hints take editable keyboard focus")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <a href="#target">Target</a><script>
                new MutationObserver(() => {
                    if (document.getElementById('hintsh')
                            && document.activeElement.id === 'hintsi')
                        document.title = 'hint-focus';
                }).observe(document.documentElement, { childList: true, subtree: true });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'f', bubbles: true, cancelable: true
                })), 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("hint-focus") << false << QStringList {};
    QTest::newRow("link hints use theme colors and font")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <a href="#target">Target</a><script>
                new MutationObserver(() => {
                    const hint = document.querySelector('#hintsh > span');
                    if (!hint) return;
                    const style = getComputedStyle(hint);
                    // The hint is the website's: an accent plate with the
                    // code in the window's ground on it, square, no border.
                    if (style.backgroundColor === 'rgb(101, 67, 33)'
                            && style.color === 'rgb(10, 20, 30)'
                            && style.borderTopWidth === '0px'
                            && style.borderRadius === '0px'
                            && style.paddingTop === '2px'
                            && style.paddingLeft === '4px'
                            && style.textTransform === 'uppercase'
                            && style.fontWeight === '600'
                            && style.fontFamily.includes('Courier')
                            && style.fontSize === '17px') document.title = 'themed';
                }).observe(document.documentElement, { childList: true, subtree: true });
                setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                    key: 'f', bubbles: true, cancelable: true
                })), 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("themed") << false << QStringList {};
    QTest::newRow("Shift+F selects only background-capable targets")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <button aria-label="Not a link">Button</button>
            <a href="#target" aria-label="Open target">Target</a>
            <script>
                addEventListener('click', event => {
                    if (event.target.matches('a[href]')) {
                        event.preventDefault();
                        document.title = event.metaKey && event.ctrlKey
                            ? 'background' : 'wrong-activation';
                    }
                }, true);
                const activateBackgroundHint = () => {
                    dispatchEvent(new KeyboardEvent('keydown', {
                        key: 'F', shiftKey: true, bubbles: true, cancelable: true
                    }));
                    if (!document.getElementById('hintsh')) {
                        setTimeout(activateBackgroundHint, 100);
                        return;
                    }
                    const hint = document.querySelector('#hintsh > span');
                    dispatchEvent(new KeyboardEvent('keydown', {
                        key: hint.textContent.toLowerCase(), bubbles: true, cancelable: true
                    }));
                };
                activateBackgroundHint();
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("background") << false << QStringList {};
    QTest::newRow("short hints remain selectable beside long hints")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <script>
                addEventListener('click', event => {
                    if (event.target.matches('a')) {
                        event.preventDefault();
                        document.title = event.target.id === 'first'
                            ? 'short-selected' : 'wrong-hint';
                    }
                }, true);
            </script>
            <a id="first" href="#first">First</a>
            <a href="#1">1</a><a href="#2">2</a><a href="#3">3</a>
            <a href="#4">4</a><a href="#5">5</a><a href="#6">6</a>
            <a href="#7">7</a><a href="#8">8</a><a href="#9">9</a>
            <a href="#10">10</a><a href="#11">11</a><a href="#12">12</a>
            <a href="#13">13</a><a href="#14">14</a><a href="#15">15</a>
            <a href="#16">16</a><a href="#17">17</a><a href="#18">18</a>
            <a href="#19">19</a><a href="#20">20</a><a href="#21">21</a>
            <a href="#22">22</a><a href="#23">23</a><a href="#24">24</a>
            <a href="#25">25</a><a href="#26">26</a>
            <script>
                setTimeout(() => {
                    dispatchEvent(new KeyboardEvent('keydown', {
                        key: 'f', bubbles: true, cancelable: true
                    }));
                    dispatchEvent(new KeyboardEvent('keydown', {
                        key: 'a', bubbles: true, cancelable: true
                    }));
                }, 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("short-selected") << false << QStringList {};
    QTest::newRow("per-key passthrough keeps site shortcuts")
        << QByteArray(R"HTML(<!doctype html><title>ready</title><script>
            addEventListener('keydown', event => document.title =
                event.defaultPrevented ? 'blocked' : 'site-key');
            setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                key: 'k', bubbles: true, cancelable: true
            })), 300);
        </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("site-key") << false
        << QStringList {QStringLiteral("k")};
    QTest::newRow("all-page passthrough keeps site shortcuts")
        << QByteArray(R"HTML(<!doctype html><title>ready</title><script>
            addEventListener('keydown', event => document.title =
                event.defaultPrevented ? 'blocked' : 'site-page');
            setTimeout(() => dispatchEvent(new KeyboardEvent('keydown', {
                key: 'j', bubbles: true, cancelable: true
            })), 300);
        </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("site-page") << true << QStringList {};
    QTest::newRow("a modal dialog hints only its own controls, above itself")
        << hintsPage(R"HTML(
            <a href="#1">Behind one</a><a href="#2">Behind two</a>
            <dialog><button>OK</button> <button>Cancel</button></dialog>)HTML",
               R"JS(document.querySelector('dialog').showModal();
                    const report = hinted;
                    hinted = () => report()
                        + (document.activeElement.id === 'hintsi' ? '+typing' : '-typing');)JS")
        << int(Qt::Key_unknown) << QStringLiteral("top:OK,Cancel+typing") << false
        << QStringList {};
    // GitHub's review menu: a positioned panel over the page, not modal.
    QTest::newRow("a dropdown over the page hints only its menu items")
        << hintsPage(R"HTML(
            <style>
                body { margin: 0 }
                a.row { display: inline-block; width: 150px; height: 40px }
                #menu { position: fixed; left: 0; top: 0; width: 640px; height: 300px;
                        background: white; z-index: 10 }
                #menu button { display: block; width: 280px; height: 40px }
            </style>
            <a class="row" href="#1">Page one</a><a class="row" href="#2">Page two</a>
            <a class="row" href="#3">Page three</a><a class="row" href="#4">Page four</a>
            <div id="menu"><button>Approve</button><button>Comment</button></div>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top:Approve,Comment") << false << QStringList {};
    QTest::newRow("a link half under a sticky header keeps its hint, one wholly under loses it")
        << hintsPage(R"HTML(
            <style>
                body { margin: 0 }
                header { position: fixed; left: 0; top: 0; width: 640px; height: 50px;
                         background: white; z-index: 1 }
                a { position: absolute; left: 10px; width: 100px; height: 40px;
                    display: block }
            </style>
            <header>Header</header>
            <a style="top:30px" href="#half">Half</a>
            <a style="top:5px" href="#under">Under</a>
            <a style="top:100px" href="#clear">Clear</a>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top:Half,Clear") << false << QStringList {};
    QTest::newRow("a link scrolled out of a panel has no hint")
        << hintsPage(R"HTML(
            <style>body { margin: 0 }</style>
            <p style="margin:0;height:50px">Heading</p>
            <div id="panel" style="height:60px;width:300px;overflow:auto">
                <a style="display:block;height:40px" href="#in">Inside</a>
                <a style="display:block;height:40px" href="#out">Outside</a>
                <div style="height:400px"></div>
            </div>
            <a href="#after">After</a>)HTML",
               "document.getElementById('panel').scrollTop = 50;")
        << int(Qt::Key_unknown) << QStringLiteral("top:Outside,After") << false << QStringList {};
    QTest::newRow("disabled, aria-disabled and tabindex-only elements have no hint")
        << hintsPage(R"HTML(
            <button disabled>Off</button>
            <input readonly aria-label="Readonly" value="x">
            <a href="#a" aria-disabled="true">Aria off</a>
            <div tabindex="-1">Negative</div>
            <div tabindex="0">Zero</div>
            <button>On</button>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top:On") << false << QStringList {};
    // YouTube's channel tabs: custom elements with the tab role, and the click
    // handled on the element (#819).
    QTest::newRow("tabs of custom elements with the tab role are hinted") << hintsPage(R"HTML(
            <div role="tablist">
                <yt-tab-shape role="tab" tabindex="0"><div>Home</div></yt-tab-shape>
                <yt-tab-shape role="tab" tabindex="0"><div>Videos</div></yt-tab-shape>
                <yt-tab-shape role="tab" tabindex="0"><div>Playlists</div></yt-tab-shape>
            </div>)HTML") << int(Qt::Key_unknown) << QStringLiteral("top:Home,Videos,Playlists")
                                                                          << false
                                                                          << QStringList {};
    QTest::newRow("each clickable role is hinted, unless aria-disabled")
        << hintsPage(R"HTML(
            <div role="tab">Tab</div> <div role="link">Link</div>
            <div role="button">Button</div> <div role="checkbox">Checkbox</div>
            <div role="menuitem">Menuitem</div> <div role="menuitemcheckbox">Check item</div>
            <div role="menuitemradio">Radio item</div> <div role="radio">Radio</div>
            <div role="textbox">Textbox</div>
            <div role="tab" aria-disabled="true">Off tab</div>)HTML")
        << int(Qt::Key_unknown)
        << QStringLiteral(
               "top:Tab,Link,Button,Checkbox,Menuitem,Check item,Radio item,Radio,Textbox")
        << false << QStringList {};
    QTest::newRow("background hints skip a tab without an address")
        << QByteArray(R"HTML(<!doctype html><title>ready</title>
            <div role="tablist"><yt-tab-shape role="tab">Videos</yt-tab-shape></div>
            <a href="#away">Away</a>
            <script>
                setTimeout(() => {
                    dispatchEvent(new KeyboardEvent('keydown', {
                        key: 'F', shiftKey: true, bubbles: true, cancelable: true
                    }));
                    const layer = document.getElementById('hintsh');
                    document.title = layer ? [...layer.querySelectorAll(':scope > span')]
                        .map(plate => plate.getAttribute('aria-label')
                            .replace(/^Link hint \w+ for /, '')).join(',') : 'none';
                }, 300);
            </script>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("Away") << false << QStringList {};
    QTest::newRow("a hint clicks the tab it names") << pickHintPage(R"HTML(
            <div role="tablist">
                <yt-tab-shape role="tab" tabindex="0"><div>Home</div></yt-tab-shape>
                <yt-tab-shape role="tab" tabindex="0"><div>Videos</div></yt-tab-shape>
            </div>)HTML",
        "Videos",
        R"JS(for (const tab of document.querySelectorAll('yt-tab-shape')) {
                        tab.addEventListener('click',
                            () => document.title = tab.textContent + ' tab');
                    })JS") << int(Qt::Key_unknown) << QStringLiteral("Videos tab")
                                                    << false << QStringList {};
    QTest::newRow("a hint opens the details it names")
        << pickHintPage(R"HTML(<details><summary>More</summary>Hidden</details>)HTML", "MoreHidden",
               R"JS(document.querySelector('details').addEventListener('toggle', event =>
                        document.title = event.target.open ? 'opened' : 'closed');)JS")
        << int(Qt::Key_unknown) << QStringLiteral("opened") << false << QStringList {};
    // Vimium stops a read-only field's tag from counting, not the field: what
    // else it has still earns a hint.
    QTest::newRow("a read-only field is hinted for a click handler it carries")
        << hintsPage(R"HTML(
            <input readonly aria-label="Plain" value="x">
            <input readonly onclick="" aria-label="Clickable" value="y">)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top:Clickable") << false << QStringList {};
    QTest::newRow("a button inside a shadow root is hinted")
        << hintsPage(R"HTML(<div id="host"></div><a href="#after">After</a>)HTML",
               R"JS(document.getElementById('host').attachShadow({ mode: 'open' })
                        .innerHTML = '<button>Inside</button>';)JS")
        << int(Qt::Key_unknown) << QStringLiteral("top:Inside,After") << false << QStringList {};
    QTest::newRow("a wrapper found by its class or as a span gives way to the control inside")
        << hintsPage(R"HTML(
            <div class="nav-button"><button>Wrapped</button></div>
            <span onclick=""><a href="#inner">In a span</a></span>
            <div class="btn">Alone</div>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top:Wrapped,In a span,Alone") << false
        << QStringList {};
    QTest::newRow("a link under 3x3 px or not visible has no hint")
        << hintsPage(R"HTML(
            <style>a { display: inline-block; background: gray; margin: 10px }</style>
            <a href="#small" style="width:2px;height:2px">Small</a>
            <a href="#hidden" style="width:20px;height:20px;visibility:hidden">Hidden</a>
            <a href="#collapse" style="width:20px;height:20px;visibility:collapse">Collapse</a>
            <a href="#edge" style="width:3px;height:3px">Edge</a>)HTML")
        << int(Qt::Key_unknown) << QStringLiteral("top:Edge") << false << QStringList {};
    QTest::newRow("a plate sits at the start of a wrapped link's first line")
        << hintsPage(R"HTML(
            <div style="width:200px;margin-left:100px;padding-top:20px;font-size:20px">
                Before <a href="#wrap">alpha beta gamma delta</a>
            </div>)HTML",
               R"JS(window.plateAt = () => {
                        const plate = document.querySelector('#hintsh > span');
                        const first = document.querySelector('a').getClientRects()[0];
                        return Math.abs(parseFloat(plate.style.left) - first.left) < 1
                            && Math.abs(parseFloat(plate.style.top) - first.top) < 1;
                    };
                    const report = hinted;
                    hinted = () => (plateAt() ? 'first line ' : 'elsewhere ') + report();)JS")
        << int(Qt::Key_unknown) << QStringLiteral("first line top:alpha beta gamma delta") << false
        << QStringList {};
}

void QtEngineContractTest::qtLinkHintsOwnSingleKeyShortcuts()
{
    QTemporaryDir root;
    QFile page(root.filePath(QStringLiteral("hint-shortcut.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    QByteArray html("<!doctype html><title>ready</title><script>"
                    "addEventListener('click',event=>{if(event.target.matches('a')){"
                    "event.preventDefault();document.title='hint-selected';}},true);</script>");
    for (auto index = 0; index < 26; ++index) {
        html += "<a href='#" + QByteArray::number(index) + "'>link</a> ";
    }
    QCOMPARE(page.write(html), html.size());
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"),
            QVariantMap {
                {QStringLiteral("f"), QStringLiteral("open-link")},
            }},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("currentUrl"), QUrl::fromLocalFile(page.fileName())},
        {QStringLiteral("keyboardNavigationConfiguration"), configuration},
        {QStringLiteral("keyboardNavigationScriptSource"), keyboardNavigationPageScript()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    engine.rootContext()->setContextProperty(QStringLiteral("testedEngineView"), adapter.get());
    QQmlComponent shortcutComponent(&engine);
    shortcutComponent.setData(R"QML(
        import QtQuick
        Item {
            id: root
            property int activations: 0
            Shortcut {
                sequence: "m"
                context: Qt.WindowShortcut
                enabled: !testedEngineView.keyboardNavigationHintModeActive
                onActivated: root.activations++
            }
        }
    )QML",
        QUrl());
    const std::unique_ptr<QObject> shortcutHost(shortcutComponent.create());
    QVERIFY2(shortcutHost, qPrintable(shortcutComponent.errorString()));
    auto *hostItem = qobject_cast<QQuickItem *>(shortcutHost.get());
    QVERIFY(hostItem);
    hostItem->setParentItem(window.contentItem());
    hostItem->setSize(QSizeF(640, 480));
    view->setParentItem(hostItem);
    view->setSize(QSizeF(640, 480));
    window.show();
    window.requestActivate();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_VERIFY(adapter->property("pageHasFocus").toBool());
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("ready"));

    // A page's title is set as its <title> is parsed, which is well before the
    // navigation script is injected into the finished document — and nothing
    // the view exposes says when that script arrived. A key sent on the
    // strength of the title alone can reach a page with no handler for it, and
    // a key that lands nowhere is not sent again. So it is offered until it
    // lands: an f that reaches a page without hints does nothing, and the one
    // that opens them ends the loop.
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (!adapter->property("keyboardNavigationHintModeActive").toBool()) {
            QTest::keyClick(&window, Qt::Key_F);
        }
        return adapter->property("keyboardNavigationHintModeActive").toBool();
    }()),
        15000);
    QTest::keyClick(&window, Qt::Key_M);

    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("hint-selected"));
    QCOMPARE(shortcutHost->property("activations").toInt(), 0);
}

void QtEngineContractTest::qtKeyboardNavigationHonorsInputContracts()
{
    QFETCH(QByteArray, html);
    QFETCH(int, key);
    QFETCH(QString, expectedTitle);
    QFETCH(bool, passthroughAll);
    QFETCH(QStringList, passthroughKeys);
    QTemporaryDir root;
    QFile page(root.filePath(QStringLiteral("keyboard.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    QCOMPARE(page.write(html), html.size());
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"),
            QVariantMap {
                {QStringLiteral("j"), QStringLiteral("scroll-down")},
                {QStringLiteral("k"), QStringLiteral("scroll-up")},
                {QStringLiteral("d"), QStringLiteral("scroll-half-page-down")},
                {QStringLiteral("u"), QStringLiteral("scroll-half-page-up")},
                {QStringLiteral("gg"), QStringLiteral("scroll-top")},
                {QStringLiteral("G"), QStringLiteral("scroll-bottom")},
                {QStringLiteral("f"), QStringLiteral("open-link")},
                {QStringLiteral("Shift+F"), QStringLiteral("open-link-background")},
            }},
        {QStringLiteral("passthroughAll"), passthroughAll},
        {QStringLiteral("passthroughKeys"), passthroughKeys},
        {QStringLiteral("hintTheme"),
            QVariantMap {
                {QStringLiteral("surface"), QStringLiteral("#123456")},
                {QStringLiteral("windowOpaque"), QStringLiteral("#0a141e")},
                {QStringLiteral("text"), QStringLiteral("#eeeeee")},
                {QStringLiteral("mutedText"), QStringLiteral("#999999")},
                {QStringLiteral("accent"), QStringLiteral("#654321")},
                {QStringLiteral("font"),
                    QVariantMap {
                        {QStringLiteral("family"), QStringLiteral("Courier")},
                        {QStringLiteral("size"), 17},
                    }},
            }},
    };
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("currentUrl"), QUrl::fromLocalFile(page.fileName())},
        {QStringLiteral("keyboardNavigationConfiguration"), configuration},
        {QStringLiteral("keyboardNavigationScriptSource"), keyboardNavigationPageScript()},
        // The hint layer's ids are the view's token and a letter, so the
        // pages here, which look for the layer, are told the token.
        {QStringLiteral("keyboardHintToken"), QStringLiteral("hints")},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    window.requestActivate();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_VERIFY(adapter->property("pageHasFocus").toBool());
    // Several of these pages drive themselves: they wait for the hint layer
    // and press their own keys as soon as the document is up. Such a page can
    // reach what the row is waiting for before this line ever samples the
    // title, and it never says "ready" again — so the page being up is what is
    // waited for here, not one particular thing the title says.
    QTRY_VERIFY(adapter->property("pageTitle").toString() == QStringLiteral("ready")
        || adapter->property("pageTitle").toString() == expectedTitle);
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "configureKeyboardNavigation", Q_ARG(QVariant, configuration)));
    QTest::qWait(50);

    if (key != Qt::Key_unknown) {
        if (expectedTitle == QStringLiteral("j")) {
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(40, 15));
        }
        QTest::keyClick(&window, static_cast<Qt::Key>(key));
    }
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), expectedTitle, 15000);
}

// One page served over HTTP, because cosmetic rules are written against a
// hostname and a file:// page has none.
namespace {

// A signal found by name, for a type the test does not link against.
QMetaMethod signalNamed(const QObject *object, const char *name)
{
    const auto *meta = object->metaObject();
    for (int index = 0; index < meta->methodCount(); ++index) {
        const auto method = meta->method(index);
        if (method.methodType() == QMetaMethod::Signal && method.name() == name)
            return method;
    }
    return {};
}

class PageServer final : public QTcpServer {
public:
    // `/redirect` answers with the address it is given, and without one with
    // this server's own page under its other loopback name, carrying the
    // redirect's own query.
    explicit PageServer(QByteArray body, QByteArray redirectTo = {})
        : m_body(std::move(body))
        , m_redirectTo(std::move(redirectTo))
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const auto request = socket->readAll();
                // "GET /page.html?a=b HTTP/1.1" — the address as it left the
                // browser, which is the only place a rewritten one shows up.
                const auto fields = request.split(' ');
                if (fields.size() > 1) {
                    m_requested.append(QString::fromUtf8(fields.at(1)));
                    m_requests.append(QString::fromUtf8(request));
                }
                const auto path = fields.value(1);
                if (path == "/redirect" || path.startsWith("/redirect?")) {
                    const auto destination = m_redirectTo.isEmpty()
                        ? "http://127.0.0.1:" + QByteArray::number(serverPort()) + "/page.html"
                            + path.mid(QByteArrayLiteral("/redirect").size())
                        : m_redirectTo;
                    socket->write("HTTP/1.1 302 Found\r\nLocation: " + destination
                        + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                // A navigation that answers with nothing leaves the page as it was.
                if (path == "/no-content") {
                    socket->write("HTTP/1.1 204 No Content\r\nContent-Length: 0\r\n"
                                  "Connection: close\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                // A service worker's script is refused unless it is served as script.
                if (path == "/worker.js") {
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/javascript\r\n"
                                  "Content-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                // A clip from tests/engine/media, whole, since the page asks for no range.
                if (path.startsWith("/media/") && !path.contains("..")) {
                    QFile clip(QStringLiteral(OMAWEB_CODEC_MEDIA_DIRECTORY "/")
                        + QString::fromUtf8(path.mid(QByteArrayLiteral("/media/").size())));
                    const bool found = clip.open(QIODevice::ReadOnly);
                    const auto bytes = found ? clip.readAll() : QByteArray();
                    socket->write((found ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Not Found\r\n")
                        + QByteArrayLiteral("Content-Type: application/octet-stream\r\n")
                        + "Content-Length: " + QByteArray::number(bytes.size())
                        + "\r\nConnection: close\r\n\r\n" + bytes);
                    socket->flush();
                    socket->disconnectFromHost();
                    return;
                }
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n" + m_responseHeader
                    + "Content-Length: " + QByteArray::number(m_body.size())
                    + "\r\nConnection: close\r\n\r\n" + m_body);
                socket->flush();
                socket->disconnectFromHost();
            });
        });
    }

    QStringList requested() const { return m_requested; }

    // A header every page answer carries, such as a Content-Security-Policy.
    void setResponseHeader(QByteArray header) { m_responseHeader = std::move(header); }

    // The value of one header on the request for one path, or an empty
    // string where the request never came or carried no such header. Header
    // names are case-insensitive on the wire, and Chromium lowercases them.
    QString header(const QString &path, const QString &name) const
    {
        for (const auto &request : m_requests) {
            const auto lines = request.split(QStringLiteral("\r\n"));
            if (lines.value(0).section(QLatin1Char(' '), 1, 1) != path) {
                continue;
            }
            for (const auto &line : lines) {
                if (line.startsWith(name + QLatin1Char(':'), Qt::CaseInsensitive)) {
                    return line.section(QLatin1Char(':'), 1).trimmed();
                }
            }
        }
        return {};
    }

    void forget()
    {
        m_requested.clear();
        m_requests.clear();
    }

private:
    QByteArray m_body;
    QByteArray m_redirectTo;
    QByteArray m_responseHeader;
    QStringList m_requested;
    QStringList m_requests;
};

// Takes connections and answers none of them, so a page that asks it for a
// subresource is still loading, whatever its DOM has done, until release().
class HeldServer final : public QTcpServer {
public:
    void release()
    {
        close();
        while (auto *socket = nextPendingConnection()) {
            socket->abort();
        }
    }
};

} // namespace

namespace {

// An adapter in a window of its own, the way the shell holds one.
struct ViewInWindow {
    QTemporaryDir profile;
    QQmlEngine engine;
    std::unique_ptr<QObject> adapter;
    QQuickItem *view = nullptr;
    QQuickItem *webView = nullptr;
    QQuickWindow window;

    // Further properties are given as the view is made, as a tab host gives
    // them.
    bool create(const QUrl &url, QVariantMap properties = {})
    {
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        properties.insert(
            QStringLiteral("profilePath"), profile.filePath(QStringLiteral("profile")));
        adapter.reset(component.createWithInitialProperties(properties));
        view = qobject_cast<QQuickItem *>(adapter.get());
        if (!view) {
            return false;
        }
        webView = adapter->findChild<QQuickItem *>(QStringLiteral("qtWebView"));
        window.resize(640, 480);
        view->setParentItem(window.contentItem());
        view->setSize(QSizeF(640, 480));
        window.show();
        adapter->setProperty("currentUrl", url);
        return webView != nullptr;
    }

    // Whether the engine draws a darkened page by colour role, toward the
    // colours Omaweb gives it (villekivela/omaweb-qtwebengine-patches#40). An
    // engine from before it inverts each colour's lightness instead.
    bool engineDarkensByRole() const
    {
        const auto *settings = webView->property("settings").value<QObject *>();
        return settings
            && settings->metaObject()->indexOfProperty("forceDarkModeGroundColor") != -1;
    }
};

} // namespace

// An extension manager with the call Omaweb's own engine adds (#961), which
// records the pages it is told are the active tab.
class SelectedPageRecorder final : public QObject {
    Q_OBJECT

public:
    QList<QObject *> selected;

    Q_INVOKABLE void setSelectedPage(QObject *page) { selected.append(page); }
};

// The engine is told which tab is active through a call Omaweb's own engine
// adds (#961). An engine with the call is told the view's page, and one
// without it hears nothing while the view says nothing either: it looks the
// call up rather than failing on it.
void QtEngineContractTest::qtLooksUpTheActiveTabCallWhenItIsMade()
{
    QTest::failOnWarning(QRegularExpression(QStringLiteral("setSelectedPage|showAsActiveTab")));
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral("about:blank"))));
    auto *profile = shown.webView->property("profile").value<QObject *>();
    QVERIFY(profile);
    QCOMPARE(shown.adapter->property("extensionManager").value<QObject *>(),
        profile->property("extensionManager").value<QObject *>());
    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "showAsActiveTab"));

    SelectedPageRecorder withCall;
    QVERIFY(
        shown.adapter->setProperty("extensionManager", QVariant::fromValue<QObject *>(&withCall)));
    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "showAsActiveTab"));
    QCOMPARE(withCall.selected, QList<QObject *> {shown.webView});

    QObject withoutCall;
    QVERIFY(shown.adapter->setProperty(
        "extensionManager", QVariant::fromValue<QObject *>(&withoutCall)));
    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "showAsActiveTab"));
}

void QtEngineContractTest::qtHistorySwipeNavigatesWithoutTakingPageScrolling()
{
    PageServer server(R"HTML(<!doctype html><html><body style="margin:0">
        <div id="scroll" style="position:absolute;left:0;top:0;width:100px;height:100px;overflow-x:scroll"><div style="width:400px;height:50px"></div></div>
        <iframe style="position:absolute;left:150px;top:0;width:100px;height:100px" srcdoc="frame"></iframe>
        <x-closed id="closed" style="position:absolute;left:0;top:150px;width:100px;height:100px;display:block;font:40px/1 sans-serif">unslotted</x-closed>
        <my-app style="position:absolute;left:300px;top:150px;width:200px;height:100px;display:block"><div style="height:100px"></div></my-app>
        <my-title style="position:absolute;left:300px;top:300px;width:300px;height:60px;display:block;font:40px/1 sans-serif">Title</my-title>
        <script>
            document.getElementById('closed').attachShadow({mode: 'closed'}).innerHTML = '<div style="height:100px"></div>';
            document.getElementById('scroll').scrollLeft = 100; document.title = location.pathname;
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto url = [&server](const QString &path) {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));
    };
    ViewInWindow shown;
    QVERIFY(shown.create(url(QStringLiteral("/first"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        shown.adapter->property("pageTitle").toString(), QStringLiteral("/first"), 15000);
    QVERIFY(shown.adapter->setProperty("currentUrl", url(QStringLiteral("/second"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        shown.adapter->property("pageTitle").toString(), QStringLiteral("/second"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("canGoBack").toBool(), 5000);
    auto *swipe = shown.adapter->findChild<omaweb::QtHistorySwipe *>();
    QVERIFY(swipe);
    const auto findInput = [](auto &&self, QQuickItem *item) -> QQuickItem * {
        if (omaweb::isPageInput(item)) {
            return item;
        }
        for (auto *child : item->childItems()) {
            if (auto *found = self(self, child)) {
                return found;
            }
        }
        return nullptr;
    };
    QPointer<QQuickItem> page;
    QTRY_VERIFY_WITH_TIMEOUT((page = findInput(findInput, shown.webView)), 5000);
    QSignalSpy queries(swipe, &omaweb::QtHistorySwipe::queryNeeded);
    QSignalSpy navigation(swipe, &omaweb::QtHistorySwipe::navigate);
    quint64 timestamp = 0;
    const auto gesture = [&](QPointF position, int delta) {
        page = findInput(findInput, shown.webView);
        QVERIFY(page);
        const auto send = [&](Qt::ScrollPhase phase, QPoint pixels) {
            QWheelEvent event(position, position, pixels, pixels * 12, Qt::NoButton, Qt::NoModifier,
                phase, false, Qt::MouseEventSynthesizedBySystem);
            event.setTimestamp(++timestamp);
            QCoreApplication::sendEvent(page, &event);
        };
        send(Qt::ScrollBegin, {});
        send(Qt::ScrollUpdate, {delta, 0});
        send(Qt::ScrollEnd, {});
    };
    // Each veto is checked after the asynchronous page query has had time to answer.
    gesture({30, 30}, 140);
    QTRY_COMPARE_WITH_TIMEOUT(queries.size(), 1, 5000);
    QTest::qWait(500);
    QCOMPARE(navigation.size(), 0);
    gesture({180, 30}, 140);
    QTRY_COMPARE_WITH_TIMEOUT(queries.size(), 2, 5000);
    QTest::qWait(500);
    QCOMPARE(navigation.size(), 0);
    // A component with a closed shadow root may scroll without a DOM scroll container, even when
    // it has light-DOM text that it does not draw.
    gesture({30, 165}, 140);
    QTRY_COMPARE_WITH_TIMEOUT(queries.size(), 3, 5000);
    QTest::qWait(500);
    QCOMPARE(navigation.size(), 0);
    // The view says which way the swipe went; the chrome runs what Settings
    // chose, which for a page is Back and forward until the reader says
    // otherwise. This stands in for the chrome.
    QSignalSpy swiped(shown.adapter.get(), SIGNAL(pageSwiped(int)));
    QObject::connect(
        shown.adapter.get(), SIGNAL(pageSwiped(int)), shown.adapter.get(), SLOT(goBack()));
    // A custom element without shadow DOM that only wraps content is walked through (#960).
    gesture({350, 200}, 140);
    QTRY_COMPARE_WITH_TIMEOUT(
        shown.adapter->property("pageTitle").toString(), QStringLiteral("/first"), 15000);
    QCOMPARE(navigation.size(), 1);
    QCOMPARE(swiped.size(), 1);
    QCOMPARE(swiped.first().first().toInt(), -1);
    QObject::disconnect(
        shown.adapter.get(), SIGNAL(pageSwiped(int)), shown.adapter.get(), SLOT(goBack()));
    QObject::connect(
        shown.adapter.get(), SIGNAL(pageSwiped(int)), shown.adapter.get(), SLOT(goForward()));
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("canGoForward").toBool(), 5000);
    // A swipe that starts on the text of a custom element's own light DOM is walked through too.
    gesture({320, 315}, -140);
    QTRY_COMPARE_WITH_TIMEOUT(
        shown.adapter->property("pageTitle").toString(), QStringLiteral("/second"), 15000);
    QCOMPARE(navigation.size(), 2);
    QCOMPARE(swiped.at(1).first().toInt(), 1);
    QObject::disconnect(
        shown.adapter.get(), SIGNAL(pageSwiped(int)), shown.adapter.get(), SLOT(goForward()));

    // Switching a tab or a Space needs no history: with none forward, a swipe
    // that way still goes.
    QVERIFY(!shown.adapter->property("canGoForward").toBool());
    QVERIFY(shown.adapter->setProperty("swipeAction", QStringLiteral("switch-tab")));
    gesture({550, 420}, -140);
    QTRY_COMPARE_WITH_TIMEOUT(swiped.size(), 3, 5000);
    QCOMPARE(swiped.at(2).first().toInt(), 1);

    // Nothing leaves the swipe to the page: the page is not even asked.
    QVERIFY(shown.adapter->setProperty("swipeAction", QStringLiteral("nothing")));
    const auto asked = queries.size();
    gesture({350, 200}, 140);
    QTest::qWait(500);
    QCOMPARE(queries.size(), asked);
    QCOMPARE(swiped.size(), 3);
}

// A page that asks for a window is answered at once, or the engine tells it the
// window was refused: `window.open` returns null, and an extension's
// `windows.create` fails. The shell takes such a request for a page in a Space
// that is not on show into a hidden view it has just built, and freezes that
// view, as it does every page the reader cannot see (#685). The page that asked
// gets its window, and the frozen page still loads.
namespace {

QByteArray openedWindowsProbe()
{
    return QByteArray(R"QML(
import QtQuick
import "ADAPTERS" as Adapters
Item {
    id: probe
    width: 640
    height: 480
    property var sharedProfile: null
    property bool takesRequests: true
    property var opened: null
    readonly property alias opener: openerView
    // Whichever view of the profile the engine hands a request to, as every
    // tab's engine passes one on, and it is taken into a hidden, frozen view
    // built for it.
    function take(request) {
        if (!probe.takesRequests)
            return;
        const view = viewComponent.createObject(probe, {
            "pageFrozen": true
        });
        view.acceptNewWindowRequest(request);
        probe.opened = view;
    }
    Component {
        id: viewComponent
        Adapters.EngineView {
            anchors.fill: parent
            sharedProfile: probe.sharedProfile
            visible: false
            onNewTabRequested: function (request, requestedUrl) {
                probe.take(request);
            }
        }
    }
    Adapters.EngineView {
        id: openerView
        anchors.fill: parent
        sharedProfile: probe.sharedProfile
        visible: false
        onNewTabRequested: function (request, requestedUrl) {
            probe.take(request);
        }
    }
    // Another hidden view of the same profile, which the engine may pick to
    // hand an extension's request to.
    Adapters.EngineView {
        anchors.fill: parent
        sharedProfile: probe.sharedProfile
        visible: false
        pageFrozen: true
        onNewTabRequested: function (request, requestedUrl) {
            probe.take(request);
        }
    }
}
)QML")
        .replace("ADAPTERS",
            QUrl::fromLocalFile(
                QFileInfo(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)).absolutePath())
                .toString()
                .toUtf8());
}

// The two views of one probe, an opener and the view that takes its request,
// on one Space's profile.
struct OpenedWindows {
    QQmlComponent component;
    std::unique_ptr<QObject> probe;
    QQuickWindow window;
    QObject *opener = nullptr;

    OpenedWindows(QQmlEngine &engine, const QVariant &profile, bool takesRequests)
        : component(&engine)
    {
        component.setData(openedWindowsProbe(), QUrl());
        probe.reset(component.createWithInitialProperties({
            {QStringLiteral("sharedProfile"), profile},
            {QStringLiteral("takesRequests"), takesRequests},
        }));
        if (!probe) {
            return;
        }
        window.resize(640, 480);
        qobject_cast<QQuickItem *>(probe.get())->setParentItem(window.contentItem());
        window.show();
        opener = probe->property("opener").value<QObject *>();
    }

    // The view the request was taken into, or nothing.
    QObject *opened() const { return probe->property("opened").value<QObject *>(); }
};

} // namespace

// A site may ask what passkeys the browser can reach before it offers one, and
// waits for the answer (#711). The engine is built without Bluetooth, so the
// answer names no phone over hybrid transport and no platform authenticator,
// and reports conditional mediation available, as Chromium on Linux does.
void QtEngineContractTest::qtTellsAPageWhatItsPasskeysCanReach()
{
    // The answer comes from patch 0028 of the engine series.
#if OMAWEB_KNOWN_EXTENSIONS
    PageServer server(R"HTML(<!doctype html><title>asking</title><script>
PublicKeyCredential.getClientCapabilities().then(answer => document.title = [
  "hybrid " + answer.hybridTransport,
  "platform " + answer.userVerifyingPlatformAuthenticator,
  "passkey " + answer.passkeyPlatformAuthenticator,
  "conditional " + answer.conditionalGet,
].join(", "));
</script>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    // A page on the loopback address is a secure context, as WebAuthn needs.
    ViewInWindow shown;
    QVERIFY(shown.create(
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(shown.adapter->property("pageTitle").toString(),
        QStringLiteral("hybrid false, platform false, passkey false, conditional true"), 15000);
#else
    QSKIP("Only Omaweb's own engine tells a page what its passkeys can reach.");
#endif
}

void QtEngineContractTest::qtGivesAPageTheWindowAHiddenViewTakesAtOnce()
{
    PageServer server(QByteArray(R"HTML(<!doctype html><html><body><script>
        if (location.pathname === "/opener")
            document.title = "opener window=" + (window.open("/opened") !== null);
        else
            document.title = "opened ran";
    </script></body></html>)HTML"));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto address = [&server](const QString &path) {
        return QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));
    };
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));

    // `window.open` from a hidden page.
    {
        const std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("open"))},
            {QStringLiteral("privateBrowsing"), false},
        }));
        QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
        for (const bool takesRequests : {true, false}) {
            server.forget();
            OpenedWindows views(engine, spaceHost->property("profile"), takesRequests);
            QVERIFY2(views.probe, qPrintable(views.component.errorString()));
            QVERIFY(views.opener->setProperty("currentUrl", address(QStringLiteral("/opener"))));
            QTRY_VERIFY_WITH_TIMEOUT(
                views.opener->property("pageTitle").toString().startsWith(QStringLiteral("opener")),
                15000);
            // Nobody takes the request, and nothing loads the page. The engine
            // still hands the opener a window object.
            if (!takesRequests) {
                QTest::qWait(1000);
                QVERIFY(!server.requested().contains(QStringLiteral("/opened")));
                continue;
            }
            QCOMPARE(views.opener->property("pageTitle").toString(),
                QStringLiteral("opener window=true"));
            QVERIFY(views.opened());
            QVERIFY(views.opened());
            QTRY_COMPARE_WITH_TIMEOUT(views.opened()->property("currentUrl").toUrl(),
                address(QStringLiteral("/opened")), 15000);
            QTRY_COMPARE_WITH_TIMEOUT(views.opened()->property("pageTitle").toString(),
                QStringLiteral("opened ran"), 15000);
            QVERIFY(views.opened()->property("pageFrozen").toBool());
        }
    }

#if OMAWEB_KNOWN_EXTENSIONS
    // An extension's `windows.create` from a hidden tab of its profile.
    QDir extension(root.filePath(QStringLiteral("windows")));
    QVERIFY(extension.mkpath(QStringLiteral(".")));
    const auto script
        = QByteArray(R"JS(
        chrome.windows.create({url: "OPENED"})
            .then((created) => document.title = "created " + (created !== undefined))
            .catch((error) => document.title = "failed: " + error.message);
    )JS")
              .replace("OPENED", address(QStringLiteral("/opened")).toString().toUtf8());
    // Outside any macro: moc misreads a raw string with quotes in a macro's
    // arguments.
    const QList<std::pair<QString, QByteArray>> files {
        {QStringLiteral("manifest.json"),
            R"JSON({"manifest_version": 3, "name": "windows", "version": "1"})JSON"},
        {QStringLiteral("page.html"),
            R"HTML(<!doctype html><title>waiting</title><script src="page.js"></script>)HTML"},
        {QStringLiteral("page.js"), script},
    };
    for (const auto &[name, contents] : files) {
        QFile file(extension.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }
    const std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("knownExtensions"),
            QVariantList {QVariantMap {
                {QStringLiteral("key"), QStringLiteral("windows")},
                {QStringLiteral("name"), QStringLiteral("windows")},
                {QStringLiteral("path"), extension.path()},
            }}},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    const auto hosted = [&spaceHost] { return spaceHost->property("hostedExtensions").toList(); };
    QTRY_COMPARE(hosted().size(), 1);
    const auto id = hosted().constFirst().toMap().value(QStringLiteral("id")).toString();
    QVERIFY(!id.isEmpty());
    const QUrl page(QStringLiteral("chrome-extension://%1/page.html").arg(id));

    for (const bool takesRequests : {true, false}) {
        OpenedWindows views(engine, spaceHost->property("profile"), takesRequests);
        QVERIFY2(views.probe, qPrintable(views.component.errorString()));
        QVERIFY(views.opener->setProperty("currentUrl", page));
        QTRY_VERIFY_WITH_TIMEOUT(
            views.opener->property("pageTitle").toString() != QStringLiteral("waiting")
                && !views.opener->property("pageTitle").toString().isEmpty()
                && !views.opener->property("pageTitle")
                    .toString()
                    .startsWith(QStringLiteral("chrome-extension")),
            15000);
        if (!takesRequests) {
            QVERIFY2(views.opener->property("pageTitle")
                         .toString()
                         .contains(QStringLiteral("did not open a window")),
                qPrintable(views.opener->property("pageTitle").toString()));
            continue;
        }
        QCOMPARE(views.opener->property("pageTitle").toString(), QStringLiteral("created true"));
        QVERIFY(views.opened());
        QTRY_COMPARE_WITH_TIMEOUT(views.opened()->property("currentUrl").toUrl(),
            address(QStringLiteral("/opened")), 15000);
        QTRY_COMPARE_WITH_TIMEOUT(
            views.opened()->property("pageTitle").toString(), QStringLiteral("opened ran"), 15000);
        QVERIFY(views.opened()->property("pageFrozen").toBool());
    }
#else
    QSKIP("Only Omaweb's own engine hosts a Known extension, so windows.create is not checked.");
#endif
}

void QtEngineContractTest::qtPaintsThePageAgainWhenItsWindowIsExposedAgain()
{
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral("data:text/html,<p>still</p>"))));
    QSignalSpy visibleSpy(shown.webView, &QQuickItem::visibleChanged);
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    // Showing the window for the first time is not a return: nothing was lost.
    QTest::qWait(100);
    QCOMPARE(visibleSpy.count(), 0);

    // A workspace switch hides the window and shows it again, after which a
    // page that is not drawing stays black (#517). Flipping the view's
    // visibility is what makes Chromium attach to the compositor anew, and it
    // is done once per return.
    shown.window.hide();
    shown.window.show();
    // The platform reports the window's going and coming as events, which
    // arrive when the event loop runs, not when the call returns.
    QTRY_COMPARE(visibleSpy.count(), 2);
    QVERIFY(shown.webView->isVisible());
    QTest::qWait(100);
    QCOMPARE(visibleSpy.count(), 2);
}

void QtEngineContractTest::qtKeepsTheKeyboardWhereItWasWhenItPaintsThePageAgain()
{
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral("data:text/html,<p>still</p>"))));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "focusPage"));
    QTRY_VERIFY(shown.adapter->property("pageHasFocus").toBool());

    shown.window.hide();
    shown.window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QTRY_VERIFY(shown.adapter->property("pageHasFocus").toBool());

    // A page the reader was not in does not take the keyboard from the window
    // around it.
    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "releasePageFocus"));
    QTRY_VERIFY(!shown.adapter->property("pageHasFocus").toBool());
    shown.window.hide();
    shown.window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QTest::qWait(100);
    QVERIFY(!shown.adapter->property("pageHasFocus").toBool());
}

// A text field a page has focused takes typing and its own editing keys, and
// leaves a chord the window binds to the window: the key that keeps a Glance
// is pressed in a Glance's field as often as anywhere (#863).
void QtEngineContractTest::qtLeavesTheWindowsChordsToItFromATextField()
{
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral(
        "data:text/html,<title>ready</title><input autofocus "
        "onfocus=\"document.title='focused'\" onkeydown=\"document.title='typed'\">"))));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QQmlComponent component(&shown.engine);
    component.setData(QByteArrayLiteral(R"QML(
import QtQuick
Shortcut {
    property int activations: 0
    sequences: ["Ctrl+Shift+Return", "Ctrl+Shift+Enter"]
    context: Qt.WindowShortcut
    onActivated: ++activations
}
)QML"),
        QUrl());
    std::unique_ptr<QObject> shortcut(component.create());
    QVERIFY2(shortcut, qPrintable(component.errorString()));
    shortcut->setParent(shown.window.contentItem());
    shown.window.requestActivate();
    QVERIFY(QTest::qWaitForWindowActive(&shown.window));
    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "focusPage"));
    QTRY_COMPARE(shown.webView->property("title").toString(), QStringLiteral("focused"));

    QTest::keyClick(&shown.window, Qt::Key_Return, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE(shortcut->property("activations").toInt(), 1);
    QTest::keyClick(
        &shown.window, Qt::Key_Enter, Qt::ControlModifier | Qt::ShiftModifier | Qt::KeypadModifier);
    QTRY_COMPARE(shortcut->property("activations").toInt(), 2);
    // The field still has the keyboard, and takes a key the window does not.
    QTest::keyClick(&shown.window, Qt::Key_A);
    QTRY_COMPARE(shown.webView->property("title").toString(), QStringLiteral("typed"));
    QCOMPARE(shortcut->property("activations").toInt(), 2);
}

void QtEngineContractTest::qtLeavesAHiddenPageHiddenWhenItsWindowIsExposedAgain()
{
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral("data:text/html,<p>still</p>"))));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    // A tab the reader is not looking at has its view hidden, and showing it
    // again would put it on screen over the one they are.
    shown.view->setVisible(false);
    QSignalSpy visibleSpy(shown.webView, &QQuickItem::visibleChanged);

    shown.window.hide();
    shown.window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QTest::qWait(100);

    QCOMPARE(visibleSpy.count(), 0);
    QVERIFY(!shown.webView->isVisible());

    // The same for a page whose own view is the hidden one.
    shown.view->setVisible(true);
    shown.webView->setVisible(false);
    visibleSpy.clear();
    shown.window.hide();
    shown.window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QTest::qWait(100);
    QCOMPARE(visibleSpy.count(), 0);
    QVERIFY(!shown.webView->isVisible());
}

// The engine draws the frame it has as an opaque texture, and after the window
// was away that texture is black. A colour under the view would never show, so
// the page's own colour is over the view from the return until the page has
// made a new frame, and is gone again after.
void QtEngineContractTest::qtShowsThePagesOwnColourWhereThePageDrawsNothing()
{
    // A page of the web, not a data: one, which the page scripts do not run in.
    PageServer server(
        QByteArrayLiteral("<!doctype html><body style=\"background:rgb(10,200,30)\">page"));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    auto *ground = shown.adapter->findChild<QQuickItem *>(QStringLiteral("pageGround"));
    QVERIFY(ground);
    QVERIFY(!ground->isVisible());
    QTRY_COMPARE(ground->property("color").value<QColor>(), QColor(10, 200, 30));

    QSignalSpy coverSpy(ground, &QQuickItem::visibleChanged);
    shown.window.hide();
    shown.window.show();
    // Up from the return, over the view, in the page's colour.
    QTRY_VERIFY(coverSpy.count() >= 1);
    QVERIFY(ground->z() > shown.webView->z());
    QCOMPARE(ground->property("color").value<QColor>(), QColor(10, 200, 30));
    // And down again, well inside the time it would otherwise be held for.
    QTRY_VERIFY_WITH_TIMEOUT(!ground->isVisible(), 2000);
    QCOMPARE(coverSpy.count(), 2);
}

namespace {

// A page whose ground (green) is not what it shows (orange), in a window that
// can be sent away and brought back, and what the page area read the first
// time the page was covered after a return.
struct ReturningPage {
    static constexpr QColor ground {10, 200, 30};
    static constexpr QColor content {230, 120, 30};
    PageServer server {QByteArrayLiteral(
        "<!doctype html><body style=\"margin:0;background:rgb(10,200,30)\">"
        "<div style=\"position:fixed;inset:0;background:rgb(230,120,30)\">page</div>")};
    ViewInWindow shown;
    QList<QColor> covered;

    QColor pixel()
    {
        return shown.window.grabWindow().pixelColor(
            QPoint(200, 150) * shown.window.effectiveDevicePixelRatio());
    }

    // Shown, with its colour reported and its content drawn.
    bool open()
    {
        if (!server.listen(QHostAddress::LocalHost)
            || !shown.create(
                QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort())))
            || !QTest::qWaitForWindowExposed(&shown.window)) {
            return false;
        }
        auto *pageGround = shown.adapter->findChild<QQuickItem *>(QStringLiteral("pageGround"));
        if (!pageGround || !QTest::qWaitFor([&] {
                return pageGround->property("color").value<QColor>() == ground;
            })
            || !QTest::qWaitFor([&] { return pixel() == content; })) {
            return false;
        }
        QObject::connect(shown.adapter.get(), SIGNAL(awaitingPageFrameChanged()), &shown.window,
            SLOT(requestUpdate()));
        QObject::connect(&shown.window, &QQuickWindow::frameSwapped, &shown.window, [this] {
            if (shown.adapter->property("awaitingPageFrame").toBool() && covered.isEmpty()) {
                QTimer::singleShot(0, &shown.window, [this] { covered.append(pixel()); });
            }
        });
        return true;
    }

    // The window sent away, what happens while it is away, then the window back.
    bool returnAfter(const std::function<void()> &whileAway = {})
    {
        shown.window.hide();
        if (!QTest::qWaitFor([&] { return !shown.window.isExposed(); })) {
            return false;
        }
        if (whileAway) {
            whileAway();
        }
        shown.window.show();
        return QTest::qWaitFor([&] { return !covered.isEmpty(); })
            && QTest::qWaitFor(
                [&] { return !shown.adapter->property("awaitingPageFrame").toBool(); }, 2000);
    }
};

} // namespace

// The page's colour is not the page: a page whose ground is dark and whose
// content is light came back as a dark frame or two before its content (#702).
// What the window showed as it went away is the page as the reader left it,
// so that is what covers the page until it has made a new frame.
void QtEngineContractTest::qtShowsThePageAsItWasUntilItDrawsAgain()
{
    ReturningPage page;
    QVERIFY(page.open());

    QVERIFY(page.returnAfter());

    QCOMPARE(page.covered.constFirst(), ReturningPage::content);
}

// A picture of the page at another size would put the page's parts where they
// no longer are, so a page resized while the window was away is covered in its
// own colour, as it was before there was a picture.
void QtEngineContractTest::qtShowsAPageResizedWhileAwayInItsOwnColour()
{
    ReturningPage page;
    QVERIFY(page.open());

    QVERIFY(page.returnAfter([&page] { page.shown.view->setSize(QSizeF(400, 300)); }));

    QCOMPARE(page.covered.constFirst(), ReturningPage::ground);
}

// A page that went somewhere else while the window was away is no longer the
// page in the picture, so it is covered in its own colour.
void QtEngineContractTest::qtShowsAPageThatMovedOnWhileAwayInItsOwnColour()
{
    PageServer elsewhere(
        QByteArrayLiteral("<!doctype html><body style=\"background:rgb(20,60,210)\">elsewhere"));
    QVERIFY(elsewhere.listen(QHostAddress::LocalHost));
    ReturningPage page;
    QVERIFY(page.open());
    const QUrl address(QStringLiteral("http://127.0.0.1:%1/page.html").arg(elsewhere.serverPort()));
    auto *pageGround = page.shown.adapter->findChild<QQuickItem *>(QStringLiteral("pageGround"));

    QVERIFY(page.returnAfter([&] {
        page.shown.adapter->setProperty("currentUrl", address);
        QTRY_COMPARE(pageGround->property("color").value<QColor>(), QColor(20, 60, 210));
    }));

    QCOMPARE(page.covered.constFirst(), QColor(20, 60, 210));
}

namespace {

// Pages by path. A page may redirect, and may be held for a while before it
// answers, which is how a sign-in's chain of bare pages is stood in for.
class SiteServer final : public QTcpServer {
public:
    struct Page {
        QByteArray body;
        QByteArray redirectTo;
        int delayMs;
        QByteArray contentType;
    };

    static Page html(QByteArray body, int delayMs = 0)
    {
        return {std::move(body), {}, delayMs, "text/html"};
    }
    static Page css(QByteArray body, int delayMs = 0)
    {
        return {std::move(body), {}, delayMs, "text/css"};
    }
    static Page redirect(QByteArray to, int delayMs = 0)
    {
        return {{}, std::move(to), delayMs, {}};
    }

    explicit SiteServer(QMap<QByteArray, Page> pages)
        : m_pages(std::move(pages))
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const auto fields = socket->readAll().split(' ');
                const auto path = fields.value(1);
                ++m_requested[path];
                const auto found = m_pages.constFind(path);
                if (found == m_pages.cend()) {
                    socket->write(
                        "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    socket->disconnectFromHost();
                    return;
                }
                const auto page = found.value();
                const auto answer = [socket, page] {
                    if (socket->state() != QAbstractSocket::ConnectedState) {
                        return;
                    }
                    if (!page.redirectTo.isEmpty()) {
                        socket->write("HTTP/1.1 302 Found\r\nLocation: " + page.redirectTo
                            + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                    } else {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + page.contentType
                            + "\r\nContent-Length: " + QByteArray::number(page.body.size())
                            + "\r\nConnection: close\r\n\r\n" + page.body);
                    }
                    socket->flush();
                    socket->disconnectFromHost();
                };
                if (page.delayMs > 0) {
                    QTimer::singleShot(page.delayMs, socket, answer);
                } else {
                    answer();
                }
            });
        });
    }

    // How many times a path was asked for, which a page that was reloaded
    // raises and one that was only restyled does not.
    int requestsFor(const QByteArray &path) const { return m_requested.value(path); }

    QUrl url(const QByteArray &path) const
    {
        return QUrl(
            QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(QString::fromUtf8(path)));
    }

private:
    QMap<QByteArray, Page> m_pages;
    QMap<QByteArray, int> m_requested;
};

} // namespace

namespace {

// What a page area shows at a point away from any text.
QColor pageAreaColour(QQuickWindow &window, QPoint at = QPoint(500, 400))
{
    return window.grabWindow().pixelColor(at * window.effectiveDevicePixelRatio());
}

bool isDark(const QColor &colour)
{
    return colour.red() < 64 && colour.green() < 64 && colour.blue() < 64;
}

bool isWhite(const QColor &colour)
{
    return colour.red() > 230 && colour.green() > 230 && colour.blue() > 230;
}

// A white ground as the engine darkens it, with no theme given: `#181a1b`, the
// ground a darkened page is drawn toward under a light theme. An engine that
// inverts lightness draws a neutral grey from #121212 to #1b1b1b instead (#936).
bool isDarkenedWhite(const QColor &colour, const ViewInWindow &shown)
{
    if (shown.engineDarkensByRole()) {
        return colour == QColor(0x18, 0x1a, 0x1b);
    }
    return colour.red() == colour.green() && colour.red() == colour.blue() && colour.red() >= 0x12
        && colour.red() <= 0x1b;
}

} // namespace

// Chromium's forced dark mode draws a page that brings no dark theme of its own
// dark, and leaves one that declares a dark colour scheme as its author drew it.
// The second is told apart by its own light-on-dark colours: a dark page the
// engine had darkened again would come out light.
void QtEngineContractTest::qtDarkensAPageWithNoDarkThemeAndLeavesADarkOneAlone()
{
    SiteServer server({
        {"/bare", SiteServer::html("<!doctype html><p>hello</p>")},
        {"/light",
            SiteServer::html(
                "<!doctype html><body style=\"margin:0;background:#f5f5f5\"><p>hi</p>")},
        {"/lightdark",
            SiteServer::html("<!doctype html><meta name=color-scheme content=\"light dark\"><body "
                             "style=\"margin:0;background:#f5f5f5\"><p>hi</p>")},
        {"/declared",
            SiteServer::html("<!doctype html><meta name=color-scheme content=dark><body "
                             "style=\"margin:0;background:#334455;color:#eee\"><p>hi</p>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/bare")));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    const auto show = [&](const char *path) {
        shown.adapter->setProperty("currentUrl", server.url(path));
        QTest::qWait(900);
        return pageAreaColour(shown.window);
    };

    // Left as it was written until darkening is asked for.
    QTRY_VERIFY_WITH_TIMEOUT(isWhite(pageAreaColour(shown.window)), 5000);
    QCOMPARE(show("/light"), QColor(0xf5, 0xf5, 0xf5));
    QCOMPARE(show("/declared"), QColor(0x33, 0x44, 0x55));

    shown.adapter->setProperty("darkenPage", true);
    const QColor bare = show("/bare");
    QVERIFY2(isDarkenedWhite(bare, shown), qPrintable(bare.name()));
    QVERIFY(isDark(show("/light")));
    QCOMPARE(show("/declared"), QColor(0x33, 0x44, 0x55));
    // Under a light scheme, a page that allows both schemes has not declared a
    // dark one, and Chromium treats it as it treats a page with none. A dark
    // scheme is measured in qtLeavesAPagesOwnDarkThemeAloneUnderADarkScheme.
    QVERIFY(isDark(show("/lightdark")));
}

// What a darkened page is drawn as, measured on 17 grounds from #09090b to
// #ffffff with #222 and #eee text and a #d4d4d8 element on each, with no theme
// given, so toward `#181a1b` and `#e8e6e3`. A ground at or below 205 of 255 is
// the page's own dark one and is left as written, text and element too. Above
// it every colour is mapped by its role, worked from Dark Reader's colour
// functions: the ground's lightness from 0.5..1 onto 0.4 down to the ground
// colour's, so white is `#181a1b` and nothing light is left on it; text onto
// 0.55 up to the text colour's; a grey takes the hue of the colour it goes
// toward. Text is a solid block glyph, so its middle is the text colour.
void QtEngineContractTest::qtDrawsADarkenedPageByColourRole()
{
    struct Ground {
        const char *written;
        const char *drawn;
    };
    // Null where the page is left as written.
    const Ground grounds[] = {
        {"#09090b", nullptr},
        {"#18181b", nullptr},
        {"#27272a", nullptr},
        {"#3f3f46", nullptr},
        {"#52525b", nullptr},
        {"#71717a", nullptr},
        {"#a1a1aa", nullptr},
        {"#cccccc", nullptr},
        {"#d0d0d0", "#333739"},
        {"#d4d4d8", "#2f3335"},
        {"#e4e4e7", "#262a2b"},
        {"#eeeeee", "#222426"},
        {"#f4f4f5", "#1e2022"},
        {"#f5f5f5", "#1e2021"},
        {"#fafafa", "#1b1d1e"},
        {"#fdfdfd", "#191b1c"},
        {"#ffffff", "#181a1b"},
    };
    const QColor darkText(0xd3, 0xcf, 0xc9);
    const QColor lightText(0xdd, 0xda, 0xd6);
    const QColor element(0x2f, 0x33, 0x35);
    QMap<QByteArray, SiteServer::Page> pages;
    for (const auto &ground : grounds) {
        const QByteArray written(ground.written);
        pages.insert("/" + written.mid(1),
            SiteServer::html("<!doctype html><body style=\"margin:0;background:" + written
                + "\"><div style=\"position:absolute;left:40px;top:40px;font:120px/1 FreeMono;"
                  "color:#222\">&#x2588;</div><div style=\"position:absolute;left:200px;"
                  "top:40px;font:120px/1 FreeMono;color:#eee\">&#x2588;</div><div style=\""
                  "position:absolute;left:400px;top:0;width:160px;height:240px;"
                  "background:#d4d4d8\"></div>"));
    }
    SiteServer server(pages);
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral("about:blank"))));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    if (!shown.engineDarkensByRole()) {
        QSKIP("The engine inverts each colour's lightness: it predates "
              "villekivela/omaweb-qtwebengine-patches#40.");
    }
    shown.adapter->setProperty("darkenPage", true);
    const QPoint darkGlyph(70, 100), lightGlyph(230, 100), block(480, 120), corner(600, 400);
    for (const auto &ground : grounds) {
        const QByteArray written(ground.written);
        shown.adapter->setProperty("currentUrl", server.url("/" + written.mid(1)));
        const bool left = ground.drawn == nullptr;
        const QColor drawn = left ? QColor(ground.written) : QColor(ground.drawn);
        QTRY_COMPARE_WITH_TIMEOUT(pageAreaColour(shown.window, corner), drawn, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(
            pageAreaColour(shown.window, block), left ? QColor(0xd4, 0xd4, 0xd8) : element, 5000);
        QCOMPARE(
            pageAreaColour(shown.window, darkGlyph), left ? QColor(0x22, 0x22, 0x22) : darkText);
        QCOMPARE(
            pageAreaColour(shown.window, lightGlyph), left ? QColor(0xee, 0xee, 0xee) : lightText);
        QCOMPARE(shown.adapter->property("pageOwnGroundDark").toBool(), left);
    }
}

// Under a dark theme a darkened page lands on the theme's own ground and text,
// so it matches the chrome around it. A light theme's ground would not be dark,
// so its pages land on `#181a1b`. A theme change reaches the open page with no
// reload.
void QtEngineContractTest::qtDarkensAPageTowardTheThemesOwnColours()
{
    SiteServer server({{"/page",
        SiteServer::html("<!doctype html><body style=\"margin:0;background:#fff\"><div "
                         "style=\"position:absolute;left:40px;top:40px;font:120px/1 FreeMono;"
                         "color:#222\">&#x2588;</div>")}});
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/page")));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    if (!shown.engineDarkensByRole()) {
        QSKIP("The engine inverts each colour's lightness: it predates "
              "villekivela/omaweb-qtwebengine-patches#40.");
    }
    const auto palette = [](const char *bg, const char *fg) {
        return QVariantMap {{QStringLiteral("bg"), QString::fromLatin1(bg)},
            {QStringLiteral("fg"), QString::fromLatin1(fg)}};
    };
    const QPoint glyph(70, 100);
    shown.adapter->setProperty("pagePalette", palette("#282a36", "#f8f8f2"));
    shown.adapter->setProperty("darkenPage", true);
    QTRY_COMPARE_WITH_TIMEOUT(pageAreaColour(shown.window), QColor(0x28, 0x2a, 0x36), 5000);
    // #222 text toward #f8f8f2, a tinted text colour whose hue a grey takes.
    QTRY_COMPARE_WITH_TIMEOUT(pageAreaColour(shown.window, glyph), QColor(0xe4, 0xe4, 0xce), 5000);

    shown.adapter->setProperty("pagePalette", palette("#fafafa", "#202020"));
    QTRY_COMPARE_WITH_TIMEOUT(pageAreaColour(shown.window), QColor(0x18, 0x1a, 0x1b), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(pageAreaColour(shown.window, glyph), QColor(0xd3, 0xcf, 0xc9), 5000);

    shown.adapter->setProperty("pagePalette", palette("#1e1e2e", "#cdd6f4"));
    QTRY_COMPARE_WITH_TIMEOUT(pageAreaColour(shown.window), QColor(0x1e, 0x1e, 0x2e), 5000);
    QCOMPARE(server.requestsFor("/page"), 1);
}

// Anyone who turns darkening on runs a dark theme, which Omaweb hands Chromium as
// Qt's colour scheme. The setting's note promises a page with a dark theme of
// its own is left as it is, so this measures what a page that answers
// `prefers-color-scheme` is given under a dark scheme, with darkening off and on,
// and says what matchMedia read each time, because a colour alone would not
// show whether the scheme reached the page.
//
// A page whose dark theme sits behind the media query keeps it, with or without
// `color-scheme: light dark`. A page that declares `light dark` and brings no
// dark colours of its own is not darkened under a dark scheme, though it is
// under a light one: it stays as bright as it was written.
void QtEngineContractTest::qtLeavesAPagesOwnDarkThemeAloneUnderADarkScheme()
{
    const QByteArray probe = "<script>const q = matchMedia('(prefers-color-scheme: dark)');"
                             "document.title = q.matches ? 'dark' : 'light';</script>";
    const QByteArray themed = "<style>body{margin:0;background:#f5f5f5;color:#222}"
                              "@media (prefers-color-scheme: dark){"
                              "body{background:#334455;color:#eee}}</style><p>hi</p>";
    const QByteArray both = "<meta name=color-scheme content=\"light dark\">";
    const QByteArray bright = "<div style=\"position:absolute;left:400px;top:0;width:160px;"
                              "height:240px;background:#d4d4d8\"></div>";
    SiteServer server({
        {"/probe", SiteServer::html("<!doctype html><p>x</p>" + probe)},
        {"/media", SiteServer::html("<!doctype html>" + themed + bright + probe)},
        {"/media-light-dark", SiteServer::html("<!doctype html>" + both + themed + bright + probe)},
        {"/light-dark",
            SiteServer::html("<!doctype html>" + both
                + "<body style=\"margin:0;background:#f5f5f5\"><p>hi</p>" + probe)},
        {"/plain",
            SiteServer::html("<!doctype html><body style=\"margin:0;background:#f5f5f5\">"
                             "<p>hi</p>"
                + probe)},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    // A platform that does not take Qt's request is told by the test, as it
    // would be by a desktop.
    auto *styleHints = QGuiApplication::styleHints();
    const auto useScheme = [styleHints](Qt::ColorScheme scheme) {
        styleHints->setColorScheme(scheme);
        if (styleHints->colorScheme() != scheme) {
            emit styleHints->colorSchemeChanged(scheme);
        }
    };
    const auto restoreScheme = qScopeGuard([styleHints] {
        styleHints->unsetColorScheme();
        emit styleHints->colorSchemeChanged(styleHints->colorScheme());
    });
    useScheme(Qt::ColorScheme::Light);
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/probe")));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QTRY_COMPARE_WITH_TIMEOUT(
        shown.adapter->property("pageTitle").toString(), QStringLiteral("light"), 10000);
    useScheme(Qt::ColorScheme::Dark);
    // A document made after the change reads the dark scheme.
    // What the page read with matchMedia is its title, which it sets on load.
    const auto show = [&](const char *path) {
        QTest::qWait(300);
        shown.adapter->setProperty("currentUrl", server.url(path));
        Q_UNUSED(QTest::qWaitFor(
            [&] {
                return shown.adapter->property("currentUrl").toUrl().path()
                    == QString::fromLatin1(path)
                    && !shown.adapter->property("loading").toBool()
                    && !shown.adapter->property("pageTitle").toString().isEmpty();
            },
            10000));
        QTest::qWait(700);
        return pageAreaColour(shown.window);
    };
    const auto read = [&shown] { return shown.adapter->property("pageTitle").toString(); };
    shown.adapter->setProperty("currentUrl", server.url("/probe"));
    QTRY_COMPARE_WITH_TIMEOUT(read(), QStringLiteral("dark"), 10000);

    for (const bool darken : {false, true}) {
        shown.adapter->setProperty("darkenPage", darken);
        // The page's own dark theme, found by its media query.
        // Its light parts are its own too: they are drawn as written.
        QCOMPARE(show("/media"), QColor(0x33, 0x44, 0x55));
        QCOMPARE(read(), QStringLiteral("dark"));
        QCOMPARE(pageAreaColour(shown.window, QPoint(480, 120)), QColor(0xd4, 0xd4, 0xd8));
        QCOMPARE(show("/media-light-dark"), QColor(0x33, 0x44, 0x55));
        QCOMPARE(read(), QStringLiteral("dark"));
        QCOMPARE(pageAreaColour(shown.window, QPoint(480, 120)), QColor(0xd4, 0xd4, 0xd8));
        // `light dark` and no dark colours of its own: left as written.
        QCOMPARE(show("/light-dark"), QColor(0xf5, 0xf5, 0xf5));
        QCOMPARE(read(), QStringLiteral("dark"));
        // A page that answers nothing is darkened, only when asked to be.
        const auto plain = show("/plain");
        QCOMPARE(read(), QStringLiteral("dark"));
        if (darken) {
            QVERIFY2(isDark(plain), qPrintable(plain.name()));
        } else {
            QCOMPARE(plain, QColor(0xf5, 0xf5, 0xf5));
        }
    }
}

// Omarchy 4.6 runs every Qt application under the `qtengine` platform theme,
// which drops Qt's colour scheme request, and pages were told light under a
// dark theme (#1003). The offscreen platform's theme drops it the same way, so
// nothing here asks Qt for a scheme: the view tells the engine its
// palette's scheme, an open page follows a change, and a page made afterwards
// and a platform that says light leave it as the palette says.
void QtEngineContractTest::qtTellsPagesThePalettesSchemeWhateverThePlatformSays()
{
    const QByteArray probe = "<!doctype html><script>"
                             "const q = matchMedia('(prefers-color-scheme: dark)');"
                             "const say = () => document.title = q.matches ? 'dark' : 'light';"
                             "q.addEventListener('change', say); say();</script>";
    SiteServer server({{"/probe", SiteServer::html(probe)}});
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QVariantMap dark {{QStringLiteral("bg"), QStringLiteral("#1a1b26")},
        {QStringLiteral("fg"), QStringLiteral("#a9b1d6")}};
    const QVariantMap light {{QStringLiteral("bg"), QStringLiteral("#f5f5f5")},
        {QStringLiteral("fg"), QStringLiteral("#222222")}};
    const auto title
        = [](ViewInWindow &shown) { return shown.adapter->property("pageTitle").toString(); };

    ViewInWindow open;
    QVERIFY(open.create(server.url("/probe")));
    if (!open.adapter->property("engineSetsColorScheme").toBool()) {
        QSKIP("The engine sets a page's colour scheme from patch 0036 of its series.");
    }
    open.adapter->setProperty("pagePalette", dark);
    QVERIFY(QTest::qWaitForWindowExposed(&open.window));
    QTRY_COMPARE_WITH_TIMEOUT(title(open), QStringLiteral("dark"), 10000);

    open.adapter->setProperty("pagePalette", light);
    QTRY_COMPARE_WITH_TIMEOUT(title(open), QStringLiteral("light"), 10000);
    open.adapter->setProperty("pagePalette", dark);
    QTRY_COMPARE_WITH_TIMEOUT(title(open), QStringLiteral("dark"), 10000);

    // A desktop theme switch arrives as Qt's change of scheme, which the
    // engine hands every page.
    auto *styleHints = QGuiApplication::styleHints();
    const auto restoreScheme = qScopeGuard(
        [styleHints] { emit styleHints->colorSchemeChanged(styleHints->colorScheme()); });
    emit styleHints->colorSchemeChanged(Qt::ColorScheme::Dark);
    emit styleHints->colorSchemeChanged(Qt::ColorScheme::Light);

    // Made with the palette, as a tab host makes a view.
    ViewInWindow later;
    QVERIFY(later.create(server.url("/probe"), {{QStringLiteral("pagePalette"), dark}}));
    QVERIFY(QTest::qWaitForWindowExposed(&later.window));
    QTRY_COMPARE_WITH_TIMEOUT(title(later), QStringLiteral("dark"), 10000);
    QCOMPARE(title(open), QStringLiteral("dark"));
}

namespace {

// A block of the colour Tailwind's zinc-300 is, which Chromium's forced dark
// mode inverts wherever it is darkening, and the reader's own dark theme means
// to leave light. It is read at its middle, and the ground at the page's far
// corner.
const QByteArray brightBlock
    = "<div style=\"position:absolute;left:400px;top:0;width:160px;height:240px;"
      "background:#d4d4d8\"></div>";
const QColor zinc300(0xd4, 0xd4, 0xd8);
const QColor zinc900(0x18, 0x18, 0x1b);

QColor blockColour(QQuickWindow &window) { return pageAreaColour(window, QPoint(480, 120)); }

// Runs a script in the page, as a theme toggle in an app would.
void runInPage(ViewInWindow &shown, const QString &script)
{
    QMetaObject::invokeMethod(shown.webView, "runJavaScript", Q_ARG(QString, script));
}

} // namespace

// An app whose dark theme is a class its script sets, with no `color-scheme`
// declared, brings a dark ground of its own and deliberately light parts. The
// engine darkens those parts, so the page is left as written once its ground
// reads dark, after load, and darkened again when the class goes. Each of the
// two colour schemes a reader's theme gives it is measured.
void QtEngineContractTest::qtLeavesAClassBasedDarkThemeAsWritten()
{
    SiteServer server({
        {"/app",
            SiteServer::html("<!doctype html><style>body{margin:0;background:#fff;color:#222}"
                             ".dark body{background:#18181b;color:#eee}</style>"
                + brightBlock
                + "<script>addEventListener('load', () => setTimeout(() => "
                  "document.documentElement.classList.add('dark'), 400));</script>")},
        {"/route", SiteServer::html("<!doctype html>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    for (const auto scheme : {Qt::ColorScheme::Light, Qt::ColorScheme::Dark}) {
        auto *styleHints = QGuiApplication::styleHints();
        const auto useScheme = [styleHints](Qt::ColorScheme wanted) {
            styleHints->setColorScheme(wanted);
            if (styleHints->colorScheme() != wanted) {
                emit styleHints->colorSchemeChanged(wanted);
            }
        };
        const auto restoreScheme = qScopeGuard([styleHints] {
            styleHints->unsetColorScheme();
            emit styleHints->colorSchemeChanged(styleHints->colorScheme());
        });
        useScheme(scheme);
        ViewInWindow shown;
        QVERIFY(shown.create(server.url("/route")));
        shown.adapter->setProperty("darkenPage", true);
        QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
        shown.adapter->setProperty("currentUrl", server.url("/app"));
        // Darkened while its ground is white: the light block is inverted.
        QTRY_VERIFY_WITH_TIMEOUT(isDark(blockColour(shown.window)), 5000);
        // Left as written once the script has set the class.
        QTRY_COMPARE_WITH_TIMEOUT(blockColour(shown.window), zinc300, 5000);
        QCOMPARE(pageAreaColour(shown.window), zinc900);

        // Its own routes do not make it a new document, and it stays so.
        runInPage(shown,
            QStringLiteral("location.hash = '#/settings'; "
                           "history.pushState({}, '', '/app?view=2');"));
        QTest::qWait(500);
        QCOMPARE(blockColour(shown.window), zinc300);

        // The class goes, and the page is darkened again.
        runInPage(shown, QStringLiteral("document.documentElement.classList.remove('dark')"));
        QTRY_VERIFY_WITH_TIMEOUT(isDark(blockColour(shown.window)), 5000);
        QTRY_VERIFY2_WITH_TIMEOUT(isDarkenedWhite(pageAreaColour(shown.window), shown),
            qPrintable(pageAreaColour(shown.window).name()), 5000);
        // And back.
        runInPage(shown, QStringLiteral("document.documentElement.classList.add('dark')"));
        QTRY_COMPARE_WITH_TIMEOUT(blockColour(shown.window), zinc300, 5000);
        QCOMPARE(pageAreaColour(shown.window), zinc900);
        // The reader's wish is the shell's, and it is what the page is asked
        // for again when the page is not one that brings its own ground.
        QCOMPARE(shown.adapter->property("darkenPage").toBool(), true);
        QCOMPARE(shown.adapter->property("pageOwnGroundDark").toBool(), true);
    }
}

// An app loads its style sheet as `media=print` and has it take effect on
// load, so the sheet arrives after the page has drawn white. It is darkened
// until the sheet applies, and left as written after.
void QtEngineContractTest::qtFollowsAStyleSheetThatArrivesLate()
{
    SiteServer server({
        {"/app",
            SiteServer::html("<!doctype html><link rel=stylesheet href=\"/theme.css\" "
                             "media=print onload=\"this.media='all'\"><body>"
                + brightBlock)},
        {"/theme.css", SiteServer::css("body{margin:0;background:#18181b}", 700)},
        {"/route", SiteServer::html("<!doctype html>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/route")));
    shown.adapter->setProperty("darkenPage", true);
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    shown.adapter->setProperty("currentUrl", server.url("/app"));
    QTRY_VERIFY_WITH_TIMEOUT(isDark(blockColour(shown.window)), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(blockColour(shown.window), zinc300, 5000);
    QCOMPARE(pageAreaColour(shown.window), zinc900);
}

// A theme that sits on a wrapper element, with the root and the body left
// transparent, is the page's ground as the reader sees it.
void QtEngineContractTest::qtLeavesAThemeOnAWrapperAsWritten()
{
    SiteServer server({
        {"/app",
            SiteServer::html("<!doctype html><body style=\"margin:0\"><div "
                             "style=\"position:fixed;inset:0;background:#18181b\">"
                + brightBlock + "</div>")},
        {"/route", SiteServer::html("<!doctype html>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/route")));
    shown.adapter->setProperty("darkenPage", true);
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    shown.adapter->setProperty("currentUrl", server.url("/app"));
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("pageOwnGroundDark").toBool(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(blockColour(shown.window), zinc300, 5000);
    QCOMPARE(pageAreaColour(shown.window), zinc900);
}

// The cover that stands in for the page when its window returns is the page's
// own ground while the page is left as written. On a wrapper's theme the root
// and the body are transparent, so the colour the cover would take from them
// is the white of the canvas.
void QtEngineContractTest::qtCoversAPageLeftAsWrittenInItsOwnGround()
{
    SiteServer server({
        {"/app",
            SiteServer::html("<!doctype html><body style=\"margin:0\"><div "
                             "style=\"position:fixed;inset:0;background:#18181b\">"
                + brightBlock + "</div>")},
        {"/route", SiteServer::html("<!doctype html>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/route")));
    shown.adapter->setProperty("darkenPage", true);
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    shown.adapter->setProperty("currentUrl", server.url("/app"));
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("pageOwnGroundDark").toBool(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(blockColour(shown.window), zinc300, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("documentPainted").toBool(), 5000);
    QList<QColor> covered;
    QObject::connect(shown.adapter.get(), SIGNAL(awaitingPageFrameChanged()), &shown.window,
        SLOT(requestUpdate()));
    QObject::connect(&shown.window, &QQuickWindow::frameSwapped, &shown.window, [&] {
        if (shown.adapter->property("awaitingPageFrame").toBool() && covered.isEmpty()) {
            QTimer::singleShot(0, &shown.window,
                [&] { covered.append(pageAreaColour(shown.window, QPoint(300, 200))); });
        }
    });

    shown.window.hide();
    QVERIFY(QTest::qWaitFor([&] { return !shown.window.isExposed(); }));
    shown.view->setSize(QSizeF(400, 300));
    shown.window.show();
    QVERIFY(QTest::qWaitFor([&] { return !covered.isEmpty(); }));

    QCOMPARE(covered.constFirst(), zinc900);
}

namespace {

// A white page, or a dark one, with the `extra` markup over it, shown with
// darkening wanted and watched for as long as it takes a wrong release to show.
struct GroundPage {
    SiteServer server;
    ViewInWindow shown;

    GroundPage(const QByteArray &body)
        : server({{"/page", SiteServer::html("<!doctype html>" + body)},
              {"/route", SiteServer::html("<!doctype html>")}})
    {
    }

    bool open()
    {
        if (!server.listen(QHostAddress::LocalHost) || !shown.create(server.url("/route"))) {
            return false;
        }
        shown.adapter->setProperty("darkenPage", true);
        if (!QTest::qWaitForWindowExposed(&shown.window)) {
            return false;
        }
        shown.adapter->setProperty("currentUrl", server.url("/page"));
        return QTest::qWaitFor(
                   [&] { return shown.adapter->property("groundWatched").toBool(); }, 10000)
            && QTest::qWaitFor([&] { return !shown.adapter->property("loading").toBool(); }, 10000);
    }
};

const QByteArray darkBar = "background:#18181b";

} // namespace

// A white page with a dark header and a dark footer is a white page: the two
// are 10 of the 25 points the ground is read at, not most of the window.
void QtEngineContractTest::qtKeepsAWhitePageDarkenedUnderADarkHeaderAndFooter()
{
    GroundPage page("<body style=\"margin:0;background:#fff\"><div style=\"position:fixed;left:0;"
                    "top:0;width:100%;height:100px;"
        + darkBar
        + "\"></div><div style=\"position:fixed;"
          "left:0;bottom:0;width:100%;height:100px;"
        + darkBar + "\"></div>");
    QVERIFY(page.open());
    QTest::qWait(1000);
    QVERIFY(!page.shown.adapter->property("pageOwnGroundDark").toBool());
    QVERIFY2(isDark(pageAreaColour(page.shown.window, QPoint(320, 240))),
        qPrintable(pageAreaColour(page.shown.window, QPoint(320, 240)).name()));
}

// A modal's backdrop is see-through: opening a dialog over a white page does
// not make the page dark, so it is not released and drawn bright under it, and
// closing the dialog does not flip it back.
void QtEngineContractTest::qtKeepsAWhitePageDarkenedUnderAModalBackdrop()
{
    GroundPage page("<body style=\"margin:0;background:#fff\"><div id=m style=\"position:fixed;"
                    "inset:0;background:rgba(0,0,0,.6)\"></div>");
    QVERIFY(page.open());
    QTest::qWait(1000);
    // Under the backdrop a darkened page is nearly black. A page drawn as
    // written would be 40% of white.
    QVERIFY2(isDark(pageAreaColour(page.shown.window, QPoint(320, 240))),
        qPrintable(pageAreaColour(page.shown.window, QPoint(320, 240)).name()));
    runInPage(page.shown, QStringLiteral("m.style.display = 'none'"));
    QTRY_VERIFY2_WITH_TIMEOUT(
        isDarkenedWhite(pageAreaColour(page.shown.window, QPoint(320, 240)), page.shown),
        qPrintable(pageAreaColour(page.shown.window, QPoint(320, 240)).name()), 5000);
    QTest::qWait(500);
    runInPage(page.shown, QStringLiteral("m.style.display = 'block'"));
    QTest::qWait(1000);
    QVERIFY2(isDark(pageAreaColour(page.shown.window, QPoint(320, 240))),
        qPrintable(pageAreaColour(page.shown.window, QPoint(320, 240)).name()));
    QVERIFY(!page.shown.adapter->property("pageOwnGroundDark").toBool());
}

// A full-height dark rail on the right is a fifth of the window.
void QtEngineContractTest::qtKeepsAWhitePageDarkenedBesideADarkRail()
{
    GroundPage page("<body style=\"margin:0;background:#fff\"><div style=\"position:fixed;right:0;"
                    "top:0;width:160px;height:100%;"
        + darkBar + "\"></div>");
    QVERIFY(page.open());
    QTest::qWait(1000);
    QVERIFY(!page.shown.adapter->property("pageOwnGroundDark").toBool());
    QVERIFY2(isDark(pageAreaColour(page.shown.window, QPoint(200, 240))),
        qPrintable(pageAreaColour(page.shown.window, QPoint(200, 240)).name()));
}

// A dark theme with a white card in the middle is a dark page, and its card is
// as written.
void QtEngineContractTest::qtLeavesADarkThemeWithAWhiteCardAsWritten()
{
    GroundPage page("<body style=\"margin:0;background:#18181b\">" + brightBlock
        + "<div style=\"position:absolute;left:220px;top:165px;width:200px;"
          "height:150px;background:#fff\"></div>");
    QVERIFY(page.open());
    QTRY_COMPARE_WITH_TIMEOUT(blockColour(page.shown.window), zinc300, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(
        pageAreaColour(page.shown.window, QPoint(320, 240)), QColor(Qt::white), 5000);
}

// A dark page with a light sidebar is a dark page.
void QtEngineContractTest::qtLeavesADarkPageWithALightSidebarAsWritten()
{
    GroundPage page("<body style=\"margin:0;background:#18181b\">" + brightBlock
        + "<div style=\"position:fixed;left:0;top:0;width:160px;height:100%;"
          "background:#fff\"></div>");
    QVERIFY(page.open());
    QTRY_COMPARE_WITH_TIMEOUT(blockColour(page.shown.window), zinc300, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(
        pageAreaColour(page.shown.window, QPoint(80, 300)), QColor(Qt::white), 5000);
}

// The script watches a page's ground only while darkening is wanted: a reader
// who has the setting off pays for no observer, timer or reading of styles. It
// starts when a document is made with darkening on or when it goes on for an
// open page, and stops when it goes off.
void QtEngineContractTest::qtWatchesAPageOnlyWhileItIsDarkened()
{
    SiteServer server({
        {"/one",
            SiteServer::html("<!doctype html><body style=\"margin:0;background:#fff\"><p>one</p>")},
        {"/two",
            SiteServer::html(
                "<!doctype html><body style=\"margin:0;background:#18181b\"><p>two</p>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/one")));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    const auto watched = [&shown] { return shown.adapter->property("groundWatched").toBool(); };
    // Off, which is the default: a document is loaded, painted and left alone.
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("documentPainted").toBool(), 10000);
    QTest::qWait(1000);
    QVERIFY(!watched());

    shown.adapter->setProperty("darkenPage", true);
    QTRY_VERIFY_WITH_TIMEOUT(watched(), 5000);
    shown.adapter->setProperty("currentUrl", server.url("/two"));
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("pageOwnGroundDark").toBool(), 5000);
    QVERIFY(watched());

    shown.adapter->setProperty("darkenPage", false);
    QTRY_VERIFY_WITH_TIMEOUT(!watched(), 5000);
    QVERIFY(!shown.adapter->property("pageOwnGroundDark").toBool());
    // And a document made after it stays unwatched.
    shown.adapter->setProperty("currentUrl", server.url("/one"));
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("documentPainted").toBool(), 10000);
    QTest::qWait(1000);
    QVERIFY(!watched());
}

namespace {

// A colour is the same to the reader within the rounding of the colour space
// it was written in.
bool near(const QColor &a, const QColor &b, int tolerance = 4)
{
    return qAbs(a.red() - b.red()) <= tolerance && qAbs(a.green() - b.green()) <= tolerance
        && qAbs(a.blue() - b.blue()) <= tolerance;
}

} // namespace

// Tailwind v4 writes its palette in oklch, and `color-mix()` and `lab()` give
// colours that `getComputedStyle` hands back in their own space, space
// separated, not as `rgb()`. Its dark theme is zinc-900 and its light part is
// zinc-300, both in oklch. A ground in any of them is read as the colour it is,
// on the body or on the root, and the page is left as written.
void QtEngineContractTest::qtReadsAGroundWrittenInAModernColourSpace()
{
    const QByteArray zincLight = "oklch(0.871 0.006 286.286)";
    const QByteArray bright = "<div style=\"position:absolute;left:400px;top:0;width:160px;"
                              "height:240px;background:"
        + zincLight + "\"></div>";
    // The base is white where the theme will sit: on the body, which spreads to
    // the canvas while the root has none, or on the root.
    const QByteArray onBody = "body{margin:0;background:#fff}";
    const QByteArray onRoot = "html{background:#fff}body{margin:0}";
    struct Variant {
        const char *name;
        QByteArray rule;
    };
    const QList<Variant> variants {
        {"oklch on the body", onBody + "html.dark body{background:oklch(0.21 0.006 285.885)}"},
        {"color-mix on the body",
            onBody
                + "html.dark body{background:color-mix(in oklch, oklch(0.21 0.006 285.885) 100%, "
                  "black)}"},
        {"lab on the body", onBody + "html.dark body{background:lab(8.5 1 -3)}"},
        {"oklch on the root", onRoot + "html.dark{background:oklch(0.21 0.006 285.885)}"},
    };
    for (const auto &variant : variants) {
        SiteServer server({
            {"/app",
                SiteServer::html("<!doctype html><style>" + variant.rule + "</style>" + bright
                    + "<script>addEventListener('load', () => setTimeout(() => "
                      "document.documentElement.classList.add('dark'), 300));</script>")},
            {"/route", SiteServer::html("<!doctype html>")},
        });
        QVERIFY(server.listen(QHostAddress::LocalHost));
        ViewInWindow shown;
        QVERIFY(shown.create(server.url("/route")));
        shown.adapter->setProperty("darkenPage", true);
        QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
        shown.adapter->setProperty("currentUrl", server.url("/app"));
        QTRY_VERIFY_WITH_TIMEOUT(isDark(blockColour(shown.window)), 5000);
        QTRY_VERIFY2_WITH_TIMEOUT(near(blockColour(shown.window), zinc300), variant.name, 8000);
        QVERIFY2(shown.adapter->property("pageOwnGroundDark").toBool(), variant.name);
    }
}

// The ground the cover is made of is read as rgb whatever space the page wrote
// it in, so a page on oklch zinc-900 is not covered in white.
void QtEngineContractTest::qtCoversAPageWithAModernColourGroundInIt()
{
    GroundPage page("<body style=\"margin:0;background:oklch(0.21 0.006 285.885)\"><p>x</p>");
    QVERIFY(page.open());
    QTRY_VERIFY_WITH_TIMEOUT(
        near(page.shown.adapter->property("pageGroundColor").value<QColor>(), zinc900), 5000);
}

// A white page written as oklch(1 0 0) is a white page, which the engine darkens
// and the page is not released for.
void QtEngineContractTest::qtDarkensAWhitePageWrittenInOklch()
{
    GroundPage page("<body style=\"margin:0;background:oklch(1 0 0)\"><p>x</p>");
    QVERIFY(page.open());
    QTest::qWait(1000);
    QVERIFY(!page.shown.adapter->property("pageOwnGroundDark").toBool());
    QVERIFY2(isDark(pageAreaColour(page.shown.window, QPoint(320, 240))),
        qPrintable(pageAreaColour(page.shown.window, QPoint(320, 240)).name()));
}

// A page left as written does not keep that for the next document: it starts
// darkened, so a white page that follows it shows no white at all.
void QtEngineContractTest::qtStartsEachDocumentDarkenedAfterAPageLeftAlone()
{
    SiteServer server({
        {"/app",
            SiteServer::html(
                "<!doctype html><body style=\"margin:0;background:#18181b\">" + brightBlock)},
        {"/white",
            SiteServer::html(
                "<!doctype html><body style=\"margin:0;background:#fff\"><p>x</p>", 200)},
        {"/route", SiteServer::html("<!doctype html>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/route")));
    shown.adapter->setProperty("darkenPage", true);
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    shown.adapter->setProperty("currentUrl", server.url("/app"));
    // Released by the page's report, which is what leaves it as written: a
    // page not yet darkened draws the same, so the colour alone shows nothing.
    QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("pageOwnGroundDark").toBool(), 5000);
    QTRY_COMPARE_WITH_TIMEOUT(blockColour(shown.window), zinc300, 5000);

    int whites = 0;
    int samples = 0;
    QTimer sampler;
    QObject::connect(&sampler, &QTimer::timeout, &sampler, [&] {
        ++samples;
        whites += isWhite(pageAreaColour(shown.window)) ? 1 : 0;
    });
    sampler.start(15);
    shown.adapter->setProperty("currentUrl", server.url("/white"));
    QTRY_VERIFY2_WITH_TIMEOUT(isDarkenedWhite(pageAreaColour(shown.window), shown),
        qPrintable(pageAreaColour(shown.window).name()), 5000);
    QTest::qWait(500);
    sampler.stop();
    QVERIFY2(samples > 20, qPrintable(QString::number(samples)));
    QCOMPARE(whites, 0);
    QVERIFY(!shown.adapter->property("pageOwnGroundDark").toBool());
}

#if OMAWEB_KNOWN_EXTENSIONS
namespace {

// A link to a page on another site across the window's lower half, where
// followTheLink clicks.
QByteArray linkAcrossTheWindowTo(const char *host, const char *path)
{
    return "<a id=go style=\"position:absolute;left:0;top:300px;width:200px;"
           "height:100px\">elsewhere</a><script>go.href = 'http://"
        + QByteArray(host) + ":' + location.port + '" + path + "';</script>";
}

// A click, as a reader follows a search result: a navigation without one
// leaves an entry Back skips.
void followTheLink(QQuickWindow &window)
{
    QTest::mouseClick(&window, Qt::LeftButton, {}, QPoint(100, 350));
}

bool stepThroughHistory(QObject *adapter, const char *method)
{
    return QMetaObject::invokeMethod(adapter, method);
}

} // namespace
#endif

// A page with a dark theme of its own is left as written when Back or Forward
// returns to it from a darkened page, as a reload leaves it, and the darkened
// page is darkened again (#985). The pages are on two sites and followed by a
// click, as a search result is: an engine before 6.140.0-4 left the view's
// scripts out of a document reached that way, and out of one Back or Forward
// returns to across sites, so the page never said whether it was dark (#988).
// The dark scheme is a dark Browser theme's, whose ground the darkened page
// lands on.
void QtEngineContractTest::qtKeepsAPagesOwnDarkThemeAfterBackAndForward()
{
#if OMAWEB_KNOWN_EXTENSIONS
    SiteServer server({
        {"/own",
            SiteServer::html("<!doctype html><style>body{margin:0;background:#f5f5f5}"
                             "@media (prefers-color-scheme: dark){body{background:#334455}}"
                             "</style>"
                + brightBlock + linkAcrossTheWindowTo("localhost", "/light"))},
        {"/light",
            SiteServer::html("<!doctype html><body style=\"margin:0;background:#fff\">"
                + linkAcrossTheWindowTo("127.0.0.1", "/own"))},
        {"/route", SiteServer::html("<!doctype html>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/route")));
    shown.adapter->setProperty("pagePalette",
        QVariantMap {{QStringLiteral("bg"), QStringLiteral("#1a1b26")},
            {QStringLiteral("fg"), QStringLiteral("#c0caf5")}});
    shown.adapter->setProperty("darkenPage", true);
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    // A document made after the change reads the dark scheme.
    auto *styleHints = QGuiApplication::styleHints();
    styleHints->setColorScheme(Qt::ColorScheme::Dark);
    if (styleHints->colorScheme() != Qt::ColorScheme::Dark) {
        emit styleHints->colorSchemeChanged(Qt::ColorScheme::Dark);
    }
    const auto restoreScheme = qScopeGuard([styleHints] {
        styleHints->unsetColorScheme();
        emit styleHints->colorSchemeChanged(styleHints->colorScheme());
    });
    QTest::qWait(300);
    shown.adapter->setProperty("currentUrl", server.url("/own"));

    const QColor own(0x33, 0x44, 0x55);
    const auto ground = [&shown] { return pageAreaColour(shown.window); };
    // Shown once the step has landed, and still so a while after.
    const auto settlesOn = [&shown](const char *path, const std::function<bool()> &shows) {
        return QTest::qWaitFor(
                   [&] {
                       return shown.adapter->property("currentUrl").toUrl().path()
                           == QString::fromLatin1(path)
                           && !shown.adapter->property("loading").toBool() && shows();
                   },
                   10000)
            && !QTest::qWaitFor([&] { return !shows(); }, 700);
    };
    const auto leftAsWritten
        = [&] { return ground() == own && blockColour(shown.window) == zinc300; };
    const auto darkened = [&] {
        return isDark(ground()) && !shown.adapter->property("pageOwnGroundDark").toBool();
    };
    const auto follow = [&shown] { followTheLink(shown.window); };
    const auto step
        = [&shown](const char *method) { return stepThroughHistory(shown.adapter.get(), method); };
    QVERIFY2(settlesOn("/own", leftAsWritten), qPrintable(ground().name()));
    follow();
    QVERIFY2(settlesOn("/light", darkened), qPrintable(ground().name()));
    QVERIFY(step("goBack"));
    QVERIFY2(settlesOn("/own", leftAsWritten), qPrintable(ground().name()));
    QVERIFY(step("goForward"));
    QVERIFY2(settlesOn("/light", darkened), qPrintable(ground().name()));
    // Followed to by a click from the darkened page, then Back and Forward.
    follow();
    QVERIFY2(settlesOn("/own", leftAsWritten), qPrintable(ground().name()));
    QVERIFY(step("goBack"));
    QVERIFY2(settlesOn("/light", darkened), qPrintable(ground().name()));
    QVERIFY(step("goForward"));
    QVERIFY2(settlesOn("/own", leftAsWritten), qPrintable(ground().name()));
#else
    QSKIP("Only Omaweb's own engine runs a view's scripts in a document reached across sites.");
#endif
}

// Every document the view shows runs the view's scripts, in both worlds and
// at each injection point, as a reload gives them: one a link opens on another
// site, and one Back or Forward returns to across sites (#988). Such a
// document is made in a main frame of its own while the frame it replaces is
// still there, by default in the same renderer process, and an engine before
// 6.140.0-4 dropped the view's scripts from that process as the old frame went.
void QtEngineContractTest::qtRunsTheViewsScriptsAfterACrossSiteNavigation()
{
#if OMAWEB_KNOWN_EXTENSIONS
    SiteServer server({
        {"/one", SiteServer::html("<!doctype html>" + linkAcrossTheWindowTo("localhost", "/two"))},
        {"/two", SiteServer::html("<!doctype html>" + linkAcrossTheWindowTo("127.0.0.1", "/one"))},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/one")));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));

    // What the scripts left in the document at `path` once it has loaded,
    // written to its title after a count of the reads and the document's own
    // path, since a document Back restores keeps its title: globals of scripts
    // made with the document and of one run once it is parsed, in Omaweb's
    // world, and the media session the page's own world is given.
    int reads = 0;
    const auto scripted = [&shown, &reads](const char *path) {
        const auto title = [&] { return shown.adapter->property("pageTitle").toString(); };
        QString last;
        QDeadlineTimer deadline(10000);
        while (!deadline.hasExpired()) {
            if (shown.adapter->property("loading").toBool()) {
                QTest::qWait(50);
                continue;
            }
            QMetaObject::invokeMethod(shown.webView, "runJavaScript",
                Q_ARG(QString,
                    QStringLiteral("document.documentElement.dataset.read = ["
                                   "typeof globalThis.__omawebHistorySwipeCanStart,"
                                   "typeof globalThis.__omawebFormHistory,"
                                   "typeof globalThis.__omawebScrollReport,"
                                   "typeof globalThis.__omawebContentEditableEdited,"
                                   "typeof globalThis.__omawebWatchGround].join(' ')")),
                Q_ARG(quint32, QWebEngineScript::ApplicationWorld));
            QMetaObject::invokeMethod(shown.webView, "runJavaScript",
                Q_ARG(QString,
                    QStringLiteral("document.title = '%1 ' + location.pathname + ' '"
                                   " + document.documentElement.dataset.read + ' '"
                                   " + (Function.prototype.toString.call(Object.getPrototypeOf("
                                   "navigator.mediaSession).setActionHandler)"
                                   ".includes('[native code]') ? 'native' : 'wrapped')")
                        .arg(++reads)));
            const QString read = QString::number(reads) + QLatin1Char(' ');
            if (!QTest::qWaitFor([&] { return title().startsWith(read); }, 1000))
                continue;
            last = title().mid(read.size());
            const QString here = QString::fromLatin1(path) + QLatin1Char(' ');
            if (last.startsWith(here))
                return last.mid(here.size());
        }
        return QStringLiteral("never read at %1: %2").arg(QString::fromLatin1(path), last);
    };
    const QString all = QStringLiteral("function object function boolean function wrapped");
    const auto follow = [&shown] { followTheLink(shown.window); };
    const auto step
        = [&shown](const char *method) { return stepThroughHistory(shown.adapter.get(), method); };
    QCOMPARE(scripted("/one"), all);
    follow();
    QCOMPARE(scripted("/two"), all);
    QVERIFY(step("goBack"));
    QCOMPARE(scripted("/one"), all);
    QVERIFY(step("goForward"));
    QCOMPARE(scripted("/two"), all);
    follow();
    QCOMPARE(scripted("/one"), all);
#else
    QSKIP("Only Omaweb's own engine runs a view's scripts in a document reached across sites.");
#endif
}

// The setting reaches the page already open: no navigation is made for it, so
// turning a site off in Site information darkens or restores each of its open
// tabs at once.
void QtEngineContractTest::qtAppliesDarkeningToTheOpenPageWithoutAReload()
{
    SiteServer server({{"/bare", SiteServer::html("<!doctype html><p>hello</p>")}});
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(server.url("/bare")));
    QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
    QTRY_VERIFY_WITH_TIMEOUT(
        server.requestsFor("/bare") == 1 && !shown.adapter->property("loading").toBool(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(isWhite(pageAreaColour(shown.window)), 5000);

    shown.adapter->setProperty("darkenPage", true);
    QTRY_VERIFY_WITH_TIMEOUT(isDark(pageAreaColour(shown.window)), 5000);
    shown.adapter->setProperty("darkenPage", false);
    QTRY_VERIFY_WITH_TIMEOUT(isWhite(pageAreaColour(shown.window)), 5000);

    QCOMPARE(server.requestsFor("/bare"), 1);
}

// The page's colour covers the page from a window's return until the page has
// drawn again, and a darkened page's colour is not the white its style says: a
// page resized while the window was away has no picture to cover it with, and
// was covered in white.
void QtEngineContractTest::qtCoversADarkenedPageInADarkColourWhenItsWindowReturns()
{
    for (const bool darken : {false, true}) {
        PageServer server(QByteArrayLiteral("<!doctype html><p>hello</p>"));
        QVERIFY(server.listen(QHostAddress::LocalHost));
        ViewInWindow shown;
        QVERIFY(shown.create(
            QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
        shown.adapter->setProperty("darkenPage", darken);
        QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
        QTRY_VERIFY_WITH_TIMEOUT(
            darken ? isDark(pageAreaColour(shown.window)) : isWhite(pageAreaColour(shown.window)),
            5000);
        QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("documentPainted").toBool(), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(
            shown.adapter->property("pageGroundColor").value<QColor>(), QColor(Qt::white), 5000);
        QList<QColor> covered;
        QObject::connect(shown.adapter.get(), SIGNAL(awaitingPageFrameChanged()), &shown.window,
            SLOT(requestUpdate()));
        QObject::connect(&shown.window, &QQuickWindow::frameSwapped, &shown.window, [&] {
            if (shown.adapter->property("awaitingPageFrame").toBool() && covered.isEmpty()) {
                // Inside the smaller page area the view is resized to.
                QTimer::singleShot(0, &shown.window,
                    [&] { covered.append(pageAreaColour(shown.window, QPoint(300, 200))); });
            }
        });

        shown.window.hide();
        QVERIFY(QTest::qWaitFor([&] { return !shown.window.isExposed(); }));
        shown.view->setSize(QSizeF(400, 300));
        shown.window.show();
        QVERIFY(QTest::qWaitFor([&] { return !covered.isEmpty(); }));

        QVERIFY2(darken ? isDark(covered.constFirst()) : isWhite(covered.constFirst()),
            qPrintable(covered.constFirst().name()));
        // The reported white through the mapping the engine draws it with.
        if (darken && shown.engineDarkensByRole()) {
            QCOMPARE(covered.constFirst(), QColor(0x18, 0x1a, 0x1b));
        }
    }
}

// An AWS device login runs through documents that are bare before the one that
// is drawn, and the maintainer saw white between them: a single-page app's
// shell whose render-blocking script asks the server where to sign in and
// navigates, a bare page that forwards again after a moment, an HTTP redirect
// to the identity provider, and there a white page whose script moves its own
// hash route and draws into the same document. The window is sampled through
// the whole run. With darkening off the samples reach white, which shows the
// sampling can see it; with it on, none does.
void QtEngineContractTest::qtShowsNoWhiteFrameWhileADarkenedPageRedirects()
{
    SiteServer server({
        {"/start",
            SiteServer::html(
                "<!doctype html><title>Portal</title><script async blocking=\"render\" "
                "type=\"module\">await fetch('/login');"
                "location.assign('/platform/login');</script>",
                200)},
        {"/login", SiteServer::html("{}", 100)},
        {"/platform/login",
            SiteServer::html("<!doctype html><title>Sign in</title><script>"
                             "setTimeout(() => location.replace('/saml2'), 150)</script>",
                150)},
        {"/saml2", SiteServer::redirect("/idp", 100)},
        {"/idp",
            SiteServer::html(
                "<!doctype html><title>Identity</title><style>body{margin:0;background:#fff}"
                "</style><p id=route></p><script>"
                "addEventListener('hashchange', () => route.textContent = location.hash);"
                "setTimeout(() => { location.hash = '#/signin'; }, 200);</script>",
                250)},
        {"/bare", SiteServer::html("<!doctype html><p>hello</p>")},
    });
    QVERIFY(server.listen(QHostAddress::LocalHost));
    for (const bool darken : {false, true}) {
        ViewInWindow shown;
        QVERIFY(shown.create(server.url("/bare")));
        shown.adapter->setProperty("darkenPage", darken);
        QVERIFY(QTest::qWaitForWindowExposed(&shown.window));
        QTRY_VERIFY_WITH_TIMEOUT(
            darken ? isDark(pageAreaColour(shown.window)) : isWhite(pageAreaColour(shown.window)),
            5000);
        int samples = 0;
        int whites = 0;
        QTimer sampler;
        QObject::connect(&sampler, &QTimer::timeout, &sampler, [&] {
            ++samples;
            whites += isWhite(pageAreaColour(shown.window)) ? 1 : 0;
        });
        sampler.start(15);
        shown.adapter->setProperty("currentUrl", server.url("/start"));
        QTRY_VERIFY_WITH_TIMEOUT(shown.adapter->property("currentUrl")
                                     .toUrl()
                                     .toString()
                                     .endsWith(QStringLiteral("/idp#/signin"))
                && !shown.adapter->property("loading").toBool(),
            10000);
        QTest::qWait(500);
        sampler.stop();

        QVERIFY2(samples > 20, qPrintable(QString::number(samples)));
        if (darken) {
            QCOMPARE(whites, 0);
        } else {
            QVERIFY(whites > 0);
        }
    }
}

// A tracker served from a subdomain of the page's own site, whose CNAME chain ends at the tracker's
// host, is refused under that name, counted, listed with it, and its element collapsed like any
// other refused one. A request its own name already refused is never looked up, so the tracker's
// DNS server does not learn of a request Omaweb was not going to make. The engine's resolver is
// stood in for, because a CNAME chain needs a DNS server this test does not have (ADR 0050).
void QtEngineContractTest::qtRefusesATrackerBehindACname()
{
#if OMAWEB_CNAME_UNCLOAKING
    QStringList lookedUp;
    QtWebEngineCore::setDnsAliasResolverForTesting([&lookedUp](const QString &host) {
        lookedUp.append(host);
        return host == QStringLiteral("metrics.site.test")
            ? std::optional<QStringList>(QStringList {QStringLiteral("collect.tracker.test")})
            : std::optional<QStringList>();
    });
    const auto restore = qScopeGuard([] { QtWebEngineCore::setDnsAliasResolverForTesting({}); });
    PageServer server(QByteArray(R"HTML(<!doctype html><html><body>
        <img id="cloaked" src="http://metrics.site.test/pixel.gif">
        <img src="http://ads.test/banner.gif">
        <script>
            setInterval(() => {
                document.title = getComputedStyle(document.getElementById("cloaked")).display;
            }, 50);
        </script>
    </body></html>)HTML"));
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("||tracker.test^\n||ads.test^"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));

    QTRY_COMPARE_WITH_TIMEOUT(contentBlocker.refusalTally(QString(), pageUrl), 2, 15000);
    const auto refused = contentBlocker.refusedRequests(QString(), pageUrl);
    const auto cloaked = std::ranges::find_if(refused, [](const QVariant &entry) {
        return entry.toMap().value(QStringLiteral("address")).toString()
            == QStringLiteral("http://metrics.site.test/pixel.gif");
    });
    QVERIFY(cloaked != refused.cend());
    QCOMPARE(cloaked->toMap().value(QStringLiteral("canonicalName")).toString(),
        QStringLiteral("collect.tracker.test"));
    QVERIFY(lookedUp.contains(QStringLiteral("metrics.site.test")));
    QVERIFY(!lookedUp.contains(QStringLiteral("ads.test")));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("none"), 5000);
#else
    QSKIP("This build's engine cannot resolve a host for the interceptor.");
#endif
}

// A site the reader turned Content blocking off for is left alone: its
// requests are not checked, so its hosts are not looked up for the names
// behind them either. The same page with the site switched back on looks its
// next host up, which shows the stand-in resolver was listening. Each load
// names a host no other test does, because the engine remembers an answer.
void QtEngineContractTest::qtLooksNothingUpForASiteWithBlockingOff()
{
#if OMAWEB_CNAME_UNCLOAKING
    QStringList lookedUp;
    QtWebEngineCore::setDnsAliasResolverForTesting([&lookedUp](const QString &host) {
        lookedUp.append(host);
        return std::optional<QStringList>(QStringList {QStringLiteral("collect.tracker.test")});
    });
    const auto restore = qScopeGuard([] { QtWebEngineCore::setDnsAliasResolverForTesting({}); });
    PageServer server(QByteArray(R"HTML(<!doctype html><html><body><script>
        const image = new Image();
        const name = location.pathname.slice(1, -".html".length);
        image.onload = image.onerror = () => { document.title = "settled " + name; };
        image.src = "http://" + name + ".site.test/pixel.gif";
    </script></body></html>)HTML"));
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("||tracker.test^"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QString site = QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort());
    contentBlocker.setSiteEnabled(QUrl(site), false);
    QVERIFY(adapter->setProperty("currentUrl", QUrl(site + QStringLiteral("switched-off.html"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("settled switched-off"), 15000);
    QVERIFY2(lookedUp.isEmpty(), qPrintable(lookedUp.join(QStringLiteral(", "))));

    contentBlocker.setSiteEnabled(QUrl(site), true);
    QVERIFY(adapter->setProperty("currentUrl", QUrl(site + QStringLiteral("switched-on.html"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("settled switched-on"), 15000);
    QCOMPARE(lookedUp, QStringList {QStringLiteral("switched-on.site.test")});
#else
    QSKIP("This build's engine cannot resolve a host for the interceptor.");
#endif
}

namespace {

// A page whose image and script are cacheable and report how many times each
// has actually been fetched. Normal reload keeps the cached copies; reload
// bypassing cache does not, which is the whole difference between the two
// commands. The script puts its count in the title, and the page puts the
// image in again when its fragment changes, and says in the title whether it
// was drawn.
class CountingServer final : public QTcpServer {
public:
    CountingServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const auto request = socket->readAll();
                const auto fields = request.split(' ');
                const auto path = fields.size() > 1 ? fields.at(1) : QByteArray();
                QByteArray headers;
                QByteArray body;
                if (path.startsWith("/counter.js")) {
                    ++m_scriptRequests;
                    body = "document.title = '" + QByteArray::number(m_scriptRequests) + "';";
                    headers = "Content-Type: application/javascript\r\n"
                              "Cache-Control: max-age=600\r\n";
                } else if (path.startsWith("/pixel.gif")) {
                    ++m_imageRequests;
                    body = QByteArray::fromBase64(
                        "R0lGODlhAQABAIAAAAAAAP///yH5BAEAAAAALAAAAAABAAEAAAIBRAA7");
                    headers = "Content-Type: image/gif\r\nCache-Control: max-age=600\r\n";
                } else if (path.startsWith("/slow")) {
                    // Answered by nothing at all: a load to stop.
                    return;
                } else {
                    body = R"HTML(<!doctype html><title>waiting</title><img src="/pixel.gif">
                        <script src="/counter.js"></script>
                        <script>
                            addEventListener("hashchange", () => {
                                const image = new Image();
                                image.onload = () => { document.title = "drawn again"; };
                                image.onerror = () => { document.title = "refused again"; };
                                image.src = "/pixel.gif";
                                document.body.appendChild(image);
                            });
                        </script>)HTML";
                    headers = "Content-Type: text/html\r\nCache-Control: no-store\r\n";
                }
                socket->write("HTTP/1.1 200 OK\r\n" + headers + "Content-Length: "
                    + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->flush();
                socket->disconnectFromHost();
            });
        });
    }

    int imageRequests() const { return m_imageRequests; }
    int scriptRequests() const { return m_scriptRequests; }

private:
    int m_imageRequests = 0;
    int m_scriptRequests = 0;
};

} // namespace

// The renderer hands a document what it still holds without a request, so the
// interceptor is never asked about it under a rule added since: not for an
// image the page puts in again, and not on the engine's own reload, which
// gives the new document the old one's copies. The first reload after any
// rule change, whether or not it touches the page, reads the page from the
// network instead, and the one after that keeps the cache again (#393).
void QtEngineContractTest::qtReadsAPageAgainUnderTheRulesThatChangedSinceItLoaded()
{
    CountingServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const auto settleAfter = [&](QObject *target, const char *reload) {
        const auto generation = adapter->property("pageGeneration").toInt();
        QVERIFY(QMetaObject::invokeMethod(target, reload));
        QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageGeneration").toInt() > generation, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    };
    const auto changeRules = [&](const QString &rules) {
        contentBlocker.setUserRules(rules);
        QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    };

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("1"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    QCOMPARE(server.imageRequests(), 1);

    changeRules(QStringLiteral("/pixel.gif$image"));

    QVERIFY(adapter->setProperty("currentUrl", QUrl(pageUrl.toString() + "#again")));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("drawn again"), 15000);
    QCOMPARE(contentBlocker.refusalTally(QString(), pageUrl), 0);

    settleAfter(webView, "reload");
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("1"), 15000);
    QCOMPARE(contentBlocker.refusalTally(QString(), pageUrl), 0);
    QCOMPARE(server.imageRequests(), 1);

    changeRules(QStringLiteral("/pixel.gif$image\n||elsewhere.test^"));
    settleAfter(adapter.get(), "reloadPage");
    QTRY_COMPARE_WITH_TIMEOUT(contentBlocker.refusalTally(QString(), pageUrl), 1, 15000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("2"));
    QCOMPARE(server.imageRequests(), 1);

    settleAfter(adapter.get(), "reloadPage");
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("2"));
    QCOMPARE(server.scriptRequests(), 2);

    // A site switched off is a rule change too.
    contentBlocker.setSiteEnabled(pageUrl, false);
    settleAfter(adapter.get(), "reloadPage");
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("3"));

    // Moving within the page is not a load, so the change before it still
    // reaches the reload after it.
    contentBlocker.setSiteEnabled(pageUrl, true);
    QVERIFY(adapter->setProperty("currentUrl", QUrl(pageUrl.toString() + "#moved")));
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().endsWith(QStringLiteral(" again")), 15000);
    settleAfter(adapter.get(), "reloadPage");
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("4"), 15000);
    QCOMPARE(server.scriptRequests(), 4);
}

// The engine takes the resolver the reader chose, named or typed, and takes
// the system back when Secure DNS is turned off (#305).
void QtEngineContractTest::qtTakesTheReadersSecureDnsResolver()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::SecureDns secureDns(root.filePath(QStringLiteral("config")));
    omaweb::QtSecureDns engineSecureDns(&secureDns);
    QVERIFY(engineSecureDns.applied());

    QVERIFY(secureDns.useResolver(QStringLiteral("quad9")));
    QVERIFY(engineSecureDns.applied());
    QVERIFY(secureDns.useCustom(QStringLiteral("https://dns.example/dns-query{?dns}")));
    QVERIFY(engineSecureDns.applied());
    secureDns.turnOff();
    QVERIFY(engineSecureDns.applied());
}

// Secure DNS on is Chromium's secure mode with the reader's resolver and
// nothing else: its automatic mode would fall back to the system in the
// clear. Off is the system's resolver. A resolver the engine refuses leaves
// the system's in force rather than the one before it (#305).
void QtEngineContractTest::qtAsksTheEngineForSecureLookupsOnly()
{
    using Mode = QWebEngineGlobalSettings::SecureDnsMode;
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::SecureDns secureDns(root.filePath(QStringLiteral("config")));
    QList<QPair<Mode, QStringList>> given;
    const auto refused = QStringLiteral("https://refused.example/dns-query");
    omaweb::QtSecureDns engineSecureDns(
        &secureDns, [&given, &refused](const QWebEngineGlobalSettings::DnsMode &mode) {
            given.append({mode.secureMode, mode.serverTemplates});
            return !mode.serverTemplates.contains(refused);
        });
    const auto quad9 = QStringLiteral("https://dns.quad9.net/dns-query");
    const auto typed = QStringLiteral("https://dns.example/dns-query{?dns}");

    QVERIFY(secureDns.useResolver(QStringLiteral("quad9")));
    QVERIFY(secureDns.useCustom(typed));
    secureDns.turnOff();
    QVERIFY(engineSecureDns.applied());
    QVERIFY(secureDns.useCustom(refused));
    QVERIFY(!engineSecureDns.applied());
    QCOMPARE(given,
        (QList<QPair<Mode, QStringList>> {
            {Mode::SystemOnly, {}},
            {Mode::SecureOnly, {quad9}},
            {Mode::SecureOnly, {typed}},
            {Mode::SystemOnly, {}},
            {Mode::SecureOnly, {refused}},
            {Mode::SystemOnly, {}},
        }));
}

// With a resolver that cannot be reached, a lookup fails rather than going to
// the system, and the page says its name could not be looked up. Nothing
// listens on the discard port, so the resolver never answers.
void QtEngineContractTest::qtFailsALookupTheResolverCannotAnswer()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::SecureDns secureDns(root.filePath(QStringLiteral("config")));
    omaweb::QtSecureDns engineSecureDns(&secureDns);
    QVERIFY(secureDns.useCustom(QStringLiteral("https://127.0.0.1:9/dns-query")));
    QVERIFY(engineSecureDns.applied());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("http://example.com/"))));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("lastLoadFailed").toBool(), 30000);
    const auto nameUnresolved = adapter->property("lastLoadNameUnresolved").toBool();
    secureDns.turnOff();
    QVERIFY(nameUnresolved);
}

// A page whose name could not be looked up is told apart from any other
// failure, so Site information can say whose resolver did not find it. A
// `.invalid` name never resolves, anywhere (RFC 6761).
void QtEngineContractTest::qtReportsANameThatCouldNotBeLookedUp()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("http://omaweb.invalid/"))));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("lastLoadFailed").toBool(), 20000);
    QVERIFY(adapter->property("lastLoadNameUnresolved").toBool());
}

// The page reports what it can see the moment its own script runs, and again
// once the view has settled. A hiding rule that arrives after the page's own
// scripts is a rule the reader watched an ad flash through, so the first
// report is as much of the contract as the second.
void QtEngineContractTest::qtHidesCosmeticRulesBeforeThePageRuns_data()
{
    QTest::addColumn<QByteArray>("tamper");
    QTest::addColumn<int>("rewritten");
    // The sheet the page found is written again by the survey, whatever it
    // carries, unless the page dropped it: then another is adopted.
    QTest::newRow("unchanged") << QByteArray() << 1;
    QTest::newRow("dropped") << QByteArray("document.adoptedStyleSheets = [];") << 0;
    QTest::newRow("cleared") << QByteArray("sheet.replaceSync('');") << 1;
    // A redirect target is a page like any other: its own site sheet from
    // its creation, written once more by its survey.
    QTest::newRow("redirect") << QByteArray("redirect") << 1;
}

void QtEngineContractTest::qtHidesCosmeticRulesBeforeThePageRuns()
{
    QFETCH(QByteArray, tamper);
    QFETCH(int, rewritten);
    // The policy refuses inline style, which is what a page's own <style>
    // element carries and what an ad-hiding rule would arrive as. A rule that
    // stops hiding under a policy hides nothing on the sites that send one, so
    // every row here is read under one. Inline script is allowed back because
    // the page reports what it can see by running one.
    const QByteArray body(R"HTML(<!doctype html><html><head>
        <meta http-equiv="Content-Security-Policy"
              content="default-src 'self'; script-src 'unsafe-inline'">
        </head><body>
        <div id="specific" class="local-ad">ad</div>
        <div id="generic" class="generic-ad">ad</div>
        <div id="article" class="story">article</div>
        <script>
            const hidden = id =>
                getComputedStyle(document.getElementById(id)).display === "none";
            const state = () => (hidden("specific") ? "S" : "-")
                + (hidden("generic") ? "G" : "-") + (hidden("article") ? "A" : "-");
            const first = state();
            // Omaweb writes the sheet from its own world, so the page sees a
            // write as rules that are not the ones it saw before.
            const sheet = document.adoptedStyleSheets.find(adopted =>
                Array.from(adopted.cssRules).some(rule => rule.selectorText === ".local-ad"));
            const written = sheet.cssRules[0];
            TAMPER
            const report = () => {
                const rewritten = sheet.cssRules.length > 0 && sheet.cssRules[0] !== written;
                document.title = first + "|" + state() + "|" + (rewritten ? 1 : 0);
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    const bool redirected = tamper == "redirect";
    PageServer server(QByteArray(body).replace("TAMPER", redirected ? QByteArray() : tamper));
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(
        QStringLiteral("127.0.0.1##.local-ad\nlocalhost##.story\n##.generic-ad"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    const QUrl initialUrl = redirected
        ? QUrl(QStringLiteral("http://localhost:%1/redirect").arg(server.serverPort()))
        : pageUrl;
    QVERIFY(adapter->setProperty("currentUrl", initialUrl));

    // The hostname rule is in the document before the page's own script runs;
    // the generic rule arrives with the survey, once there is a DOM to survey.
    // A redirect target runs the rules of the address it arrived at, not the
    // one the load set out from, whose rule would hide the article instead.
    if (redirected)
        QTRY_COMPARE_WITH_TIMEOUT(adapter->property("currentUrl").toUrl(), pageUrl, 15000);
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        QStringLiteral("S--|SG-|%1").arg(rewritten), 15000);

    // Turning the site off gives both back without a reload, the surveyed
    // rules included.
    contentBlocker.setSiteEnabled(pageUrl, false);
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().section('|', 1, 1), QStringLiteral("---"), 15000);
    contentBlocker.setSiteEnabled(pageUrl, true);
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().section('|', 1, 1), QStringLiteral("SG-"), 15000);
}

// The reader's own sheet for a site is in the document before the page's own
// script runs, under a policy that refuses inline style, and with Content
// blocking off for the site: a style is the reader's, not the blocker's. A
// saved edit, a removed file and a view whose styles are taken away restyle
// the open page, never reloading it.
void QtEngineContractTest::qtStylesAPageWithTheReadersSiteStyle()
{
    const QByteArray body(R"HTML(<!doctype html><html><head>
        <meta http-equiv="Content-Security-Policy"
              content="default-src 'self'; script-src 'unsafe-inline'">
        </head><body>
        <p id="text">text</p>
        <script>
            const colour = () => getComputedStyle(document.getElementById("text")).color;
            const first = colour();
            const report = () => {
                document.title = performance.timeOrigin + "|" + first + "|" + colour();
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    PageServer server(body);
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    const auto configRoot = root.filePath(QStringLiteral("config"));
    const auto stylePath = root.filePath(QStringLiteral("config/styles/127.0.0.1.css"));
    const auto writeStyle = [&stylePath](const QByteArray &css) {
        QDir().mkpath(QFileInfo(stylePath).absolutePath());
        QSaveFile file(stylePath);
        return file.open(QIODevice::WriteOnly) && file.write(css) == css.size() && file.commit();
    };
    QVERIFY(writeStyle("#text { color: rgb(255, 0, 0); }"));
    omaweb::SiteStyles siteStyles(configRoot);
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    contentBlocker.setSiteEnabled(pageUrl, false);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("siteStyles"), QVariant::fromValue<QObject *>(&siteStyles)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const auto title = [&adapter] { return adapter->property("pageTitle").toString(); };
    const auto drawn = [&title] { return title().section('|', 2, 2); };
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        title().section('|', 1), QStringLiteral("rgb(255, 0, 0)|rgb(255, 0, 0)"), 15000);
    const auto document = title().section('|', 0, 0);

    QVERIFY(writeStyle("#text { color: rgb(0, 0, 255); }"));
    QTRY_COMPARE_WITH_TIMEOUT(drawn(), QStringLiteral("rgb(0, 0, 255)"), 15000);
    QVERIFY(adapter->setProperty("siteStyles", QVariant::fromValue<QObject *>(nullptr)));
    QTRY_COMPARE_WITH_TIMEOUT(drawn(), QStringLiteral("rgb(0, 0, 0)"), 15000);
    QVERIFY(adapter->setProperty("siteStyles", QVariant::fromValue<QObject *>(&siteStyles)));
    QTRY_COMPARE_WITH_TIMEOUT(drawn(), QStringLiteral("rgb(0, 0, 255)"), 15000);
    QVERIFY(QFile::remove(stylePath));
    QTRY_COMPARE_WITH_TIMEOUT(drawn(), QStringLiteral("rgb(0, 0, 0)"), 15000);
    QCOMPARE(title().section('|', 0, 0), document);
}

// The Site style panel's picker. A click picks the element under it and the
// page's elements never hear the click. The selector prefers an id, then classes that
// are not generated, and widens from the element to all related ones. The
// keys move the pick and hide it, and a selector the reader edits is counted.
void QtEngineContractTest::qtPicksAnElementToHide()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>ready</title></head>
        <body style="margin:0" onclick="document.title = 'clicked'">
        <main id="feed">
          <article class="post" style="position:absolute;left:0;top:0;width:300px;height:100px">
            <p>one</p>
            <aside class="promo sc-a1b2c3"
                   style="position:absolute;left:200px;top:10px;width:80px;height:40px">ad</aside>
          </article>
          <article class="post" style="position:absolute;left:0;top:120px;width:300px;height:100px">
            <p>two</p>
            <aside class="promo sc-d4e5f6"
                   style="position:absolute;left:200px;top:10px;width:80px;height:40px">ad</aside>
          </article>
          <article class="post" style="position:absolute;left:0;top:240px;width:300px;height:100px">
            <p>three</p>
          </article>
        </main>
        <div id="cookie-banner"
             style="position:absolute;left:0;top:400px;width:200px;height:40px">cookies</div>
        <section style="position:absolute;left:320px;top:0;width:200px;height:100px">
          <button data-testid="share" style="width:80px;height:30px">share</button>
        </section>
        <div style="position:absolute;left:320px;top:200px;width:200px;height:100px">
          <span style="display:block;height:30px">a</span>
          <span style="display:block;height:30px">b</span>
        </div>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(600, 600);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(600, 600));
    window.show();
    auto *webView = adapter->findChild<QQuickItem *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    omaweb::QtAgentInput input;

    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    const auto pick = [&adapter] { return adapter->property("pick").toMap(); };
    const auto selector = [&pick] { return pick().value(QStringLiteral("selector")).toString(); };
    const auto count = [&pick] { return pick().value(QStringLiteral("count")).toInt(); };
    QSignalSpy hidden(adapter.get(), SIGNAL(pickHidden(QString)));

    // The picker says so once it runs in the page, before which a click is
    // the page's.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "startPicking"));
    QVERIFY(adapter->property("picking").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(pick().contains(QStringLiteral("levels")), 5000);
    // Hovering highlights what is under the pointer, and a click picks it.
    QTest::mouseMove(&window, QPoint(100, 420));
    QTRY_COMPARE_WITH_TIMEOUT(selector(), QStringLiteral("#cookie-banner"), 5000);
    QVERIFY(input.click(webView, QPointF(100, 420)));
    QTRY_COMPARE_WITH_TIMEOUT(selector(), QStringLiteral("#cookie-banner"), 5000);
    QCOMPARE(count(), 1);

    // An element with no id or class of its own is named by an attribute that
    // says what it is, and one with nothing to tell it from its siblings by
    // its place among them.
    QVERIFY(input.click(webView, QPointF(350, 15)));
    QTRY_VERIFY_WITH_TIMEOUT(selector().contains(QStringLiteral("[data-testid=\"share\"]")), 5000);
    QCOMPARE(count(), 1);
    QVERIFY(input.click(webView, QPointF(350, 245)));
    QTRY_VERIFY_WITH_TIMEOUT(selector().contains(QStringLiteral(":nth-child(2)")), 5000);
    QCOMPARE(count(), 1);

    QVERIFY(input.click(webView, QPointF(240, 30)));
    QTRY_VERIFY_WITH_TIMEOUT(selector().contains(QStringLiteral("promo")), 5000);
    QVERIFY2(!selector().contains(QStringLiteral("sc-")), qPrintable(selector()));
    QCOMPARE(count(), 1);
    QVERIFY(pick().value(QStringLiteral("levels")).toInt() >= 2);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "widenPick", Q_ARG(QVariant, 1)));
    QTRY_COMPARE_WITH_TIMEOUT(count(), 2, 5000);
    QCOMPARE(pick().value(QStringLiteral("level")).toInt(), 1);

    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "movePick", Q_ARG(QVariant, QStringLiteral("parent"))));
    QTRY_VERIFY_WITH_TIMEOUT(!selector().contains(QStringLiteral("promo")), 5000);
    QCOMPARE(count(), 1);
    QCOMPARE(pick().value(QStringLiteral("level")).toInt(), 0);
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "movePick", Q_ARG(QVariant, QStringLiteral("child"))));
    QTRY_VERIFY_WITH_TIMEOUT(selector().contains(QStringLiteral("promo")), 5000);

    // The keys are the picker's while it picks, and the page's elements hear
    // none.
    QVERIFY(input.pressKey(webView, QStringLiteral("ArrowUp")));
    QTRY_VERIFY_WITH_TIMEOUT(!selector().contains(QStringLiteral("promo")), 5000);
    const auto article = selector();
    QVERIFY(input.pressKey(webView, QStringLiteral("ArrowRight")));
    QTRY_VERIFY_WITH_TIMEOUT(selector() != article && count() == 1, 5000);
    QVERIFY(input.pressKey(webView, QStringLiteral("ArrowLeft")));
    QTRY_COMPARE_WITH_TIMEOUT(selector(), article, 5000);
    QVERIFY(input.pressKey(webView, QStringLiteral("]")));
    QTRY_COMPARE_WITH_TIMEOUT(count(), 3, 5000);
    const auto widened = selector();
    QVERIFY(input.pressKey(webView, QStringLiteral("Enter")));
    QTRY_COMPARE_WITH_TIMEOUT(hidden.count(), 1, 5000);
    QCOMPARE(hidden.at(0).at(0).toString(), widened);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("picking").toBool(), 5000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("ready"));

    // A selector the reader writes is counted as it stands, and one that does
    // not parse matches nothing.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "startPicking"));
    QTRY_VERIFY_WITH_TIMEOUT(pick().contains(QStringLiteral("levels")), 5000);
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "setPickSelector", Q_ARG(QVariant, QStringLiteral("article p"))));
    QTRY_COMPARE_WITH_TIMEOUT(count(), 3, 5000);
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "setPickSelector", Q_ARG(QVariant, QStringLiteral("article["))));
    QTRY_VERIFY_WITH_TIMEOUT(!pick().value(QStringLiteral("valid")).toBool(), 5000);
    QCOMPARE(count(), 0);
    QVERIFY(input.pressKey(webView, QStringLiteral("Escape")));
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("picking").toBool(), 5000);
    QCOMPARE(hidden.count(), 1);
}

// The picker's highlight is drawn with styles a page's Content Security
// Policy cannot block: a policy without 'unsafe-inline' refuses a <style>
// element, shadow root or not, and left the box without its border and tint.
void QtEngineContractTest::qtDrawsThePickerUnderAStrictContentSecurityPolicy()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>ready</title></head>
        <body><canvas id="target" width="200" height="100"></canvas></body></html>)HTML");
    // The page cannot carry an inline style either, so its element is sized
    // by its attributes and sits where the body's default margin puts it.
    server.setResponseHeader("Content-Security-Policy: default-src 'self'\r\n");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(400, 400);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 400));
    window.show();
    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    const auto pick = [&adapter] { return adapter->property("pick").toMap(); };

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "startPicking"));
    QTRY_VERIFY_WITH_TIMEOUT(pick().contains(QStringLiteral("levels")), 5000);
    auto *webView = adapter->findChild<QQuickItem *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    omaweb::QtAgentInput input;
    QTest::mouseMove(&window, QPoint(100, 50));
    QVERIFY(input.click(webView, QPointF(100, 50)));
    QTRY_COMPARE_WITH_TIMEOUT(
        pick().value(QStringLiteral("selector")).toString(), QStringLiteral("#target"), 5000);

    // The box's border is the accent, and the tint over its inside is not the
    // page's own colour.
    const auto drawn = [&window](QPoint at) {
        const auto ratio = window.effectiveDevicePixelRatio();
        return window.grabWindow().pixelColor(at * ratio);
    };
    const QColor accent(0x7c, 0x6c, 0xff);
    QTRY_COMPARE_WITH_TIMEOUT(drawn(QPoint(9, 50)), accent, 5000);
    QVERIFY(drawn(QPoint(100, 50)) != drawn(QPoint(300, 300)));
    // The label sits over the box's top left, its padding the accent too.
    QCOMPARE(drawn(QPoint(11, 20)), accent);
}

// Each row the panel lists for a hidden element says how many it hides on the
// page, and its preview shows them again, outlined, until it is let go.
void QtEngineContractTest::qtCountsAndPreviewsWhatAStyleHides()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>ready</title></head><body>
        <div id="cookie-banner" style="display:flex">cookies</div>
        <p class="note">one</p><p class="note">two</p>
        <script>
            const report = () => {
                document.title = getComputedStyle(document.getElementById("cookie-banner")).display;
                requestAnimationFrame(report);
            };
            addEventListener("load", report);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::SiteStyles siteStyles(root.filePath(QStringLiteral("config")));
    QVERIFY(siteStyles.hide(QStringLiteral("127.0.0.1"), QStringLiteral("#cookie-banner")));
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("siteStyles"), QVariant::fromValue<QObject *>(&siteStyles)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("none"), 15000);
    // Every change below restyles the document on show: none loads another.
    const auto generation = adapter->property("pageGeneration").toInt();

    const QStringList selectors {QStringLiteral("#cookie-banner"), QStringLiteral(".note"),
        QStringLiteral("p["), QStringLiteral("#gone")};
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "countHidden", Q_ARG(QVariant, selectors)));
    const QVariantMap counted {{QStringLiteral("#cookie-banner"), 1}, {QStringLiteral(".note"), 2},
        {QStringLiteral("p["), 0}, {QStringLiteral("#gone"), 0}};
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("hiddenCounts").toMap(), counted, 5000);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "previewHidden",
        Q_ARG(QVariant, QStringLiteral("#cookie-banner")), Q_ARG(QVariant, true)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("flex"), 5000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "previewHidden",
        Q_ARG(QVariant, QStringLiteral("#cookie-banner")), Q_ARG(QVariant, false)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("none"), 5000);

    // Undoing the hide shows the element again, and hiding it again hides it.
    QVERIFY(siteStyles.unhide(QStringLiteral("127.0.0.1"), QStringLiteral("#cookie-banner")));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("flex"), 5000);
    QVERIFY(siteStyles.hide(QStringLiteral("127.0.0.1"), QStringLiteral("#cookie-banner")));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("none"), 5000);
    QCOMPARE(adapter->property("pageGeneration").toInt(), generation);
}

// A load that answers with nothing, a download or another app's address
// starts without replacing the document, and the picker in it is still
// picking: still reported, and stopped when asked, so the page hears its
// clicks again. A load that does replace it takes the picker with it.
void QtEngineContractTest::qtKeepsPickingThroughALoadThatLeavesTheDocument()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>ready</title></head>
        <body style="margin:0" onclick="document.title = 'clicked'">
        <div id="box" style="width:200px;height:100px">box</div>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(400, 300);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 300));
    window.show();
    auto *webView = adapter->findChild<QQuickItem *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    omaweb::QtAgentInput input;
    const auto title = [&adapter] { return adapter->property("pageTitle").toString(); };
    const auto pick = [&adapter] { return adapter->property("pick").toMap(); };

    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(title(), QStringLiteral("ready"), 15000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "startPicking"));
    QTRY_VERIFY_WITH_TIMEOUT(pick().contains(QStringLiteral("levels")), 5000);

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/no-content").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(server.requested().contains(QStringLiteral("/no-content")), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 5000);
    QVERIFY(adapter->property("picking").toBool());
    QVERIFY(input.click(webView, QPointF(50, 50)));
    QTRY_COMPARE_WITH_TIMEOUT(
        pick().value(QStringLiteral("selector")).toString(), QStringLiteral("#box"), 5000);
    QCOMPARE(title(), QStringLiteral("ready"));

    // The stop reaches the page as a script, beside the clicks rather than
    // before them, so the page is clicked until it hears one.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "stopPicking"));
    QVERIFY(!adapter->property("picking").toBool());
    QTRY_VERIFY_WITH_TIMEOUT(
        input.click(webView, QPointF(50, 50)) && title() == QStringLiteral("clicked"), 5000);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "startPicking"));
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("pick").toMap().contains(QStringLiteral("levels")), 5000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("picking").toBool(), 15000);
}

// An HTML parser takes almost anything up to a space or `>` as a tag's name,
// so a page can name one `x,body` or `p"q`. Written into a selector as it is,
// the first would hide the whole body and the second would open a string the
// rest of the file falls into. The picker escapes it.
void QtEngineContractTest::qtNamesATagThatIsNoIdentifierByItself()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>ready</title></head>
        <body style="margin:0">
        <x,body style="display:block;width:200px;height:50px">comma</x,body>
        <p"q style="display:block;width:200px;height:50px;margin-top:100px">quote</p"q>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(400, 300);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 300));
    window.show();
    auto *webView = adapter->findChild<QQuickItem *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    omaweb::QtAgentInput input;
    const auto pick = [&adapter] { return adapter->property("pick").toMap(); };
    const auto selector = [&pick] { return pick().value(QStringLiteral("selector")).toString(); };

    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "startPicking"));
    QTRY_VERIFY_WITH_TIMEOUT(pick().contains(QStringLiteral("levels")), 5000);

    QVERIFY(input.click(webView, QPointF(50, 25)));
    QTRY_COMPARE_WITH_TIMEOUT(selector(), QStringLiteral("x\\,body"), 5000);
    QCOMPARE(pick().value(QStringLiteral("count")).toInt(), 1);
    QVERIFY(input.click(webView, QPointF(50, 175)));
    QTRY_COMPARE_WITH_TIMEOUT(selector(), QStringLiteral("p\\\"q"), 5000);
    QCOMPARE(pick().value(QStringLiteral("count")).toInt(), 1);
}

// Every document a navigation creates runs the view's scripts and the
// Content blocking script of its own address, whenever in the navigation it
// is created. Two documents used to miss: the target of a cross-site
// redirect, whose frame the engine creates once the redirect is known, and
// the target of any navigation to another site, whose frame the engine
// creates, in a renderer process of its own, before the view hears of the
// navigation and with the scripts of the page being left. Twenty-one loads
// alternate between the two loopback names, so every load but the first
// changes process, through a cross-site redirect, a same-site one, and none;
// each page carries a subframe, and every frame is surveyed with nothing
// asking after it.
void QtEngineContractTest::qtScriptsEveryDocumentForItsOwnAddress()
{
    // The same body serves as page and as subframe: the page embeds one
    // frame and reads its state, the frame only offers it.
    const QByteArray body(R"HTML(<!doctype html><html><head>
        <meta http-equiv="Content-Security-Policy"
              content="default-src 'self'; script-src 'unsafe-inline'">
        </head><body>
        <div id="specific" class="local-ad">ad</div>
        <div id="generic" class="generic-ad">ad</div>
        <div id="article" class="story">article</div>
        <script>
            const hidden = id =>
                getComputedStyle(document.getElementById(id)).display === "none";
            const state = () => (hidden("specific") ? "S" : "-")
                + (hidden("generic") ? "G" : "-") + (hidden("article") ? "A" : "-");
            if (window === top) {
                const first = state();
                const frame = document.createElement("iframe");
                frame.src = "/frame.html" + location.search;
                document.body.appendChild(frame);
                const report = () => {
                    const inner = frame.contentWindow && frame.contentWindow.omawebState
                        ? frame.contentWindow.omawebState() : "";
                    document.title = location.search + "|" + first + "|" + state() + "|" + inner;
                    requestAnimationFrame(report);
                };
                report();
            } else {
                window.omawebState = state;
            }
        </script>
    </body></html>)HTML");
    PageServer server(body);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(
        QStringLiteral("127.0.0.1##.local-ad\nlocalhost##.story\n##.generic-ad"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    // A page carries its own site rule from its creation, never the other
    // name's, and the generic rule from its survey; the subframe is surveyed
    // too, and site rules go into no subframe. Each load has a query of its
    // own, so a title is only ever the document it names.
    const int port = server.serverPort();
    const QString page127 = QStringLiteral("S--|SG-|-G-");
    const QString pageLocalhost = QStringLiteral("--A|-GA|-G-");
    for (int load = 1; load <= 21; ++load) {
        QString address;
        QString expected;
        switch (load % 3) {
        case 1:
            address = QStringLiteral("http://localhost:%1/redirect?load=%2");
            expected = page127;
            break;
        case 2:
            address = QStringLiteral("http://localhost:%1/page.html?load=%2");
            expected = pageLocalhost;
            break;
        default:
            address = QStringLiteral("http://127.0.0.1:%1/redirect?load=%2");
            expected = page127;
            break;
        }
        QVERIFY(adapter->setProperty("currentUrl", QUrl(address.arg(port).arg(load))));
        QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
            QStringLiteral("?load=%1|%2").arg(load).arg(expected), 15000);
    }
}

void QtEngineContractTest::qtRejectsObsoleteCosmeticSurveys_data()
{
    QTest::addColumn<QString>("change");
    QTest::newRow("same-url-reload") << QStringLiteral("reload");
    QTest::newRow("rule-replacement") << QStringLiteral("rulesChanged");
    QTest::newRow("site-toggle") << QStringLiteral("configurationChanged");
}

void QtEngineContractTest::qtRejectsObsoleteCosmeticSurveys()
{
    QFETCH(QString, change);
    PageServer server(
        "<html><body class='ad'><script>document.title='ready';</script></body></html>");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QQmlEngine engine;
    // Count requests at the adapter's blocker boundary. The survey runs in Chromium,
    // so a change issued in this event-loop turn precedes its asynchronous reply.
    QQmlComponent blockerComponent(&engine);
    blockerComponent.setData(blockerFakeSource(), QUrl());
    const std::unique_ptr<QObject> blocker(blockerComponent.create());
    QVERIFY2(blocker, qPrintable(blockerComponent.errorString()));
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue(blocker.get())},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(blocker->property("genericRequests").toInt(), 1, 15000);
    // The page can survey itself before its load is over, and a change during
    // the load is the next test's.
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "surveyGenericCosmeticRules"));
    if (change == QStringLiteral("reload")) {
        QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    } else {
        QVERIFY(QMetaObject::invokeMethod(blocker.get(), change.toUtf8().constData()));
    }
    QTRY_COMPARE_WITH_TIMEOUT(blocker->property("genericRequests").toInt(), 2, 15000);
    QTest::qWait(250);
    QCOMPARE(blocker->property("genericRequests").toInt(), 2);
}

// A document surveys itself as soon as its DOM is parsed, which can be before
// its load is over, and a change to the rules in between answers to a survey
// already made. The page's image is held, so the load stays open after the
// survey until the test lets it end.
void QtEngineContractTest::qtSurveysAgainForAChangeWhileThePageLoads_data()
{
    QTest::addColumn<QString>("change");
    QTest::newRow("rule-replacement") << QStringLiteral("rulesChanged");
    QTest::newRow("site-toggle") << QStringLiteral("configurationChanged");
}

void QtEngineContractTest::qtSurveysAgainForAChangeWhileThePageLoads()
{
    QFETCH(QString, change);
    HeldServer held;
    QVERIFY(held.listen(QHostAddress::LocalHost));
    PageServer server("<html><body class='ad'><img src='http://127.0.0.1:"
        + QByteArray::number(held.serverPort()) + "/held.gif'></body></html>");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QQmlEngine engine;
    QQmlComponent blockerComponent(&engine);
    blockerComponent.setData(blockerFakeSource(), QUrl());
    const std::unique_ptr<QObject> blocker(blockerComponent.create());
    QVERIFY2(blocker, qPrintable(blockerComponent.errorString()));
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue(blocker.get())},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(blocker->property("genericRequests").toInt(), 1, 15000);
    QTRY_VERIFY_WITH_TIMEOUT(held.hasPendingConnections(), 15000);
    QVERIFY(adapter->property("loading").toBool());
    QVERIFY(QMetaObject::invokeMethod(blocker.get(), change.toUtf8().constData()));
    held.release();
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(blocker->property("genericRequests").toInt(), 2, 15000);
    QTest::qWait(250);
    QCOMPARE(blocker->property("genericRequests").toInt(), 2);
}

// The generic survey runs when the document's DOM is parsed, and an ad slot a
// script fills in afterwards carries a class the survey never saw. The page
// keeps watching itself after that first survey, so the late element is hidden
// too, in the main frame and in a frame of another origin. Both pages wait for
// the first survey's answer before adding anything, so the element is one the
// first survey could not have seen.
void QtEngineContractTest::qtHidesElementsAddedAfterLoad_data()
{
    QTest::addColumn<QString>("path");
    QTest::addColumn<QString>("exception");
    QTest::addColumn<QString>("expected");
    QTest::newRow("surveyed") << QStringLiteral("/page.html") << QString()
                              << QStringLiteral("main:EL|frame:EL");
    // The page names its address escaped and the view names it as Qt writes
    // it; a report has to find its frame either way.
    QTest::newRow("escaped-path") << QStringLiteral("/sivu %C3%A4.html") << QString()
                                  << QStringLiteral("main:EL|frame:EL");
    // A $generichide site is not surveyed, and a page that is not surveyed is
    // not watched either. The frame's origin has no exception and goes on
    // being surveyed.
    QTest::newRow("generichide") << QStringLiteral("/page.html")
                                 << QStringLiteral("@@||127.0.0.1^$generichide")
                                 << QStringLiteral("main:--|frame:EL");
}

void QtEngineContractTest::qtHidesElementsAddedAfterLoad()
{
    QFETCH(QString, path);
    QFETCH(QString, exception);
    QFETCH(QString, expected);
    // Hidden or not, for the element that was there at load and for the one
    // added after the first survey answered, reported as two letters. The frame
    // reports its own pair to the page it is in.
    const QByteArray watcher(R"JS(
        const hidden = id => {
            const element = document.getElementById(id);
            return element && getComputedStyle(element).display === "none";
        };
        const surveyed = () => document.adoptedStyleSheets.some(sheet =>
            Array.from(sheet.cssRules).some(rule => rule.selectorText === ".early-ad"));
        const started = performance.now();
        const arm = () => {
            if (!surveyed() && performance.now() - started < 2000) {
                setTimeout(arm, 20);
                return;
            }
            document.body.insertAdjacentHTML(
                "beforeend", '<div id="late" class="late-ad">late</div>');
            // On a timer rather than an animation frame: Chromium stops
            // painting a frame of another origin that is not on screen, and
            // the view under test has no size for it to be on.
            const report = () => {
                REPORT((hidden("early") ? "E" : "-") + (hidden("late") ? "L" : "-"));
                setTimeout(report, 50);
            };
            report();
        };
        addEventListener("load", arm);
    )JS");
    PageServer frameServer(QByteArray(R"HTML(<!doctype html><html><body>
        <div id="early" class="early-ad">early</div>
        <script>
            const REPORT = state => parent.postMessage(state, "*");
            WATCHER
        </script></body></html>)HTML")
            .replace("WATCHER", watcher));
    QVERIFY(frameServer.listen(QHostAddress::LocalHost));
    PageServer server(QByteArray(R"HTML(<!doctype html><html><body>
        <div id="early" class="early-ad">early</div>
        <iframe src="http://localhost:@PORT@/frame.html"></iframe>
        <script>
            const states = { main: "--", frame: "--" };
            const publish = () => {
                document.title = "main:" + states.main + "|frame:" + states.frame;
            };
            addEventListener("message", event => {
                states.frame = String(event.data);
                publish();
            });
            const REPORT = state => { states.main = state; publish(); };
            WATCHER
        </script></body></html>)HTML")
            .replace("@PORT@", QByteArray::number(frameServer.serverPort()))
            .replace("WATCHER", watcher));
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("##.early-ad\n##.late-ad\n") + exception);
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), expected, 15000);
    // A late element that is to stay shown must still be shown once the watch
    // would have had time to hide it.
    QTest::qWait(500);
    QCOMPARE(adapter->property("pageTitle").toString(), expected);
}

// What the watch asks about is only what the page has not been asked about
// before: an element with a class the first survey saw costs nothing, a burst
// of additions costs one round trip, and a document that has asked its share
// stops asking. A rule change surveys the whole document again and starts the
// count over.
void QtEngineContractTest::qtSurveysOnlyWhatThePageAddsAnew()
{
    PageServer server(R"HTML(<!doctype html><html><body class="ad"><script>
        const surveyed = () => document.adoptedStyleSheets.some(sheet =>
            Array.from(sheet.cssRules).some(rule => rule.selectorText === ".ad"));
        const add = (className, id) => {
            const element = document.createElement("div");
            if (className) element.className = className;
            if (id) element.id = id;
            document.body.appendChild(element);
        };
        const wait = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds));
        // Each phase is reported after a pause, and the next phase starts
        // after another, so the test reads each count while it still holds.
        const pause = 400;
        const phase = async name => {
            await wait(pause);
            document.title = name;
            await wait(pause);
        };
        (async () => {
            while (!surveyed()) await wait(20);
            await phase("surveyed");
            add("ad", "");
            add("", "");
            await phase("repeated");
            add("fresh-one", "fresh-bait");
            document.body.classList.add("fresh-two");
            await phase("added");
            for (let index = 0; index < 100; ++index) add("burst-" + index, "");
            await phase("burst");
            add("over-one", "");
            await wait(pause);
            add("over-two", "");
            await phase("done");
        })();
    </script></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QQmlEngine engine;
    QQmlComponent blockerComponent(&engine);
    blockerComponent.setData(blockerFakeSource(), QUrl());
    const std::unique_ptr<QObject> blocker(blockerComponent.create());
    QVERIFY2(blocker, qPrintable(blockerComponent.errorString()));
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue(blocker.get())},
        // Three late surveys per document, so the ceiling is reached within
        // the page's own script rather than after a minute of churn.
        {QStringLiteral("lateCosmeticSurveyLimit"), 3},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", page));

    const auto surveys = [&blocker] { return blocker->property("surveys").toList(); };
    const auto names = [](const QVariantMap &survey, const char *field) {
        const auto list = survey.value(QString::fromLatin1(field)).toStringList();
        return QSet<QString>(list.cbegin(), list.cend());
    };
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("repeated"), 15000);
    // A class the first survey saw, and an element with nothing to ask about.
    QCOMPARE(surveys().size(), 1);

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("added"), 15000);
    QCOMPARE(surveys().size(), 2);
    const auto late = surveys().at(1).toMap();
    QCOMPARE(late.value(QStringLiteral("url")).toString(), page.toString());
    QCOMPARE(names(late, "classes"), (QSet<QString> {"fresh-one", "fresh-two"}));
    QCOMPARE(names(late, "ids"), (QSet<QString> {"fresh-bait"}));

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("burst"), 15000);
    QCOMPARE(surveys().size(), 3);
    const auto burst = surveys().at(2).toMap();
    QCOMPARE(names(burst, "classes").size(), 100);
    QVERIFY(names(burst, "classes").contains(QStringLiteral("burst-99")));
    QVERIFY(!names(burst, "classes").contains(QStringLiteral("ad")));

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("done"), 15000);
    // The third late survey is the last one this document gets.
    QCOMPARE(surveys().size(), 4);
    QCOMPARE(names(surveys().at(3).toMap(), "classes"), (QSet<QString> {"over-one"}));

    // A rule change is a fresh survey of the whole document, and it counts
    // from nothing again.
    QVERIFY(QMetaObject::invokeMethod(blocker.get(), "rulesChanged"));
    QTRY_COMPARE_WITH_TIMEOUT(surveys().size(), 5, 15000);
    const auto whole = names(surveys().at(4).toMap(), "classes");
    QVERIFY(whole.contains(QStringLiteral("ad")));
    QVERIFY(whole.contains(QStringLiteral("over-two")));
    QVERIFY(whole.contains(QStringLiteral("burst-99")));
}

// A renderer that ends abnormally is said in the log, so a crash is seen even
// where nothing else looks for it. It does not name the page, so a private
// window's pages stay out of the journal.
void QtEngineContractTest::qtSaysWhenAPagesRendererEnds()
{
    QTemporaryDir root;
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("about:blank"))));
    QTRY_VERIFY(!adapter->property("loading").toBool());
    QSignalSpy failed(adapter.get(), SIGNAL(rendererFailed(QString)));
    QVERIFY(failed.isValid());

    QTest::ignoreMessage(QtWarningMsg,
        QRegularExpression(
            QStringLiteral("^A page's renderer ended: status \\d+, exit code -?\\d+$")));
    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("chrome://crash"))));

    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 15000);
}

// A page may read the rules of the sheet Omaweb writes for it, and reading one
// of them gives that rule a CSSOM wrapper and leaves the others without. Omaweb
// writes the whole sheet again on a rule change, and engines up to 6.140.0-4
// killed the page's renderer there, on the first rule without a wrapper (#994).
// The distribution's engine still does.
void QtEngineContractTest::qtKeepsThePageAliveAsItsSheetIsWrittenAgainAfterItReadOneRule()
{
#if OMAWEB_KNOWN_EXTENSIONS
    PageServer server(R"HTML(<!doctype html><html><body class="ad"><script>
        // Found by its first rule alone, so no other rule of it gets a wrapper.
        const ours = () => document.adoptedStyleSheets.find(sheet =>
            sheet.cssRules.length > 1 && sheet.cssRules[0].selectorText === ".ad");
        const wait = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds));
        (async () => {
            while (!ours()) await wait(20);
            const sheet = ours();
            const read = sheet.cssRules[0];
            document.title = "read";
            while (sheet.cssRules[0] === read) await wait(20);
            document.title = "written again";
        })();
    </script></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QQmlEngine engine;
    // The fake's answer with a second rule: a sheet of one rule leaves no rule
    // unread.
    const QByteArray oneRule = blockerFakeSource();
    const QByteArray twoRules
        = QByteArray(oneRule).replace("return \".ad { display: none !important; }\";",
            "return \".ad { display: none !important; } .ad-two { display: none !important; }\";");
    QVERIFY(twoRules != oneRule);
    QQmlComponent blockerComponent(&engine);
    blockerComponent.setData(twoRules, QUrl());
    const std::unique_ptr<QObject> blocker(blockerComponent.create());
    QVERIFY2(blocker, qPrintable(blockerComponent.errorString()));
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue(blocker.get())},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("read"), 15000);
    QSignalSpy failed(adapter.get(), SIGNAL(rendererFailed(QString)));
    QVERIFY(failed.isValid());

    QVERIFY(QMetaObject::invokeMethod(blocker.get(), "rulesChanged"));

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("written again"), 15000);
    QCOMPARE(failed.count(), 0);
#else
    QSKIP("Only Omaweb's own engine keeps a page's renderer alive as its sheet is written again.");
#endif
}

// A site with a $generichide exception is not surveyed at load, and an
// element it adds afterwards is not asked about either: nothing watches a
// page nothing was asked about.
void QtEngineContractTest::qtSkipsTheLateSurveyOnAGenerichideSite()
{
    PageServer server(R"HTML(<!doctype html><html><body class="ad"><script>
        addEventListener("load", () => {
            setTimeout(() => {
                const element = document.createElement("div");
                element.className = "late-ad";
                element.id = "late-bait";
                document.body.appendChild(element);
                setTimeout(() => { document.title = "done"; }, 400);
            }, 300);
        });
    </script></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QQmlEngine engine;
    QQmlComponent blockerComponent(&engine);
    blockerComponent.setData(blockerFakeSource(), QUrl());
    const std::unique_ptr<QObject> blocker(blockerComponent.create());
    QVERIFY2(blocker, qPrintable(blockerComponent.errorString()));
    QVERIFY(blocker->setProperty("surveyWanted", false));
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue(blocker.get())},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("done"), 15000);
    QCOMPARE(blocker->property("genericRequests").toInt(), 0);
}

// A navigation replaces the document, and the watch and the sheet go with it:
// the new document surveys itself from nothing and is watched from nothing,
// so a name the old document was asked about is asked about again.
void QtEngineContractTest::qtStartsTheWatchOverOnNavigation()
{
    PageServer server(R"HTML(<!doctype html><html><body class="ad"><script>
        const surveyed = () => document.adoptedStyleSheets.some(sheet =>
            Array.from(sheet.cssRules).some(rule => rule.selectorText === ".ad"));
        const arm = () => {
            if (!surveyed()) {
                setTimeout(arm, 20);
                return;
            }
            const element = document.createElement("div");
            element.className = "late";
            document.body.appendChild(element);
        };
        arm();
    </script></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QQmlEngine engine;
    QQmlComponent blockerComponent(&engine);
    blockerComponent.setData(blockerFakeSource(), QUrl());
    const std::unique_ptr<QObject> blocker(blockerComponent.create());
    QVERIFY2(blocker, qPrintable(blockerComponent.errorString()));
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue(blocker.get())},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", page));

    const auto surveys = [&blocker] { return blocker->property("surveys").toList(); };
    const auto classes = [&surveys](int index) {
        const auto list
            = surveys().at(index).toMap().value(QStringLiteral("classes")).toStringList();
        return QSet<QString>(list.cbegin(), list.cend());
    };
    QTRY_COMPARE_WITH_TIMEOUT(surveys().size(), 2, 15000);
    QCOMPARE(classes(0), (QSet<QString> {"ad"}));
    QCOMPARE(classes(1), (QSet<QString> {"late"}));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_COMPARE_WITH_TIMEOUT(surveys().size(), 4, 15000);
    QCOMPARE(classes(2), (QSet<QString> {"ad"}));
    QCOMPARE(classes(3), (QSet<QString> {"late"}));
    QTest::qWait(250);
    QCOMPARE(surveys().size(), 4);
}

// The vendored matcher, fed the operator JSON the pinned parser emits for one
// rule per operator, finds the element the rule names and not the one beside
// it. The JSON is the parser's own, read back from the C interface by
// tst_contentblocker, so a matcher bump that renames an operator fails here
// rather than on a page. The bundle runs in the application world, and the
// page's own world never sees its global.
void QtEngineContractTest::qtMatchesWhatEveryProceduralOperatorNames_data()
{
    QTest::addColumn<QByteArray>("page");
    QTest::addColumn<QString>("selector");
    QTest::addColumn<QStringList>("matches");

    QFile file(QStringLiteral(OMAWEB_PROCEDURAL_RULES_PATH));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto rows = QJsonDocument::fromJson(file.readAll()).array();
    QVERIFY(!rows.isEmpty());
    for (const auto &value : rows) {
        const auto row = value.toObject();
        QStringList matches;
        for (const auto &id : row.value(QStringLiteral("matches")).toArray())
            matches.append(id.toString());
        const QJsonDocument selector(row.value(QStringLiteral("action"))
                .toObject()
                .value(QStringLiteral("selector"))
                .toArray());
        QTest::newRow(qPrintable(row.value(QStringLiteral("name")).toString()))
            << row.value(QStringLiteral("page")).toString().toUtf8()
            << QString::fromUtf8(selector.toJson(QJsonDocument::Compact)) << matches;
    }
}

void QtEngineContractTest::qtMatchesWhatEveryProceduralOperatorNames()
{
    QFETCH(QByteArray, page);
    QFETCH(QString, selector);
    QFETCH(QStringList, matches);

    QFile bundle(QStringLiteral(OMAWEB_PROCEDURAL_FILTERS_PATH));
    QVERIFY(bundle.open(QIODevice::ReadOnly));
    const auto matcher = QString::fromUtf8(bundle.readAll());

    PageServer server("<!doctype html><html><body>" + page + "</body></html>");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QWebEngineProfile profile;
    QWebEnginePage webPage(&profile);
    QSignalSpy loaded(&webPage, &QWebEnginePage::loadFinished);
    webPage.load(
        QUrl(QStringLiteral("http://127.0.0.1:%1/procedural.html").arg(server.serverPort())));
    QTRY_COMPARE_WITH_TIMEOUT(loaded.size(), 1, 15000);
    QVERIFY(loaded.first().first().toBool());

    const auto evaluate = [&webPage](const QString &script, quint32 world) {
        std::optional<QVariant> result;
        webPage.runJavaScript(script, world, [&result](const QVariant &value) { result = value; });
        if (!QTest::qWaitFor([&result] { return result.has_value(); }, 5000))
            return QVariant(QStringLiteral("no answer"));
        return *result;
    };
    evaluate(matcher, QWebEngineScript::ApplicationWorld);
    QCOMPARE(evaluate(QStringLiteral("typeof omawebProceduralFilters"),
                 QWebEngineScript::ApplicationWorld)
                 .toString(),
        QStringLiteral("object"));
    QCOMPARE(evaluate(QStringLiteral("typeof omawebProceduralFilters"), QWebEngineScript::MainWorld)
                 .toString(),
        QStringLiteral("undefined"));

    const auto found
        = evaluate(QStringLiteral("(() => {"
                                  "  const filters = omawebProceduralFilters;"
                                  "  const compiled = filters.compileProceduralSelector(%1);"
                                  "  return filters.applyCompiledSelector(compiled)"
                                  "      .map(element => element.id);"
                                  "})()")
                       .arg(selector),
            QWebEngineScript::ApplicationWorld);
    QCOMPARE(found.toStringList(), matches);
}

namespace {

// A Qt view on a real content blocker holding `rules`, in a window of its
// own. The members are declared in the order they have to go away in
// reverse: the view before the blocker it asks.
struct ProceduralFilteringView {
    QTemporaryDir root;
    std::unique_ptr<omaweb::ContentBlocker> blocker;
    QQmlEngine engine;
    std::unique_ptr<QObject> adapter;
    QQuickWindow window;

    explicit ProceduralFilteringView(const QString &rules)
    {
        blocker = std::make_unique<omaweb::ContentBlocker>(
            root.path(), omaweb::ContentBlocker::DefaultLists::None);
        blocker->setUserRules(rules);
        if (!QTest::qWaitFor([this] { return !blocker->compiling(); }, 5000))
            qWarning() << "The rules did not compile in time";
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        adapter.reset(component.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
            {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(blocker.get())},
        }));
        if (!adapter)
            qWarning() << component.errorString();
        else
            qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
        window.show();
    }

    ~ProceduralFilteringView()
    {
        adapter.reset();
        blocker.reset();
    }

    QString title() const { return adapter->property("pageTitle").toString(); }
};

// What the page's own world sees of an element: gone, or shown or hidden,
// with the outline a `:style()` rule gives it and the attribute and class
// the removal rules take away.
const QByteArray proceduralStateScript(R"JS(
        const read = id => {
            const element = document.getElementById(id);
            if (!element) return "gone";
            const style = getComputedStyle(element);
            return [style.display === "none" ? "hidden" : "shown",
                    style.outlineStyle === "solid" ? "styled" : "",
                    element.hasAttribute("data-track") ? "tracked" : "",
                    element.classList.contains("promo") ? "promo" : ""]
                .filter(Boolean).join(" ");
        };
    )JS");

} // namespace

// Each operator and action the pinned parser reads, through Content blocking
// and the view to the page: the element the rule names is hidden, restyled,
// removed or stripped, and the one beside it is left as it was.
void QtEngineContractTest::qtAppliesEveryProceduralOperatorAndAction_data()
{
    QTest::addColumn<QString>("rule");
    QTest::addColumn<QByteArray>("page");
    QTest::addColumn<QString>("expected");

    QFile file(QStringLiteral(OMAWEB_PROCEDURAL_RULES_PATH));
    QVERIFY(file.open(QIODevice::ReadOnly));
    for (const auto &value : QJsonDocument::fromJson(file.readAll()).array()) {
        const auto row = value.toObject();
        const auto action = row.value(QStringLiteral("action"))
                                .toObject()
                                .value(QStringLiteral("action"))
                                .toObject()
                                .value(QStringLiteral("type"))
                                .toString();
        const bool matches = !row.value(QStringLiteral("matches")).toArray().isEmpty();
        QString expected;
        if (!matches)
            expected = QStringLiteral("gone|shown");
        else if (action.isEmpty())
            expected = QStringLiteral("hidden|shown");
        else if (action == QStringLiteral("remove"))
            expected = QStringLiteral("gone|shown");
        else if (action == QStringLiteral("style"))
            expected = QStringLiteral("shown styled|shown");
        else if (action == QStringLiteral("remove-attr"))
            expected = QStringLiteral("shown|shown tracked");
        else if (action == QStringLiteral("remove-class"))
            expected = QStringLiteral("shown|shown promo");
        QTest::newRow(qPrintable(row.value(QStringLiteral("name")).toString()))
            << row.value(QStringLiteral("rule")).toString()
            << row.value(QStringLiteral("page")).toString().toUtf8() << expected;
    }
}

void QtEngineContractTest::qtAppliesEveryProceduralOperatorAndAction()
{
    QFETCH(QString, rule);
    QFETCH(QByteArray, page);
    QFETCH(QString, expected);

    PageServer server(
        "<!doctype html><html><body>" + page + "<script>" + proceduralStateScript + R"JS(
            const report = () => {
                document.title = read("match") + "|" + read("miss");
                requestAnimationFrame(report);
            };
            report();
        </script></body></html>)JS");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(rule);
    QVERIFY(view.adapter);
    QVERIFY(view.adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/procedural.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), expected, 15000);
}

// A matching element the page adds after load is handled within the watch's
// interval: a feed that pages in more cards gets its sponsored ones hidden as
// they arrive, not at the next navigation.
void QtEngineContractTest::qtAppliesProceduralRulesToWhatThePageAddsLater()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <div class="card" id="first">Sponsored</div>
        <script>
            addEventListener("load", () => setTimeout(() => {
                const card = document.createElement("div");
                card.className = "card";
                card.textContent = "Sponsored later";
                const added = performance.now();
                new MutationObserver(() => {
                    if (getComputedStyle(card).display === "none" && !document.title)
                        document.title = "late:" + Math.ceil(performance.now() - added);
                }).observe(card, { attributes: true });
                document.body.append(card);
            }, 500));
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(QStringLiteral("127.0.0.1##.card:has-text(Sponsored)"));
    QVERIFY(view.adapter);
    QVERIFY(view.adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/late.html").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(view.title().startsWith(QStringLiteral("late:")), 15000);
    const int latency = view.title().section(':', 1).toInt();
    QVERIFY2(latency <= 100, qPrintable(view.title()));
}

// A text or attribute change after load re-runs the rules it can make match,
// and no others. The page takes the hide off the element a tree rule hid, which
// only a re-run of that rule would put back, and then makes the card match.
void QtEngineContractTest::qtRerunsOnlyTheProceduralRulesAChangeCanAffect_data()
{
    QTest::addColumn<QString>("rule");
    QTest::addColumn<QByteArray>("change");
    QTest::newRow("text") << QStringLiteral("127.0.0.1##.card:has-text(Sponsored)")
                          << QByteArray("card.firstChild.data = 'Sponsored';");
    QTest::newRow("attribute") << QStringLiteral(
        R"(127.0.0.1##.card:matches-attr("data-kind"="promo"))")
                               << QByteArray("card.setAttribute('data-kind', 'promo');");
}

void QtEngineContractTest::qtRerunsOnlyTheProceduralRulesAChangeCanAffect()
{
    QFETCH(QString, rule);
    QFETCH(QByteArray, change);
    PageServer server("<!doctype html><html><body>"
                      "<div class=\"fixed\" id=\"fixed\">Fixed</div>"
                      "<div class=\"card\" id=\"card\">News</div><script>"
        + proceduralStateScript + R"JS(
            addEventListener("load", () => {
                const fixed = document.getElementById("fixed");
                const card = document.getElementById("card");
                const unhide = () => {
                    if (getComputedStyle(fixed).display !== "none") return setTimeout(unhide, 20);
                    for (const name of fixed.getAttributeNames())
                        if (name !== "id" && name !== "class") fixed.removeAttribute(name);
                    setTimeout(() => {
                        )JS"
        + change + R"JS(
                        setTimeout(() => {
                            document.title = read("card") + "|" + read("fixed");
                        }, 400);
                    }, 300);
                };
                unhide();
            });
        </script></body></html>)JS");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(rule + QStringLiteral("\n127.0.0.1##.fixed:matches-path(/page)"));
    QVERIFY(view.adapter);
    QVERIFY(view.adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("hidden|shown"), 15000);
}

// A site switched off with its page open gets back what the rules hid,
// restyled and stripped, without a reload, and no element keeps the marker a
// hide or a style set. What `:remove()` took out stays out until the page
// loads again. Switching the site back on applies the rules again.
void QtEngineContractTest::qtUndoesProceduralRulesWhenTheSiteIsSwitchedOff()
{
    PageServer server("<!doctype html><html><body>"
                      "<div class=\"card promo\" id=\"hide\" data-track=\"1\">Hide</div>"
                      "<div class=\"card\" id=\"style\">Style</div>"
                      "<div class=\"card\" id=\"remove\">Remove</div><script>"
        + proceduralStateScript + R"JS(
            const marked = () => Array.from(document.body.querySelectorAll("*")).some(element =>
                element.getAttributeNames().some(name =>
                    !["id", "class", "data-track"].includes(name))) ? "|marked" : "";
            const report = () => {
                document.title = read("hide") + "|" + read("style") + "|" + read("remove")
                    + marked();
                requestAnimationFrame(report);
            };
            report();
        </script></body></html>)JS");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(
        QStringLiteral("127.0.0.1##.card:has-text(Hide)\n"
                       "127.0.0.1##.card:has-text(Style):style(outline: 3px solid red !important)\n"
                       "127.0.0.1##.card:has-text(Remove):remove()\n"
                       "127.0.0.1##.card:remove-attr(data-track)\n"
                       "127.0.0.1##.card:remove-class(promo)"));
    QVERIFY(view.adapter);
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(view.adapter->setProperty("currentUrl", page));
    const QString applied = QStringLiteral("hidden|shown styled|gone|marked");
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), applied, 15000);

    view.blocker->setSiteEnabled(page, false);
    QTRY_COMPARE_WITH_TIMEOUT(
        view.title(), QStringLiteral("shown tracked promo|shown|gone"), 15000);
    view.blocker->setSiteEnabled(page, true);
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), applied, 15000);
}

// The procedural rules start before the page's load is over, and a site
// switched off in between is undone when the load ends, whether the page
// finished or the reader stopped it. The page's image is held, so the load
// stays open until the test lets it end.
void QtEngineContractTest::qtUndoesProceduralRulesSwitchedOffWhileThePageLoads_data()
{
    QTest::addColumn<bool>("stopped");
    QTest::newRow("finished") << false;
    QTest::newRow("stopped") << true;
}

void QtEngineContractTest::qtUndoesProceduralRulesSwitchedOffWhileThePageLoads()
{
    QFETCH(bool, stopped);
    HeldServer held;
    QVERIFY(held.listen(QHostAddress::LocalHost));
    PageServer server("<!doctype html><html><body>"
                      "<div class=\"card\" id=\"hide\">Hide</div><img src=\"http://127.0.0.1:"
        + QByteArray::number(held.serverPort()) + "/held.gif\"><script>" + proceduralStateScript
        + R"JS(
            const report = () => {
                document.title = read("hide");
                requestAnimationFrame(report);
            };
            report();
        </script></body></html>)JS");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(QStringLiteral("127.0.0.1##.card:has-text(Hide)"));
    QVERIFY(view.adapter);
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(view.adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("hidden"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(held.hasPendingConnections(), 15000);
    QVERIFY(view.adapter->property("loading").toBool());

    view.blocker->setSiteEnabled(page, false);
    if (stopped) {
        QVERIFY(QMetaObject::invokeMethod(view.adapter.get(), "stopLoading"));
    } else {
        held.release();
    }
    QTRY_VERIFY_WITH_TIMEOUT(!view.adapter->property("loading").toBool(), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("shown"), 15000);
    held.release();
}

// A page on 127.0.0.1 holding a frame from localhost, each with a card and
// each reporting whether it is shown: the page's in the title, before the
// frame's.
static QByteArray framedCardPage()
{
    return "<!doctype html><html><body>"
           "<div class=\"card\" id=\"match\">Sponsored</div><script>"
        + proceduralStateScript + R"JS(
            if (window === top) {
                let inner = "";
                addEventListener("message", event => { inner = String(event.data); });
                const frame = document.createElement("iframe");
                frame.src = "http://localhost:" + location.port + "/frame.html";
                document.body.appendChild(frame);
                const report = () => {
                    document.title = read("match") + "|" + inner;
                    requestAnimationFrame(report);
                };
                report();
            } else {
                const tell = () => {
                    parent.postMessage(read("match"), "*");
                    setTimeout(tell, 50);
                };
                tell();
            }
        </script></body></html>)JS";
}

// A subframe from another site gets the rules of its own address, not the
// page's: each loopback name is its own site, and a rule is written against
// one of them.
void QtEngineContractTest::qtAppliesTheProceduralRulesOfEachFramesOwnAddress_data()
{
    QTest::addColumn<QString>("rule");
    QTest::addColumn<QString>("expected");
    QTest::newRow("the-page's-site")
        << QStringLiteral("127.0.0.1##.card:has-text(Sponsored)") << QStringLiteral("hidden|shown");
    QTest::newRow("the-frame's-site")
        << QStringLiteral("localhost##.card:has-text(Sponsored)") << QStringLiteral("shown|hidden");
}

void QtEngineContractTest::qtAppliesTheProceduralRulesOfEachFramesOwnAddress()
{
    QFETCH(QString, rule);
    QFETCH(QString, expected);
    PageServer server(framedCardPage());
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(rule);
    QVERIFY(view.adapter);
    QVERIFY(view.adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), expected, 15000);
}

// The page's site decides whether a frame's rules apply, as it does for the
// frame's requests: switching it off undoes the rules a frame from another
// site was given, though that site is still on.
void QtEngineContractTest::qtUndoesAFramesProceduralRulesWhenThePagesSiteIsSwitchedOff()
{
    PageServer server(framedCardPage());
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(QStringLiteral("localhost##.card:has-text(Sponsored)"));
    QVERIFY(view.adapter);
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(view.adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("shown|hidden"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!view.adapter->property("loading").toBool(), 15000);

    view.blocker->setSiteEnabled(page, false);
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("shown|shown"), 15000);
}

// The same holds for the generic cosmetic rules a frame's survey is answered
// with: the page's site switched off takes them back in every frame.
void QtEngineContractTest::qtUndoesAFramesGenericCosmeticRulesWhenThePagesSiteIsSwitchedOff()
{
    PageServer server(framedCardPage());
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(QStringLiteral("##.card"));
    QVERIFY(view.adapter);
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(view.adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("hidden|hidden"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!view.adapter->property("loading").toBool(), 15000);

    view.blocker->setSiteEnabled(page, false);
    QTRY_COMPARE_WITH_TIMEOUT(view.title(), QStringLiteral("shown|shown"), 15000);
}

// The page shares the DOM with the applier and nothing else: it cannot read
// the applier's state or the matcher from its own world, and the attribute a
// hide sets is named afresh for each document, so no fixed name finds it.
void QtEngineContractTest::qtKeepsTheProceduralApplierOutOfThePagesReach()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <div class="card" id="match">Sponsored</div>
        <script>
            const report = () => {
                const names = document.getElementById("match").getAttributeNames()
                    .filter(name => name !== "id" && name !== "class");
                document.title = typeof globalThis.__omawebProcedural + "|"
                    + typeof globalThis.omawebProceduralFilters + "|" + names.join(",")
                    + location.search;
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ProceduralFilteringView view(QStringLiteral("127.0.0.1##.card:has-text(Sponsored)"));
    QVERIFY(view.adapter);
    QStringList markers;
    for (int load = 1; load <= 2; ++load) {
        QVERIFY(view.adapter->setProperty("currentUrl",
            QUrl(QStringLiteral("http://127.0.0.1:%1/page.html?load=%2")
                    .arg(server.serverPort())
                    .arg(load))));
        const QRegularExpression reached(
            QStringLiteral("^undefined\\|undefined\\|([a-z0-9]+)\\?load=%1$").arg(load));
        QTRY_VERIFY_WITH_TIMEOUT(reached.match(view.title()).hasMatch(), 15000);
        markers.append(reached.match(view.title()).captured(1));
    }
    QVERIFY(markers.first() != markers.last());
}

// A `##+js(...)` rule is worth something only if its scriptlet has already run
// when the page's own first script does: neutralising an anti-adblock check
// after the check ran changes nothing. The page reports what it saw, so the
// assertion is about ordering rather than about the value eventually arriving.
void QtEngineContractTest::qtRunsScriptletsBeforeThePageRuns()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>document.title = String(window.omawebScriptletRan);</script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(
        QStringLiteral("127.0.0.1##+js(set-constant, omawebScriptletRan, true)"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("true"), 15000);

    // A scriptlet is list-named code running in the page, so a site the user
    // turned blocking off for runs none of it, and a site turned back on runs
    // it before the page's first script again. A reload is the document that
    // used to run the scriptlet of the page before it, so the site is turned
    // off and on by turns across twenty reloads.
    for (int reload = 1; reload <= 20; ++reload) {
        const bool enabled = reload % 2 == 0;
        contentBlocker.setSiteEnabled(pageUrl, enabled);
        QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
        QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
            enabled ? QStringLiteral("true") : QStringLiteral("undefined"), 15000);
    }
}

// The shell's palette reaches a page as custom properties on its root, and
// only a page whose markup asks for it: which theme the reader runs is a fact
// about them, so a page that has not asked reads nothing. The page that asks
// reads it before its own script runs, under a policy that refuses inline
// style, and reads the change when the theme changes without a reload.
void QtEngineContractTest::qtHandsThePaletteOnlyToAPageThatAsks_data()
{
    QTest::addColumn<QByteArray>("head");
    QTest::addColumn<QString>("first");
    QTest::addColumn<QString>("changed");
    QTest::newRow("asked") << QByteArray(R"HTML(<meta name="omaweb-palette" content="follow">)HTML")
                           << QStringLiteral("rgb(16 16 32)|rgb(1 2 3)|rgb(200 200 200)")
                           << QStringLiteral("rgb(255 255 255)|rgb(1 2 3)|rgb(200 200 200)");
    QTest::newRow("silent") << QByteArray() << QStringLiteral("||") << QStringLiteral("||");
}

void QtEngineContractTest::qtHandsThePaletteOnlyToAPageThatAsks()
{
    QFETCH(QByteArray, head);
    QFETCH(QString, first);
    QFETCH(QString, changed);
    const QByteArray body(R"HTML(<!doctype html><html><head>
        <meta http-equiv="Content-Security-Policy"
              content="default-src 'self'; script-src 'unsafe-inline'">
        HEAD
        </head><body>
        <script>
            const read = () => {
                const style = getComputedStyle(document.documentElement);
                return ["bg", "accent", "muted"]
                    .map(role => style.getPropertyValue("--omaweb-" + role).trim())
                    .join("|");
            };
            const first = read();
            const report = () => {
                document.title = first + "#" + read();
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    PageServer server(QByteArray(body).replace("HEAD", head));
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    // Strings as the shell's palette names them, and a role the shell has no
    // colour for, which the page is not handed.
    const QVariantMap palette {
        {QStringLiteral("bg"), QStringLiteral("#101020")},
        {QStringLiteral("accent"), QStringLiteral("#010203")},
        {QStringLiteral("muted"), QStringLiteral("#c8c8c8")},
        {QStringLiteral("fg"), QString()},
    };
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("pagePalette"), palette},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), first + "#" + first, 15000);

    auto repainted = palette;
    repainted.insert(QStringLiteral("bg"), QStringLiteral("#ffffff"));
    QVERIFY(adapter->setProperty("pagePalette", repainted));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), first + "#" + changed, 15000);
}

// The shell draws the bar the document scrolls in, so the engine's is hidden,
// and only that one: a box inside the page keeps the bar the page styled for
// it (#742).
void QtEngineContractTest::qtLeavesTheBarsInsideAPageToThePage()
{
    PageServer server(R"HTML(<!doctype html><html><head><style>
            #panel { width: 200px; height: 100px; overflow-y: scroll; }
            #panel::-webkit-scrollbar { width: 30px; }
        </style></head><body style="margin:0">
        <div id="panel"><div style="height:1000px"></div></div>
        <div style="height:3000px"></div>
        <script>
            const report = () => {
                const panel = document.getElementById("panel");
                document.title = (innerWidth - document.documentElement.clientWidth) + "|"
                    + (panel.offsetWidth - panel.clientWidth);
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("0|30"), 15000);
}

// A document's load can end before its first paint: a page that reveals itself
// late, or whose first frame waits on the compositor. The shell takes the page
// to have painted when the page says so, and a document the paint script reached
// is not taken to have painted at the end of its load: the road a new tab shows
// until its page has painted would end a frame or more too early.
void QtEngineContractTest::qtWaitsForThePaintReportAfterTheLoad()
{
    PageServer server(R"HTML(<!doctype html>
        <html style="display:none"><title>late</title><body style="background:#123">
        <script>setTimeout(() => { document.documentElement.style.display = "block"; }, 1500);
        </script></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(320, 240);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(320, 240));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("late"), 15000);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);

    // The load is over and nothing has painted.
    QTest::qWait(250);
    QVERIFY(!adapter->property("documentPainted").toBool());

    // Once the page reveals itself and paints.
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("documentPainted").toBool(), 15000);
}

// A page is written against the white canvas every browser gives it, and the
// view's own colour under the page is the theme's, held constant: changing it
// after the page's first frame was shown as a white frame with nothing of the
// page on it. So the page script gives the document the white itself, in the
// page's own frames, and only where the page set no ground of its own: html and
// body both transparent, and not a page that chose a dark canvas. A page that
// sets only the body's background keeps it spreading to the canvas, a page that
// sets the root's is left alone, and a frame inside a page is not the page. A
// ground the page drops or sets once it has drawn is followed (#720).
void QtEngineContractTest::qtGivesAPageWithNoBackgroundAWhiteGroundOfItsOwn()
{
    const QString report = QStringLiteral(R"JS(
        addEventListener("load", () => setTimeout(() => {
            const of = (element) => getComputedStyle(element).backgroundColor;
            document.title = "ground:" + of(document.documentElement) + "|" + of(document.body);
        }, 700));)JS");
    const auto groundOf = [&](const QString &html, const QString &expectedTitlePrefix) {
        PageServer server(html.toUtf8());
        if (!server.listen(QHostAddress::LocalHost))
            return QString();
        QTemporaryDir root;
        QQmlEngine engine;
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        const QColor theme(QStringLiteral("#123456"));
        const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
            {QStringLiteral("pageBackgroundColor"), theme},
        }));
        if (!adapter)
            return QString();
        auto *view = qobject_cast<QQuickItem *>(adapter.get());
        QQuickWindow window;
        window.resize(320, 240);
        view->setParentItem(window.contentItem());
        view->setSize(QSizeF(320, 240));
        window.show();
        auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
        adapter->setProperty("currentUrl",
            QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort())));
        QElapsedTimer waited;
        waited.start();
        while (!adapter->property("pageTitle").toString().startsWith(expectedTitlePrefix)
            && waited.elapsed() < 15000)
            QTest::qWait(50);
        // The view's own colour is the theme's for the page's whole life.
        if (webView->property("backgroundColor").value<QColor>() != theme)
            return QStringLiteral("the view's colour changed");
        return adapter->property("pageTitle").toString();
    };
    const QString script = QStringLiteral("<script>") + report + QStringLiteral("</script>");

    // Nothing set: the root is given the white.
    QCOMPARE(groundOf(QStringLiteral("<!doctype html><title>t</title><body><p>bare</p>") + script,
                 QStringLiteral("ground:")),
        QStringLiteral("ground:rgb(255, 255, 255)|rgba(0, 0, 0, 0)"));
    // Only the body set: its background still spreads to the canvas.
    QCOMPARE(groundOf(QStringLiteral("<!doctype html><title>t</title>"
                                     "<body style=\"background:#123456\"><p>body</p>")
                     + script,
                 QStringLiteral("ground:")),
        QStringLiteral("ground:rgba(0, 0, 0, 0)|rgb(18, 52, 86)"));
    // The root set: left alone.
    QCOMPARE(groundOf(QStringLiteral("<!doctype html><title>t</title>"
                                     "<html style=\"background:#654321\"><body><p>root</p>")
                     + script,
                 QStringLiteral("ground:")),
        QStringLiteral("ground:rgb(101, 67, 33)|rgba(0, 0, 0, 0)"));
    // A ground the page drops once it has drawn, as a loading body does, leaves
    // its sides beside a centred column bare: the root is given the white then,
    // and keeps it while the page goes on changing its body.
    const QString afterLoad = QStringLiteral(
        "<script>addEventListener('load', () => setTimeout(() => {%1}, 200));</script>");
    QCOMPARE(groundOf(QStringLiteral("<!doctype html><title>t</title>"
                                     "<style>.loading { background: #f3f2f1; }</style>"
                                     "<body class=\"loading\" style=\"margin:0\">"
                                     "<main style=\"max-width:200px;margin:0 auto;"
                                     "background:white\">apps</main>")
                     + afterLoad.arg(QStringLiteral(
                         "document.body.classList.remove('loading');"
                         " setTimeout(() => document.body.style.cursor = 'grab', 100)"))
                     + script,
                 QStringLiteral("ground:")),
        QStringLiteral("ground:rgb(255, 255, 255)|rgba(0, 0, 0, 0)"));
    // A ground the page sets once it has drawn is its own: the body's spreads
    // to the canvas, however it arrives, and a dark canvas the root asks for is
    // the page's.
    const auto bareThen = [&](const QString &change) {
        return groundOf(QStringLiteral("<!doctype html><title>t</title><body><p>bare</p>")
                + afterLoad.arg(change) + script,
            QStringLiteral("ground:"));
    };
    QCOMPARE(bareThen(QStringLiteral("document.body.style.background = '#123456'")),
        QStringLiteral("ground:rgba(0, 0, 0, 0)|rgb(18, 52, 86)"));
    QCOMPARE(bareThen(QStringLiteral(
                 "document.head.append(Object.assign(document.createElement('style'),"
                 " {textContent: 'body { background: #123456; }'}))")),
        QStringLiteral("ground:rgba(0, 0, 0, 0)|rgb(18, 52, 86)"));
    QCOMPARE(
        bareThen(QStringLiteral("document.head.append(Object.assign(document.createElement('link'),"
                                " {rel: 'stylesheet', href: URL.createObjectURL(new Blob("
                                "['body { background: #123456; }'], {type: 'text/css'}))}))")),
        QStringLiteral("ground:rgba(0, 0, 0, 0)|rgb(18, 52, 86)"));
    QCOMPARE(
        groundOf(QStringLiteral("<!doctype html><title>t</title>"
                                "<style>[data-theme=dark] body { background: #123456; }</style>"
                                "<body><p>themed</p>")
                + afterLoad.arg(QStringLiteral("document.documentElement.dataset.theme = 'dark'"))
                + script,
            QStringLiteral("ground:")),
        QStringLiteral("ground:rgba(0, 0, 0, 0)|rgb(18, 52, 86)"));
    QCOMPARE(bareThen(QStringLiteral("document.documentElement.style.colorScheme = 'dark'")),
        QStringLiteral("ground:rgba(0, 0, 0, 0)|rgba(0, 0, 0, 0)"));
    // A frame inside the page is not the page: it stays as it was written.
    QCOMPARE(groundOf(QStringLiteral("<!doctype html><title>t</title><body><iframe srcdoc=\""
                                     "&lt;script&gt;addEventListener('load',()=&gt;"
                                     "parent.document.title='frame:'+getComputedStyle("
                                     "document.documentElement).backgroundColor)"
                                     "&lt;/script&gt;\"></iframe>"),
                 QStringLiteral("frame:")),
        QStringLiteral("frame:rgba(0, 0, 0, 0)"));
}

// A window the page asks for comes from somewhere on the page, and the request
// does not say where, so the adapter reports where the page was last pressed:
// the link or control under the click, in the view's own coordinates, and so
// through the zoom. A click the page synthesised has no point and names the
// element as well. Content blocking is on for the page, because installing its
// script once replaced the whole collection and took every later script with
// it: a report that survives the blocker is one that will be there in use.
void QtEngineContractTest::qtReportsWhereThePageWasPressed()
{
    PageServer server(R"HTML(<!doctype html><html><body style="margin:0">
        <a id="link" href="#pressed"
           style="position:absolute;left:30px;top:50px;width:100px;height:20px;display:block">x</a>
        <script>
            addEventListener("load", () => setTimeout(() => {
                document.getElementById("link").click();
                document.title = "pressed";
            }, 50));
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("127.0.0.1##.nothing-here"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QCOMPARE(adapter->property("pressOrigin").toRectF(), QRectF());
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "setZoomFactor", Q_ARG(QVariant, 2.0)));
    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("pressed"), 15000);

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pressOrigin").toRectF(), QRectF(60, 100, 200, 40), 5000);

    // A press on the page being left says nothing about the next page.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pressOrigin").toRectF(), QRectF(), 15000);
}

namespace {

// A page of fields for form history, each placed where its report can be
// checked, and a form that submits to nowhere so the document stays.
const QByteArray formHistoryPage = R"HTML(<!doctype html><html><head><title>ready</title></head>
    <body style="margin:0">
    <form id="kept" onsubmit="event.preventDefault(); document.title = 'submitted'">
        <input id="city" name="city"
               style="position:absolute;left:20px;top:40px;width:200px;height:24px;box-sizing:border-box">
        <input id="q" type="search" name="q">
        <input id="phone" type="tel" autocomplete="tel" name="phone">
        <input data-field="nameless">
        <input id="pin" type="password" name="pin">
        <input id="off" name="off" autocomplete="off">
        <input id="payment" name="number" autocomplete="cc-number">
        <input id="cardnumber" name="cardnumber">
        <input id="code" name="code" autocomplete="one-time-code">
        <input id="box" type="checkbox" name="box" checked>
        <input id="prefilled" name="prefilled" value="from the server">
        <input id="scripted" name="scripted">
        <textarea id="notes" name="notes"></textarea>
        <button>Send</button>
    </form>
    <form id="unkept" autocomplete="off" onsubmit="event.preventDefault()">
        <input id="secret" name="secret">
        <input id="allowed" name="allowed" autocomplete="email">
    </form>
    </body></html>)HTML";

struct FormHistoryView {
    QTemporaryDir root;
    QQmlEngine engine;
    std::unique_ptr<QObject> adapter;
    QQuickWindow window;
    QObject *webView = nullptr;

    bool load(const QVariantMap &extra = {}, const QByteArray &html = formHistoryPage)
    {
        QFile page(root.filePath(QStringLiteral("form.html")));
        if (!page.open(QIODevice::WriteOnly) || page.write(html) != html.size())
            return false;
        page.close();
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        QVariantMap properties = extra;
        properties.insert(QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile")));
        adapter.reset(component.createWithInitialProperties(properties));
        if (!adapter) {
            qWarning() << component.errorString();
            return false;
        }
        window.resize(640, 480);
        auto *view = qobject_cast<QQuickItem *>(adapter.get());
        view->setParentItem(window.contentItem());
        view->setSize(QSizeF(640, 480));
        window.show();
        window.requestActivate();
        webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
        return webView && adapter->setProperty("currentUrl", QUrl::fromLocalFile(page.fileName()));
    }

    void run(const QString &script)
    {
        QMetaObject::invokeMethod(webView, "runJavaScript", Q_ARG(QString, script));
    }

    static QString fieldSelector(const QString &id)
    {
        return QStringLiteral("#%1, [data-field=%1]").arg(id);
    }

    // Focuses a field afresh, as the reader's Tab would.
    void focus(const QString &id)
    {
        run(QStringLiteral("document.activeElement && document.activeElement.blur();"
                           "document.querySelector('%1').focus();")
                .arg(fieldSelector(id)));
    }

    // Keys the reader presses, which is what makes a value theirs.
    void type(const QString &text)
    {
        for (const auto character : text) {
            QTest::keyClick(&window, character.toLatin1());
        }
    }

    QVariantMap field() const { return adapter->property("formField").toMap(); }

    int reads = 0;

    // What a page expression comes to, read back through the page's title.
    QJsonValue read(const QString &expression)
    {
        // The title holds whatever was last written there until the script
        // runs, so each read is numbered.
        ++reads;
        run(QStringLiteral("document.title = JSON.stringify({read: %1, value: %2});")
                .arg(QString::number(reads), expression));
        QJsonObject answer;
        static_cast<void>(QTest::qWaitFor(
            [&] {
                answer = QJsonDocument::fromJson(adapter->property("pageTitle").toString().toUtf8())
                             .object();
                return answer.value(QStringLiteral("read")).toInt() == reads;
            },
            5000));
        return answer.value(QStringLiteral("value"));
    }

    // What the page holds in each field, by id.
    QVariantMap values(const QString &selector)
    {
        return read(QStringLiteral("Object.fromEntries([...document.querySelectorAll('%1')]"
                                   ".map(e => [e.id || e.dataset.field, e.value]))")
                        .arg(selector))
            .toObject()
            .toVariantMap();
    }

    // Types into an empty field and waits until it holds the text. A script
    // reaches the page by one way and keys by another, and either can overtake
    // the other: keys pressed before the focus lands, or still on their way when
    // the next field is focused, end up in another field (#701). So the focus
    // is read back before the keys, and the value after them. The focus is read
    // from the page rather than from field(), which reports only a field form
    // history may keep.
    bool typeInto(const QString &id, const QString &text)
    {
        focus(id);
        if (!read(QStringLiteral("document.activeElement === document.querySelector('%1')")
                      .arg(fieldSelector(id)))
                .toBool()) {
            return false;
        }
        type(text);
        return QTest::qWaitFor(
            [&] { return values(fieldSelector(id)).value(id).toString() == text; }, 5000);
    }
};

} // namespace

// The page says which field has the keyboard only for a field whose value
// form history may keep: a text field with a name, which the page has not
// marked as a password, a card field, a one-time code, or not to be
// remembered. What it reports is in the view's own units, zoom and all.
void QtEngineContractTest::qtReportsOnlyAFieldFormHistoryMayKeep()
{
    FormHistoryView form;
    QVERIFY(form.load());
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "setZoomFactor", Q_ARG(QVariant, 2.0)));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    QSignalSpy submitted(form.adapter.get(), SIGNAL(formSubmitted(QVariant)));
    QVERIFY(submitted.isValid());

    // The report script arrives with the finished document, which nothing
    // the view exposes announces, so the first focus is offered until heard.
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (form.field().isEmpty()) {
            form.focus(QStringLiteral("city"));
        }
        return !form.field().isEmpty();
    }()),
        15000);
    QCOMPARE(form.field().value(QStringLiteral("name")).toString(), QStringLiteral("city"));
    QCOMPARE(form.field().value(QStringLiteral("x")).toReal(), 40.0);
    QCOMPARE(form.field().value(QStringLiteral("y")).toReal(), 80.0);
    QCOMPARE(form.field().value(QStringLiteral("width")).toReal(), 400.0);
    QCOMPARE(form.field().value(QStringLiteral("height")).toReal(), 48.0);

    form.run(QStringLiteral("document.getElementById('city').value = 'Ou';"
                            "document.getElementById('city').dispatchEvent("
                            "new InputEvent('input', {bubbles: true}));"));
    QTRY_COMPARE(form.field().value(QStringLiteral("value")).toString(), QStringLiteral("Ou"));

    for (const auto &kept :
        {QStringLiteral("q"), QStringLiteral("phone"), QStringLiteral("allowed")}) {
        form.focus(kept);
        QTRY_COMPARE(form.field().value(QStringLiteral("name")).toString(), kept);
    }
    for (const auto &unkept : {QStringLiteral("nameless"), QStringLiteral("pin"),
             QStringLiteral("off"), QStringLiteral("cardnumber"), QStringLiteral("code"),
             QStringLiteral("box"), QStringLiteral("notes"), QStringLiteral("secret")}) {
        form.focus(QStringLiteral("city"));
        QTRY_COMPARE(form.field().value(QStringLiteral("name")).toString(), QStringLiteral("city"));
        form.focus(unkept);
        QTRY_VERIFY2(form.field().isEmpty(), qPrintable(unkept));
    }
    // A card field is reported, so a press can offer the saved cards, but
    // with nothing form history could keep and nothing of what it holds.
    form.focus(QStringLiteral("city"));
    QTRY_COMPARE(form.field().value(QStringLiteral("name")).toString(), QStringLiteral("city"));
    form.focus(QStringLiteral("payment"));
    QTRY_VERIFY(form.field().value(QStringLiteral("name")).toString().isEmpty());
    QCOMPARE(form.field().value(QStringLiteral("value")).toString(), QString());
    QCOMPARE(form.field().value(QStringLiteral("card")).toString(), QString());

    // Submitting reports the fields that may be kept and have a value, and
    // none of the others whatever they hold.
    // Only what the reader typed counts: a value the page wrote itself, or
    // sent prefilled, is not theirs.
    form.run(QStringLiteral("document.getElementById('city').value = '';"));
    for (const auto &[id, text] : std::initializer_list<std::pair<QString, QString>> {
             {QStringLiteral("city"), QStringLiteral("Oulu")},
             {QStringLiteral("q"), QStringLiteral("night radio")},
             {QStringLiteral("phone"), QStringLiteral("040 123")},
             {QStringLiteral("pin"), QStringLiteral("hunter2")},
             {QStringLiteral("payment"), QStringLiteral("4111111111111111")},
             {QStringLiteral("cardnumber"), QStringLiteral("4111111111111111")},
             {QStringLiteral("notes"), QStringLiteral("typed")}}) {
        QVERIFY2(form.typeInto(id, text), qPrintable(id));
    }
    form.run(QStringLiteral(
        "for (const [id, value] of [['nameless', 'x'], ['off', 'x'], ['code', '123456'],"
        "    ['scripted', 'written by the page']])"
        "  document.querySelector(`#${id}, [data-field=${id}]`).value = value;"
        "document.getElementById('kept').requestSubmit();"));
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("submitted"));
    QTRY_COMPARE(submitted.count(), 1);
    const QVariantList expected {
        QVariantMap {{QStringLiteral("name"), QStringLiteral("city")},
            {QStringLiteral("value"), QStringLiteral("Oulu")}},
        QVariantMap {{QStringLiteral("name"), QStringLiteral("q")},
            {QStringLiteral("value"), QStringLiteral("night radio")}},
        QVariantMap {{QStringLiteral("name"), QStringLiteral("phone")},
            {QStringLiteral("value"), QStringLiteral("040 123")}},
    };
    const auto reported = submitted.takeFirst().first();
    QCOMPARE(reported.metaType() == QMetaType::fromType<QJSValue>()
            ? reported.value<QJSValue>().toVariant().toList()
            : reported.toList(),
        expected);

    // A form the page marked not to be remembered reports nothing on submit.
    QVERIFY(form.typeInto(QStringLiteral("secret"), QStringLiteral("typed")));
    form.run(QStringLiteral("document.getElementById('unkept').requestSubmit();"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    // Accepting a value fills the field the page reported.
    form.focus(QStringLiteral("city"));
    QTRY_COMPARE(form.field().value(QStringLiteral("name")).toString(), QStringLiteral("city"));
    QVERIFY(QMetaObject::invokeMethod(
        form.adapter.get(), "fillFormField", Q_ARG(QVariant, QStringLiteral("Turku"))));
    QTRY_COMPARE(form.field().value(QStringLiteral("value")).toString(), QStringLiteral("Turku"));

    // The page being left takes its field with it.
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "reloadPage"));
    QTRY_VERIFY(form.field().isEmpty());
}

// The keys that walk the list reach the shell only while the list is shown,
// and Enter and Shift+Delete only while a row is highlighted. Otherwise the
// page has them, and Escape goes on handing the keyboard back to the page as
// keyboard navigation has it do.
void QtEngineContractTest::qtTakesTheSuggestionKeysOnlyWhileTheListIsShown()
{
    FormHistoryView form;
    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"), QVariantMap {}},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    QVERIFY(form.load({
        {QStringLiteral("keyboardNavigationConfiguration"), configuration},
        {QStringLiteral("keyboardNavigationScriptSource"), keyboardNavigationPageScript()},
    }));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_VERIFY(form.adapter->property("pageHasFocus").toBool());
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    QSignalSpy keys(form.adapter.get(), SIGNAL(formKeyPressed(QString)));
    QVERIFY(keys.isValid());
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (form.field().isEmpty()) {
            form.focus(QStringLiteral("city"));
        }
        return !form.field().isEmpty();
    }()),
        15000);

    QTest::keyClick(&form.window, Qt::Key_Down);
    QTest::keyClick(&form.window, Qt::Key_Escape);
    QTRY_VERIFY(form.field().isEmpty());
    QCOMPARE(keys.count(), 0);

    form.focus(QStringLiteral("city"));
    QTRY_VERIFY(!form.field().isEmpty());
    QVERIFY(QMetaObject::invokeMethod(
        form.adapter.get(), "showFormSuggestions", Q_ARG(QVariant, true), Q_ARG(QVariant, false)));
    QTest::qWait(100);
    QTest::keyClick(&form.window, Qt::Key_Down);
    QTRY_COMPARE(keys.count(), 1);
    QTest::keyClick(&form.window, Qt::Key_Up);
    QTRY_COMPARE(keys.count(), 2);
    QTest::qWait(300);
    QTest::keyClick(&form.window, Qt::Key_Escape);
    QTRY_COMPARE(keys.count(), 3);
    QCOMPARE(keys.at(0).first().toString(), QStringLiteral("down"));
    QCOMPARE(keys.at(1).first().toString(), QStringLiteral("up"));
    QCOMPARE(keys.at(2).first().toString(), QStringLiteral("escape"));
    // Escape closed the list and left the field with the keyboard. The page
    // knows the list is gone without waiting to be told, so the next Escape
    // is the page's own again and hands the keyboard back.
    QTest::qWait(200);
    QVERIFY(!form.field().isEmpty());
    QTest::keyClick(&form.window, Qt::Key_Escape);
    QTRY_VERIFY(form.field().isEmpty());
    QCOMPARE(keys.count(), 3);
    form.focus(QStringLiteral("city"));
    QTRY_VERIFY(!form.field().isEmpty());

    QVERIFY(QMetaObject::invokeMethod(
        form.adapter.get(), "showFormSuggestions", Q_ARG(QVariant, true), Q_ARG(QVariant, true)));
    QTest::qWait(100);
    QTest::keyClick(&form.window, Qt::Key_Delete, Qt::ShiftModifier);
    QTest::keyClick(&form.window, Qt::Key_Return);
    QTRY_COMPARE(keys.count(), 5);
    QCOMPARE(keys.at(3).first().toString(), QStringLiteral("forget"));
    QCOMPARE(keys.at(4).first().toString(), QStringLiteral("accept"));
    QCOMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("ready"));

    // With the list gone again, Enter is the page's and submits its form.
    QVERIFY(QMetaObject::invokeMethod(
        form.adapter.get(), "showFormSuggestions", Q_ARG(QVariant, false), Q_ARG(QVariant, false)));
    QTest::qWait(100);
    QTest::keyClick(&form.window, Qt::Key_Return);
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("submitted"));
    QCOMPARE(keys.count(), 5);
}

// The page shares the DOM with the listener, so it could focus a field with
// history and dispatch the keys that walk the list and accept a row, then
// read the reader's value out of the field. Only keys the reader pressed
// reach the shell.
void QtEngineContractTest::qtTakesNoSuggestionKeyThePageDispatches()
{
    FormHistoryView form;
    QVERIFY(form.load());
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_VERIFY(form.adapter->property("pageHasFocus").toBool());
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    QSignalSpy keys(form.adapter.get(), SIGNAL(formKeyPressed(QString)));
    QVERIFY(keys.isValid());
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (form.field().isEmpty()) {
            form.focus(QStringLiteral("city"));
        }
        return !form.field().isEmpty();
    }()),
        15000);
    QVERIFY(QMetaObject::invokeMethod(
        form.adapter.get(), "showFormSuggestions", Q_ARG(QVariant, true), Q_ARG(QVariant, true)));
    QTest::qWait(100);

    form.run(
        QStringLiteral("const field = document.getElementById('city');"
                       "for (const [key, shiftKey] of [['ArrowDown', false], ['ArrowUp', false],"
                       "    ['Enter', false], ['Delete', true], ['Escape', false]])"
                       "  field.dispatchEvent(new KeyboardEvent('keydown',"
                       "      {key, shiftKey, bubbles: true, cancelable: true}));"
                       "document.title = 'dispatched';"));
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("dispatched"));
    QTest::qWait(200);
    QCOMPARE(keys.count(), 0);

    // The reader's own key is still heard.
    QTest::keyClick(&form.window, Qt::Key_Down);
    QTRY_COMPARE(keys.count(), 1);
    QCOMPARE(keys.at(0).first().toString(), QStringLiteral("down"));
}

namespace {

// Two forms of address fields. The first has every token an address fills,
// spelled the ways pages spell them, beside fields an address has nothing
// for; the second has only some of them, and one already holds a value.
const QByteArray addressPage = R"HTML(<!doctype html><html><head><title>ready</title></head>
    <body style="margin:0">
    <form id="full" onsubmit="event.preventDefault()">
        <input data-field="fullName" autocomplete="name">
        <input id="street" name="street" autocomplete="section-home shipping street-address">
        <input id="line1" name="line1" autocomplete="address-line1">
        <input id="line2" name="line2" autocomplete="address-line2">
        <input id="postal" name="postal" autocomplete="postal-code">
        <input id="city" name="city" autocomplete="Address-Level2">
        <select id="country" name="country" autocomplete="country">
            <option value="">Choose</option><option value="SE">Sweden</option>
            <option value="FI">Finland</option>
        </select>
        <input id="countryCode" name="countryCode" autocomplete="country">
        <input id="countryName" name="countryName" autocomplete="country-name">
        <input id="tel" type="tel" name="tel" autocomplete="shipping tel">
        <input id="telNational" type="tel" name="telNational" autocomplete="tel-national">
        <input id="email" type="email" name="email" autocomplete="email">
        <input id="unseen" name="unseen" autocomplete="email" style="display:none">
        <input id="faded" name="faded" autocomplete="email" style="opacity:0">
        <input id="away" name="away" autocomplete="email" style="position:absolute;left:-9999px">
        <input id="tiny" name="tiny" autocomplete="email" style="width:1px;height:1px;padding:0;border:0">
        <input id="locked" name="locked" autocomplete="tel" readonly>
        <input id="q" name="q">
    </form>
    <form id="partial" onsubmit="event.preventDefault()">
        <input id="given" name="given" autocomplete="given-name">
        <input id="family" name="family" autocomplete="family-name">
        <input id="partialEmail" type="email" name="mail" autocomplete="email"
               value="old@example.com">
        <input id="note" name="note">
        <textarea id="partialStreet" name="partialStreet" autocomplete="street-address"></textarea>
    </form>
    </body></html>)HTML";

QVariantMap homeAddress()
{
    return {{QStringLiteral("id"), QStringLiteral("home")},
        {QStringLiteral("name"), QStringLiteral("Ville Antero Kivelä")},
        {QStringLiteral("street"), QStringLiteral("Rantakatu 1 A 2")},
        {QStringLiteral("postalCode"), QStringLiteral("90100")},
        {QStringLiteral("city"), QStringLiteral("Oulu")},
        {QStringLiteral("country"), QStringLiteral("finland")},
        {QStringLiteral("phone"), QStringLiteral("+358 40 123 4567")},
        {QStringLiteral("email"), QStringLiteral("ville@home.example")}};
}

void focusFirstAddressField(FormHistoryView &form, const QString &id)
{
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (form.field().isEmpty()) {
            form.focus(id);
        }
        return !form.field().isEmpty();
    }()),
        15000);
}

// Presses a field as the reader's pointer would, which focuses it.
void press(FormHistoryView &form, const QString &id)
{
    // A block of its own: each run shares the page's top level with the last.
    form.run(
        QStringLiteral("{ const pressed = document.querySelector('#%1, [data-field=%1]');"
                       "pressed.scrollIntoView({block: 'center'});"
                       "const box = pressed.getBoundingClientRect();"
                       "document.title = JSON.stringify("
                       "{id: '%1', x: box.left + box.width / 2, y: box.top + box.height / 2}); }")
            .arg(id));
    // The title still holds the last press's point until the script runs.
    QJsonObject point;
    QTRY_VERIFY(([&] {
        point = QJsonDocument::fromJson(form.adapter->property("pageTitle").toString().toUtf8())
                    .object();
        return point.value(QStringLiteral("id")).toString() == id;
    }()));
    QTest::mouseClick(&form.window, Qt::LeftButton, Qt::NoModifier,
        QPoint(qRound(point.value(QStringLiteral("x")).toDouble()),
            qRound(point.value(QStringLiteral("y")).toDouble())));
}

bool fillAddress(FormHistoryView &form, int serial)
{
    return QMetaObject::invokeMethod(
        form.adapter.get(), "fillAddress", Q_ARG(QVariant, homeAddress()), Q_ARG(QVariant, serial));
}

int fieldSerial(FormHistoryView &form)
{
    return form.field().value(QStringLiteral("serial")).toInt();
}

} // namespace

// A field with an address token is reported with it once the reader has
// pressed or typed into it, whether or not form history could keep it, and
// accepting an address fills every address field of the focused field's form
// that the reader could see and type into: inputs, and a select by its
// option's value or text. A field the address has nothing for is left as it
// was, and so is the other form.
void QtEngineContractTest::qtFillsEveryAddressFieldOfTheFocusedForm()
{
    FormHistoryView form;
    QVERIFY(form.load({}, addressPage));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    // The page focusing a field itself offers no address.
    focusFirstAddressField(form, QStringLiteral("fullName"));
    QCOMPARE(form.field().value(QStringLiteral("address")).toString(), QString());
    QCOMPARE(form.field().value(QStringLiteral("name")).toString(), QString());
    press(form, QStringLiteral("fullName"));
    QTRY_COMPARE(form.field().value(QStringLiteral("address")).toString(), QStringLiteral("name"));
    press(form, QStringLiteral("street"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("address")).toString(), QStringLiteral("street-address"));
    QCOMPARE(form.field().value(QStringLiteral("name")).toString(), QStringLiteral("street"));
    press(form, QStringLiteral("q"));
    QTRY_COMPARE(form.field().value(QStringLiteral("name")).toString(), QStringLiteral("q"));
    QCOMPARE(form.field().value(QStringLiteral("address")).toString(), QString());
    // A country code is not what an address holds.
    press(form, QStringLiteral("countryCode"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("name")).toString(), QStringLiteral("countryCode"));
    QCOMPARE(form.field().value(QStringLiteral("address")).toString(), QString());
    press(form, QStringLiteral("city"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("address")).toString(), QStringLiteral("address-level2"));

    QVERIFY(fillAddress(form, fieldSerial(form)));
    QTRY_COMPARE(form.field().value(QStringLiteral("value")).toString(), QStringLiteral("Oulu"));
    const QVariantMap expected {
        {QStringLiteral("fullName"), QStringLiteral("Ville Antero Kivelä")},
        {QStringLiteral("street"), QStringLiteral("Rantakatu 1 A 2")},
        {QStringLiteral("line1"), QStringLiteral("Rantakatu 1 A 2")},
        {QStringLiteral("line2"), QString()},
        {QStringLiteral("postal"), QStringLiteral("90100")},
        {QStringLiteral("city"), QStringLiteral("Oulu")},
        {QStringLiteral("country"), QStringLiteral("FI")},
        {QStringLiteral("countryCode"), QString()},
        {QStringLiteral("countryName"), QStringLiteral("finland")},
        {QStringLiteral("tel"), QStringLiteral("+358 40 123 4567")},
        {QStringLiteral("telNational"), QString()},
        {QStringLiteral("email"), QStringLiteral("ville@home.example")},
        {QStringLiteral("unseen"), QString()},
        {QStringLiteral("faded"), QString()},
        {QStringLiteral("away"), QString()},
        {QStringLiteral("tiny"), QString()},
        {QStringLiteral("locked"), QString()},
        {QStringLiteral("q"), QString()},
        {QStringLiteral("given"), QString()},
        {QStringLiteral("family"), QString()},
        {QStringLiteral("partialEmail"), QStringLiteral("old@example.com")},
        {QStringLiteral("note"), QString()},
        {QStringLiteral("partialStreet"), QString()},
    };
    QCOMPARE(form.values(QStringLiteral("input, select, textarea")), expected);
}

// A form with only some address fields gets those: the focused field, and
// every other one that is empty, with a name split into the given and family
// names. A field that already holds a value keeps it, whether the reader typed
// it or the page put it there. The fill is for the focus the list was drawn
// for, and a page that has moved the keyboard since gets nothing.
void QtEngineContractTest::qtFillsTheAddressFieldsAPartialFormHas()
{
    FormHistoryView form;
    QVERIFY(form.load({}, addressPage));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    // Typing into a field the page focused takes it up as a press would.
    focusFirstAddressField(form, QStringLiteral("given"));
    QCOMPARE(form.field().value(QStringLiteral("address")).toString(), QString());
    form.type(QStringLiteral("V"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("address")).toString(), QStringLiteral("given-name"));
    press(form, QStringLiteral("partialStreet"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("address")).toString(), QStringLiteral("street-address"));

    press(form, QStringLiteral("family"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("address")).toString(), QStringLiteral("family-name"));
    QVERIFY(fillAddress(form, fieldSerial(form) - 1));
    QTest::qWait(300);
    QCOMPARE(form.values(QStringLiteral("#partial input")).value(QStringLiteral("family")),
        QVariant(QString()));
    QVERIFY(fillAddress(form, fieldSerial(form)));
    QTRY_COMPARE(form.field().value(QStringLiteral("value")).toString(), QStringLiteral("Kivelä"));
    const QVariantMap expected {
        {QStringLiteral("given"), QStringLiteral("V")},
        {QStringLiteral("family"), QStringLiteral("Kivelä")},
        {QStringLiteral("partialEmail"), QStringLiteral("old@example.com")},
        {QStringLiteral("note"), QString()},
    };
    QCOMPARE(form.values(QStringLiteral("#partial input")), expected);
    QCOMPARE(form.values(QStringLiteral("#partial textarea"))
                 .value(QStringLiteral("partialStreet"))
                 .toString(),
        QStringLiteral("Rantakatu 1 A 2"));
    QCOMPARE(form.values(QStringLiteral("#full input")).value(QStringLiteral("email")).toString(),
        QString());
}

namespace {

// A payment form with every card token beside the security code and a field
// that is not the card's, and a second form with a card field of its own.
const QByteArray cardPage = R"HTML(<!doctype html><html><head><title>ready</title></head>
    <body style="margin:0">
    <form id="pay" onsubmit="event.preventDefault(); document.title = 'paid'">
        <input id="number" name="cardnumber" autocomplete="cc-number" inputmode="numeric">
        <input id="holder" name="holder" autocomplete="billing cc-name">
        <input id="expiry" name="expiry" autocomplete="cc-exp" placeholder="MM / YY">
        <select id="month" name="month" autocomplete="cc-exp-month">
            <option value="">MM</option><option value="7">07</option>
            <option value="8">08</option><option value="9">09</option>
        </select>
        <input id="year" name="year" autocomplete="cc-exp-year">
        <input id="shortYear" name="shortYear" autocomplete="cc-exp-year" maxlength="2">
        <input id="code" name="cvc" autocomplete="cc-csc">
        <input id="email" type="email" name="email" autocomplete="email">
        <input id="hidden" name="hidden" autocomplete="cc-name" style="display:none">
        <button>Pay</button>
    </form>
    <form id="other" onsubmit="event.preventDefault()">
        <input id="otherNumber" name="otherNumber" autocomplete="cc-number">
    </form>
    </body></html>)HTML";

QVariantMap savedCard()
{
    return {{QStringLiteral("id"), QStringLiteral("everyday")},
        {QStringLiteral("number"), QStringLiteral("4242424242424242")},
        {QStringLiteral("last4"), QStringLiteral("4242")},
        {QStringLiteral("brand"), QStringLiteral("Visa")},
        {QStringLiteral("name"), QStringLiteral("Meri Laine")}, {QStringLiteral("expiryMonth"), 8},
        {QStringLiteral("expiryYear"), 2029},
        {QStringLiteral("nickname"), QStringLiteral("Everyday")}};
}

bool fillCard(FormHistoryView &form, int serial)
{
    return QMetaObject::invokeMethod(form.adapter.get(), "fillPaymentCard",
        Q_ARG(QVariant, savedCard()), Q_ARG(QVariant, serial));
}

// Every console message the page's view hears, the adapter's own reports
// among them, and the page's.
std::unique_ptr<QSignalSpy> consoleSpy(QObject *webView)
{
    const auto *meta = webView->metaObject();
    for (int index = 0; index < meta->methodCount(); ++index) {
        const auto method = meta->method(index);
        if (method.name() == "javaScriptConsoleMessage") {
            return std::make_unique<QSignalSpy>(webView, method);
        }
    }
    return nullptr;
}

// The adapter's reports carry random base-36 tokens, so what is looked for is
// long enough not to turn up in one by chance.
bool consoleCarries(const QSignalSpy &console, const QString &text)
{
    for (const auto &message : console) {
        if (message.value(1).toString().contains(text)) {
            return true;
        }
    }
    return false;
}

QVariantMap asMap(const QVariant &value)
{
    return value.metaType() == QMetaType::fromType<QJSValue>()
        ? value.value<QJSValue>().toVariant().toMap()
        : value.toMap();
}

} // namespace

// A card field is reported with its token once the reader has pressed it,
// and never with what is in it: the field's report goes over the page's
// console, which the inspector shows. The security code is not a field a
// card is offered under, and is not reported at all.
void QtEngineContractTest::qtReportsACardFieldButNeverWhatIsTypedIntoIt()
{
    FormHistoryView form;
    QVERIFY(form.load({}, cardPage));
    const auto console = consoleSpy(form.webView);
    QVERIFY(console && console->isValid());
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    // The page focusing the field itself offers no card.
    focusFirstAddressField(form, QStringLiteral("number"));
    QCOMPARE(form.field().value(QStringLiteral("card")).toString(), QString());
    press(form, QStringLiteral("number"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("card")).toString(), QStringLiteral("cc-number"));
    QVERIFY(form.field().value(QStringLiteral("empty")).toBool());
    QCOMPARE(form.field().value(QStringLiteral("name")).toString(), QString());

    form.type(QStringLiteral("4242424242424242"));
    QTRY_VERIFY(!form.field().value(QStringLiteral("empty")).toBool());
    QCOMPARE(form.field().value(QStringLiteral("value")).toString(), QString());

    press(form, QStringLiteral("holder"));
    QTRY_COMPARE(form.field().value(QStringLiteral("card")).toString(), QStringLiteral("cc-name"));
    form.type(QStringLiteral("Meri"));
    QTRY_VERIFY(!form.field().value(QStringLiteral("empty")).toBool());
    QCOMPARE(form.field().value(QStringLiteral("value")).toString(), QString());

    press(form, QStringLiteral("code"));
    QTRY_VERIFY(form.field().isEmpty());
    form.type(QStringLiteral("867530"));
    QTest::qWait(300);
    QVERIFY(form.field().isEmpty());
    QVERIFY(!consoleCarries(*console, QStringLiteral("4242424242")));
    QVERIFY(!consoleCarries(*console, QStringLiteral("867530")));
}

// Accepting a card fills the focused field and every empty card field of
// its form that the reader could see, for the focus the list was drawn for:
// the number, the name, the expiry as the field asks for it. The security
// code is left for the reader, and so is everything outside the form. Site
// information is told which card went where.
void QtEngineContractTest::qtFillsTheCardFieldsOfTheFocusedFormButTheSecurityCode()
{
    FormHistoryView form;
    QVERIFY(form.load({}, cardPage));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    form.run(QStringLiteral("document.getElementById('year').value = '2031';"));

    press(form, QStringLiteral("holder"));
    QTRY_COMPARE(form.field().value(QStringLiteral("card")).toString(), QStringLiteral("cc-name"));
    QVERIFY(fillCard(form, fieldSerial(form) - 1));
    QTest::qWait(300);
    QCOMPARE(form.values(QStringLiteral("#pay input")).value(QStringLiteral("number")),
        QVariant(QString()));
    QVERIFY(form.adapter->property("paymentCardFills").toList().isEmpty());

    QVERIFY(fillCard(form, fieldSerial(form)));
    QTRY_COMPARE(form.values(QStringLiteral("#pay input")).value(QStringLiteral("number")),
        QVariant(QStringLiteral("4242424242424242")));
    const QVariantMap expected {
        {QStringLiteral("number"), QStringLiteral("4242424242424242")},
        {QStringLiteral("holder"), QStringLiteral("Meri Laine")},
        {QStringLiteral("expiry"), QStringLiteral("08/29")},
        {QStringLiteral("month"), QStringLiteral("8")},
        {QStringLiteral("year"), QStringLiteral("2031")},
        {QStringLiteral("shortYear"), QStringLiteral("29")},
        {QStringLiteral("code"), QString()},
        {QStringLiteral("email"), QString()},
        {QStringLiteral("hidden"), QString()},
        {QStringLiteral("otherNumber"), QString()},
    };
    QCOMPARE(form.values(QStringLiteral("input, select")), expected);
    const auto fills = form.adapter->property("paymentCardFills").toList();
    QCOMPARE(fills.size(), 1);
    QCOMPARE(fills.at(0).toMap().value(QStringLiteral("last4")).toString(), QStringLiteral("4242"));
    QVERIFY(!fills.at(0).toMap().contains(QStringLiteral("number")));

    // The fill is the card's, not typed, so submitting offers nothing to save.
    QSignalSpy submitted(form.adapter.get(), SIGNAL(paymentCardSubmitted(QVariant)));
    QVERIFY(submitted.isValid());
    press(form, QStringLiteral("code"));
    form.type(QStringLiteral("123"));
    QTest::keyClick(&form.window, Qt::Key_Return);
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    // A new document forgets what was filled into the last one.
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "reloadPage"));
    QTRY_VERIFY(form.adapter->property("paymentCardFills").toList().isEmpty());
}

namespace {

// A page answering a card form of its own, and when asked by a message, the
// values its fields hold.
QByteArray framedCardPage(const QByteArray &who)
{
    return QByteArray(R"HTML(<!doctype html><html><body style="margin:0">
        <form onsubmit="event.preventDefault()">
            <input id="number" autocomplete="cc-number"
                   style="position:absolute;left:10px;top:10px;width:200px;height:24px">
            <input id="holder" autocomplete="cc-name"
                   style="position:absolute;left:10px;top:50px;width:200px;height:24px">
        </form>
        <script>
            addEventListener('message', event => {
                if (event.data !== 'values') return;
                parent.postMessage({who: 'WHO', values: Object.fromEntries(
                    [...document.querySelectorAll('input')].map(field => [field.id, field.value]))},
                    '*');
            });
            addEventListener('load', () => parent.postMessage({who: 'WHO', ready: true}, '*'));
        </script></body></html>)HTML")
        .replace("WHO", who);
}

} // namespace

// A payment frame from a processor gets the card and the page around it does
// not: the field's report names its frame and where it stands in the view,
// and the fill goes into that frame alone, never the page or a frame beside it.
void QtEngineContractTest::qtFillsACardOnlyIntoTheFrameItsFieldIsIn()
{
    PageServer payment(framedCardPage("payment"));
    QVERIFY(payment.listen(QHostAddress::LocalHost));
    PageServer sibling(framedCardPage("sibling"));
    QVERIFY(sibling.listen(QHostAddress::LocalHost));
    PageServer page(QByteArray(R"HTML(<!doctype html><html><head><title>loading</title></head>
        <body style="margin:0">
        <form onsubmit="event.preventDefault()">
            <input id="pageNumber" autocomplete="cc-number"
                   style="position:absolute;left:10px;top:10px;width:200px;height:24px">
        </form>
        <iframe id="payment" src="http://localhost:PAYMENT/"
                style="position:absolute;left:40px;top:150px;width:300px;height:100px;border:0"></iframe>
        <iframe id="sibling" src="http://localhost:SIBLING/"
                style="position:absolute;left:40px;top:300px;width:300px;height:100px;border:0"></iframe>
        <script>
            const ready = new Set();
            let reads = 0;
            let leaked = false;
            addEventListener('message', event => {
                if (event.data && event.data.omawebFrame !== undefined) leaked = true;
                if (event.data === 'leaked?') {
                    document.title = leaked ? 'leaked' : 'not leaked';
                    return;
                }
                if (event.data && event.data.ready) ready.add(event.data.who);
                if (event.data && event.data.values)
                    document.title = JSON.stringify(
                        {read: ++reads, who: event.data.who, values: event.data.values});
                else if (ready.size === 2) document.title = 'ready';
            });
        </script></body></html>)HTML")
            .replace("PAYMENT", QByteArray::number(payment.serverPort()))
            .replace("SIBLING", QByteArray::number(sibling.serverPort())));
    QVERIFY(page.listen(QHostAddress::LocalHost));

    FormHistoryView form;
    QVERIFY(form.load());
    QVERIFY(form.adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(page.serverPort()))));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    // The frame's field, pressed where the reader sees it. The first press
    // after a load can reach the view before the frame takes input.
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (form.field().value(QStringLiteral("card")).toString().isEmpty()) {
            QTest::mouseClick(
                &form.window, Qt::LeftButton, Qt::NoModifier, QPoint(40 + 110, 150 + 22));
        }
        return form.field().value(QStringLiteral("card")).toString() == QLatin1String("cc-number");
    }()),
        15000);
    QVERIFY(!form.field().value(QStringLiteral("frame")).toString().isEmpty());
    QTRY_COMPARE(qRound(form.field().value(QStringLiteral("x")).toDouble()), 50);
    QCOMPARE(qRound(form.field().value(QStringLiteral("y")).toDouble()), 160);

    QVERIFY(fillCard(form, fieldSerial(form)));
    const auto valuesOf = [&form](const QString &frame) {
        const auto reads = form.adapter->property("pageTitle").toString();
        form.run(QStringLiteral("document.getElementById('%1').contentWindow.postMessage("
                                "'values', '*');")
                .arg(frame));
        QJsonObject read;
        static_cast<void>(QTest::qWaitFor(
            [&] {
                read = QJsonDocument::fromJson(
                    form.adapter->property("pageTitle").toString().toUtf8())
                           .object();
                return read.value(QStringLiteral("who")).toString() == frame
                    && form.adapter->property("pageTitle").toString() != reads;
            },
            5000));
        return read.value(QStringLiteral("values")).toObject().toVariantMap();
    };
    QTRY_COMPARE(valuesOf(QStringLiteral("payment")).value(QStringLiteral("number")).toString(),
        QStringLiteral("4242424242424242"));
    QCOMPARE(valuesOf(QStringLiteral("payment")).value(QStringLiteral("holder")).toString(),
        QStringLiteral("Meri Laine"));
    QCOMPARE(valuesOf(QStringLiteral("sibling")),
        (QVariantMap {
            {QStringLiteral("number"), QString()}, {QStringLiteral("holder"), QString()}}));
    QCOMPARE(form.values(QStringLiteral("input")),
        (QVariantMap {{QStringLiteral("pageNumber"), QString()}}));
    const auto fills = form.adapter->property("paymentCardFills").toList();
    QCOMPARE(fills.size(), 1);
    QCOMPARE(fills.at(0).toMap().value(QStringLiteral("origin")).toString(),
        QStringLiteral("http://localhost:%1").arg(payment.serverPort()));

    // Where a frame stands is passed up the frame tree by message, and the
    // page around it never hears one.
    form.run(QStringLiteral("postMessage('leaked?', '*');"));
    QTRY_VERIFY(form.adapter->property("pageTitle").toString().endsWith(QStringLiteral("leaked")));
    QCOMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("not leaked"));
}

// A card the reader typed and submitted is handed to the shell when the shell
// asks for it, which it does the moment the page says a card was submitted:
// never over the page's console, where the inspector would show it. A form
// that leaves its page on submit leaves it after the card is handed over. The
// security code is never read.
void QtEngineContractTest::qtHandsOverATypedCardOnlyWhenTheShellAsksAfterASubmit()
{
    PageServer page(QByteArray(R"HTML(<!doctype html><html><head><title>ready</title></head>
        <body style="margin:0">
        <form id="pay" method="post" action="/paid">
            <input id="number" name="number" autocomplete="cc-number">
            <input id="holder" name="holder" autocomplete="cc-name">
            <input id="expiry" name="expiry" autocomplete="cc-exp">
            <input id="code" name="code" autocomplete="cc-csc">
            <button>Pay</button>
        </form></body></html>)HTML"));
    QVERIFY(page.listen(QHostAddress::LocalHost));
    FormHistoryView form;
    QVERIFY(form.load());
    const auto console = consoleSpy(form.webView);
    QVERIFY(console && console->isValid());
    QSignalSpy submitted(form.adapter.get(), SIGNAL(paymentCardSubmitted(QVariant)));
    QVERIFY(submitted.isValid());
    QVERIFY(form.adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(page.serverPort()))));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    press(form, QStringLiteral("number"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("card")).toString(), QStringLiteral("cc-number"));
    form.type(QStringLiteral("4242 4242 4242 4242"));
    press(form, QStringLiteral("holder"));
    form.type(QStringLiteral("Meri Laine"));
    press(form, QStringLiteral("expiry"));
    form.type(QStringLiteral("08/29"));
    press(form, QStringLiteral("code"));
    form.type(QStringLiteral("867530"));
    QTest::keyClick(&form.window, Qt::Key_Return);

    QTRY_COMPARE_WITH_TIMEOUT(submitted.count(), 1, 10000);
    QTRY_VERIFY(page.requested().contains(QStringLiteral("/paid")));
    const auto card = asMap(submitted.first().first());
    QCOMPARE(card,
        (QVariantMap {{QStringLiteral("number"), QStringLiteral("4242424242424242")},
            {QStringLiteral("name"), QStringLiteral("Meri Laine")},
            {QStringLiteral("expiryMonth"), 8}, {QStringLiteral("expiryYear"), 2029},
            {QStringLiteral("origin"),
                QStringLiteral("http://127.0.0.1:%1").arg(page.serverPort())}}));
    QVERIFY(!consoleCarries(*console, QStringLiteral("4242424242")));
    QVERIFY(!consoleCarries(*console, QStringLiteral("867530")));
}

// Only the reader's own typing makes a card theirs to save: a number the page
// wrote, changed after the reader typed it or prefilled but for a digit, a
// submit the page made up or made with no input of the reader's behind it,
// and what was typed before the view was told to forget it, offer nothing.
void QtEngineContractTest::qtOffersNoCardThePageWroteOrSubmitted()
{
    FormHistoryView form;
    QVERIFY(form.load({}, cardPage));
    QSignalSpy submitted(form.adapter.get(), SIGNAL(paymentCardSubmitted(QVariant)));
    QVERIFY(submitted.isValid());
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        form.adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    form.run(QStringLiteral("document.getElementById('number').value = '4242424242424242';"
                            "document.getElementById('pay').requestSubmit();"));
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    form.run(
        QStringLiteral("document.title = 'ready'; document.getElementById('number').value = '';"));
    press(form, QStringLiteral("number"));
    QTRY_COMPARE(
        form.field().value(QStringLiteral("card")).toString(), QStringLiteral("cc-number"));
    form.type(QStringLiteral("4242424242424242"));
    QTRY_VERIFY(!form.field().value(QStringLiteral("empty")).toBool());
    form.run(QStringLiteral("document.getElementById('pay').dispatchEvent("
                            "new Event('submit', {bubbles: true, cancelable: true}));"));
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    form.run(QStringLiteral("document.title = 'ready';"
                            "document.getElementById('number').value = '5555555555554444';"
                            "document.getElementById('pay').requestSubmit();"));
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    // A page that prefilled all but a digit does not make its number the
    // reader's by their typing the last one.
    form.run(QStringLiteral("document.title = 'ready';"
                            "document.getElementById('number').value = '424242424242424';"));
    press(form, QStringLiteral("number"));
    form.run(QStringLiteral("{ const field = document.getElementById('number');"
                            "field.setSelectionRange(15, 15); }"));
    form.type(QStringLiteral("2"));
    QTest::keyClick(&form.window, Qt::Key_Return);
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    // What the reader typed is not submitted by the page when it likes: a
    // submit with no input of the reader's behind it offers nothing.
    form.run(
        QStringLiteral("document.title = 'ready'; document.getElementById('number').value = '';"));
    press(form, QStringLiteral("number"));
    form.type(QStringLiteral("4242424242424242"));
    QTest::qWait(5500);
    form.run(QStringLiteral("document.getElementById('pay').requestSubmit();"));
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    // What was typed before the view was told to forget it, as it is when an
    // Agent's step ends, is not the reader's.
    form.run(
        QStringLiteral("document.title = 'ready'; document.getElementById('number').value = '';"));
    press(form, QStringLiteral("number"));
    form.type(QStringLiteral("4242424242424242"));
    QVERIFY(QMetaObject::invokeMethod(form.adapter.get(), "forgetTypedInput"));
    QTest::qWait(200);
    QTest::keyClick(&form.window, Qt::Key_Return);
    QTRY_COMPARE(form.adapter->property("pageTitle").toString(), QStringLiteral("paid"));
    QTest::qWait(300);
    QCOMPARE(submitted.count(), 0);

    // The reader's own submit of what they typed is offered.
    form.run(
        QStringLiteral("document.title = 'ready'; document.getElementById('number').value = '';"));
    press(form, QStringLiteral("number"));
    form.type(QStringLiteral("4242424242424242"));
    QTest::keyClick(&form.window, Qt::Key_Return);
    QTRY_COMPARE(submitted.count(), 1);
}

// The page reports scroll, media and presses to the shell over its console,
// and the console is the page's own: what it writes there, a page can read,
// forge, and see between its own lines in the inspector. So a report is sent
// only when it changed, from a world the page cannot reach, under a name the
// page does not know, and a page that patches its console or shouts the
// shell's prefix into it changes nothing the shell believes.
void QtEngineContractTest::qtKeepsItsPageReportsOutOfThePagesReach()
{
    PageServer server(R"HTML(<!doctype html><html><head>
        <script>
            // Whatever the shell's scripts say, the page hears it first. Its
            // own forgeries go through the console it found, not the one it
            // patched.
            const found = {};
            for (const level of ["log", "info", "debug", "warn", "error"]) {
                found[level] = console[level].bind(console);
                console[level] = (...args) => {
                    if (String(args[0]).startsWith("__omaweb_")) document.title = "overheard";
                    found[level](...args);
                };
            }
        </script>
    </head><body style="margin:0"><div style="height:3000px"></div>
        <script>
            addEventListener("load", () => setTimeout(() => {
                navigator.mediaSession.metadata = new MediaMetadata({title: "genuine"});
                found.log('__omaweb_page_scroll__'
                    + JSON.stringify({offset: 0, length: 99999, viewport: 1}));
                found.info('__omaweb_media_session__' + JSON.stringify({
                    state: "playing", title: "forged", artist: "", album: "", artwork: "",
                    canGoNext: false, canGoPrevious: false}));
                found.info('__omaweb_user_activation__');
                if (document.title !== "overheard") document.title = "shouted";
            }, 100));
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    const auto consoleSignal = signalNamed(webView, "javaScriptConsoleMessage");
    QVERIFY(consoleSignal.isValid());
    QSignalSpy consoleSpy(webView, consoleSignal);
    QVERIFY(consoleSpy.isValid());
    QSignalSpy activation(adapter.get(), SIGNAL(userActivated()));
    QVERIFY(activation.isValid());

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("shouted"), 15000);

    // The shell's reports were not overheard, and the page's forgeries were
    // not believed: the metadata the page set arrived and the forgery sent
    // after it did not replace it.
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageScrollLength").toReal(), 3000.0, 5000);
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageMediaSession").toMap().value("title").toString(),
        QStringLiteral("genuine"), 5000);
    QCOMPARE(activation.count(), 0);

    // A press of the reader's own is still heard. The page has settled before
    // the press, the way it has when a reader presses on it.
    QTest::qWait(500);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(100, 100));
    QTRY_COMPARE_WITH_TIMEOUT(activation.count(), 1, 5000);

    // A page that stands still is measured on the timer and not reported
    // again: the sealed scroll reports are the one or two the document sent
    // as it came up, and no more arrive while nothing moves.
    const auto seal = adapter->property("reportSeal").toString();
    const auto scrollReports = [&] {
        int count = 0;
        for (const auto &message : consoleSpy) {
            if (message.at(1).toString().startsWith(QStringLiteral("__omaweb_page_scroll") + seal))
                ++count;
        }
        return count;
    };
    const int settled = scrollReports();
    QVERIFY2(settled >= 1 && settled <= 2, qPrintable(QString::number(settled)));
    QTest::qWait(2500);
    QCOMPARE(scrollReports(), settled);
}

// Omaweb's scripts in a page keep their handles where the page's own scripts
// cannot name them, so no script can tell the browser is Omaweb from its
// globals, or call one. The page lists every global it holds whose name is
// Omaweb's, and every property of its own on the style sheets Omaweb adopted
// into it, once it is up and again after the shell has configured keyboard
// navigation, handed it a media key and asked whether it was edited, which
// is when a handle is used. The scrollbar's sheet is always there, so the
// sheets are never an empty list.
void QtEngineContractTest::qtLeavesThePageNoOmawebGlobal()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>loading</title>
        <script>
            globalThis.omawebGlobals = () => {
                const names = Reflect.ownKeys(globalThis).map(String)
                    .filter(name => name.startsWith("__omaweb"));
                const sheets = document.adoptedStyleSheets;
                for (const sheet of sheets)
                    names.push(...Reflect.ownKeys(sheet).map(name => "sheet." + String(name)));
                return (sheets.length > 0 ? "" : "no sheet:") + (names.join(",") || "none");
            };
            addEventListener("load", () => setTimeout(() => {
                document.title = "up:" + omawebGlobals();
            }, 300));
        </script>
    </head><body><p contenteditable="true">page</p></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"),
            QVariantMap {{QStringLiteral("j"), QStringLiteral("scroll-down")}}},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("keyboardNavigationConfiguration"), configuration},
        {QStringLiteral("keyboardNavigationScriptSource"), keyboardNavigationPageScript()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageTitle").toString().startsWith("up:"), 15000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("up:none"));

    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "configureKeyboardNavigation", Q_ARG(QVariant, configuration)));
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "invokeMediaAction", Q_ARG(QVariant, QStringLiteral("pause"))));
    // Asked last, and answered after the two before it have run, which is
    // when the page looks again.
    QObject answers;
    QJSEngine::setObjectOwnership(&answers, QJSEngine::CppOwnership);
    const auto callback
        = engine.evaluate(QStringLiteral("(answers => () => { answers.objectName = 'answered'; })"))
              .call({engine.newQObject(&answers)});
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "checkForEditedFormState", Q_ARG(QVariant, QVariant::fromValue(callback))));
    QTRY_COMPARE(answers.objectName(), QStringLiteral("answered"));

    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    QVERIFY(QMetaObject::invokeMethod(webView, "runJavaScript",
        Q_ARG(QString, QStringLiteral("document.title = 'used:' + omawebGlobals();"))));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageTitle").toString().startsWith("used:"), 5000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("used:none"));
}

// A media key the desktop sends reaches the handler the page registered for
// it, and a key the page registered nothing for reaches the element on show.
// No sound plays: the page's media has no source.
void QtEngineContractTest::qtHandsAMediaKeyToThePagesOwnHandler()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>loading</title></head><body>
        <video id="video"></video>
        <script>
            const heard = [];
            const tell = () => { document.title = heard.join(",") || "ready"; };
            navigator.mediaSession.setActionHandler("nexttrack", () => {
                heard.push("next");
                tell();
            });
            const video = document.getElementById("video");
            video.pause = () => {
                heard.push("paused");
                tell();
            };
            addEventListener("load", tell);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);

    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "invokeMediaAction", Q_ARG(QVariant, QStringLiteral("next"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("next"), 5000);
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "invokeMediaAction", Q_ARG(QVariant, QStringLiteral("pause"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("next,paused"), 5000);
}

// Omaweb wraps the media session's setters in the page's own world, and a
// page that inspects the session finds it shaped as Chromium shapes it: the
// same names on the same objects, with the same flags, and functions of the
// same name and length. The page's own frame has the wrapper and a blank
// subframe does not, since the script runs in no subframe, so the subframe
// is Chromium's own answer. The functions' source is not compared: it is
// Omaweb's, and hiding it would mean replacing Function.prototype.toString
// for the whole page, which a page can detect in turn.
void QtEngineContractTest::qtShapesTheMediaSessionAsChromiumDoes()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>loading</title></head><body>
        <iframe src="about:blank"></iframe>
        <script>
            const describe = value => value === undefined ? "-"
                : typeof value === "function"
                    ? "function " + value.name + "/" + value.length + "/" + ("prototype" in value)
                    : typeof value;
            const shape = view => {
                const session = view.navigator.mediaSession;
                const prototype = view.MediaSession.prototype;
                const names = Object.getOwnPropertyNames(prototype).sort();
                const lines = [
                    "own: " + Reflect.ownKeys(session).map(String).join(","),
                    "prototype: " + names.join(","),
                    "shared: " + (session.setActionHandler === prototype.setActionHandler),
                ];
                try {
                    session.setActionHandler("unheard-of", () => {});
                    lines.push("refused: nothing");
                } catch (error) {
                    lines.push("refused: " + error.name + " " + error.message);
                }
                for (const name of names) {
                    const property = Object.getOwnPropertyDescriptor(prototype, name);
                    lines.push(name + ": " + [property.enumerable, property.configurable,
                        property.writable, describe(property.get), describe(property.set),
                        describe(property.value)].join(" "));
                }
                return lines;
            };
            addEventListener("load", () => {
                const page = shape(window);
                const chromium = shape(document.querySelector("iframe").contentWindow);
                const differences = page.filter((line, index) => line !== chromium[index]);
                document.title = differences.length === 0 && page.length === chromium.length
                    ? "same" : "differs: " + differences.join(" | ");
            });
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageTitle").toString() == QStringLiteral("same")
            || adapter->property("pageTitle").toString().startsWith("differs"),
        15000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("same"));
}

// Closing a tab asks first when the reader has typed into it, and text typed
// into an editable element has no default value to compare with, so the page
// is watched for it as it is typed.
void QtEngineContractTest::qtTellsAnEditedContentEditableFromAnUntouchedOne()
{
    PageServer server(R"HTML(<!doctype html><html><head><title>ready</title></head>
        <body><div id="note" contenteditable="true">note</div></body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    QTRY_VERIFY(!adapter->property("loading").toBool());

    QObject answers;
    QJSEngine::setObjectOwnership(&answers, QJSEngine::CppOwnership);
    const auto ask = [&] {
        answers.setObjectName({});
        const auto callback
            = engine
                  .evaluate(QStringLiteral(
                      "(answers => edited => { answers.objectName = String(edited); })"))
                  .call({engine.newQObject(&answers)});
        QVERIFY(QMetaObject::invokeMethod(adapter.get(), "checkForEditedFormState",
            Q_ARG(QVariant, QVariant::fromValue(callback))));
    };

    ask();
    QTRY_COMPARE(answers.objectName(), QStringLiteral("false"));

    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    QVERIFY(QMetaObject::invokeMethod(webView, "runJavaScript",
        Q_ARG(QString,
            QStringLiteral("document.getElementById('note').focus();"
                           "document.execCommand('insertText', false, 'typed');"
                           "document.title = 'typed';"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("typed"));
    ask();
    QTRY_COMPARE(answers.objectName(), QStringLiteral("true"));
}

// A binding the reader changes reaches the pages already open, not only the
// ones loaded after it: a page that came up with keyboard navigation off
// scrolls on its key once the shell turns it on.
void QtEngineContractTest::qtReconfiguresKeyboardNavigationOnAnOpenPage()
{
    const QByteArray html(R"HTML(<!doctype html><title>ready</title>
        <body style="margin:0"><div style="height:3000px"></div>
        <script>
            addEventListener("scroll", () => {
                if (scrollY > 0) document.title = "scrolled";
            });
        </script>)HTML");
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QFile page(root.filePath(QStringLiteral("keyboard.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    QCOMPARE(page.write(html), html.size());
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), false},
        {QStringLiteral("bindings"),
            QVariantMap {{QStringLiteral("j"), QStringLiteral("scroll-down")}}},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("currentUrl"), QUrl::fromLocalFile(page.fileName())},
        {QStringLiteral("keyboardNavigationConfiguration"), configuration},
        {QStringLiteral("keyboardNavigationScriptSource"), keyboardNavigationPageScript()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    window.requestActivate();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_VERIFY(adapter->property("pageHasFocus").toBool());
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("ready"));

    // Off, the key is the page's and nothing moves.
    QTest::keyClick(&window, Qt::Key_J);
    QTest::qWait(300);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("ready"));

    configuration.insert(QStringLiteral("enabled"), true);
    QVERIFY(QMetaObject::invokeMethod(
        adapter.get(), "configureKeyboardNavigation", Q_ARG(QVariant, configuration)));
    QTest::qWait(50);
    QTest::keyClick(&window, Qt::Key_J);
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("scrolled"), 5000);
}

// What keyboard navigation draws in a page, the key sequence it is reading
// and the hint layer, carries no name of Omaweb's: its ids are the view's own
// token and a letter, and a page that watches every element added to it
// learns nothing it could look for in another view.
void QtEngineContractTest::qtNamesTheLinkHintsByTheViewsOwnToken()
{
    const QByteArray html(R"HTML(<!doctype html><title>ready</title>
        <a href="#target">Target</a>
        <script>
            const ids = [];
            const collect = node => {
                if (node.nodeType !== Node.ELEMENT_NODE) return;
                if (node.id) ids.push(node.id);
                for (const child of node.children) collect(child);
            };
            new MutationObserver(records => {
                for (const record of records) record.addedNodes.forEach(collect);
            }).observe(document.documentElement, { childList: true, subtree: true });
            const press = key => dispatchEvent(new KeyboardEvent("keydown", {
                key, bubbles: true, cancelable: true
            }));
            // A sequence's first key, left to run out, then the hints.
            setTimeout(() => press("g"), 300);
            setTimeout(() => press("f"), 1300);
            setTimeout(() => { document.title = "ids:" + ids.join(","); }, 1800);
        </script>)HTML");
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QFile page(root.filePath(QStringLiteral("keyboard.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    QCOMPARE(page.write(html), html.size());
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const QVariantMap configuration = {
        {QStringLiteral("version"), 1},
        {QStringLiteral("enabled"), true},
        {QStringLiteral("bindings"),
            QVariantMap {
                {QStringLiteral("gg"), QStringLiteral("scroll-top")},
                {QStringLiteral("f"), QStringLiteral("open-link")},
            }},
        {QStringLiteral("passthroughAll"), false},
        {QStringLiteral("passthroughKeys"), QStringList {}},
    };
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("currentUrl"), QUrl::fromLocalFile(page.fileName())},
        {QStringLiteral("keyboardNavigationConfiguration"), configuration},
        {QStringLiteral("keyboardNavigationScriptSource"), keyboardNavigationPageScript()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const auto token = adapter->property("keyboardHintToken").toString();
    QVERIFY(token.size() >= 8);
    QVERIFY(!token.contains(QStringLiteral("omaweb"), Qt::CaseInsensitive));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageTitle").toString().startsWith("ids:"), 15000);
    QCOMPARE(
        adapter->property("pageTitle").toString(), QStringLiteral("ids:%1s,%1h,%1i").arg(token));
}

// A page that asks for a tracker and is handed nothing waits forever, which is
// why the lists name a substitute for some of what they refuse. The page
// reports what it got: an image that loaded and measures one pixel came from
// the vendored library, and one that failed to load was simply refused.
void QtEngineContractTest::qtServesTheSubstitutesTheListsName()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>
            const load = (path, mark) => new Promise(resolve => {
                const image = new Image();
                image.onload = () => resolve(image.naturalWidth === 1 ? mark : "?");
                image.onerror = () => resolve("-");
                image.src = path;
            });
            Promise.all([
                load("/tracker.gif", "S"),
                load("/banner.gif", "B"),
            ]).then(marks => { document.title = marks.join(""); });
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("/tracker.gif$image,redirect=1x1.gif\n"
                                               "/banner.gif$image"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));

    // The substitute stood in for the first request; the second was refused
    // outright, because no rule named anything to put in its place.
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("S-"), 15000);

    // Neither image reached the site: the substitute came out of the vendored
    // library rather than off the network, and the refusal was a refusal.
    QVERIFY(!server.requested().contains(QStringLiteral("/tracker.gif")));
    QVERIFY(!server.requested().contains(QStringLiteral("/banner.gif")));
}

// Chromium draws an image whose request failed as a broken-image icon, so a
// refusal on its own leaves a hole where the ad was, and a page measuring its
// own bait reads the bait as shown. The element whose request was refused, or
// answered with a substitute, is taken out of the layout instead, in a
// subframe as in the main frame. A request that failed for any other reason is
// left as the engine draws it: the collapse follows a refusal, not an error.
// The tally counts the refusals as before; the collapse is not a fifth.
//
// The late image is added once the first batch has long been delivered, and
// reads its own display from its error handler, which runs after the
// document's own listener: an address refused earlier is still held against
// the element that names it later. The address carries characters the page
// and the engine each write their own way, so the two spellings have to meet.
void QtEngineContractTest::qtCollapsesTheElementWhoseRequestItRefused()
{
    // The frame reports its own image to the page, because the page cannot
    // read into a frame of another origin, and the page puts both in its title
    // every time either changes.
    PageServer frameServer(R"HTML(<!doctype html><html><body>
        <img id="refused" src="/banner.gif">
        <script>
            const report = () => parent.postMessage("frame=" + getComputedStyle(
                document.getElementById("refused")).display, "*");
            setInterval(report, 50);
        </script>
    </body></html>)HTML");
    QVERIFY(frameServer.listen(QHostAddress::LocalHost));
    PageServer server(QStringLiteral(R"HTML(<!doctype html><html><body>
        <img id="refused" src="/banner.gif?bait=&auml; b">
        <img id="substituted" src="/tracker.gif">
        <img id="failed" src="http://127.0.0.1:1/unreachable.gif">
        <iframe src="http://127.0.0.1:%1/frame.html"></iframe>
        <script>
            let frame = "frame=?";
            let late = "late=?";
            addEventListener("message", event => { frame = event.data; });
            const display = id => id + "=" + getComputedStyle(
                document.getElementById(id)).display;
            setInterval(() => {
                document.title = [display("refused"), display("substituted"),
                    display("failed"), frame, late].join(" ");
            }, 50);
            setTimeout(() => {
                const image = document.createElement("img");
                image.onerror = () => { late = "late=" + getComputedStyle(image).display; };
                image.src = "/banner.gif?bait=\u00e4 b";
                document.body.appendChild(image);
            }, 1500);
        </script>
    </body></html>)HTML")
            .arg(frameServer.serverPort())
            .toUtf8());
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("/tracker.gif$image,redirect=1x1.gif\n"
                                               "/banner.gif$image"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));

    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        QStringLiteral("refused=none substituted=none failed=inline frame=none late=none"), 15000);
    // A refusal, a substitute and the late refusal in the page, and a refusal
    // in its frame.
    QTRY_COMPARE_WITH_TIMEOUT(contentBlocker.refusalTally(QString(), pageUrl), 4, 5000);
    QVERIFY(!server.requested().contains(QStringLiteral("/banner.gif")));
    QVERIFY(!frameServer.requested().contains(QStringLiteral("/banner.gif")));
}

// HTTPS-only mode sends a page's plain address over HTTPS before it leaves.
// `upgrade.example` is mapped to this machine and is not a local-development
// name, so its load goes to the page server as TLS, which a plain HTTP server
// cannot answer: the view names the failure by the plain address the reader
// asked for. Let through once, the same address loads over HTTP; a local
// address is never upgraded at all.
void QtEngineContractTest::qtSendsAPagesPlainAddressOverHttps()
{
    PageServer server(R"HTML(<!doctype html><title>plain</title>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);
    omaweb::HttpsOnly httpsOnly(root.filePath(QStringLiteral("config")));
    engineContentBlocker.setHttpsOnly(&httpsOnly);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
        {QStringLiteral("spaceId"), QStringLiteral("space-1")},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const QUrl plain(
        QStringLiteral("http://upgrade.example:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", plain));
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("httpsUpgradeFailure").toMap().contains(QStringLiteral("plainUrl")),
        15000);
    const auto failure = adapter->property("httpsUpgradeFailure").toMap();
    QCOMPARE(failure.value(QStringLiteral("plainUrl")).toUrl(), plain);
    QCOMPARE(failure.value(QStringLiteral("reason")).toString(), QStringLiteral("unreachable"));
    QVERIFY(!server.requested().contains(QStringLiteral("/page.html")));

    httpsOnly.allowOnce(QStringLiteral("space-1"), plain);
    QVERIFY(adapter->setProperty("currentUrl", plain));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("plain"), 15000);
    QVERIFY(server.requested().contains(QStringLiteral("/page.html")));
    QVERIFY(adapter->property("httpsUpgradeFailure").toMap().isEmpty());
    QVERIFY(!adapter->property("arrivedThroughHttpsUpgrade").toBool());

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/local.html").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(server.requested().contains(QStringLiteral("/local.html")), 15000);
    QVERIFY(adapter->property("httpsUpgradeFailure").toMap().isEmpty());
}

// Only the page's own address is upgraded, however it got there. A plain
// image on a page is the engine's mixed-content policy's and goes as asked; a
// redirect to a plain address is a page's address like a typed one; and a
// form sent to a plain address is refused rather than redirected, because a
// redirect would drop its body. Each page starts at 127.0.0.1, which the mode
// leaves alone, and names `upgrade.example`, which it does not.
void QtEngineContractTest::qtUpgradesOnlyWhatArrivesAtAPagesOwnAddress()
{
    PageServer target(R"HTML(<!doctype html><title>target</title>)HTML");
    QVERIFY(target.listen(QHostAddress::LocalHost));
    const auto remote
        = QByteArray("http://upgrade.example:") + QByteArray::number(target.serverPort());
    PageServer imagePage(R"HTML(<!doctype html><title>image</title><img src=")HTML" + remote
        + R"HTML(/pixel.gif">)HTML");
    QVERIFY(imagePage.listen(QHostAddress::LocalHost));
    PageServer redirectPage(QByteArray(), remote + "/moved.html");
    QVERIFY(redirectPage.listen(QHostAddress::LocalHost));
    PageServer formPage(R"HTML(<!doctype html><title>form</title><form method="post" action=")HTML"
        + remote + R"HTML(/submit"><input name="a" value="b"></form>
<script>document.forms[0].submit();</script>)HTML");
    QVERIFY(formPage.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);
    omaweb::HttpsOnly httpsOnly(root.filePath(QStringLiteral("config")));
    engineContentBlocker.setHttpsOnly(&httpsOnly);
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
        {QStringLiteral("spaceId"), QStringLiteral("space-1")},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    const auto failureReason = [&adapter] {
        return adapter->property("httpsUpgradeFailure")
            .toMap()
            .value(QStringLiteral("reason"))
            .toString();
    };

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(imagePage.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(target.requested().contains(QStringLiteral("/pixel.gif")), 15000);

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/redirect").arg(redirectPage.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(failureReason(), QStringLiteral("unreachable"), 15000);
    QCOMPARE(
        adapter->property("httpsUpgradeFailure").toMap().value(QStringLiteral("plainUrl")).toUrl(),
        QUrl(QString::fromLatin1(remote + "/moved.html")));
    QVERIFY(!target.requested().contains(QStringLiteral("/moved.html")));

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(formPage.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(failureReason(), QStringLiteral("form"), 15000);
    QVERIFY(!target.requested().contains(QStringLiteral("/submit")));
}

// A $removeparam rule refuses nothing. The request goes out, with the tracking
// parameters the rule names stripped off the address the site receives, so the
// assertion is about what arrived at the server rather than what the page saw.
// The frame is a navigation because that, a document and an XHR are the three
// kinds of request the option applies to when a rule names no type of its own.
void QtEngineContractTest::qtStripsTheParametersTheListsName()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>
            if (window.top === window) {
                const frame = document.createElement("iframe");
                frame.onload = () => { document.title = "asked"; };
                frame.src = "/frame.html?utm_source=ads&id=7";
                document.body.appendChild(frame);
            }
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("$removeparam=utm_source"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));

    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("asked"), 15000);
    QVERIFY2(server.requested().contains(QStringLiteral("/frame.html?id=7")),
        qPrintable(server.requested().join(QStringLiteral(", "))));
}

// The lists' $popup rules decide which windows a page gets to open, a link
// asking for a new tab included: that is how an ad link opens. A background
// tab takes a middle- or ctrl-click, which is the user asking rather than the
// page, and a site the user turned blocking off for opens whatever it likes.
void QtEngineContractTest::qtRefusesTheWindowsTheListsNameAndNoOthers()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    contentBlocker.setUserRules(QStringLiteral("||popads.example^$popup"));
    QTRY_VERIFY_WITH_TIMEOUT(!contentBlocker.compiling(), 5000);

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("contentBlocker"), QVariant::fromValue<QObject *>(&contentBlocker)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    const QUrl opener(QStringLiteral("https://site.example/article"));
    QVERIFY(adapter->setProperty("currentUrl", opener));

    const auto refused
        = [&adapter](QWebEngineNewWindowRequest::DestinationType destination, const QString &url) {
              QVariant result;
              const auto invoked = QMetaObject::invokeMethod(adapter.get(), "popupRefused",
                  Q_RETURN_ARG(QVariant, result),
                  Q_ARG(QVariant, QVariant::fromValue(static_cast<int>(destination))),
                  Q_ARG(QVariant, QVariant::fromValue(QUrl(url))));
              return invoked && result.toBool();
          };

    QVERIFY(refused(
        QWebEngineNewWindowRequest::InNewWindow, QStringLiteral("https://popads.example/win")));
    QVERIFY(refused(
        QWebEngineNewWindowRequest::InNewDialog, QStringLiteral("https://popads.example/win")));
    QVERIFY(refused(
        QWebEngineNewWindowRequest::InNewTab, QStringLiteral("https://popads.example/win")));
    QVERIFY(!refused(QWebEngineNewWindowRequest::InNewBackgroundTab,
        QStringLiteral("https://popads.example/win")));
    QVERIFY(!refused(
        QWebEngineNewWindowRequest::InNewDialog, QStringLiteral("https://pay.example/checkout")));

    contentBlocker.setSiteEnabled(opener, false);
    QVERIFY(!refused(
        QWebEngineNewWindowRequest::InNewWindow, QStringLiteral("https://popads.example/win")));
}

// QML's WebEngineProfile is QQuickWebEngineProfile, a different class from the
// QWebEngineProfile the widget API uses, and neither derives from the other.
// Attaching to only one of them leaves every request on a Space's profile
// unintercepted while Settings still reports the rules the lists contributed —
// blocking that says it is on and is not. The return value says so, and the
// QML that calls this discards it, so the assertion belongs here.
void QtEngineContractTest::qtAttachesBlockingToTheProfileQmlCreates()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(
        "import QtWebEngine\nWebEngineProfile { storageName: \"omaweb-attach\" }", QUrl());
    const std::unique_ptr<QObject> profile(component.create());
    QVERIFY2(profile, qPrintable(component.errorString()));
    QVERIFY(engineContentBlocker.attachToProfile(profile.get(), QStringLiteral("space-1")));

    QObject notAProfile;
    QVERIFY(!engineContentBlocker.attachToProfile(&notAProfile, QStringLiteral("space-1")));
}

void QtEngineContractTest::qtSendsNoEngineTokenInTheUserAgent_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// Sites such as WhatsApp Web refuse a user agent that names `QtWebEngine/x.y.z`
// and answer with their "update your browser" page. The token goes, along with
// the space that separated it, and the rest is the engine's own default so an
// engine update reports its own Chrome version.
void QtEngineContractTest::qtSendsNoEngineTokenInTheUserAgent()
{
    QFETCH(bool, privateWindow);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("privateBrowsing"), privateWindow},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    auto *profile = host->property("profile").value<QObject *>();
    QVERIFY(profile);
    const auto agent = profile->property("httpUserAgent").toString();
    QVERIFY2(!agent.contains(QStringLiteral("QtWebEngine")), qPrintable(agent));
    QVERIFY2(agent.contains(QRegularExpression(QStringLiteral("Chrome/\\d+\\.\\d+\\.\\d+\\.\\d+"))),
        qPrintable(agent));
    QVERIFY2(!agent.contains(QStringLiteral("  ")), qPrintable(agent));
    QVERIFY2(agent == agent.trimmed(), qPrintable(agent));

    // The rest is the engine's own default, read from a profile nobody has
    // touched, so a hard-coded string would not pass.
    QWebEngineProfile untouched;
    auto expected = untouched.httpUserAgent();
    expected.remove(QRegularExpression(QStringLiteral(" ?QtWebEngine/\\S+")));
    QVERIFY(expected != untouched.httpUserAgent());
    QCOMPARE(agent, expected);
}

void QtEngineContractTest::qtReportsTheHeaderUserAgentToThePage_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// The header and `navigator.userAgent` are one string, so a site that checks
// either reads the same browser.
void QtEngineContractTest::qtReportsTheHeaderUserAgentToThePage()
{
    QFETCH(bool, privateWindow);
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>
            document.title = navigator.userAgent + "|"
                + navigator.userAgentData.brands.map(brand => brand.brand).join(",");
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("privateBrowsing"), privateWindow},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    auto *profile = host->property("profile").value<QObject *>();
    QVERIFY(profile);
    const auto agent = profile->property("httpUserAgent").toString();

    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), QVariant::fromValue(profile)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().contains(QLatin1Char('|')), 15000);
    const auto reported = adapter->property("pageTitle").toString().split(QLatin1Char('|'));
    QCOMPARE(reported.value(0), agent);
    QVERIFY2(
        !reported.value(0).contains(QStringLiteral("QtWebEngine")), qPrintable(reported.value(0)));
    // Client hints stay as the engine sets them.
    QVERIFY2(reported.value(1).contains(QStringLiteral("Chromium")), qPrintable(reported.value(1)));
    QCOMPARE(server.header(QStringLiteral("/page.html"), QStringLiteral("User-Agent")), agent);
}

void QtEngineContractTest::qtGivesAPageTheWindowChromeChromeDoes_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// Chrome's renderer gives every page `chrome.app`, `chrome.csi` and
// `chrome.loadTimes`, and Google's sign-in turns away a Chrome-like browser
// without `chrome.app` (#711). A page can tell a script's stand-in from
// Chrome's own by reading a function's source, so each must read as native
// code (#766). The expected answers are Chromium 154's, read from a page with
// no extension installed. The engine defines them with no help from Omaweb,
// in the main world and in a same-site, an `about:blank` and a `srcdoc` frame,
// and `installState()` asks the browser, which answers as Chrome does for a
// page that is not an installed app.
void QtEngineContractTest::qtGivesAPageTheWindowChromeChromeDoes()
{
#if OMAWEB_KNOWN_EXTENSIONS
    QFETCH(bool, privateWindow);
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>
            const describe = (win) => {
                const chrome = win.chrome;
                if (!chrome)
                    return "no chrome";
                const keys = (object) => object ? Object.keys(object).sort().join(",") : "";
                const app = chrome.app;
                return [
                    "chrome:" + keys(chrome),
                    "app:" + typeof app,
                    "members:" + (app ? Object.getOwnPropertyNames(app).sort().join(",") : ""),
                    "installed:" + (app && app.isInstalled),
                    "getDetails:" + (app && app.getDetails.toString()),
                    "details:" + (app && app.getDetails()),
                    "running:" + (app && app.runningState()),
                    "csi:" + typeof chrome.csi,
                    "csiSource:" + (chrome.csi && chrome.csi.toString()),
                    "csiKeys:" + keys(chrome.csi && chrome.csi()),
                    "loadTimes:" + typeof chrome.loadTimes,
                    "loadTimesSource:" + (chrome.loadTimes && chrome.loadTimes.toString()),
                ].join(" ");
            };
            if (window.top === window) {
                const answers = {};
                const names = ["main", "frame", "blank", "srcdoc", "installState"];
                window.describe = describe;
                window.report = (name, answer) => {
                    answers[name] = answer;
                    if (names.every((key) => key in answers))
                        document.title = names.map((key) => key + "=" + answers[key]).join("|");
                };
                report("main", describe(window));
                if (window.chrome && window.chrome.app)
                    chrome.app.installState((state) => report("installState", state));
                else
                    report("installState", "none");
                const frame = document.createElement("iframe");
                frame.src = "/frame.html";
                document.body.appendChild(frame);
                const blank = document.createElement("iframe");
                blank.onload = () => setTimeout(
                    () => report("blank", describe(blank.contentWindow)), 50);
                blank.src = "about:blank";
                document.body.appendChild(blank);
                const srcdoc = document.createElement("iframe");
                srcdoc.srcdoc = "<!doctype html><script>"
                    + "parent.report('srcdoc', parent.describe(window))<\/script>";
                document.body.appendChild(srcdoc);
            } else {
                parent.report("frame", describe(window));
            }
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("privateBrowsing"), privateWindow},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    auto *profile = host->property("profile").value<QObject *>();
    QVERIFY(profile);

    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), QVariant::fromValue(profile)},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().startsWith(QStringLiteral("main=")), 15000);
    const auto chrome = QStringList {
        QStringLiteral("chrome:app,csi,loadTimes"),
        QStringLiteral("app:object"),
        QStringLiteral("members:InstallState,RunningState,getDetails,getIsInstalled,installState,"
                       "isInstalled,runningState"),
        QStringLiteral("installed:false"),
        QStringLiteral("getDetails:function getDetails() { [native code] }"),
        QStringLiteral("details:null"),
        QStringLiteral("running:cannot_run"),
        QStringLiteral("csi:function"),
        QStringLiteral("csiSource:function () { [native code] }"),
        QStringLiteral("csiKeys:onloadT,pageT,startE,tran"),
        QStringLiteral("loadTimes:function"),
        QStringLiteral("loadTimesSource:function () { [native code] }"),
    }.join(QLatin1Char(' '));
    QCOMPARE(adapter->property("pageTitle").toString(),
        QStringLiteral("main=%1|frame=%1|blank=%1|srcdoc=%1|installState=not_installed")
            .arg(chrome));
#else
    QSKIP("Only Omaweb's own engine gives a page Chrome's window.chrome.");
#endif
}

void QtEngineContractTest::qtTellsEverySiteNotToSellTheReadersData_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// Global Privacy Control is two halves the specification requires together:
// `Sec-GPC: 1` on every request, and `navigator.globalPrivacyControl` reading
// `true` in every frame. Both ride the profile, so a Space's profile and the
// Private windows' shared one send them alike, and every request that leaves
// a page sends the header — the document, a frame the engine loads on its
// behalf, an image, a fetch. Off turns both off, and on brings both back.
void QtEngineContractTest::qtTellsEverySiteNotToSellTheReadersData()
{
    QFETCH(bool, privateWindow);
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>
            if (window.top === window) {
                const answers = {};
                window.report = (name, value) => {
                    answers[name] = String(value);
                    if (Object.keys(answers).length < 4) return;
                    document.title = ["main", "frame", "image", "fetch"]
                        .map(key => key + ":" + answers[key]).join(" ");
                };
                report("main", navigator.globalPrivacyControl);
                const image = new Image();
                image.onload = image.onerror = () => report("image", "asked");
                image.src = "/pixel.gif" + location.search;
                fetch("/data.json" + location.search).then(() => report("fetch", "asked"));
                const frame = document.createElement("iframe");
                frame.src = "/frame.html" + location.search;
                document.body.appendChild(frame);
            } else {
                parent.report("frame", navigator.globalPrivacyControl);
            }
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::GlobalPrivacyControl control(root.filePath(QStringLiteral("config")));
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker, &control);

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> profileHost;
    QVariantMap viewProperties {
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    };
    if (privateWindow) {
        profileHost.reset(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
            {QStringLiteral("privateBrowsing"), true},
            {QStringLiteral("engineContentBlocker"),
                QVariant::fromValue<QObject *>(&engineContentBlocker)},
        }));
        QVERIFY2(profileHost, qPrintable(profileComponent.errorString()));
        viewProperties.insert(QStringLiteral("sharedProfile"), profileHost->property("profile"));
    }
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties(viewProperties));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    const auto pageUrl = [&server](const QString &query) {
        return QUrl(
            QStringLiteral("http://127.0.0.1:%1/page.html?%2").arg(server.serverPort()).arg(query));
    };
    const QStringList paths {QStringLiteral("/page.html"), QStringLiteral("/frame.html"),
        QStringLiteral("/pixel.gif"), QStringLiteral("/data.json")};
    const auto header = [&server, &paths](const QString &query) {
        QStringList values;
        for (const auto &path : paths) {
            values.append(
                server.header(path + QLatin1Char('?') + query, QStringLiteral("Sec-GPC")));
        }
        return values;
    };

    QVERIFY(adapter->setProperty("currentUrl", pageUrl(QStringLiteral("on"))));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        QStringLiteral("main:true frame:true image:asked fetch:asked"), 15000);
    QCOMPARE(header(QStringLiteral("on")), QStringList(4, QStringLiteral("1")));

    control.setEnabled(false);
    server.forget();
    QVERIFY(adapter->setProperty("currentUrl", pageUrl(QStringLiteral("off"))));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        QStringLiteral("main:undefined frame:undefined image:asked fetch:asked"), 15000);
    QCOMPARE(header(QStringLiteral("off")), QStringList(4, QString()));

    control.setEnabled(true);
    server.forget();
    QVERIFY(adapter->setProperty("currentUrl", pageUrl(QStringLiteral("again"))));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        QStringLiteral("main:true frame:true image:asked fetch:asked"), 15000);
    QCOMPARE(header(QStringLiteral("again")), QStringList(4, QStringLiteral("1")));
}

void QtEngineContractTest::qtSendsTheReadersFirstLanguage_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// A site that picks its language from the request, or from `navigator.languages`, hears the
// same one: the first of the locale the browser was started under, as `fi-FI` for `fi_FI`
// (#735). It rides the profile, so a Space's profile and the Private windows' shared one send
// the same value.
void QtEngineContractTest::qtSendsTheReadersFirstLanguage()
{
    QFETCH(bool, privateWindow);
    const auto previous = qgetenv("LC_ALL");
    qputenv("LC_ALL", "fi_FI.UTF-8");
    const auto restore = qScopeGuard([&previous] {
        if (previous.isNull()) {
            qunsetenv("LC_ALL");
        } else {
            qputenv("LC_ALL", previous);
        }
    });
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>document.title = navigator.languages.join(",");</script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::GlobalPrivacyControl control(root.filePath(QStringLiteral("config")));
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker, &control);

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> profileHost;
    QVariantMap viewProperties {
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    };
    if (privateWindow) {
        profileHost.reset(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
            {QStringLiteral("privateBrowsing"), true},
            {QStringLiteral("engineContentBlocker"),
                QVariant::fromValue<QObject *>(&engineContentBlocker)},
        }));
        QVERIFY2(profileHost, qPrintable(profileComponent.errorString()));
        viewProperties.insert(QStringLiteral("sharedProfile"), profileHost->property("profile"));
    }
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties(viewProperties));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("fi-FI"), 15000);
    QCOMPARE(server.header(QStringLiteral("/page.html"), QStringLiteral("Accept-Language")),
        QStringLiteral("fi-FI"));
}

namespace {

// What a page reads of the browser, joined with `|`: `navigator.userAgent`,
// the brands of `navigator.userAgentData`, its high-entropy `fullVersionList`
// and `navigator.languages`. Each list is sorted, since the engine's order is
// its own.
const QByteArray whatSitesSeePage = R"HTML(<!doctype html><html><body>
    <script>
        const named = list => list.map(entry => entry.brand + " " + entry.version).sort().join(",");
        navigator.userAgentData.getHighEntropyValues(["fullVersionList"]).then(values => {
            document.title = [navigator.userAgent, named(navigator.userAgentData.brands),
                named(values.fullVersionList), navigator.languages.join(",")].join("|");
        });
    </script>
</body></html>)HTML";

// Loads `whatSitesSeePage` from `server` in a view of `profile` and answers
// what it read, or nothing when it read nothing in time.
QStringList readWhatSitesSee(QQmlEngine &engine, QObject *profile, const PageServer &server)
{
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), QVariant::fromValue(profile)},
    }));
    if (!adapter) {
        qWarning("%s", qPrintable(component.errorString()));
        return {};
    }
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort())));
    const auto read = [&adapter] { return adapter->property("pageTitle").toString(); };
    if (!QTest::qWaitFor([&read] { return read().count(QLatin1Char('|')) == 3; }, 15000)) {
        return {};
    }
    return read().split(QLatin1Char('|'));
}

// A Space's profile, or the Private windows' shared one, attached to
// `engineContentBlocker` the way the shell builds every profile.
std::unique_ptr<QObject> attachedProfileHost(QQmlEngine &engine, const QString &path,
    bool privateWindow, omaweb::QtContentBlocker &engineContentBlocker)
{
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> host(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), path},
        {QStringLiteral("privateBrowsing"), privateWindow},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    }));
    if (!host) {
        qWarning("%s", qPrintable(component.errorString()));
    }
    return host;
}

} // namespace

void QtEngineContractTest::qtShowsPagesTheDiagnosticOverrides_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// `omaweb --diagnose report-chrome=152 --diagnose "brands=Chromium,Google Chrome"
// --diagnose language=sv-FI` (#753): a page reads Chrome 152 in the user agent,
// the brands and the full version list, the brand list named, and the one
// language, in the request as in script. A Space's profile and the Private
// windows' shared one present alike.
void QtEngineContractTest::qtShowsPagesTheDiagnosticOverrides()
{
    QFETCH(bool, privateWindow);
    PageServer server(whatSitesSeePage);
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::GlobalPrivacyControl control(root.filePath(QStringLiteral("config")));
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker, &control);
    omaweb::QtDiagnosticOverrides overrides(omaweb::readDiagnosticOverrides({
        QStringLiteral("omaweb"),
        QStringLiteral("--diagnose"),
        QStringLiteral("report-chrome=152"),
        QStringLiteral("--diagnose=brands=Chromium,Google Chrome"),
        QStringLiteral("--diagnose"),
        QStringLiteral("language=sv-FI"),
    }));
    QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached, &overrides,
        &omaweb::QtDiagnosticOverrides::attachToProfile);

    QQmlEngine engine;
    const auto host = attachedProfileHost(
        engine, root.filePath(QStringLiteral("profile")), privateWindow, engineContentBlocker);
    QVERIFY(host);
    const auto read
        = readWhatSitesSee(engine, host->property("profile").value<QObject *>(), server);
    QCOMPARE(read.size(), 4);

    const auto agent = read.at(0);
    QVERIFY2(agent.contains(QStringLiteral(" Chrome/152.0.0.0 ")), qPrintable(agent));
    QCOMPARE(agent.count(QStringLiteral("Chrome/")), 1);
    QVERIFY2(!agent.contains(QStringLiteral("QtWebEngine")), qPrintable(agent));
    QCOMPARE(read.at(1), QStringLiteral("Chromium 152,Google Chrome 152"));
    QCOMPARE(read.at(2), QStringLiteral("Chromium 152.0.0.0,Google Chrome 152.0.0.0"));
    QCOMPARE(read.at(3), QStringLiteral("sv-FI"));
    QCOMPARE(server.header(QStringLiteral("/page.html"), QStringLiteral("User-Agent")), agent);
    QCOMPARE(server.header(QStringLiteral("/page.html"), QStringLiteral("Accept-Language")),
        QStringLiteral("sv-FI"));
}

// `omaweb --diagnose report-chrome=152` alone (#753): the page reads Chrome 152
// in the user agent, the brands and the full version list, and every other
// brand the engine sends, the made-up one Chrome adds among them, stays as the
// engine sends it.
void QtEngineContractTest::qtReportsTheNamedChromeAlone()
{
    PageServer server(whatSitesSeePage);
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::GlobalPrivacyControl control(root.filePath(QStringLiteral("config")));
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker, &control);
    omaweb::QtDiagnosticOverrides overrides(
        omaweb::readDiagnosticOverrides({QStringLiteral("omaweb"), QStringLiteral("--diagnose"),
            QStringLiteral("report-chrome=152")}));
    QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached, &overrides,
        &omaweb::QtDiagnosticOverrides::attachToProfile);

    QWebEngineProfile untouched;
    const auto engineVersions = untouched.clientHints()->fullVersionList();
    const auto chromium = engineVersions.value(QStringLiteral("Chromium")).toString();
    QVERIFY(!chromium.isEmpty());
    QVERIFY(!chromium.startsWith(QStringLiteral("152.")));
    QStringList brands;
    QStringList fullVersions;
    for (auto brand = engineVersions.cbegin(); brand != engineVersions.cend(); ++brand) {
        const auto version = brand.value().toString();
        const auto chrome = version.section(u'.', 0, 0) == chromium.section(u'.', 0, 0);
        brands.append(
            brand.key() + u' ' + (chrome ? QStringLiteral("152") : version.section(u'.', 0, 0)));
        fullVersions.append(brand.key() + u' ' + (chrome ? QStringLiteral("152.0.0.0") : version));
    }
    brands.sort();
    fullVersions.sort();
    QVERIFY(engineVersions.size() > 1);

    QQmlEngine engine;
    const auto host = attachedProfileHost(
        engine, root.filePath(QStringLiteral("profile")), false, engineContentBlocker);
    QVERIFY(host);
    const auto read
        = readWhatSitesSee(engine, host->property("profile").value<QObject *>(), server);
    QCOMPARE(read.size(), 4);
    QVERIFY2(read.at(0).contains(QStringLiteral(" Chrome/152.0.0.0 ")), qPrintable(read.at(0)));
    QCOMPARE(read.at(1), brands.join(u','));
    QCOMPARE(read.at(2), fullVersions.join(u','));
    QCOMPARE(read.at(3), omaweb::acceptLanguage(omaweb::requestedLocale()));
}

// The overrides are the run's: a profile they were set on keeps none of them,
// so the same profile started again without the flag presents the engine's
// own, and nothing in its directory names them.
void QtEngineContractTest::qtKeepsNoDiagnosticOverridePastItsRun()
{
    PageServer server(whatSitesSeePage);
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    const auto profilePath = root.filePath(QStringLiteral("profile"));
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::GlobalPrivacyControl control(root.filePath(QStringLiteral("config")));

    // What the engine presents untouched: its user agent less the token
    // Omaweb drops, its own brands, and the reader's language.
    QWebEngineProfile untouched;
    auto engineAgent = untouched.httpUserAgent();
    engineAgent.remove(QRegularExpression(QStringLiteral(" ?QtWebEngine/\\S+")));
    const auto engineVersions = untouched.clientHints()->fullVersionList();
    QStringList engineBrands;
    QStringList engineFullVersions;
    for (auto brand = engineVersions.cbegin(); brand != engineVersions.cend(); ++brand) {
        const auto version = brand.value().toString();
        engineBrands.append(brand.key() + u' ' + version.section(u'.', 0, 0));
        engineFullVersions.append(brand.key() + u' ' + version);
    }
    engineBrands.sort();
    engineFullVersions.sort();
    QVERIFY(!engineBrands.contains(QStringLiteral("Omaweb Diagnose 152")));

    {
        omaweb::QtContentBlocker engineContentBlocker(&contentBlocker, &control);
        omaweb::QtDiagnosticOverrides overrides(omaweb::readDiagnosticOverrides({
            QStringLiteral("omaweb"),
            QStringLiteral("--diagnose=report-chrome=152"),
            QStringLiteral("--diagnose=brands=Chromium,Omaweb Diagnose"),
            QStringLiteral("--diagnose=language=eo"),
        }));
        QObject::connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached,
            &overrides, &omaweb::QtDiagnosticOverrides::attachToProfile);
        QQmlEngine engine;
        const auto host = attachedProfileHost(engine, profilePath, false, engineContentBlocker);
        QVERIFY(host);
        const auto read
            = readWhatSitesSee(engine, host->property("profile").value<QObject *>(), server);
        QCOMPARE(read.value(1), QStringLiteral("Chromium 152,Omaweb Diagnose 152"));
    }
    // The engine lets go of a profile's files once it is gone.
    QTest::qWait(500);

    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker, &control);
    QQmlEngine engine;
    const auto host = attachedProfileHost(engine, profilePath, false, engineContentBlocker);
    QVERIFY(host);
    const auto read
        = readWhatSitesSee(engine, host->property("profile").value<QObject *>(), server);
    QCOMPARE(read.size(), 4);
    QCOMPARE(read.at(0), engineAgent);
    QCOMPARE(read.at(1), engineBrands.join(u','));
    QCOMPARE(read.at(2), engineFullVersions.join(u','));
    QCOMPARE(read.at(3), omaweb::acceptLanguage(omaweb::requestedLocale()));

    QDirIterator files(root.path(), QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        QFile file(files.next());
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        QVERIFY2(!bytes.contains("Omaweb Diagnose"), qPrintable(file.fileName()));
        QVERIFY2(!bytes.contains("152.0.0.0"), qPrintable(file.fileName()));
    }
}

void QtEngineContractTest::qtDrawsAPageInTheReadersFonts_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// A page that names no family is drawn in the reader's, a page that names a
// size under the reader's floor is drawn at the floor, and both reach a page
// already open. The reader's fonts ride the profile, so a Space's profile and
// the Private windows' shared one draw alike. A family or a default size
// restyles the open page at once; the floor alone does not, and lands on the
// page's next layout, a reload or any other font change, which is what #293
// asked for and what the engine does. Zoom is a tab's and composes with the
// floor the way the engine composes them: the floor is a CSS size, so a
// zoomed page's floored text is zoomed too rather than floored again after,
// and a font change under a zoom leaves the zoom where the tab put it.
void QtEngineContractTest::qtDrawsAPageInTheReadersFonts()
{
    QFETCH(bool, privateWindow);
    // The title is what the page computes, re-read on a timer so that a
    // change reaching the open page shows up without a reload. A generic
    // family resolves to a name only when drawn, so the fixed-width face is
    // told apart by measuring the same word in the two candidate families,
    // named in the query, against the word as `pre` draws it.
    PageServer server(R"HTML(<!doctype html><html><body>
        <p id="text">text</p><pre><span id="code">code</span></pre>
        <span id="small" style="font-size: 6px">small</span>
        <span id="engine">code</span><span id="chosen">code</span>
        <script>
            const params = new URLSearchParams(location.search);
            const probes = ["engine", "chosen"];
            for (const probe of probes) {
                document.getElementById(probe).style.fontFamily =
                    JSON.stringify(params.get(probe));
            }
            const style = (id) => getComputedStyle(document.getElementById(id));
            const width = (id) => document.getElementById(id).getBoundingClientRect().width;
            const read = () => {
                for (const probe of probes) {
                    document.getElementById(probe).style.fontSize = style("code").fontSize;
                }
                const fixed = probes.find((probe) => width(probe) === width("code")) || "neither";
                return [style("text").fontFamily, style("text").fontSize, "fixed:" + fixed,
                    style("code").fontSize, style("small").fontSize,
                    "zoom:" + window.devicePixelRatio].join(" | ");
            };
            setInterval(() => {
                const now = read();
                if (document.title !== now) document.title = now;
            }, 50);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    const auto installed = QFontDatabase::families();
    QVERIFY2(installed.size() >= 2, "the host offers too few families to choose between");

    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);
    omaweb::FontSettings fontSettings(root.filePath(QStringLiteral("config")), installed);
    omaweb::QtPageFonts pageFonts(&fontSettings);
    QVERIFY(pageFonts.available());
    connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached, &pageFonts,
        &omaweb::QtPageFonts::attachToProfile);

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> profileHost;
    QVariantMap viewProperties {
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    };
    if (privateWindow) {
        profileHost.reset(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
            {QStringLiteral("privateBrowsing"), true},
            {QStringLiteral("engineContentBlocker"),
                QVariant::fromValue<QObject *>(&engineContentBlocker)},
        }));
        QVERIFY2(profileHost, qPrintable(profileComponent.errorString()));
        viewProperties.insert(QStringLiteral("sharedProfile"), profileHost->property("profile"));
    }
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties(viewProperties));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    // The engine's own defaults were read off the profile as it attached.
    const auto engineFonts = fontSettings.pageFonts();
    QVERIFY(!engineFonts.standardFamily.isEmpty());
    QVERIFY(!engineFonts.fixedFamily.isEmpty());
    QVERIFY(engineFonts.fontSize > 0);
    // Families the engine was not going to use, so that a change can only
    // have come from the setting; a proportional face for the fixed slot,
    // whose word measures unlike any monospace one.
    const auto other = [&installed](const QString &current) {
        for (const auto &family : installed) {
            if (family != current && !QFontDatabase::isFixedPitch(family)) {
                return family;
            }
        }
        return QString {};
    };
    const auto standard = other(engineFonts.standardFamily);
    const auto fixed = other(engineFonts.fixedFamily);
    QVERIFY(!standard.isEmpty());
    QVERIFY(!fixed.isEmpty());

    QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("engine"), engineFonts.fixedFamily);
    query.addQueryItem(QStringLiteral("chosen"), fixed);
    pageUrl.setQuery(query);
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    const auto quoted = [](const QString &family) {
        return family.contains(QLatin1Char(' ')) ? QLatin1Char('"') + family + QLatin1Char('"')
                                                 : family;
    };
    const auto report = [&quoted](const QString &standard, int size, const QString &fixed,
                            int codeSize, const QString &small, const QString &zoom) {
        return QStringLiteral("%1 | %2px | fixed:%3 | %4px | %5 | zoom:%6")
            .arg(quoted(standard), QString::number(size), fixed, QString::number(codeSize), small,
                zoom);
    };
    // The page is drawn in the engine's fonts until the reader says otherwise.
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().contains(QStringLiteral("fixed:")), 15000);
    const auto initial = adapter->property("pageTitle").toString();
    const auto engineFixedSize = initial.section(QStringLiteral(" | "), 3, 3).chopped(2).toInt();
    QVERIFY(engineFixedSize > 0);
    QCOMPARE(initial,
        report(engineFonts.standardFamily, engineFonts.fontSize, QStringLiteral("engine"),
            engineFixedSize, QStringLiteral("6px"), QStringLiteral("1")));

    // The floor alone leaves the open page as it was, and a reload takes it.
    fontSettings.setPageSize(omaweb::FontSettings::PageSize::Minimum, 12);
    QTest::qWait(500);
    QCOMPARE(adapter->property("pageTitle").toString(), initial);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        report(engineFonts.standardFamily, engineFonts.fontSize, QStringLiteral("engine"),
            engineFixedSize, QStringLiteral("12px"), QStringLiteral("1")),
        15000);

    // The fixed-width size keeps the engine's own distance below the default
    // size, so code stays a step smaller than prose the way it was.
    const auto chosenFixedSize = 20 - (engineFonts.fontSize - engineFixedSize);
    fontSettings.setPageFamily(omaweb::FontSettings::PageFamily::Standard, standard);
    fontSettings.setPageFamily(omaweb::FontSettings::PageFamily::Fixed, fixed);
    fontSettings.setPageSize(omaweb::FontSettings::PageSize::Default, 20);
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        report(standard, 20, QStringLiteral("chosen"), chosenFixedSize, QStringLiteral("12px"),
            QStringLiteral("1")),
        15000);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "setZoomFactor", Q_ARG(QVariant, 1.5)));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        report(standard, 20, QStringLiteral("chosen"), chosenFixedSize, QStringLiteral("12px"),
            QStringLiteral("1.5")),
        15000);
    // A default size restyles the page, and the floor set beside it rides
    // along; neither touches the zoom.
    fontSettings.setPageSize(omaweb::FontSettings::PageSize::Minimum, 14);
    fontSettings.setPageSize(omaweb::FontSettings::PageSize::Default, 22);
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        report(standard, 22, QStringLiteral("chosen"), chosenFixedSize + 2, QStringLiteral("14px"),
            QStringLiteral("1.5")),
        15000);
    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.5);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "setZoomFactor", Q_ARG(QVariant, 1.0)));

    // Reset is the engine's own again, not a number remembered from before.
    fontSettings.setPageFamily(omaweb::FontSettings::PageFamily::Standard, QString());
    fontSettings.setPageFamily(omaweb::FontSettings::PageFamily::Fixed, QString());
    fontSettings.setPageSize(omaweb::FontSettings::PageSize::Default, 0);
    fontSettings.setPageSize(omaweb::FontSettings::PageSize::Minimum, 0);
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), initial, 15000);
}

void QtEngineContractTest::qtOffersACallThePublicInterfaceOnly_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space's profile") << false;
    QTest::newRow("the private profile") << true;
}

// The WebRTC address policy rides the profile the way the reader's fonts do,
// so a Space's profile and the Private windows' shared one restrict a call
// alike, and a view reads the restriction off its profile. The attribute is
// what the engine promises about a candidate list, and this reads it back
// through the view's public settings rather than gathering candidates: what a
// host offers depends on its interfaces, and a runner with one interface
// gathers the same one address either way.
void QtEngineContractTest::qtOffersACallThePublicInterfaceOnly()
{
    QFETCH(bool, privateWindow);
    QTemporaryDir root;
    QVERIFY(root.isValid());
    omaweb::ContentBlocker contentBlocker(root.path(), omaweb::ContentBlocker::DefaultLists::None);
    omaweb::QtContentBlocker engineContentBlocker(&contentBlocker);
    omaweb::WebRtcPolicy policy(root.filePath(QStringLiteral("config")));
    omaweb::QtWebRtcPolicy enginePolicy(&policy);
    QVERIFY(enginePolicy.available());
    connect(&engineContentBlocker, &omaweb::QtContentBlocker::profileAttached, &enginePolicy,
        &omaweb::QtWebRtcPolicy::attachToProfile);

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    std::unique_ptr<QObject> profileHost;
    QVariantMap viewProperties {
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("engineContentBlocker"),
            QVariant::fromValue<QObject *>(&engineContentBlocker)},
    };
    if (privateWindow) {
        profileHost.reset(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
            {QStringLiteral("privateBrowsing"), true},
            {QStringLiteral("engineContentBlocker"),
                QVariant::fromValue<QObject *>(&engineContentBlocker)},
        }));
        QVERIFY2(profileHost, qPrintable(profileComponent.errorString()));
        viewProperties.insert(QStringLiteral("sharedProfile"), profileHost->property("profile"));
    }
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties(viewProperties));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    auto *settings = webView->property("settings").value<QObject *>();
    QVERIFY(settings);
    const auto publicInterfacesOnly
        = [settings] { return settings->property("webRTCPublicInterfacesOnly").toBool(); };

    // On from the first page, before the reader has set anything up.
    QVERIFY(publicInterfacesOnly());

    // Off reaches the open profile without a restart, and on comes back the
    // same way.
    policy.setPublicInterfacesOnly(false);
    QVERIFY(!publicInterfacesOnly());
    policy.setPublicInterfacesOnly(true);
    QVERIFY(publicInterfacesOnly());
}

// An extension reads where its window is through chrome.windows and places a
// window of its own from that (#684). The engine asks about the view a call
// came from, which is the page's QtWebEngine view, and Omaweb answers with the
// window that view is drawn in: the main window, or the Tab window a tab was
// popped out into. A call with no page behind it, an extension's worker, is
// answered with the main window.
void QtEngineContractTest::qtTellsAnExtensionWhereThePagesWindowIs()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *page = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(page);

    QQuickWindow mainWindow;
    mainWindow.setGeometry(120, 80, 1400, 900);
    QQuickWindow tabWindow;
    tabWindow.setGeometry(1600, 40, 1024, 768);
    omaweb::QtExtensionWindows windows(omaweb::QtExtensionWindows::Positions::FromPlatform);
    windows.setMainWindow(&mainWindow);

    // A tab in the main window, and a worker, which no page is behind.
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(mainWindow.contentItem());
    QCOMPARE(windows.geometryOf(page), mainWindow.frameGeometry());
    QCOMPARE(windows.geometryOf(nullptr), mainWindow.frameGeometry());
    // Never shown, so no frame is drawn and the frame is the size asked for.
    QCOMPARE(windows.geometryOf(page).size(), QSize(1400, 900));

    // Popped out, the tab's engine is lent to its Tab window.
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(tabWindow.contentItem());
    QCOMPARE(windows.geometryOf(page), tabWindow.frameGeometry());
    QCOMPARE(windows.geometryOf(page).size(), QSize(1024, 768));
    QCOMPARE(windows.geometryOf(nullptr), mainWindow.frameGeometry());

    // The reader resizes the Tab window, and the next call reads the new size.
    tabWindow.resize(800, 500);
    QCOMPARE(windows.geometryOf(page).size(), QSize(800, 500));

    // A page drawn in no window is answered with the main window.
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(nullptr);
    QCOMPARE(windows.geometryOf(page), mainWindow.frameGeometry());
}

// Wayland tells no window where it is, so the window is reported at the top
// left and only its size is real.
void QtEngineContractTest::qtTellsAnExtensionNoPositionWhereThePlatformHasNone()
{
    QQuickWindow mainWindow;
    mainWindow.setGeometry(120, 80, 1400, 900);
    omaweb::QtExtensionWindows windows(omaweb::QtExtensionWindows::Positions::Unknown);
    windows.setMainWindow(&mainWindow);
    QCOMPARE(windows.geometryOf(nullptr), QRect(0, 0, 1400, 900));
}

// Wayland, under either of Qt's names for it, is the platform that tells a
// window nothing about where it is. Elsewhere the platform's position stands,
// and a browser picks its answer from the platform it runs on.
void QtEngineContractTest::qtKnowsWhichPlatformsSayWhereAWindowIs()
{
    using Positions = omaweb::QtExtensionWindows::Positions;
    QCOMPARE(
        omaweb::QtExtensionWindows::positionsOn(QStringLiteral("wayland")), Positions::Unknown);
    QCOMPARE(
        omaweb::QtExtensionWindows::positionsOn(QStringLiteral("wayland-egl")), Positions::Unknown);
    QCOMPARE(
        omaweb::QtExtensionWindows::positionsOn(QStringLiteral("xcb")), Positions::FromPlatform);
    QCOMPARE(
        omaweb::QtExtensionWindows::positionsOn(QStringLiteral("cocoa")), Positions::FromPlatform);

    // The tests run offscreen, which says where a window is.
    QQuickWindow mainWindow;
    mainWindow.setGeometry(120, 80, 1400, 900);
    omaweb::QtExtensionWindows windows;
    windows.setMainWindow(&mainWindow);
    QCOMPARE(windows.geometryOf(nullptr).topLeft(), QPoint(120, 80));
}

#if OMAWEB_KNOWN_EXTENSIONS && OMAWEB_EXTENSION_WINDOW_GEOMETRY
// The answers above reach an extension only through the profile it runs in.
// Attached to that profile, Omaweb is what the engine asks, so a Known
// extension's page reads the window it is drawn in rather than the engine's
// guess of the top left and the page's own size.
void QtEngineContractTest::qtAnswersAKnownExtensionThroughItsProfile()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QDir extension(root.filePath(QStringLiteral("windows")));
    QVERIFY(extension.mkpath(QStringLiteral(".")));
    // Outside any macro: moc misreads a raw string with quotes in a macro's
    // arguments.
    const QList<std::pair<QString, QByteArray>> files {
        {QStringLiteral("manifest.json"),
            R"JSON({"manifest_version": 3, "name": "windows", "version": "1"})JSON"},
        {QStringLiteral("page.html"),
            R"HTML(<!doctype html><title>waiting</title><script src="page.js"></script>)HTML"},
        {QStringLiteral("page.js"), R"JS(
            chrome.windows.getCurrent()
                .then((w) => document.title = ["at", w.left, w.top, w.width, w.height].join(" "))
                .catch((error) => document.title = "failed: " + error.message);
        )JS"},
    };
    for (const auto &[name, contents] : files) {
        QFile file(extension.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("knownExtensions"),
            QVariantList {QVariantMap {
                {QStringLiteral("key"), QStringLiteral("windows")},
                {QStringLiteral("name"), QStringLiteral("windows")},
                {QStringLiteral("path"), extension.path()},
            }}},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    const auto hosted = [&spaceHost] { return spaceHost->property("hostedExtensions").toList(); };
    QTRY_COMPARE(hosted().size(), 1);
    const auto id = hosted().constFirst().toMap().value(QStringLiteral("id")).toString();
    QVERIFY(!id.isEmpty());

    omaweb::QtExtensionWindows windows(omaweb::QtExtensionWindows::Positions::FromPlatform);
    windows.attachToProfile(spaceHost->property("profile").value<QObject *>());

    OpenedWindows views(engine, spaceHost->property("profile"), true);
    QVERIFY2(views.probe, qPrintable(views.component.errorString()));
    views.window.setGeometry(120, 80, 640, 480);
    QVERIFY(views.opener->setProperty(
        "currentUrl", QUrl(QStringLiteral("chrome-extension://%1/page.html").arg(id))));
    QTRY_VERIFY_WITH_TIMEOUT(
        views.opener->property("pageTitle").toString().startsWith(QStringLiteral("at "))
            || views.opener->property("pageTitle").toString().startsWith(QStringLiteral("failed")),
        15000);
    // The frame, which the offscreen platform draws two pixels wide.
    const QRect frame = views.window.frameGeometry();
    QVERIFY(frame.topLeft() != QPoint(0, 0));
    QCOMPARE(views.opener->property("pageTitle").toString(),
        QStringLiteral("at %1 %2 %3 %4")
            .arg(frame.x())
            .arg(frame.y())
            .arg(frame.width())
            .arg(frame.height()));
}
#endif

void QtEngineContractTest::adaptersNameTheColoursTheirInspectorIsDrawnIn_data()
{
    adaptersExposeSharedContract_data();
}

// Every adapter that reports the capability takes a palette for its inspector
// and hands the inspector back attached to one tab at a time. The shell gives
// the same palette to whichever engine is running, so neither one is allowed to
// leave the inspector looking like something other than this window.
void QtEngineContractTest::adaptersNameTheColoursTheirInspectorIsDrawnIn()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QVERIFY(adapter->property("capabilities").toInt() & EngineCapabilities::DeveloperTools);

    QVERIFY(adapter->setProperty("developerToolsColors", inspectorPalette()));
    QVERIFY(!adapter->property("developerToolsAttached").toBool());
    QVERIFY(adapter->property("developerToolsView").value<QObject *>() == nullptr);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    QVERIFY(adapter->property("developerToolsAttached").toBool());
    auto *first = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(first);

    // Asking twice does not build a second inspector.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    QCOMPARE(adapter->property("developerToolsView").value<QObject *>(), first);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
    QVERIFY(!adapter->property("developerToolsAttached").toBool());
    QVERIFY(adapter->property("developerToolsView").value<QObject *>() == nullptr);
}

// Chromium's inspector is a webpage whose whole design system is custom
// properties on its own root element, so Omaweb names them again rather than
// patching the frontend or speaking a protocol to it. The assertion is what the
// frontend actually computes, because a sheet that lost the cascade would look
// exactly like one that was never injected.
void QtEngineContractTest::qtDocksAnInspectorDrawnInOmawebsColours()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("developerToolsColors"), inspectorPalette()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(1200, 800);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(700, 800));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(
            QStringLiteral("data:text/html,<title>Inspected</title><p id=target>inspect me</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Inspected"));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    auto *tools = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(tools);
    auto *toolsItem = qobject_cast<QQuickItem *>(tools);
    QVERIFY(toolsItem);
    // The shell docks the inspector beside the page; here the test window
    // stands in for it.
    toolsItem->setParentItem(window.contentItem());
    toolsItem->setPosition(QPointF(700, 0));
    toolsItem->setSize(QSizeF(500, 800));

    // The frontend is served from Chromium's own scheme out of the engine's
    // resources, so this is also the check that this build ships one.
    QTRY_VERIFY_WITH_TIMEOUT(
        tools->property("url").toUrl().scheme() == QLatin1String("devtools"), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!tools->property("loading").toBool(), 20000);

    // What the frontend resolves for one of its own tokens. The frontend owns
    // its own document title and rewrites it as the inspected page reports one,
    // so the answer comes back over the console instead: nothing else writes to
    // it under this prefix, and nothing overwrites what was already said.
    const auto consoleSignal = signalNamed(tools, "javaScriptConsoleMessage");
    QVERIFY(consoleSignal.isValid());
    QSignalSpy consoleSpy(tools, consoleSignal);
    QVERIFY(consoleSpy.isValid());

    const auto reports = [&](const QString &expression, const QString &expected) {
        const auto script = QStringLiteral("console.log('omaweb-token:' + (%1))").arg(expression);
        const auto wanted = QStringLiteral("omaweb-token:") + expected;
        consoleSpy.clear();
        for (int attempt = 0; attempt < 40; ++attempt) {
            QMetaObject::invokeMethod(tools, "runJavaScript", Q_ARG(QString, script));
            QTest::qWait(250);
            for (const auto &message : consoleSpy) {
                if (message.at(1).toString() == wanted) {
                    return true;
                }
            }
        }
        return false;
    };
    const auto resolves = [&](const char *token, const QString &colour) {
        return reports(QStringLiteral("getComputedStyle(document.documentElement)"
                                      ".getPropertyValue('%1').trim()")
                           .arg(QString::fromLatin1(token)),
            colour);
    };

    QVERIFY(resolves("--sys-color-token-keyword", QStringLiteral("#123456")));
    QVERIFY(resolves("--sys-color-token-string", QStringLiteral("#654321")));
    QVERIFY(resolves("--sys-color-token-comment", QStringLiteral("#fedcba")));
    // An attribute's value is a string, and reads as one. The theme names no
    // separate colour for it, and the inspector must not invent one.
    QVERIFY(resolves("--sys-color-token-attribute-value", QStringLiteral("#654321")));
    QVERIFY(resolves("--sys-color-token-attribute", QStringLiteral("#040506")));
    QVERIFY(resolves("--sys-color-token-tag", QStringLiteral("#010203")));
    QVERIFY(resolves("--sys-color-cdt-base-container", QStringLiteral("#0b1a0b")));
    QVERIFY(resolves("--sys-color-primary", QStringLiteral("#00ff88")));

    // A Network table and the Styles pane's layer headers sit on the panel's
    // ground, not on bands of the theme's surface (#792).
    QVERIFY(resolves("--sys-color-surface", QStringLiteral("#0b1a0b")));
    QVERIFY(resolves("--sys-color-surface1", QStringLiteral("#0b1a0b")));
    QVERIFY(resolves("--sys-color-surface2", QStringLiteral("#0b1a0b")));
    QVERIFY(resolves("--sys-color-surface3", QStringLiteral("#1a3d1a")));
    QVERIFY(resolves("--sys-color-surface4", QStringLiteral("#1a3d1a")));
    QVERIFY(resolves("--sys-color-surface5", QStringLiteral("#1a3d1a")));
    // The rules inside those panels are hairlines, Omaweb's own: the theme's
    // border is a frame's colour, and drawn between a table's columns it
    // boxed every one of them in (#792). Asked of a drawn rule, because CSS
    // reads a colour's alpha last and Qt writes it first.
    QVERIFY(reports(QStringLiteral("(() => { const rule = document.createElement('div');"
                                   "rule.style.borderTop = '1px solid var(--sys-color-divider)';"
                                   "document.body.append(rule);"
                                   "const colour = getComputedStyle(rule).borderTopColor;"
                                   "rule.remove(); return colour; })()"),
        QStringLiteral("rgba(232, 255, 232, 0.12)")));

    // Chromium themes its inspector through the tonal ramp underneath the
    // tokens, which is served from the browser's own UI theme, so a token
    // Omaweb never names still has to land in Omaweb's palette rather than in
    // Chrome's. `--sys-color-purple` is one Omaweb says nothing about: it is a
    // tone of the ramp, and the ramp is the theme's.
    QVERIFY(!resolves("--ref-palette-primary80", QStringLiteral("#a8c7fa")));
    QVERIFY(resolves("--ref-palette-neutral10", QStringLiteral("#171c17")));
    QVERIFY(resolves("--sys-color-purple", QStringLiteral("#abcced")));

    // The inspector's own interface takes the theme's type, not the platform's:
    // Omaweb's chrome is drawn in one family and the dock is part of it.
    QVERIFY(reports(QStringLiteral("getComputedStyle(document.documentElement)"
                                   ".getPropertyValue('--default-font-family').trim()"
                                   ".includes('Menlo')"),
        QStringLiteral("true")));
    // The frontend has a light face and a dark one, and Omaweb's own window
    // colour is what decides which of the two this is.
    QVERIFY(reports(QStringLiteral("document.documentElement.classList"
                                   ".contains('theme-with-dark-background')"),
        QStringLiteral("true")));

    // A live theme change reaches an inspector that is already open.
    auto palette = inspectorPalette();
    auto syntax = palette.value(QStringLiteral("syntax")).toMap();
    syntax.insert(QStringLiteral("keyword"), QStringLiteral("#ff00ff"));
    palette.insert(QStringLiteral("syntax"), syntax);
    QVERIFY(adapter->setProperty("developerToolsColors", palette));
    QVERIFY(resolves("--sys-color-token-keyword", QStringLiteral("#ff00ff")));

    // A context menu is raised on the theme's surface on either face, and
    // framed in its border where the frontend draws one (#792).
    QVERIFY(resolves("--app-color-menu-background", QStringLiteral("#1a3d1a")));
    QVERIFY(resolves("--sys-color-neutral-outline", QStringLiteral("#2f6b2f")));
    palette.insert(QStringLiteral("windowOpaque"), QStringLiteral("#f0fff0"));
    palette.insert(QStringLiteral("sidebarOpaque"), QStringLiteral("#e0f5e0"));
    palette.insert(QStringLiteral("surface"), QStringLiteral("#c8e8c8"));
    QVERIFY(adapter->setProperty("developerToolsColors", palette));
    QVERIFY(reports(QStringLiteral("document.documentElement.classList"
                                   ".contains('theme-with-dark-background')"),
        QStringLiteral("false")));
    QVERIFY(resolves("--app-color-menu-background", QStringLiteral("#c8e8c8")));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
    QVERIFY(!adapter->property("developerToolsAttached").toBool());
    QVERIFY(adapter->property("developerToolsView").value<QObject *>() == nullptr);
}

// The frontend draws a toolbar button's hover as a layer over the button, in
// `--sys-color-state-hover-on-subtle`, and Chromium's own value for it is a
// tenth of white. Omaweb names the theme's solid hover colour instead, so a
// layer drawn above the glyph covers it: the reader sees a bare filled disc
// where the button's icon was (#765). The fill is the theme's and the size is
// the button's, and the glyph stays on top of both.
void QtEngineContractTest::qtInspectorHoverFillLeavesTheToolbarGlyphVisible()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("developerToolsColors"), inspectorPalette()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(1200, 800);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(700, 800));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Inspected</title><p>inspect me</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Inspected"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    auto *tools = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(tools);
    auto *toolsItem = qobject_cast<QQuickItem *>(tools);
    QVERIFY(toolsItem);
    toolsItem->setParentItem(window.contentItem());
    toolsItem->setPosition(QPointF(700, 0));
    toolsItem->setSize(QSizeF(500, 800));
    QTRY_VERIFY_WITH_TIMEOUT(
        tools->property("url").toUrl().scheme() == QLatin1String("devtools"), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(!tools->property("loading").toBool(), 20000);

    const auto consoleSignal = signalNamed(tools, "javaScriptConsoleMessage");
    QVERIFY(consoleSignal.isValid());
    QSignalSpy consoleSpy(tools, consoleSignal);
    QVERIFY(consoleSpy.isValid());

    // What the inspector says about its element picker, the first button of
    // its top toolbar. The buttons live in shadow trees, so the page is walked.
    const auto ask = [&](const QString &body) {
        const auto script = QStringLiteral(
            "console.log('omaweb-answer:' + (() => {"
            "const find = (root) => { for (const e of root.querySelectorAll('*')) {"
            "if (e.tagName === 'BUTTON' && /^Select an element/.test(e.title)) return e;"
            "const found = e.shadowRoot && find(e.shadowRoot); if (found) return found; }"
            "return null; };"
            "const picker = find(document); if (!picker) return 'none';"
            "const box = picker.getBoundingClientRect();"
            "const layer = getComputedStyle(picker, '::after');"
            "%1 })())")
                                .arg(body);
        for (int attempt = 0; attempt < 40; ++attempt) {
            consoleSpy.clear();
            QMetaObject::invokeMethod(tools, "runJavaScript", Q_ARG(QString, script));
            QTest::qWait(250);
            for (const auto &message : consoleSpy) {
                const auto text = message.at(1).toString();
                if (text.startsWith(QLatin1String("omaweb-answer:"))
                    && text != QLatin1String("omaweb-answer:none")) {
                    return text.mid(14);
                }
            }
        }
        return QString();
    };

    const auto box = ask(
        QStringLiteral(
            "return Math.round(box.x) + ',' + Math.round(box.y) + ',' + Math.round(box.width) + ','"
            " + Math.round(box.height);"))
                         .split(QLatin1Char(','));
    QCOMPARE(box.size(), 4);
    const QRect button(box.at(0).toInt(), box.at(1).toInt(), box.at(2).toInt(), box.at(3).toInt());
    QVERIFY(!button.isEmpty());
    const QColor fill(inspectorPalette().value(QStringLiteral("surfaceHover")).toString());
    const QPoint pointer(toolsItem->x() + button.center().x(), button.center().y());
    QTest::mouseMove(&window, pointer - QPoint(4, 4));
    QTest::mouseMove(&window, pointer);

    QTRY_COMPARE_WITH_TIMEOUT(
        ask(QStringLiteral("return layer.backgroundColor + ' ' + layer.width + ' ' + layer.height"
                           " + ' ' + layer.borderRadius;")),
        QStringLiteral("rgb(%1, %2, %3) %4px %5px 9999px")
            .arg(fill.red())
            .arg(fill.green())
            .arg(fill.blue())
            .arg(button.width())
            .arg(button.height()),
        10000);

    QTest::qWait(500);
    const auto image = window.grabWindow();
    const auto scale = image.devicePixelRatio();
    int glyph = 0;
    // The icon's box is square and the fill round, so only its middle is sampled.
    const QRect icon(toolsItem->x() + button.x() + 10, button.y() + 7, 12, 12);
    for (int y = icon.top(); y < icon.bottom(); ++y) {
        for (int x = icon.left(); x < icon.right(); ++x) {
            const QColor pixel = image.pixelColor(QPoint(x * scale, y * scale));
            if (qAbs(pixel.red() - fill.red()) + qAbs(pixel.green() - fill.green())
                    + qAbs(pixel.blue() - fill.blue())
                > 60) {
                ++glyph;
            }
        }
    }
    const QPoint beside(toolsItem->x() + button.x() + 3, button.center().y());
    QCOMPARE(image.pixelColor(QPoint(beside.x() * scale, beside.y() * scale)), fill);
    QVERIFY2(glyph > 10,
        qPrintable(QStringLiteral("%1 pixels of the icon differ from the fill").arg(glyph)));
}

// An inspected tab keeps running while another tab or Space is on show, and
// stops being exempt the moment Developer tools go. Qt is what enforces this:
// a hidden view is ordinarily recommended for freezing and accepts it, and one
// with an inspector attached is recommended Active and refuses. So this is a
// test of the engine contract Omaweb is relying on rather than of Omaweb's code —
// and it is the thing that would break silently if Qt changed its mind.
void QtEngineContractTest::qtKeepsAnInspectedTabActiveOnlyWhileAttached()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(800, 600);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(800, 600));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Retained</title><p>retained</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Retained"));

    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    const auto activeState = webView->property("lifecycleState");
    QVERIFY(activeState.isValid());
    const auto frozenState = QVariant::fromValue(activeState.toInt() + 1);

    // Hidden and uninspected: Qt says this page may be frozen, and freezes it.
    webView->setProperty("visible", false);
    QTRY_COMPARE(webView->property("recommendedState"), frozenState);
    QVERIFY(webView->setProperty("lifecycleState", frozenState));
    QCOMPARE(webView->property("lifecycleState"), frozenState);

    // Attached, and still hidden: Qt says Active and refuses anything less.
    QVERIFY(webView->setProperty("lifecycleState", activeState));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    QTRY_COMPARE(webView->property("recommendedState"), activeState);
    webView->setProperty("lifecycleState", frozenState);
    QCOMPARE(webView->property("lifecycleState"), activeState);

    // Detached: the exception goes with the inspector.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
    QTRY_COMPARE(webView->property("recommendedState"), frozenState);
}

// The shell states that a page has no reader, and the adapter is what carries
// that to Chromium: the page stops running and keeps its document, so clearing
// the decision continues it rather than loading it again. Chromium refuses to
// freeze a page it is drawing or a page under an inspector, and says so through
// a recommendation of its own, so the decision is applied against that answer
// rather than written once and assumed.
void QtEngineContractTest::qtFreezesAHiddenPageTheShellHasFinishedWith()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(800, 600);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(800, 600));
    window.show();

    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("data:text/html,<title>Running</title><p>page</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Running"));

    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    const auto activeState = webView->property("lifecycleState");
    QVERIFY(activeState.isValid());
    const auto frozenState = QVariant::fromValue(activeState.toInt() + 1);

    // Something only this document holds, to tell a continued page from a
    // reloaded one afterwards.
    QVERIFY(QMetaObject::invokeMethod(webView, "runJavaScript",
        Q_ARG(QString, QStringLiteral("globalThis.__omawebMarker = 'kept';"))));

    // A page the shell is still drawing goes on running whatever it asks for.
    QVERIFY(adapter->setProperty("pageFrozen", true));
    QCOMPARE(webView->property("lifecycleState"), activeState);

    item->setVisible(false);
    QTRY_COMPARE(webView->property("lifecycleState"), frozenState);

    // The inspector is the reader: a page under one runs whatever the shell
    // decided, and freezes again when the inspector goes.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    QTRY_COMPARE(webView->property("lifecycleState"), activeState);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
    QTRY_COMPARE(webView->property("lifecycleState"), frozenState);

    // Selecting the tab again continues the same document.
    item->setVisible(true);
    QVERIFY(adapter->setProperty("pageFrozen", false));
    QTRY_COMPARE(webView->property("lifecycleState"), activeState);
    QVERIFY(QMetaObject::invokeMethod(webView, "runJavaScript",
        Q_ARG(
            QString, QStringLiteral("document.title = globalThis.__omawebMarker || 'reloaded';"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("kept"));
}

// A tab holding the camera is not making sound, so nothing in Omaweb's own rule
// exempts it, and freezing one would stop a capture the reader is in the middle
// of. Qt reports capture as a permission the page asked for and never as a state
// the page is in, so Omaweb cannot write that exemption: what protects the
// capture is Chromium refusing to freeze a page that holds one, which it reports
// by recommending Active for a view that is hidden. That is an engine fact
// Omaweb relies on and would lose silently, which is what this pins.
void QtEngineContractTest::qtRefusesToFreezeAPageThatIsCapturing()
{
    PageServer server(R"HTML(<!doctype html><html><body><title>asking</title>
        <script>
            navigator.mediaDevices.getUserMedia({video: true}).then(stream => {
                globalThis.__omawebCapture = stream;
                document.title = "capturing";
            }, error => document.title = "refused:" + error.name);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    // Loopback is a secure context, which capture requires. The camera is
    // Chromium's fake device, asked for in main(), so the capture really runs.
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(800, 600);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(800, 600));
    window.show();

    QSignalSpy asked(adapter.get(), SIGNAL(sitePermissionRequested(QString, QString, QString)));
    QVERIFY(asked.isValid());
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_VERIFY_WITH_TIMEOUT(asked.count() > 0, 20000);
    QCOMPARE(asked.first().at(2).toString(), QStringLiteral("camera"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToPermission",
        Q_ARG(QVariant, asked.first().at(0)), Q_ARG(QVariant, 2)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("capturing"), 20000);

    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    const auto activeState = webView->property("lifecycleState");
    QVERIFY(activeState.isValid());

    // Hidden, and the shell has finished with it, but the camera is still on.
    item->setVisible(false);
    QVERIFY(adapter->setProperty("pageFrozen", true));
    QTest::qWait(2000);
    QCOMPARE(webView->property("recommendedState"), activeState);
    QCOMPARE(webView->property("lifecycleState"), activeState);

    // The camera off, and the same hidden page freezes: the exemption is the
    // capture rather than anything about this page, and the decision the shell
    // made while the capture held it out is still standing to be applied.
    QVERIFY(QMetaObject::invokeMethod(webView, "runJavaScript",
        Q_ARG(QString,
            QStringLiteral("globalThis.__omawebCapture.getTracks().forEach(t => t.stop());"))));
    const auto frozenState = QVariant::fromValue(activeState.toInt() + 1);
    QTRY_COMPARE_WITH_TIMEOUT(webView->property("lifecycleState"), frozenState, 20000);
}

// A Private window's pages run in one temporary off-the-record profile, and the
// inspector is a page: it runs in the same profile, so what it stores about the
// pages it inspected goes when the Private session does.
void QtEngineContractTest::qtInspectsAPrivateTabInItsOwnTemporaryProfile()
{
    QQmlEngine engine;
    QQmlComponent profileComponent(&engine);
    profileComponent.setData("import QtWebEngine\nWebEngineProfile { offTheRecord: true }", QUrl());
    const std::unique_ptr<QObject> privateProfile(profileComponent.create());
    QVERIFY2(privateProfile, qPrintable(profileComponent.errorString()));
    QVERIFY(privateProfile->property("offTheRecord").toBool());

    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), QVariant::fromValue(privateProfile.get())},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    auto *tools = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(tools);
    // The same profile object the inspected page runs in, not a profile of the
    // inspector's own and not the default one.
    QCOMPARE(tools->property("profile").value<QObject *>(), privateProfile.get());
    QCOMPARE(adapter->property("browserProfile").value<QObject *>(), privateProfile.get());
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
}

// Chromium's InspectElement reads the node a context menu was opened over and
// dereferences it without checking, so asking for it from the keyboard — where
// no menu has been opened — used to take the whole browser down. This test
// crashes the suite if that comes back.
void QtEngineContractTest::qtPicksAnElementWhenNoContextMenuNamedOne()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(1200, 800);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(700, 800));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Pick me</title><p id=target>pick me</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Pick me"));
    QVERIFY(!adapter->property("contextMenuTargetKnown").toBool());

    // The keyboard route: the inspector opens, and the frontend's own element
    // picker is asked for once it has loaded, because nothing named a node.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "inspectElement"));
    QVERIFY(adapter->property("developerToolsAttached").toBool());
    auto *tools = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(tools);
    auto *toolsItem = qobject_cast<QQuickItem *>(tools);
    QVERIFY(toolsItem);
    toolsItem->setParentItem(window.contentItem());
    toolsItem->setPosition(QPointF(700, 0));
    toolsItem->setSize(QSizeF(500, 800));
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("elementPickPending").toBool(), 20000);

    // A context menu names a node, and then the action that reads it is the one
    // that runs. Navigating away takes the node with it: what sits at those
    // coordinates on the next page is not what the reader pointed at.
    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    QMetaMethod contextMenuSignal;
    for (int index = 0; index < webView->metaObject()->methodCount(); ++index) {
        const auto method = webView->metaObject()->method(index);
        if (method.name() == "contextMenuRequested") {
            contextMenuSignal = method;
            break;
        }
    }
    QVERIFY(contextMenuSignal.isValid());
    void *request = nullptr;
    QVERIFY(contextMenuSignal.invoke(webView, Qt::DirectConnection,
        QGenericArgument(contextMenuSignal.parameterMetaType(0).name(), &request)));
    QVERIFY(adapter->property("contextMenuTargetKnown").toBool());

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Elsewhere</title><p>elsewhere</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Elsewhere"));
    QVERIFY(!adapter->property("contextMenuTargetKnown").toBool());

    // And asking again on the page that named nothing still opens the picker
    // rather than reading a node Chromium no longer has.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "inspectElement"));
    QVERIFY(adapter->property("developerToolsAttached").toBool());
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
}

// An editor draws a document's delimiters apart from the names between them:
// the brackets and the slashes take the language's own colour and the names
// carry the theme's. The frontend's DOM tree draws all of it in one token,
// because the name is a span inside the `<...>` that token wraps, so no design
// token can tell them apart — only a rule can, and the spans live in shadow
// trees a rule in the document cannot reach. This is the test that the way in
// still works: the frontend's own `attachShadow` is wrapped before its scripts
// run, and every tree it opens takes one more stylesheet.
void QtEngineContractTest::qtDrawsMarkupDelimitersApartFromTheNamesBetweenThem()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("developerToolsColors"), inspectorPalette()},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(1300, 800);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(700, 800));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral(
            "data:text/html,<title>Markup</title><p id=target class=x>read me</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Markup"));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "attachDeveloperTools"));
    auto *tools = adapter->property("developerToolsView").value<QObject *>();
    QVERIFY(tools);
    auto *toolsItem = qobject_cast<QQuickItem *>(tools);
    QVERIFY(toolsItem);
    toolsItem->setParentItem(window.contentItem());
    toolsItem->setPosition(QPointF(700, 0));
    toolsItem->setSize(QSizeF(600, 800));
    QTRY_VERIFY_WITH_TIMEOUT(!tools->property("loading").toBool(), 20000);

    const auto consoleSignal = signalNamed(tools, "javaScriptConsoleMessage");
    QVERIFY(consoleSignal.isValid());
    QSignalSpy consoleSpy(tools, consoleSignal);
    QVERIFY(consoleSpy.isValid());

    // The tree is built inside shadow roots, so the walk follows them down.
    const auto script = QStringLiteral(R"JS(
(() => {
  const seen = new Set();
  const walk = (node, depth) => {
    if (depth > 40) return;
    for (const element of node.querySelectorAll('*')) {
      const classes = element.classList;
      if (classes && classes.contains('webkit-html-tag-name'))
        seen.add('name=' + getComputedStyle(element).color);
      else if (classes && classes.contains('webkit-html-tag'))
        seen.add('delimiter=' + getComputedStyle(element).color);
      if (element.shadowRoot) walk(element.shadowRoot, depth + 1);
    }
  };
  walk(document, 0);
  console.log('omaweb-markup:' + [...seen].join(' '));
})()
)JS");

    QString report;
    for (int attempt = 0; attempt < 40 && report.isEmpty(); ++attempt) {
        QMetaObject::invokeMethod(tools, "runJavaScript", Q_ARG(QString, script));
        QTest::qWait(250);
        for (const auto &message : consoleSpy) {
            const auto text = message.at(1).toString();
            if (text.startsWith(QLatin1String("omaweb-markup:"))
                && text.contains(QLatin1String("name="))) {
                report = text;
            }
        }
    }
    QVERIFY2(!report.isEmpty(), "the markup tree never rendered");
    // The name carries the theme's tag colour; the brackets around it carry the
    // one the theme names for a type, which is where an editor puts markup's
    // own delimiters.
    QVERIFY2(report.contains(QLatin1String("name=rgb(1, 2, 3)")), qPrintable(report));
    QVERIFY2(report.contains(QLatin1String("delimiter=rgb(16, 17, 18)")), qPrintable(report));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "detachDeveloperTools"));
}

// Omaweb draws the page's context menu, so the engine must report what was
// under the pointer as plain values and then draw nothing itself. Accepting
// the request is what does the second half, and a menu appearing over Omaweb's
// own is exactly what this catches.
void QtEngineContractTest::qtReportsThePageContextAndDrawsNoMenuOfItsOwn()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(800, 600);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(800, 600));
    window.show();

    QSignalSpy contextSpy(adapter.get(), SIGNAL(pageContextRequested(QVariant)));
    QVERIFY(contextSpy.isValid());
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Context</title>"
                            "<a id=link href='https://example.com/target' "
                            "style='position:absolute;top:0;left:0;font-size:40px'>a link</a>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Context"));
    QTest::qWait(500);

    QTest::mouseClick(&window, Qt::RightButton, {}, QPoint(40, 20));
    QTRY_VERIFY_WITH_TIMEOUT(contextSpy.count() > 0, 10000);
    const auto context = contextSpy.first().first().toMap();
    QCOMPARE(context.value(QStringLiteral("linkUrl")).toUrl(),
        QUrl(QStringLiteral("https://example.com/target")));
    QCOMPARE(context.value(QStringLiteral("mediaType")).toString(), QStringLiteral("none"));
    QVERIFY(!context.value(QStringLiteral("editable")).toBool());
    // The position is the engine's own, for the shell to place its menu at.
    QVERIFY(context.value(QStringLiteral("x")).toInt() > 0);

    // Nothing of the engine's own is left standing over the page.
    int menuRows = 0;
    for (auto *top : QGuiApplication::allWindows()) {
        for (auto *node : top->findChildren<QObject *>()) {
            if (QString::fromLatin1(node->metaObject()->className())
                    .contains(QLatin1String("MenuItem"))) {
                ++menuRows;
            }
        }
    }
    QCOMPARE(menuRows, 0);

    // Chromium is holding the node now, so Inspect element can read it back.
    QVERIFY(adapter->property("contextMenuTargetKnown").toBool());
}

void QtEngineContractTest::qtReportsTargetsInsideCrossOriginFrames()
{
    PageServer frameServer(R"HTML(<!doctype html><style>body{margin:0}</style>
        <a href="https://target.example/from-frame"
           style="display:block;width:240px;height:80px;font-size:24px">frame link</a>
        <script>document.querySelector('a').focus()</script>)HTML");
    QVERIFY(frameServer.listen(QHostAddress::LocalHost));
    PageServer pageServer(
        QStringLiteral("<!doctype html><title>Cross-origin frame</title>"
                       "<style>body{margin:0}iframe{border:0;width:300px;height:120px}</style>"
                       "<iframe src=\"http://127.0.0.1:%1/frame.html\"></iframe>")
            .arg(frameServer.serverPort())
            .toUtf8());
    QVERIFY(pageServer.listen(QHostAddress::LocalHost));

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(640, 480);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy contextSpy(adapter.get(), SIGNAL(pageContextRequested(QVariant)));
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(pageServer.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("Cross-origin frame"), 10000);
    // A click is a one-shot event. Sent before the frame inside the page is up,
    // it lands on a document that has no link to report, and no amount of
    // waiting afterwards brings the gesture back — the count simply stays at
    // zero until the test times out. So the gesture is repeated until the page
    // answers for the frame, which is what a reader does when a click seems not
    // to have landed, rather than the test guessing at how long a frame takes.
    const auto rightClickReportsTheFrameLink = [&window, &contextSpy] {
        QTest::mouseClick(&window, Qt::RightButton, {}, QPoint(40, 30));
        QTest::qWait(200);
        return contextSpy.count() > 0
            && contextSpy.last().first().toMap().value(QStringLiteral("linkUrl")).toUrl()
            == QUrl(QStringLiteral("https://target.example/from-frame"));
    };
    QTRY_VERIFY_WITH_TIMEOUT(rightClickReportsTheFrameLink(), 10000);

    contextSpy.clear();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "requestPageContextMenu"));
    QTRY_VERIFY_WITH_TIMEOUT(contextSpy.count() > 0, 10000);
    QCOMPARE(contextSpy.last().first().toMap().value(QStringLiteral("linkUrl")).toUrl(),
        QUrl(QStringLiteral("https://target.example/from-frame")));
}

void QtEngineContractTest::qtOwnsJavaScriptPromptsAndReturnsTheirAnswer()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(640, 480);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy promptSpy(adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    QVERIFY(promptSpy.isValid());
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral(
            "data:text/html,<title>waiting</title><script>setTimeout(()=>{"
            "document.title=prompt('Name','suggested')===null?'cancelled':'accepted'},0)"
            "</script>"))));
    QTRY_VERIFY_WITH_TIMEOUT(promptSpy.count() > 0, 10000);
    const auto request = promptSpy.takeFirst();
    const auto prompt = request.at(1).toMap();
    QCOMPARE(prompt.value(QStringLiteral("kind")).toString(), QStringLiteral("javascript-prompt"));
    QCOMPARE(prompt.value(QStringLiteral("defaultText")).toString(), QStringLiteral("suggested"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToBrowserPrompt",
        Q_ARG(QVariant, request.at(0)), Q_ARG(QVariant, false), Q_ARG(QVariant, QVariantMap {})));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("cancelled"), 10000);
}

// A site hands the reader over to a desktop app with an address in the app's
// own scheme, often with no click at all: Slack's sign-in sends it from a page
// that loads after the reader signs in (#746). Omaweb asks before opening the
// app, whichever way the page sends the address, and hands the app the address
// as the page wrote it.
namespace {
const QByteArray slackSignIn = "slack://T0123/magic-login/abc-DEF?team=T0123";
} // namespace

void QtEngineContractTest::qtAsksBeforeAPageHandsOverToAnApp_data()
{
    QTest::addColumn<QByteArray>("body");
    QTest::addColumn<QByteArray>("redirectTo");
    QTest::addColumn<QString>("path");
    QTest::newRow("script") << "<!doctype html><script>location.href = '" + slackSignIn
            + "';</script>" << QByteArray()
                            << QStringLiteral("/page.html");
    QTest::newRow("server redirect")
        << QByteArray("<!doctype html>") << slackSignIn << QStringLiteral("/redirect");
    QTest::newRow("meta refresh") << "<!doctype html><meta http-equiv=\"refresh\" content=\"0; url="
            + slackSignIn + "\">" << QByteArray()
                                  << QStringLiteral("/page.html");
}

void QtEngineContractTest::qtAsksBeforeAPageHandsOverToAnApp()
{
    QFETCH(QByteArray, body);
    QFETCH(QByteArray, redirectTo);
    QFETCH(QString, path);
    // The desktop's opener, stood in for by one that writes down what it was
    // handed.
    QTemporaryDir opener;
    QVERIFY(opener.isValid());
    const auto opened = opener.filePath(QStringLiteral("opened"));
    QFile script(opener.filePath(QStringLiteral("xdg-open")));
    QVERIFY(script.open(QIODevice::WriteOnly));
    script.write("#!/bin/sh\nprintf '%s' \"$1\" > \"$(dirname \"$0\")/opened\"\n");
    script.close();
    QVERIFY(script.setPermissions(script.permissions() | QFileDevice::ExeOwner));
    const auto inheritedPath = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(opener.path()) + ':' + inheritedPath);
    const auto restorePath = qScopeGuard([inheritedPath] { qputenv("PATH", inheritedPath); });

    PageServer server(body, redirectTo);
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl()));
    QSignalSpy prompts(shown.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    QSignalSpy events(shown.adapter.get(), SIGNAL(problemEvent(QString, QUrl, QString)));
    shown.adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path)));

    QTRY_COMPARE_WITH_TIMEOUT(prompts.count(), 1, 10000);
    const auto prompt = prompts.first().at(1).toMap();
    QCOMPARE(prompt.value(QStringLiteral("kind")).toString(), QStringLiteral("external-protocol"));
    QCOMPARE(prompt.value(QStringLiteral("scheme")).toString(), QStringLiteral("slack"));
    QCOMPARE(prompt.value(QStringLiteral("origin")).toString(),
        QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));

    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "respondToBrowserPrompt",
        Q_ARG(QVariant, prompts.first().at(0)), Q_ARG(QVariant, true),
        Q_ARG(QVariant, QVariantMap {})));
    const auto handed = [&opened] {
        QFile file(opened);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    };
    QTRY_VERIFY_WITH_TIMEOUT(!handed().isEmpty(), 5000);
    // Qt lowercases what follows the scheme as it parses the address, and no
    // script sees a server's redirect to say how the server wrote it.
    QEXPECT_FAIL("server redirect", "Qt hands Omaweb a redirect's address lowercased", Continue);
    QCOMPARE(
        prompt.value(QStringLiteral("destination")).toString(), QString::fromUtf8(slackSignIn));
    QEXPECT_FAIL("server redirect", "Qt hands Omaweb a redirect's address lowercased", Continue);
    QCOMPARE(handed(), slackSignIn);

    // A Problem recording holds what was asked and what the reader did, under
    // the page's address.
    QList<QPair<QString, QUrl>> handOffs;
    for (const auto &event : events) {
        if (event.at(0).toString().contains(QStringLiteral("hand"))) {
            handOffs.append({event.at(0).toString(), event.at(1).toUrl()});
        }
    }
    const QUrl recorded(QString::fromUtf8(slackSignIn));
    QCOMPARE(handOffs,
        (QList<QPair<QString, QUrl>> {{QStringLiteral("hand-off asked"), recorded},
            {QStringLiteral("handed off"), recorded}}));
}

// A page that sends the address again while the reader is still deciding, as
// one with a retry timer does, gets no second prompt over the first. Once the
// reader has answered, the page may ask again.
void QtEngineContractTest::qtAsksOnceAtATimeWhileAPageKeepsHandingOver()
{
    PageServer server(R"HTML(<!doctype html><script>
setInterval(() => location.href = 'slack://T0123/magic-login/abc', 200);
</script>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    ViewInWindow shown;
    QVERIFY(shown.create(QUrl()));
    QSignalSpy prompts(shown.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    QSignalSpy events(shown.adapter.get(), SIGNAL(problemEvent(QString, QUrl, QString)));
    shown.adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort())));

    QTRY_COMPARE_WITH_TIMEOUT(prompts.count(), 1, 10000);
    QTest::qWait(1000);
    QCOMPARE(prompts.count(), 1);
    // The recording has the one question the reader saw, not each retry.
    QCOMPARE(std::count_if(events.cbegin(), events.cend(),
                 [](const QList<QVariant> &event) {
                     return event.at(0).toString() == QStringLiteral("hand-off asked");
                 }),
        1);

    QVERIFY(QMetaObject::invokeMethod(shown.adapter.get(), "respondToBrowserPrompt",
        Q_ARG(QVariant, prompts.first().at(0)), Q_ARG(QVariant, false),
        Q_ARG(QVariant, QVariantMap {})));
    QTRY_COMPARE_WITH_TIMEOUT(prompts.count(), 2, 5000);
}

// A frame without the reader's click hands over only for the page's own site,
// as Chrome allows.
void QtEngineContractTest::qtAsksForAFrameOnlyOnItsOwnSitesBehalf()
{
    // The top page frames itself from the address in its query; the frame
    // sends the reader to the app.
    PageServer server(R"HTML(<!doctype html><body><script>
if (top === self) {
    const frame = document.createElement('iframe');
    frame.src = new URLSearchParams(location.search).get('frame');
    document.body.append(frame);
} else if (location.search !== '') {
    const link = document.createElement('a');
    link.href = 'slack://T0123/magic-login/abc';
    link.style = 'position: fixed; inset: 0';
    document.body.append(link);
    if (location.search === '?click')
        link.click();
} else {
    location.href = 'slack://T0123/magic-login/abc';
}
</script>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto port = server.serverPort();
    const auto frameFrom = [port](const QString &host, const QString &query = {}) {
        return QUrl(QStringLiteral("http://127.0.0.1:%1/page.html?frame=http://%2:%1/page.html%3")
                .arg(port)
                .arg(host, QString::fromLatin1(QUrl::toPercentEncoding(query))));
    };

    ViewInWindow sameSite;
    QVERIFY(sameSite.create(QUrl()));
    QSignalSpy sameSitePrompts(
        sameSite.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    sameSite.adapter->setProperty("currentUrl", frameFrom(QStringLiteral("127.0.0.1")));
    QTRY_COMPARE_WITH_TIMEOUT(sameSitePrompts.count(), 1, 10000);
    QCOMPARE(sameSitePrompts.first().at(1).toMap().value(QStringLiteral("origin")).toString(),
        QStringLiteral("http://127.0.0.1:%1").arg(port));

    ViewInWindow otherSite;
    QVERIFY(otherSite.create(QUrl()));
    QSignalSpy otherSitePrompts(
        otherSite.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    otherSite.adapter->setProperty("currentUrl", frameFrom(QStringLiteral("upgrade.example")));
    QTRY_VERIFY_WITH_TIMEOUT(server.requested().count() >= 4, 10000);
    QTest::qWait(1000);
    QCOMPARE(otherSitePrompts.count(), 0);

    // A click the frame's script makes is not the reader's.
    ViewInWindow scriptedClick;
    QVERIFY(scriptedClick.create(QUrl()));
    QSignalSpy scriptedClickPrompts(
        scriptedClick.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    scriptedClick.adapter->setProperty(
        "currentUrl", frameFrom(QStringLiteral("upgrade.example"), QStringLiteral("?click")));
    QTRY_VERIFY_WITH_TIMEOUT(
        server.requested().contains(QStringLiteral("/page.html?click")), 10000);
    QTest::qWait(1000);
    QCOMPARE(scriptedClickPrompts.count(), 0);

    // The reader's own click there is theirs to answer, for that site.
    ViewInWindow readersClick;
    QVERIFY(readersClick.create(QUrl()));
    QSignalSpy readersClickPrompts(
        readersClick.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    readersClick.adapter->setProperty(
        "currentUrl", frameFrom(QStringLiteral("upgrade.example"), QStringLiteral("?link")));
    QTRY_VERIFY_WITH_TIMEOUT(server.requested().contains(QStringLiteral("/page.html?link")), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(
        [&] {
            QTest::mouseClick(&readersClick.window, Qt::LeftButton, {}, QPoint(60, 60));
            return readersClickPrompts.count() > 0;
        }(),
        10000);
    QCOMPARE(readersClickPrompts.first().at(1).toMap().value(QStringLiteral("origin")).toString(),
        QStringLiteral("http://upgrade.example:%1").arg(port));
}

void QtEngineContractTest::qtOpensOneLocalFileWithoutDirectoryWideAccess()
{
    QTemporaryDir root;
    QFile sibling(root.filePath(QStringLiteral("sibling.txt")));
    QVERIFY(sibling.open(QIODevice::WriteOnly));
    sibling.write("not granted");
    sibling.close();
    QFile page(root.filePath(QStringLiteral("chosen.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    page.write(R"HTML(<!doctype html><title>waiting</title><script>
        fetch('sibling.txt').then(() => document.title = 'wide access')
            .catch(() => document.title = 'isolated');
    </script>)HTML");
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(640, 480);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", QUrl::fromLocalFile(page.fileName())));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("isolated"), 10000);
}

// A local document is written against a browser, and a browser fetches the
// styles and scripts it names. Withholding them leaves the reader an unstyled
// page and no sign of why, which the directory-wide refusal above does not ask
// for: that one is about reading the disk around the chosen file.
void QtEngineContractTest::qtLoadsTheRemoteResourcesALocalPageNames()
{
    PageServer server("body { }");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QFile page(root.filePath(QStringLiteral("chosen.html")));
    QVERIFY(page.open(QIODevice::WriteOnly));
    // A local document has no origin to be granted one, so the fetch asks for
    // no answer it could read. Whether the request leaves at all is the whole
    // question, and the server below is what saw it.
    page.write(QByteArray(R"HTML(<!doctype html><title>waiting</title><script>
        fetch('http://127.0.0.1:PORT/style.css', { mode: 'no-cors' })
            .then(() => document.title = 'fetched')
            .catch(() => document.title = 'refused');
    </script>)HTML")
            .replace("PORT", QByteArray::number(server.serverPort())));
    page.close();

    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *item = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(item);
    QQuickWindow window;
    window.resize(640, 480);
    item->setParentItem(window.contentItem());
    item->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", QUrl::fromLocalFile(page.fileName())));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("fetched"), 10000);
    QVERIFY(server.requested().contains(QStringLiteral("/style.css")));
}

void QtEngineContractTest::adaptersAnswerForEveryEverydayPageOperation_data()
{
    adaptersExposeSharedContract_data();
}

// Every adapter answers for the everyday page operations one way or the other.
// The contract above already requires the properties and the operations; this
// is the capability beside them, which is what tells the shell whether a
// command can run here or has to say that it cannot.
void QtEngineContractTest::adaptersAnswerForEveryEverydayPageOperation()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const auto capabilities = adapter->property("capabilities").toInt();
    QVERIFY(capabilities & EngineCapabilities::PageFind);
    QVERIFY(capabilities & EngineCapabilities::PageZoom);
    QVERIFY(capabilities & EngineCapabilities::Printing);
    QVERIFY(capabilities & EngineCapabilities::SiteFullscreen);
    QVERIFY(capabilities & EngineCapabilities::InlinePdfViewing);

    // Every tab starts at 100 percent and searching for nothing.
    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.0);
    QCOMPARE(adapter->property("findQuery").toString(), QString {});
    QCOMPARE(adapter->property("findMatchCount").toInt(), 0);
    QVERIFY(!adapter->property("siteFullscreenActive").toBool());
}

// Find belongs to the tab: the query and the match position live on the
// adapter, a navigation takes the matches and leaves the query, and clearing
// takes both.
void QtEngineContractTest::qtFindsInThePageAndKeepsTheQueryAcrossNavigation()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    // The page has to be shown before it is loaded, not merely at some point
    // after. Chromium only lays a document out once the widget drawing it is
    // on screen, and find-in-page searches the layout: a page that finished
    // loading into a window that was not up yet is answered "nothing found",
    // once, and that answer is final. Waiting for the window here is what puts
    // the layout inside the load rather than in a race with it.
    QVERIFY(QTest::qWaitForWindowExposed(&window));

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Findable</title>"
                            "<p>alpha beta alpha gamma alpha</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Findable"));
    // A title arrives before the document is finished, and a search is answered
    // once against whatever is there when it is asked: a query issued mid-load
    // is told nothing was found and is never run again. That is the contract —
    // matches belong to the document that was searched — so the test waits for
    // the page rather than searching one that is still arriving.
    QTRY_VERIFY(!adapter->property("loading").toBool());

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "findText",
        Q_ARG(QVariant, QStringLiteral("alpha")), Q_ARG(QVariant, true)));
    QCOMPARE(adapter->property("findQuery").toString(), QStringLiteral("alpha"));
    QTRY_COMPARE(adapter->property("findMatchCount").toInt(), 3);
    QCOMPARE(adapter->property("findActiveMatch").toInt(), 1);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "findText",
        Q_ARG(QVariant, QStringLiteral("alpha")), Q_ARG(QVariant, true)));
    QTRY_COMPARE(adapter->property("findActiveMatch").toInt(), 2);

    // The matches were in the page being replaced; the query is the reader's.
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Elsewhere</title><p>nothing here</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Elsewhere"));
    QTRY_VERIFY(!adapter->property("loading").toBool());
    // Chromium answers a search asynchronously, so the answer for the page
    // being replaced can arrive after the navigation took its matches away.
    // Give a late one room to land: it belongs to a page that is gone, and
    // reporting it against this one is what the generation guard prevents.
    QTest::qWait(250);
    QCOMPARE(adapter->property("findMatchCount").toInt(), 0);
    QCOMPARE(adapter->property("findQuery").toString(), QStringLiteral("alpha"));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "clearFind"));
    QCOMPARE(adapter->property("findQuery").toString(), QString {});
    QCOMPARE(adapter->property("findMatchCount").toInt(), 0);
}

// Zoom is the tab's rather than the page's: it is set once and every page the
// tab goes on to show is drawn at it.
namespace {

// The pages an Agent works on in these tests: a sign-up form, the page it
// submits to, and a page that goes on changing after a click. Served over
// HTTP, because a local document is not let reach another.
class AgentSite final : public QTcpServer {
public:
    AgentSite()
    {
        page("/form.html", R"HTML(<!doctype html><title>Sign up</title>
<h1>Join the list</h1><p>We send one letter a month.</p>
<form action="thanks.html">
<label>Email <input id="email" type="email" name="email"></label>
<label>Name <input id="name" name="name"></label>
<label>Country <select id="country" name="country"><option>Finland</option><option>Sweden</option></select></label>
<label><input type="checkbox" id="terms" name="terms"> I agree</label>
<button id="submit" type="submit">Sign up</button>
</form>
<p style="margin-top:3000px"><a href="#end">Far below</a></p>
<script>
window.pageSecret = 42;
// Kept in the document, where an Agent's own world can read it.
const events = [];
for (const type of ["click", "keydown"])
  addEventListener(type, e => {
    events.push({type, trusted: e.isTrusted, id: e.target.id});
    document.documentElement.dataset.events = JSON.stringify(events);
  }, true);
</script>)HTML");
        page("/thanks.html", R"HTML(<!doctype html><title>Thanks</title>
<h1>Thank you</h1><p id="who"></p>
<p id="more"></p>
<script>
// As many targets as the form had, so a label counted again from 1 would
// name one of them.
for (let index = 1; index <= 8; index++) {
  const link = document.createElement("a");
  link.href = "#" + index;
  link.textContent = "More " + index;
  document.getElementById("more").append(link, " ");
}</script>
<script>document.getElementById("who").textContent =
  new URLSearchParams(location.search).get("email") + " / " +
  new URLSearchParams(location.search).get("country");</script>)HTML");
        page("/settle.html", R"HTML(<!doctype html><title>Settle</title>
<button id="go">Go</button>
<script>
document.getElementById("go").addEventListener("click", () => {
  for (const delay of [100, 250, 400])
    setTimeout(() => {
      const late = document.createElement("p");
      late.className = "late";
      late.textContent = "late " + delay;
      document.body.append(late);
    }, delay);
});
</script>)HTML");
        // More words and more buttons than a look carries.
        QByteArray crowded = "<!doctype html><title>Long</title><div style=\"font-size:4px\">";
        for (int index = 0; index < 300; ++index) {
            crowded += "<button>b" + QByteArray::number(index) + "</button>";
        }
        crowded += "</div>";
        for (int index = 0; index < 200; ++index) {
            crowded
                += "<p>Paragraph " + QByteArray::number(index) + " " + QByteArray(90, 'w') + "</p>";
        }
        page("/long.html", crowded);
        page("/slow.html", "<!doctype html><title>Slow</title><h1>Arrived</h1>");
        page("/console.html", R"HTML(<!doctype html><title>Console</title>
<script>
if (location.search === "?next") console.error("second document");
addEventListener("hashchange", () => {
  console.log("hello");
  console.warn("careful");
  // What Omaweb's own keyboard script says, written by the page instead.
  console.debug("__omaweb_keyboard_hint_mode__:1");
  console.error("boom");
});
</script>)HTML");
        page("/dialogs.html", R"HTML(<!doctype html><title>Dialogs</title>
<button id="ask">Ask</button> <button id="name">Name</button> <button id="later">Later</button>
<p id="said">none</p>
<script>
const said = document.getElementById("said");
document.getElementById("ask").onclick = () => { said.textContent = confirm("Delete it?") ? "yes" : "no"; };
document.getElementById("name").onclick = () => { said.textContent = "name " + prompt("Your name?", "Reader"); };
document.getElementById("later").onclick = () => setTimeout(() => { alert("Done"); said.textContent = "alerted"; }, 400);
</script>)HTML");
        page("/upload.html", R"HTML(<!doctype html><title>Upload</title>
<label>Report <input type="file" id="report"></label>
<label>Photos <input type="file" id="photos" multiple></label>
<p id="got">nothing</p>
<script>
for (const id of ["report", "photos"])
  document.getElementById(id).addEventListener("change", e => {
    document.getElementById("got").textContent =
      id + ": " + [...e.target.files].map(f => f.name + " " + f.size).join(", ");
  });
</script>)HTML");
        page("/downloads.html", R"HTML(<!doctype html><title>Downloads</title>
<a href="notes.txt" download>Notes</a> <a href="install.sh" download>Installer</a>)HTML");
        page("/notes.txt", "Some notes.");
        page("/network.html", R"HTML(<!doctype html><title>Network</title>
<script>fetch("data.json").then(r => r.text()).then(t => document.title = "Fetched " + t);</script>)HTML");
        page("/data.json", R"({"n":1})");
        // A service worker serves every tab of its scope, so what it fetches
        // is no one tab's.
        page("/worker.html", R"HTML(<!doctype html><title>Worker</title>
<script>
navigator.serviceWorker.onmessage = e => document.title = "Worker fetched " + e.data;
// Asked a moment after it is ready, by when a session given the worker has
// had time to listen to it.
fetch("data.json").then(() => navigator.serviceWorker.register("sw.js"))
  .then(() => navigator.serviceWorker.ready)
  .then(r => setTimeout(() => r.active.postMessage("go"), 1500));
</script>)HTML");
        page("/sw.js", R"(self.onmessage = e =>
  fetch("worker.json").then(r => r.text()).then(t => e.source.postMessage(t));)");
        page("/worker.json", R"({"w":1})");
        page("/install.sh", "echo hi");
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                const auto path = socket->readAll().split(' ').value(1).split('?').value(0);
                const auto body = m_pages.value(path);
                const auto respond = [socket, body, path] {
                    socket->write((body.isEmpty() ? "HTTP/1.1 404 Not Found" : "HTTP/1.1 200 OK")
                        + QByteArray("\r\nContent-Type: ")
                        + (path.endsWith(".js") ? "text/javascript" : "text/html")
                        + QByteArray("\r\nContent-Length: ") + QByteArray::number(body.size())
                        + "\r\nConnection: close\r\n\r\n" + body);
                    socket->flush();
                    socket->disconnectFromHost();
                };
                // A page whose server is slow, so a navigation to it commits
                // long after the click that started it.
                if (path == "/slow.html") {
                    QTimer::singleShot(1500, socket, respond);
                } else {
                    respond();
                }
            });
        });
        listen(QHostAddress::LocalHost);
    }

    QUrl url(const QString &path) const
    {
        return QUrl(QStringLiteral("http://127.0.0.1:%1/%2").arg(serverPort()).arg(path));
    }

private:
    void page(const QByteArray &path, const QByteArray &html) { m_pages.insert(path, html); }

    QHash<QByteArray, QByteArray> m_pages;
};

// The adapter on a page, as an Agent tab's is: under the page the reader has
// on show, which has their keyboard, and drawn at no opacity (#376).
struct AgentPage {
    QTemporaryDir profiles;
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> reader;
    std::unique_ptr<QObject> adapter;
    // Given to the Agent's page as it is made, such as a Space's profile.
    QVariantMap adapterProperties;
    int nextRequest = 1;

    bool load(const QUrl &url)
    {
        QQmlComponent component(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        // Each in a profile of its own, as two Spaces are.
        QVariantMap properties {{QStringLiteral("currentUrl"), url},
            {QStringLiteral("profilePath"), profiles.filePath(QStringLiteral("agent"))}};
        properties.insert(adapterProperties);
        adapter.reset(component.createWithInitialProperties(properties));
        reader.reset(component.createWithInitialProperties(
            {{QStringLiteral("currentUrl"), QUrl(QStringLiteral("about:blank"))},
                {QStringLiteral("profilePath"), profiles.filePath(QStringLiteral("reader"))}}));
        if (!adapter || !reader) {
            qWarning("%s", qPrintable(component.errorString()));
            return false;
        }
        window.resize(800, 600);
        for (auto *object : {adapter.get(), reader.get()}) {
            auto *view = qobject_cast<QQuickItem *>(object);
            view->setParentItem(window.contentItem());
            view->setSize(QSizeF(800, 600));
        }
        qobject_cast<QQuickItem *>(adapter.get())->setOpacity(0);
        qobject_cast<QQuickItem *>(reader.get())->setZ(1);
        window.show();
        if (!QTest::qWaitForWindowExposed(&window)) {
            return false;
        }
        QMetaObject::invokeMethod(reader.get(), "focusPage");
        return QTest::qWaitFor([this] { return reader->property("pageHasFocus").toBool(); });
    }

    // One verb, answered as the socket would hear it.
    QJsonObject ask(const QString &verb, const QVariantMap &arguments = {}, int timeoutMs = 30000)
    {
        const auto requestId = nextRequest++;
        QSignalSpy answered(adapter.get(), SIGNAL(agentVerbAnswered(int, QVariant)));
        QMetaObject::invokeMethod(adapter.get(), "answerAgentVerb", Q_ARG(QVariant, requestId),
            Q_ARG(QVariant, verb), Q_ARG(QVariant, arguments));
        QDeadlineTimer deadline(timeoutMs);
        while (!deadline.hasExpired()) {
            for (const auto &arguments : std::as_const(answered)) {
                if (arguments.at(0).toInt() != requestId) {
                    continue;
                }
                auto answer = arguments.at(1);
                if (answer.canConvert<QJSValue>()) {
                    answer = answer.value<QJSValue>().toVariant();
                }
                return QJsonObject::fromVariantMap(answer.toMap());
            }
            QTest::qWait(10);
        }
        return {};
    }

    QJsonValue evaluate(const QString &expression)
    {
        return ask(QStringLiteral("eval"), {{QStringLiteral("expression"), expression}})
            .value(QStringLiteral("value"));
    }

    QJsonObject look()
    {
        return ask(QStringLiteral("look")).value(QStringLiteral("look")).toObject();
    }

    // A batch, with steps in the CLI's own words.
    QJsonObject batch(const QStringList &steps, const QVariantMap &options = {})
    {
        QStringList arguments {QStringLiteral("omaweb"), QStringLiteral("do")};
        arguments += steps;
        const auto command = omaweb::readAgentCommand(arguments, QStringLiteral("test"));
        if (!command.error.isEmpty()) {
            qWarning("%s", qPrintable(command.error));
            return {};
        }
        QVariantMap all {
            {QStringLiteral("steps"), command.request.value(QStringLiteral("steps")).toVariant()},
            {QStringLiteral("settle"), 300},
            {QStringLiteral("timeout"), 10000},
        };
        all.insert(options);
        return ask(QStringLiteral("do"), all);
    }
};

// The label `look` gave the target of this name.
QString labelNamed(const QJsonObject &look, const QString &name)
{
    for (const auto &value : look.value(QStringLiteral("targets")).toArray()) {
        const auto target = value.toObject();
        if (target.value(QStringLiteral("name")).toString() == name) {
            return target.value(QStringLiteral("label")).toString();
        }
    }
    return {};
}

} // namespace

// The whole of what a typical form costs an Agent to look at, printed as the
// CLI prints it, stays under 500 tokens at four characters a token.
void QtEngineContractTest::qtAgentLooksAtAFormInFewTokens()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto answer = page.ask(QStringLiteral("look"));
    QVERIFY2(answer.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(answer).toJson(QJsonDocument::Compact).constData());
    const auto look = answer.value(QStringLiteral("look")).toObject();
    QCOMPARE(look.value(QStringLiteral("title")).toString(), QStringLiteral("Sign up"));
    QVERIFY(look.value(QStringLiteral("outline")).toString().contains(u"# Join the list"));
    QVERIFY(!labelNamed(look, QStringLiteral("Email")).isEmpty());
    QVERIFY(!labelNamed(look, QStringLiteral("Country")).isEmpty());
    QVERIFY(!labelNamed(look, QStringLiteral("I agree")).isEmpty());
    QVERIFY(!labelNamed(look, QStringLiteral("Sign up")).isEmpty());
    // The link far down the page is counted, not listed.
    QVERIFY(labelNamed(look, QStringLiteral("Far below")).isEmpty());
    QCOMPARE(look.value(QStringLiteral("below")).toInt(), 1);

    const auto printed = omaweb::formatAgentAnswer(QStringLiteral("look"), answer);
    const auto json = QJsonDocument(answer).toJson(QJsonDocument::Compact);
    qInfo("look of the form: %lld characters printed, %lld of JSON",
        static_cast<long long>(printed.size()), static_cast<long long>(json.size()));
    QVERIFY2(printed.size() < 2000, qPrintable(printed));
    QVERIFY2(json.size() < 2000, json.constData());

    const auto all = page.ask(QStringLiteral("look"), {{QStringLiteral("all"), true}})
                         .value(QStringLiteral("look"))
                         .toObject();
    QVERIFY(!labelNamed(all, QStringLiteral("Far below")).isEmpty());
    QCOMPARE(all.value(QStringLiteral("below")).toInt(), 0);
}

// A page with more on it than a look carries: the outline stops near 1,500
// tokens, and the targets past the most a look lists are counted as not
// listed, not as below, since they are on screen.
void QtEngineContractTest::qtAgentKeepsALookWithinBounds()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("long.html"))));
    const auto look = page.look();
    QCOMPARE(look.value(QStringLiteral("targets")).toArray().size(), 200);
    QCOMPARE(look.value(QStringLiteral("unlisted")).toInt(), 100);
    QCOMPARE(look.value(QStringLiteral("below")).toInt(), 0);
    QVERIFY(omaweb::formatAgentAnswer(
        QStringLiteral("look"), {{QStringLiteral("ok"), true}, {QStringLiteral("look"), look}})
            .contains(u"100 more not listed"));

    const auto all = page.ask(QStringLiteral("look"), {{QStringLiteral("all"), true}})
                         .value(QStringLiteral("look"))
                         .toObject();
    const auto outline = all.value(QStringLiteral("outline")).toString();
    QVERIFY2(outline.size() <= 6000, qPrintable(QString::number(outline.size())));
    QVERIFY(outline.size() > 5000);
    QVERIFY(outline.endsWith(u"…"));
    QCOMPARE(all.value(QStringLiteral("below")).toInt(), 0);
}

void QtEngineContractTest::qtAgentLabelsStayWithTheirElements()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto first = page.look();
    const auto email = labelNamed(first, QStringLiteral("Email"));
    const auto terms = labelNamed(first, QStringLiteral("I agree"));
    QVERIFY(!email.isEmpty());

    // Something new above the form takes a new label and moves no old one.
    page.evaluate(QStringLiteral("document.body.prepend(Object.assign("
                                 "document.createElement('button'), {textContent: 'New'}))"));
    const auto second = page.look();
    QCOMPARE(labelNamed(second, QStringLiteral("Email")), email);
    QCOMPARE(labelNamed(second, QStringLiteral("I agree")), terms);
    QVERIFY(labelNamed(second, QStringLiteral("New")).toInt() > email.toInt());

    // A click sent to a label is trusted by the page.
    QVERIFY(page.batch({QStringLiteral("click ") + terms}).value(QStringLiteral("ok")).toBool());
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('terms').checked")),
        QJsonValue(true));
    QCOMPARE(page.evaluate(QStringLiteral("JSON.parse(document.documentElement.dataset.events)"
                                          ".filter(e => e.type === 'click').map(e => e.trusted)")),
        QJsonValue(QJsonArray {true}));

    // An element that has gone answers "stale label", with a fresh look.
    page.evaluate(QStringLiteral("document.getElementById('email').closest('label').remove()"));
    const auto stale = page.batch({QStringLiteral("click ") + email});
    QVERIFY(!stale.value(QStringLiteral("ok")).toBool());
    QCOMPARE(stale.value(QStringLiteral("code")).toString(), QStringLiteral("stale-label"));
    QVERIFY(labelNamed(stale.value(QStringLiteral("look")).toObject(), QStringLiteral("Email"))
            .isEmpty());

    // A navigation clears them: no label of the last page names anything on
    // the next one.
    QVERIFY(page.batch({QStringLiteral("click ") + labelNamed(second, QStringLiteral("Sign up"))})
            .value(QStringLiteral("ok"))
            .toBool());
    QTRY_COMPARE(page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Thanks"));
    QVERIFY(!labelNamed(page.look(), QStringLiteral("More 8")).isEmpty());
    QCOMPARE(
        page.batch({QStringLiteral("click ") + terms}).value(QStringLiteral("code")).toString(),
        QStringLiteral("stale-label"));
}

// Every kind of step the issue names, beyond those the form's batch takes.
void QtEngineContractTest::qtAgentRunsEveryKindOfStep()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto look = page.look();
    const auto name = labelNamed(look, QStringLiteral("Name"));

    // A character past the first 65,536 is typed whole, and + is a key.
    auto answer = page.batch(
        {QStringLiteral("fill ") + name + QStringLiteral(" '😀 a'"), QStringLiteral("press +")});
    QVERIFY2(answer.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(answer).toJson(QJsonDocument::Compact).constData());
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('name').value")),
        QJsonValue(QStringLiteral("😀 a+")));

    // A label scrolled to is brought on screen.
    const auto far = labelNamed(page.ask(QStringLiteral("look"), {{QStringLiteral("all"), true}})
                                    .value(QStringLiteral("look"))
                                    .toObject(),
        QStringLiteral("Far below"));
    answer = page.batch({QStringLiteral("scroll ") + far});
    QVERIFY(answer.value(QStringLiteral("ok")).toBool());
    QCOMPARE(
        labelNamed(answer.value(QStringLiteral("look")).toObject(), QStringLiteral("Far below")),
        far);

    // Enter in a field sends its form, a wait for an address sees the next
    // page arrive, and back returns to the form.
    answer = page.batch({QStringLiteral("scroll top"),
        QStringLiteral("fill ") + name + QStringLiteral(" x"), QStringLiteral("press Enter"),
        QStringLiteral("wait url thanks.html"), QStringLiteral("back")});
    QVERIFY2(answer.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(answer).toJson(QJsonDocument::Compact).constData());
    QCOMPARE(
        answer.value(QStringLiteral("look")).toObject().value(QStringLiteral("title")).toString(),
        QStringLiteral("Sign up"));
    QCOMPARE(
        page.batch({QStringLiteral("wait url nowhere.html")}, {{QStringLiteral("timeout"), 300}})
            .value(QStringLiteral("code"))
            .toString(),
        QStringLiteral("timeout"));
}

// Five steps, and what they did read off the page they arrived at, in one call.
void QtEngineContractTest::qtAgentFillsAndSubmitsAFormInOneBatch()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto look = page.look();
    const auto label
        = [&look](const char *name) { return labelNamed(look, QString::fromUtf8(name)); };

    QElapsedTimer clock;
    clock.start();
    const auto answer = page.batch({
        QStringLiteral("fill ") + label("Email") + QStringLiteral(" reader@example.com"),
        QStringLiteral("fill ") + label("Name") + QStringLiteral(" 'A Reader'"),
        QStringLiteral("select ") + label("Country") + QStringLiteral(" Sweden"),
        QStringLiteral("click ") + label("I agree"),
        QStringLiteral("click ") + label("Sign up"),
    });
    qInfo("five steps took %lld ms", static_cast<long long>(clock.elapsed()));
    QVERIFY2(answer.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(answer).toJson(QJsonDocument::Compact).constData());
    QCOMPARE(answer.value(QStringLiteral("steps")).toArray().size(), 5);
    // Each step says what the page calls the element it reached, which is how
    // the reader is told the Agent's last act.
    QStringList reached;
    for (const auto &step : answer.value(QStringLiteral("steps")).toArray()) {
        reached.append(step.toObject().value(QStringLiteral("name")).toString());
    }
    QCOMPARE(reached,
        QStringList({QStringLiteral("Email"), QStringLiteral("Name"), QStringLiteral("Country"),
            QStringLiteral("I agree"), QStringLiteral("Sign up")}));
    // The reader's page kept their keyboard through all of it.
    QVERIFY(page.reader->property("pageHasFocus").toBool());
    QVERIFY(!page.adapter->property("pageHasFocus").toBool());
    const auto arrived = answer.value(QStringLiteral("look")).toObject();
    QCOMPARE(arrived.value(QStringLiteral("title")).toString(), QStringLiteral("Thanks"));
    QVERIFY(arrived.value(QStringLiteral("outline"))
            .toString()
            .contains(u"reader@example.com / Sweden"));
}

void QtEngineContractTest::qtAgentStopsABatchAtTheFirstFailedStep()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto look = page.look();
    const auto answer = page.batch({
        QStringLiteral("fill ") + labelNamed(look, QStringLiteral("Email"))
            + QStringLiteral(" a@b.example"),
        QStringLiteral("click 9999"),
        QStringLiteral("fill ") + labelNamed(look, QStringLiteral("Name"))
            + QStringLiteral(" Never"),
    });
    QVERIFY(!answer.value(QStringLiteral("ok")).toBool());
    QCOMPARE(answer.value(QStringLiteral("failedStep")).toInt(), 2);
    QCOMPARE(answer.value(QStringLiteral("steps")).toArray().size(), 2);
    QVERIFY(answer.value(QStringLiteral("error")).toString().contains(u"click 9999"));
    QCOMPARE(labelNamed(answer.value(QStringLiteral("look")).toObject(), QStringLiteral("Email")),
        labelNamed(look, QStringLiteral("Email")));
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('email').value")),
        QJsonValue(QStringLiteral("a@b.example")));
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('name').value")),
        QJsonValue(QString()));

    // Typing is trusted too.
    QCOMPARE(
        page.evaluate(QStringLiteral("JSON.parse(document.documentElement.dataset.events)"
                                     ".filter(e => e.type === 'keydown').every(e => e.trusted)")),
        QJsonValue(true));

    // A press the page stood something in front of does not reach the target.
    page.evaluate(
        QStringLiteral("document.body.append(Object.assign(document.createElement('div'), "
                       "{id: 'cover', style: 'position:fixed;inset:0;background:white'}))"));
    const auto covered
        = page.batch({QStringLiteral("click ") + labelNamed(look, QStringLiteral("Sign up"))});
    QCOMPARE(covered.value(QStringLiteral("code")).toString(), QStringLiteral("covered"));
}

// A step waits until the page has stopped changing for the settle time, and no
// longer than its timeout, which is answered as not settled.
void QtEngineContractTest::qtAgentWaitsForThePageToSettle()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("settle.html"))));
    const auto go = labelNamed(page.look(), QStringLiteral("Go"));
    const auto settled = page.batch({QStringLiteral("click ") + go});
    QVERIFY(settled.value(QStringLiteral("ok")).toBool());
    QCOMPARE(settled.value(QStringLiteral("steps"))
                 .toArray()
                 .at(0)
                 .toObject()
                 .value(QStringLiteral("settled")),
        QJsonValue(true));
    QCOMPARE(
        page.evaluate(QStringLiteral("document.querySelectorAll('.late').length")), QJsonValue(3));

    page.evaluate(QStringLiteral("document.querySelectorAll('.late').forEach(e => e.remove())"));
    const auto hurried
        = page.batch({QStringLiteral("click ") + go}, {{QStringLiteral("timeout"), 200}});
    QVERIFY(hurried.value(QStringLiteral("ok")).toBool());
    QCOMPARE(hurried.value(QStringLiteral("steps"))
                 .toArray()
                 .at(0)
                 .toObject()
                 .value(QStringLiteral("settled")),
        QJsonValue(false));
    QVERIFY(hurried.value(QStringLiteral("look"))
                .toObject()
                .value(QStringLiteral("outline"))
                .toString()
                .count(u"late")
        < 3);

    // The settle time is the call's own: a longer one waits that long after
    // the last change.
    page.evaluate(QStringLiteral("document.querySelectorAll('.late').forEach(e => e.remove())"));
    QElapsedTimer clock;
    clock.start();
    const auto patient
        = page.batch({QStringLiteral("click ") + go}, {{QStringLiteral("settle"), 1500}});
    QVERIFY(patient.value(QStringLiteral("ok")).toBool());
    QVERIFY2(clock.elapsed() >= 400 + 1500, qPrintable(QString::number(clock.elapsed())));

    // A wait step is answered once what it waits for is there.
    const auto waited = page.batch({QStringLiteral("wait text 'late 400'")});
    QVERIFY(waited.value(QStringLiteral("ok")).toBool());
    const auto missing = page.batch(
        {QStringLiteral("wait text 'never there'")}, {{QStringLiteral("timeout"), 300}});
    QCOMPARE(missing.value(QStringLiteral("code")).toString(), QStringLiteral("timeout"));

    // A step that starts a navigation waits for it to commit, however long
    // the server takes, before it waits for the next page to be quiet.
    page.evaluate(QStringLiteral("document.body.append(Object.assign(document.createElement('a'), "
                                 "{href: 'slow.html', textContent: 'Slow'}))"));
    const auto slow = labelNamed(page.look(), QStringLiteral("Slow"));
    const auto arrived = page.batch({QStringLiteral("click ") + slow});
    QVERIFY(arrived.value(QStringLiteral("ok")).toBool());
    QCOMPARE(
        arrived.value(QStringLiteral("look")).toObject().value(QStringLiteral("title")).toString(),
        QStringLiteral("Slow"));
}

// The reader's keyboard in the tab is the reader working in it. `do` waits
// for them; the verbs that only read go on answering.
void QtEngineContractTest::qtAgentWaitsWhileTheReaderIsInTheTab()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto look = page.look();
    // The reader has the tab on show and is typing in it.
    qobject_cast<QQuickItem *>(page.adapter.get())->setOpacity(1);
    qobject_cast<QQuickItem *>(page.adapter.get())->setZ(2);
    QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), "focusPage"));
    QTRY_VERIFY(page.adapter->property("pageHasFocus").toBool());

    const auto refused
        = page.batch({QStringLiteral("click ") + labelNamed(look, QStringLiteral("I agree"))});
    QVERIFY(!refused.value(QStringLiteral("ok")).toBool());
    QCOMPARE(refused.value(QStringLiteral("code")).toString(), QStringLiteral("reader-using"));
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('terms').checked")),
        QJsonValue(false));
    QVERIFY(page.ask(QStringLiteral("look")).value(QStringLiteral("ok")).toBool());
    QVERIFY(page.ask(QStringLiteral("read")).value(QStringLiteral("ok")).toBool());
    QCOMPARE(
        page.evaluate(QStringLiteral("document.title")), QJsonValue(QStringLiteral("Sign up")));
    QTemporaryDir shots;
    QVERIFY(
        page.ask(QStringLiteral("shot"),
                {{QStringLiteral("destination"), shots.filePath(QStringLiteral("shot.png"))}})
            .value(QStringLiteral("ok"))
            .toBool());

    // A page held at no opacity is not one the reader is using, whatever has
    // Qt's focus for a moment.
    qobject_cast<QQuickItem *>(page.adapter.get())->setOpacity(0);
    QVERIFY(page.batch({QStringLiteral("scroll down")}).value(QStringLiteral("ok")).toBool());

    // With the reader in Omaweb's own controls, a click waits for them to
    // leave, since the moment's move of Qt's focus would reach those controls.
    QQuickItem control(page.window.contentItem());
    control.forceActiveFocus();
    QVERIFY(!page.adapter->property("pageHasFocus").toBool());
    const auto waited
        = page.batch({QStringLiteral("click ") + labelNamed(look, QStringLiteral("I agree"))},
            {{QStringLiteral("timeout"), 300}});
    QCOMPARE(
        waited.value(QStringLiteral("code")).toString(), QStringLiteral("reader-in-interface"));
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('terms').checked")),
        QJsonValue(false));
    // Typing takes no focus, so it does not wait.
    QVERIFY(
        page.batch({QStringLiteral("fill ") + labelNamed(look, QStringLiteral("Name"))
                       + QStringLiteral(" Typed")})
            .value(QStringLiteral("ok"))
            .toBool());
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('name').value")),
        QJsonValue(QStringLiteral("Typed")));
    QVERIFY(control.hasActiveFocus());
}

void QtEngineContractTest::qtAgentEvaluatesInItsOwnWorld()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    // The page's own globals are out of reach, its document is not.
    QCOMPARE(page.evaluate(QStringLiteral("typeof window.pageSecret")),
        QJsonValue(QStringLiteral("undefined")));
    QCOMPARE(
        page.evaluate(QStringLiteral("document.title")), QJsonValue(QStringLiteral("Sign up")));
    QCOMPARE(page.evaluate(QStringLiteral("({n: 1, list: [true, null]})")),
        QJsonValue(QJsonObject {
            {QStringLiteral("n"), 1}, {QStringLiteral("list"), QJsonArray {true, QJsonValue()}}}));
    QCOMPARE(page.evaluate(QStringLiteral("new Promise(done => setTimeout(() => done(7), 50))")),
        QJsonValue(7));
    const auto threw = page.ask(QStringLiteral("eval"),
        {{QStringLiteral("expression"), QStringLiteral("(() => { throw new Error('boom'); })()")}});
    QCOMPARE(threw.value(QStringLiteral("code")).toString(), QStringLiteral("threw"));
    QVERIFY(threw.value(QStringLiteral("error")).toString().contains(u"boom"));
    const auto broken
        = page.ask(QStringLiteral("eval"), {{QStringLiteral("expression"), QStringLiteral("1 +")}});
    QVERIFY(!broken.value(QStringLiteral("ok")).toBool());
}

// `eval --main-world` reaches what the isolated world cannot: the page's own
// globals, through the session of that page alone, while an Agent holds it.
// The core lets it through in an Agent Space only. On an engine without the
// session it is refused as unsupported.
void QtEngineContractTest::qtAgentEvaluatesInThePagesMainWorld()
{
    AgentSite site;
    AgentPage page;
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto inMainWorld = [&page](const QString &expression) {
        return page.ask(QStringLiteral("eval"),
            {{QStringLiteral("expression"), expression}, {QStringLiteral("mainWorld"), true}});
    };
    QCOMPARE(page.evaluate(QStringLiteral("typeof window.pageSecret")),
        QJsonValue(QStringLiteral("undefined")));
#if OMAWEB_AGENT_NETWORK
    const auto secret = inMainWorld(QStringLiteral("window.pageSecret"));
    QVERIFY2(secret.value(QStringLiteral("ok")).toBool(),
        qPrintable(secret.value(QStringLiteral("error")).toString()));
    QCOMPARE(secret.value(QStringLiteral("value")), QJsonValue(42));
    QCOMPARE(inMainWorld(QStringLiteral("({n: pageSecret, missing: undefined})"))
                 .value(QStringLiteral("value")),
        QJsonValue(QJsonObject {{QStringLiteral("n"), 42}}));
    QCOMPARE(inMainWorld(QStringLiteral("new Promise(done => setTimeout(() => done(pageSecret + "
                                        "1), 50))"))
                 .value(QStringLiteral("value")),
        QJsonValue(43));
    QVERIFY(inMainWorld(QStringLiteral("undefined")).value(QStringLiteral("value")).isNull());
    const auto threw = inMainWorld(QStringLiteral("(() => { throw new Error('boom'); })()"));
    QCOMPARE(threw.value(QStringLiteral("code")).toString(), QStringLiteral("threw"));
    QCOMPARE(threw.value(QStringLiteral("error")).toString(), QStringLiteral("boom"));
    const auto rejected = inMainWorld(QStringLiteral("Promise.reject(new Error('later'))"));
    QCOMPARE(rejected.value(QStringLiteral("code")).toString(), QStringLiteral("threw"));
    QCOMPARE(rejected.value(QStringLiteral("error")).toString(), QStringLiteral("later"));
    QCOMPARE(inMainWorld(QStringLiteral("window")).value(QStringLiteral("code")).toString(),
        QStringLiteral("not-json"));
    // A page stopped on a dialog runs nothing, so it is answered at once.
    QVERIFY(
        page.ask(QStringLiteral("eval"),
                {{QStringLiteral("expression"),
                    QStringLiteral("setTimeout(() => alert('Hi'), 0), 1")}})
            .value(QStringLiteral("ok"))
            .toBool());
    QTRY_COMPARE(inMainWorld(QStringLiteral("pageSecret")).value(QStringLiteral("code")).toString(),
        QStringLiteral("dialog"));
    QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), "answerAgentDialog",
        Q_ARG(QVariant, false), Q_ARG(QVariant, QString())));

    // The Agent letting go ends the session, and the main world with it.
    QVERIFY(page.adapter->setProperty("agentOwned", false));
    QCOMPARE(inMainWorld(QStringLiteral("pageSecret")).value(QStringLiteral("code")).toString(),
        QStringLiteral("failed"));
#else
    QCOMPARE(
        inMainWorld(QStringLiteral("window.pageSecret")).value(QStringLiteral("code")).toString(),
        QStringLiteral("unsupported"));
#endif
}

// An Agent tab runs wherever its Space is, and is drawn while it does, so
// Chromium recommends Active for it. Chromium works the recommendation out
// again when the page is hidden, and not when the Agent's session closes: a page
// hidden while the session is still open stays recommended Active after it
// closes. The host lets the Agent go first, and the page hidden after that
// freezes as any other (#996).
void QtEngineContractTest::qtFreezesAHiddenAgentPageOnceTheAgentLetsGo()
{
    AgentSite site;
    AgentPage page;
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    QVERIFY(page.ask(QStringLiteral("look")).value(QStringLiteral("ok")).toBool());
    auto *webView = page.adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    const auto activeState = webView->property("lifecycleState");
    const auto frozenState = QVariant::fromValue(activeState.toInt() + 1);

    QVERIFY(page.adapter->setProperty("agentOwned", false));
    qobject_cast<QQuickItem *>(page.adapter.get())->setVisible(false);
    QVERIFY(page.adapter->setProperty("pageFrozen", true));
    QTRY_COMPARE_WITH_TIMEOUT(webView->property("lifecycleState"), frozenState, 20000);
}

void QtEngineContractTest::qtAgentReadsThePageAsMarkdown()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto markdown
        = page.ask(QStringLiteral("read")).value(QStringLiteral("markdown")).toString();
    QVERIFY2(markdown.contains(u"# Join the list"), qPrintable(markdown));
    QVERIFY2(markdown.contains(u"We send one letter a month."), qPrintable(markdown));
    QVERIFY2(markdown.contains(u"[Far below]("), qPrintable(markdown));
    QVERIFY(!markdown.contains(u"pageSecret"));
    const auto part
        = page.ask(QStringLiteral("read"), {{QStringLiteral("selector"), QStringLiteral("h1")}});
    QCOMPARE(part.value(QStringLiteral("markdown")).toString(), QStringLiteral("# Join the list"));
    QCOMPARE(
        page.ask(QStringLiteral("read"), {{QStringLiteral("selector"), QStringLiteral("#nothing")}})
            .value(QStringLiteral("code"))
            .toString(),
        QStringLiteral("not-found"));
}

void QtEngineContractTest::qtAgentCapturesThePage()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    QTRY_COMPARE(page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Sign up"));
    QTemporaryDir root;
    const auto path = root.filePath(QStringLiteral("shot.png"));
    const auto answer = page.ask(QStringLiteral("shot"), {{QStringLiteral("destination"), path}});
    QVERIFY2(answer.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(answer).toJson(QJsonDocument::Compact).constData());
    QCOMPARE(answer.value(QStringLiteral("path")).toString(), path);
    const QImage shot(path, "PNG");
    QVERIFY(!shot.isNull());
    QVERIFY(shot.width() >= 800);
    QVERIFY(shot.height() < 1000);

    // The whole page, down past the link 3,000 pixels below the form.
    const auto fullPath = root.filePath(QStringLiteral("full.png"));
    const auto full = page.ask(QStringLiteral("shot"),
        {{QStringLiteral("destination"), fullPath}, {QStringLiteral("full"), true}}, 60000);
    QVERIFY2(full.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(full).toJson(QJsonDocument::Compact).constData());
    const QImage whole(fullPath, "PNG");
    QVERIFY(!whole.isNull());
    QVERIFY2(whole.height() > 3000, qPrintable(QString::number(whole.height())));
}

// Allow agents going off calls off a batch between its steps: the page is
// sent nothing more, and nothing it holds is answered.
void QtEngineContractTest::qtAgentStopsWhatIsUnderWayWhenCalledOff()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("form.html"))));
    const auto terms = labelNamed(page.look(), QStringLiteral("I agree"));
    const auto command = omaweb::readAgentCommand(
        {QStringLiteral("omaweb"), QStringLiteral("do"), QStringLiteral("wait text 'never there'"),
            QStringLiteral("click ") + terms},
        QStringLiteral("test"));
    QSignalSpy answered(page.adapter.get(), SIGNAL(agentVerbAnswered(int, QVariant)));
    QMetaObject::invokeMethod(page.adapter.get(), "answerAgentVerb", Q_ARG(QVariant, 999),
        Q_ARG(QVariant, QStringLiteral("do")),
        Q_ARG(QVariant,
            QVariantMap({{QStringLiteral("steps"),
                             command.request.value(QStringLiteral("steps")).toVariant()},
                {QStringLiteral("settle"), 300}, {QStringLiteral("timeout"), 1500}})));
    QTest::qWait(300);
    QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), "cancelAgentVerbs"));
    QTest::qWait(2500);
    QCOMPARE(answered.count(), 0);
    QCOMPARE(page.evaluate(QStringLiteral("document.getElementById('terms').checked")),
        QJsonValue(false));

    // A screenshot called off writes nothing, since the core has let its file
    // go and a picture written late would make it again.
    QTemporaryDir root;
    const auto before = answered.count();
    for (const auto full : {false, true}) {
        const auto path
            = root.filePath(full ? QStringLiteral("full.png") : QStringLiteral("shot.png"));
        QMetaObject::invokeMethod(page.adapter.get(), "answerAgentVerb", Q_ARG(QVariant, 1000),
            Q_ARG(QVariant, QStringLiteral("shot")),
            Q_ARG(QVariant,
                QVariantMap(
                    {{QStringLiteral("destination"), path}, {QStringLiteral("full"), full}})));
        QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), "cancelAgentVerbs"));
        QTest::qWait(1500);
        QVERIFY2(!QFileInfo::exists(path), qPrintable(path));
    }
    QCOMPARE(answered.count(), before);
}

// What an Agent reads with `network` and `request`: the page's requests from
// the moment an Agent holds it, through a session of that page alone, and a
// body read back from the engine. On an engine without the session nothing is
// reported and a body is refused.
void QtEngineContractTest::qtReadsAnAgentTabsNetwork()
{
    AgentSite site;
    AgentPage page;
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    QVERIFY(page.load(site.url(QStringLiteral("network.html"))));
    QSignalSpy reported(page.adapter.get(), SIGNAL(pageNetworkRequest(QVariant)));
    QTRY_COMPARE(
        page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Fetched {\"n\":1}"));
    const auto reports = [&reported] {
        QHash<QString, QVariantMap> requests;
        for (const auto &arguments : std::as_const(reported)) {
            auto report = arguments.at(0);
            if (report.canConvert<QJSValue>()) {
                report = report.value<QJSValue>().toVariant();
            }
            const auto map = report.toMap();
            requests[map.value(QStringLiteral("key")).toString()].insert(map);
        }
        return requests;
    };

    // A load once the session is open is seen whole, its document first.
    reported.clear();
    const auto again = site.url(QStringLiteral("network.html?again"));
    QVERIFY(QMetaObject::invokeMethod(
        page.adapter.get(), [&page, again] { page.adapter->setProperty("currentUrl", again); }));
#if OMAWEB_AGENT_NETWORK
    QVariantMap data;
    QTRY_VERIFY_WITH_TIMEOUT(
        [&] {
            for (const auto &request : reports()) {
                if (request.value(QStringLiteral("url")).toString().endsWith(u"/data.json")
                    && request.value(QStringLiteral("size")).toLongLong() > 0) {
                    data = request;
                    return true;
                }
            }
            return false;
        }(),
        15000);
    QCOMPARE(data.value(QStringLiteral("method")).toString(), QStringLiteral("GET"));
    QCOMPARE(data.value(QStringLiteral("status")).toInt(), 200);
    QCOMPARE(data.value(QStringLiteral("type")).toString(), QStringLiteral("Fetch"));
    QVERIFY(!data.value(QStringLiteral("requestHeaders")).toList().isEmpty());
    QStringList documents;
    for (const auto &request : reports()) {
        if (request.value(QStringLiteral("type")).toString() == u"Document"
            && request.value(QStringLiteral("url")).toString() == again.toString()) {
            documents.append(request.value(QStringLiteral("document")).toString());
        }
    }
    QCOMPARE(documents.size(), 1);
    QCOMPARE(data.value(QStringLiteral("document")).toString(), documents.constFirst());

    const auto body = page.ask(QStringLiteral("request"),
        {{QStringLiteral("body"), data.value(QStringLiteral("body"))},
            {QStringLiteral("part"), QStringLiteral("response")}, {QStringLiteral("limit"), 100},
            {QStringLiteral("size"), data.value(QStringLiteral("size"))}});
    QVERIFY2(body.value(QStringLiteral("ok")).toBool(),
        qPrintable(body.value(QStringLiteral("error")).toString()));
    QCOMPARE(QByteArray::fromBase64(body.value(QStringLiteral("body")).toString().toLatin1()),
        QByteArray(R"({"n":1})"));
    QCOMPARE(body.value(QStringLiteral("size")).toInt(), 7);
    // The adapter cuts a body to the core's limit before answering.
    const auto cut = page.ask(QStringLiteral("request"),
        {{QStringLiteral("body"), data.value(QStringLiteral("body"))},
            {QStringLiteral("part"), QStringLiteral("response")}, {QStringLiteral("limit"), 3}});
    QCOMPARE(QByteArray::fromBase64(cut.value(QStringLiteral("body")).toString().toLatin1()),
        QByteArray(R"({"n)"));
    QCOMPARE(cut.value(QStringLiteral("size")).toInt(), 7);

    // The Agent letting go ends the session, and nothing more is reported.
    QVERIFY(page.adapter->setProperty("agentOwned", false));
    const auto before = reported.count();
    QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), [&page, &site] {
        page.adapter->setProperty("currentUrl", site.url(QStringLiteral("network.html?gone")));
    }));
    QTRY_COMPARE(
        page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Fetched {\"n\":1}"));
    QTest::qWait(500);
    QCOMPARE(reported.count(), before);
    QCOMPARE(page.ask(QStringLiteral("request"),
                     {{QStringLiteral("body"), data.value(QStringLiteral("body"))},
                         {QStringLiteral("part"), QStringLiteral("response")}})
                 .value(QStringLiteral("code"))
                 .toString(),
        QStringLiteral("not-found"));
#else
    QTRY_COMPARE(page.look().value(QStringLiteral("url")).toString(), again.toString());
    QTest::qWait(500);
    QVERIFY(reports().isEmpty());
    QCOMPARE(page.ask(QStringLiteral("request"),
                     {{QStringLiteral("body"),
                          QVariantMap {{QStringLiteral("requestId"), QStringLiteral("1")}}},
                         {QStringLiteral("part"), QStringLiteral("response")}})
                 .value(QStringLiteral("code"))
                 .toString(),
        QStringLiteral("not-found"));
#endif
}

// The page's session reaches the service worker whose scope holds the page,
// and the adapter leaves it out: the worker's fetches are for every tab it
// serves, not this one's.
void QtEngineContractTest::qtLeavesAServiceWorkersRequestsOut()
{
#if OMAWEB_AGENT_NETWORK
    AgentSite site;
    AgentPage page;
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    QVERIFY(page.load(site.url(QStringLiteral("worker.html"))));
    QSignalSpy reported(page.adapter.get(), SIGNAL(pageNetworkRequest(QVariant)));
    const auto fetched = QStringLiteral("Worker fetched {\"w\":1}");
    QTRY_COMPARE_WITH_TIMEOUT(
        page.look().value(QStringLiteral("title")).toString(), fetched, 15000);
    const auto urls = [&reported] {
        QStringList seen;
        for (const auto &arguments : std::as_const(reported)) {
            auto report = arguments.at(0);
            if (report.canConvert<QJSValue>()) {
                report = report.value<QJSValue>().toVariant();
            }
            seen.append(report.toMap().value(QStringLiteral("url")).toString());
        }
        return seen;
    };

    // The worker is running when the session opens, and is in scope of the
    // document loaded next.
    reported.clear();
    const auto again = site.url(QStringLiteral("worker.html?again"));
    QVERIFY(QMetaObject::invokeMethod(
        page.adapter.get(), [&page, again] { page.adapter->setProperty("currentUrl", again); }));
    QTRY_VERIFY_WITH_TIMEOUT(page.look().value(QStringLiteral("url")).toString() == again.toString()
            && page.look().value(QStringLiteral("title")).toString() == fetched,
        15000);
    QTest::qWait(500);
    const auto seen = urls();
    QVERIFY2(
        std::ranges::any_of(seen, [](const QString &url) { return url.endsWith(u"/data.json"); }),
        qPrintable(seen.join(u' ')));
    QVERIFY2(std::ranges::none_of(
                 seen, [](const QString &url) { return url.endsWith(u"/worker.json"); }),
        qPrintable(seen.join(u' ')));
#else
    QSKIP("This build's engine has no page session.");
#endif
}

// What an Agent reads with `console`: the page's own lines, in order, with
// level, line and source, and a new document numbered anew. Omaweb's markers
// and the reports its scripts send the adapter never come through.
void QtEngineContractTest::qtReportsOnlyThePagesOwnConsole()
{
    AgentSite site;
    AgentPage page;
    QVERIFY(page.load(site.url(QStringLiteral("console.html"))));
    QTRY_COMPARE(page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Console"));
    QSignalSpy logged(
        page.adapter.get(), SIGNAL(pageConsoleMessage(int, QString, int, QString, int)));
    const auto said = [&logged] {
        QStringList texts;
        for (const auto &arguments : std::as_const(logged)) {
            texts.append(arguments.at(1).toString());
        }
        return texts;
    };

    page.evaluate(QStringLiteral("location.hash = 'go'"));
    QTRY_VERIFY(said().contains(QStringLiteral("boom")));
    QCOMPARE(said(),
        QStringList({QStringLiteral("hello"), QStringLiteral("careful"), QStringLiteral("boom")}));
    QCOMPARE(logged.at(0).at(0).toInt(), 0);
    QCOMPARE(logged.at(1).at(0).toInt(), 1);
    QCOMPARE(logged.at(2).at(0).toInt(), 2);
    QVERIFY(logged.at(2).at(2).toInt() > 0);
    QVERIFY(logged.at(2).at(3).toString().contains(QStringLiteral("console.html")));
    const auto firstDocument = logged.at(0).at(4).toInt();

    const auto next = site.url(QStringLiteral("console.html?next"));
    QVERIFY(QMetaObject::invokeMethod(
        page.adapter.get(), [&page, next] { page.adapter->setProperty("currentUrl", next); }));
    QTRY_VERIFY(said().contains(QStringLiteral("second document")));
    QVERIFY(logged.constLast().at(4).toInt() != firstDocument);
    for (const auto &text : said()) {
        QVERIFY2(!text.startsWith(QStringLiteral("__omaweb_")), qPrintable(text));
    }

    // What `console` answers from those lines: the errors and warnings of the
    // first document in order, then only what is newer than its cursor.
    omaweb::AgentConsole console;
    const auto keep = [&console, &logged](qsizetype from, qsizetype to) {
        for (auto index = from; index < to; ++index) {
            const auto &arguments = logged.at(index);
            console.record(QStringLiteral("tab"), arguments.at(4).toString(),
                arguments.at(0).toInt(), arguments.at(1).toString(), arguments.at(3).toString(),
                arguments.at(2).toInt());
        }
    };
    keep(0, 3);
    const auto first = console.read(QStringLiteral("tab"), omaweb::AgentConsole::Warning, 0);
    QCOMPARE(first.messages.size(), 2);
    QCOMPARE(first.messages.at(0).text, QStringLiteral("careful"));
    QCOMPARE(first.messages.at(0).level, omaweb::AgentConsole::Warning);
    QCOMPARE(first.messages.at(1).text, QStringLiteral("boom"));
    QCOMPARE(first.messages.at(1).level, omaweb::AgentConsole::Error);
    QVERIFY(first.messages.at(1).source.contains(QStringLiteral("console.html")));
    QVERIFY(first.messages.at(1).line > 0);
    const auto errors = console.read(QStringLiteral("tab"), omaweb::AgentConsole::Error, 0);
    QCOMPARE(errors.messages.size(), 1);
    QCOMPARE(errors.messages.constFirst().text, QStringLiteral("boom"));
    QVERIFY(console.read(QStringLiteral("tab"), omaweb::AgentConsole::Info, first.cursor)
            .messages.isEmpty());

    keep(3, logged.size());
    const auto newer
        = console.read(QStringLiteral("tab"), omaweb::AgentConsole::Warning, first.cursor);
    QCOMPARE(newer.messages.size(), 1);
    QCOMPARE(newer.messages.constFirst().text, QStringLiteral("second document"));
}

void QtEngineContractTest::qtKeepsTheZoomItIsGivenAcrossNavigation()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("data:text/html,<title>Zoomed</title><p>page</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Zoomed"));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "setZoomFactor", Q_ARG(QVariant, 1.5)));
    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.5);

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Still zoomed</title><p>next</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Still zoomed"));
    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.5);

    // A factor that is not a size is not a zoom.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "setZoomFactor", Q_ARG(QVariant, 0)));
    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.5);
}

void QtEngineContractTest::qtSeparatesReloadBypassingCacheFromReloadAndStop()
{
    CountingServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    const QUrl pageUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", pageUrl));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("1"), 15000);

    // Reading the page again keeps what the cache already holds.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("1"), 15000);
    QCOMPARE(server.scriptRequests(), 1);

    // Reading it again from the network does not.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPageBypassingCache"));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("2"), 15000);
    QCOMPARE(server.scriptRequests(), 2);

    // Stopping ends the load and leaves the page that was there standing.
    const QUrl slowUrl(QStringLiteral("http://127.0.0.1:%1/slow").arg(server.serverPort()));
    QVERIFY(adapter->setProperty("currentUrl", slowUrl));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("loading").toBool(), 15000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "stopLoading"));
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("2"));
}

// A capture is the engine's own render of the page area at the display's
// pixel density: a page painted in two halves comes back as those two halves,
// the size of the view.
void QtEngineContractTest::qtCapturesThePageAreaAsTheEngineDrewIt()
{
    PageServer server(R"HTML(<!doctype html><html><body style="margin: 0">
        <div style="position: fixed; inset: 0 50% 0 0; background: rgb(200, 30, 40)"></div>
        <div style="position: fixed; inset: 0 0 0 50%; background: rgb(20, 60, 210)"></div>
        <script>requestAnimationFrame(() => requestAnimationFrame(() => {
            document.title = "painted";
        }));</script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(400, 300);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 300));
    window.show();
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("painted"), 15000);

    // The page's own frames reach the window's scene a little after the page
    // has painted them. Under the offscreen platform the scene is drawn by Qt
    // Quick's software renderer, which the engine's frames never reach: the
    // window shows the view's canvas and the web view itself draws nothing.
    // The capture's answer and size are checked there too; what it shows can
    // only be checked where the scene shows the page.
    const auto ratio = window.effectiveDevicePixelRatio();
    const bool pageDrawn = QTest::qWaitFor(
        [&window, ratio] {
            return window.grabWindow().pixelColor(qRound(100 * ratio), qRound(150 * ratio))
                == QColor(200, 30, 40);
        },
        5000);

    QSignalSpy captured(adapter.get(), SIGNAL(pageCaptured(QString, bool, QString)));
    const auto path = root.filePath(QStringLiteral("capture.png"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "capturePage", Q_ARG(QVariant, path)));
    QTRY_COMPARE_WITH_TIMEOUT(captured.size(), 1, 15000);
    QCOMPARE(captured.first().at(0).toString(), path);
    QVERIFY(captured.first().at(1).toBool());
    auto image = QImage(path).convertToFormat(QImage::Format_RGB32);
    QCOMPARE(image.size(), QSize(qRound(400 * ratio), qRound(300 * ratio)));

    // With nowhere to write to there is nothing to capture into, and the
    // answer says so rather than never coming.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "capturePage", Q_ARG(QVariant, QString())));
    QTRY_COMPARE_WITH_TIMEOUT(captured.size(), 2, 5000);
    QVERIFY(!captured.last().at(1).toBool());

    if (!pageDrawn)
        QSKIP("This platform's scene never shows the engine's frames, so what a capture shows "
              "cannot be compared with the page here.");
    // What the reader sees in the page area, and nothing else: the view fills
    // the window, so the capture is the window's own render of it.
    auto shown = window.grabWindow().convertToFormat(QImage::Format_RGB32);
    shown.setDevicePixelRatio(1);
    image.setDevicePixelRatio(1);
    QCOMPARE(image, shown);
    QCOMPARE(image.pixelColor(image.width() / 4, image.height() / 2), QColor(200, 30, 40));
    QCOMPARE(image.pixelColor(image.width() * 3 / 4, image.height() / 2), QColor(20, 60, 210));
}

// The whole page from top to bottom, a screenful at a time: a page four
// screenfuls tall comes back that tall, with what was below the fold in it,
// and the header fixed to the viewport once at the top rather than in every
// screenful. The reader's scroll position, their selection and the header
// are as they were afterwards.
void QtEngineContractTest::qtCapturesTheWholePageAndLeavesTheReaderWhereTheyWere()
{
    PageServer server(R"HTML(<!doctype html><html><body style="margin: 0">
        <header id="header" style="position: fixed; top: 0; left: 0; right: 0; height: 40px;
                                   background: rgb(30, 160, 60)"></header>
        <div style="height: 600px; background: rgb(200, 30, 40)"><p id="words" style="margin: 0">Chosen words</p></div>
        <div style="height: 600px; background: rgb(20, 60, 210)"></div>
        <script>
            const range = document.createRange();
            range.selectNodeContents(document.getElementById("words"));
            getSelection().addRange(range);
            scrollTo(0, 123);
            const report = () => {
                document.title = scrollY + "|" + getSelection().toString() + "|"
                    + getComputedStyle(document.getElementById("header")).visibility;
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(400, 300);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 300));
    window.show();
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    const QString atRest = QStringLiteral("123|Chosen words|visible");
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), atRest, 15000);
    const auto ratio = window.effectiveDevicePixelRatio();
    const bool pageDrawn = QTest::qWaitFor(
        [&window] { return window.grabWindow().pixelColor(10, 10) == QColor(30, 160, 60); }, 5000);

    QSignalSpy captured(adapter.get(), SIGNAL(pageCaptured(QString, bool, QString)));
    const auto path = root.filePath(QStringLiteral("page.png"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "capturePageFully", Q_ARG(QVariant, path)));
    QTRY_COMPARE_WITH_TIMEOUT(captured.size(), 1, 15000);
    QCOMPARE(captured.first().at(0).toString(), path);
    QVERIFY(captured.first().at(1).toBool());
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), atRest, 5000);

    const QImage image(path);
    QCOMPARE(image.size(), QSize(qRound(400 * ratio), qRound(1200 * ratio)));
    if (!pageDrawn)
        QSKIP("This platform's scene never shows the engine's frames, so what a capture shows "
              "cannot be compared with the page here.");
    const auto at = [&image, ratio](int y) { return image.pixelColor(10, qRound(y * ratio)); };
    QCOMPARE(at(10), QColor(30, 160, 60));
    QCOMPARE(at(300), QColor(200, 30, 40));
    QCOMPARE(at(610), QColor(20, 60, 210));
    QCOMPARE(at(1190), QColor(20, 60, 210));
}

// What a page makes sticky is drawn once, where it sits in the page, rather
// than stuck to the top of every screenful or left out of all but the first:
// the site's header at the top, and a section's header below the fold at the
// head of its section. Both are sticky again afterwards.
void QtEngineContractTest::qtCapturesAStickyElementOnceWhereItSits()
{
    PageServer server(R"HTML(<!doctype html><html><body style="margin: 0">
        <nav id="nav" style="position: sticky; top: 0; height: 30px; background: rgb(120, 40, 160)"></nav>
        <div style="height: 570px; background: rgb(200, 30, 40)"></div>
        <section style="height: 600px; background: rgb(20, 60, 210)">
            <h2 id="heading" style="position: sticky; top: 30px; height: 40px; margin: 0;
                                     background: rgb(30, 160, 60)"></h2>
        </section>
        <div style="height: 300px; background: rgb(230, 200, 20)"></div>
        <script>
            scrollTo(0, 123);
            const report = () => {
                document.title = scrollY + "|"
                    + getComputedStyle(document.getElementById("nav")).position + "|"
                    + getComputedStyle(document.getElementById("heading")).position;
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    window.resize(400, 300);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 300));
    window.show();
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    const QString atRest = QStringLiteral("123|sticky|sticky");
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), atRest, 15000);
    const auto ratio = window.effectiveDevicePixelRatio();
    const bool pageDrawn = QTest::qWaitFor(
        [&window] { return window.grabWindow().pixelColor(10, 10) == QColor(120, 40, 160); }, 5000);

    QSignalSpy captured(adapter.get(), SIGNAL(pageCaptured(QString, bool, QString)));
    const auto path = root.filePath(QStringLiteral("page.png"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "capturePageFully", Q_ARG(QVariant, path)));
    QTRY_COMPARE_WITH_TIMEOUT(captured.size(), 1, 15000);
    QVERIFY(captured.first().at(1).toBool());
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), atRest, 5000);

    const QImage image(path);
    QCOMPARE(image.size(), QSize(qRound(400 * ratio), qRound(1500 * ratio)));
    if (!pageDrawn)
        QSKIP("This platform's scene never shows the engine's frames, so what a capture shows "
              "cannot be compared with the page here.");
    const auto at = [&image, ratio](int y) { return image.pixelColor(10, qRound(y * ratio)); };
    QCOMPARE(at(15), QColor(120, 40, 160));
    QCOMPARE(at(315), QColor(200, 30, 40));
    QCOMPARE(at(620), QColor(30, 160, 60));
    QCOMPARE(at(915), QColor(20, 60, 210));
    QCOMPARE(at(945), QColor(20, 60, 210));
    QCOMPARE(at(1215), QColor(230, 200, 20));
}

// A page taller than a screenshot holds is refused before anything moves: the
// answer names the limit, nothing is written, and the page is never scrolled.
// The limit is in the image's pixels, so the page is only just too tall at the
// window's pixel ratio, and would fit if the ratio were left out.
void QtEngineContractTest::qtRefusesAPageTallerThanAScreenshotBeforeScrollingIt()
{
    QQuickWindow window;
    const auto ratio = window.effectiveDevicePixelRatio();
    const auto tall = qCeil((omaweb::PageImages::kHeightLimit + 1000) / ratio);
    PageServer server(QByteArray(R"HTML(<!doctype html><html><body style="margin: 0">
        <div style="height: )HTML")
        + QByteArray::number(tall) + QByteArray(R"HTML(px; background: rgb(200, 30, 40)"></div>
        <script>
            scrollTo(0, 50);
            let scrolls = 0;
            addEventListener("scroll", () => { scrolls += 1; });
            const report = () => {
                document.title = scrollY + "|" + scrolls;
                requestAnimationFrame(report);
            };
            report();
        </script>
    </body></html>)HTML"));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    window.resize(400, 300);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(400, 300));
    window.show();
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(
        adapter->property("pageTitle").toString().startsWith(QStringLiteral("50|")), 15000);
    // The page's own scroll to 50 may be reported once as a scroll event.
    QTest::qWait(200);
    const auto atRest = adapter->property("pageTitle").toString();

    QSignalSpy captured(adapter.get(), SIGNAL(pageCaptured(QString, bool, QString)));
    const auto path = root.filePath(QStringLiteral("page.png"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "capturePageFully", Q_ARG(QVariant, path)));
    QTRY_COMPARE_WITH_TIMEOUT(captured.size(), 1, 15000);
    QVERIFY(!captured.first().at(1).toBool());
    const auto reason = captured.first().at(2).toString();
    QVERIFY2(
        reason.contains(QString::number(omaweb::PageImages::kHeightLimit)), qPrintable(reason));
    QVERIFY(!QFileInfo::exists(path));
    QTest::qWait(300);
    QCOMPARE(adapter->property("pageTitle").toString(), atRest);
}

// The adapter renders the page into a PDF for the platform's print dialog to
// present, and draws a PDF in Chromium's own sandboxed viewer rather than
// handing it to the download stack.
void QtEngineContractTest::qtRendersAPageForPrintingAndDrawsPdfsInline()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("data:text/html,<title>Printable</title><h1>Invoice</h1>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Printable"));

    QSignalSpy printSpy(adapter.get(), SIGNAL(printFinished(QString, bool)));
    QVERIFY(printSpy.isValid());

    // A render with nowhere to go is reported rather than attempted.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "printPage", Q_ARG(QVariant, QString {})));
    QCOMPARE(printSpy.count(), 1);
    QVERIFY(!printSpy.takeFirst().at(1).toBool());

    const auto destination = root.filePath(QStringLiteral("page.pdf"));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "printPage", Q_ARG(QVariant, destination)));
    QTRY_VERIFY_WITH_TIMEOUT(printSpy.count() == 1, 15000);
    const auto rendered = printSpy.takeFirst();
    QCOMPARE(rendered.at(0).toString(), destination);
    QVERIFY(rendered.at(1).toBool());

    QFile pdf(destination);
    QVERIFY(pdf.open(QIODevice::ReadOnly));
    QVERIFY(pdf.read(4).startsWith("%PDF"));
    pdf.close();

    // And the same document opens inside the engine rather than downloading.
    auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
    QVERIFY(webView);
    const auto settings = webView->property("settings").value<QObject *>();
    QVERIFY(settings);
    QVERIFY(settings->property("pdfViewerEnabled").toBool());

    // Zoom reaches the document as it reaches a page: the viewer is drawn
    // inside the view, not in an application of its own.
    QVERIFY(adapter->setProperty("currentUrl", QUrl::fromLocalFile(destination)));
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 15000);
    QCOMPARE(adapter->property("currentUrl").toUrl(), QUrl::fromLocalFile(destination));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "setZoomFactor", Q_ARG(QVariant, 1.5)));
    QCOMPARE(adapter->property("zoomFactor").toDouble(), 1.5);
}

// A page asking for the screen is the one path the shell cannot drive itself,
// and the adapter is what turns the engine's request into a state Omaweb is in.
// Chromium refuses a fullscreen request that no gesture asked for, so the page
// asks from a key press.
void QtEngineContractTest::qtReportsSiteFullscreenWithItsOrigin()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <script>
            document.title = "ready";
            document.addEventListener("keydown", () => {
                if (document.fullscreenElement) document.exitFullscreen();
                else document.documentElement.requestFullscreen();
            });
            document.addEventListener("fullscreenchange", () => {
                document.title = document.fullscreenElement ? "full" : "windowed";
            });
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    window.requestActivate();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("ready"), 15000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_VERIFY(adapter->property("pageHasFocus").toBool());

    QVERIFY(!adapter->property("siteFullscreenActive").toBool());

    // A page's title is set as its <title> is parsed, well before its scripts
    // have run, and a key that lands on a page with no handler for it is not
    // sent again. So it is offered until it lands.
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (!adapter->property("siteFullscreenActive").toBool()) {
            QTest::keyClick(&window, Qt::Key_F);
        }
        return adapter->property("siteFullscreenActive").toBool();
    }()),
        15000);

    // The shell hears that a page took the screen, and whose page it was.
    QVERIFY(adapter->property("siteFullscreenActive").toBool());
    QCOMPARE(adapter->property("siteFullscreenOrigin").toString(),
        QStringLiteral("127.0.0.1:%1").arg(server.serverPort()));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("full"), 15000);

    // A page that gives the screen back of its own accord is the same request
    // the other way, and the shell has to leave the state with it.
    QTest::keyClick(&window, Qt::Key_F);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("siteFullscreenActive").toBool(), 15000);
    QCOMPARE(adapter->property("siteFullscreenOrigin").toString(), QString {});
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("windowed"), 15000);

    // And the page is told when the reader takes it back instead.
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        if (!adapter->property("siteFullscreenActive").toBool()) {
            QTest::keyClick(&window, Qt::Key_F);
        }
        return adapter->property("siteFullscreenActive").toBool();
    }()),
        15000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "exitSiteFullscreen"));
    QVERIFY(!adapter->property("siteFullscreenActive").toBool());
    QCOMPARE(adapter->property("siteFullscreenOrigin").toString(), QString {});
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("windowed"), 15000);
}

// QtWebEngine turns picture-in-picture off in every page and has nothing to
// attach a floating window to (docs/research/picture-in-picture.md). What a
// reader is owed is a page that knows: it is told the feature is off and its
// request is rejected, rather than left waiting on a promise. An engine update
// that changes either answer has to be decided on, not inherited.
void QtEngineContractTest::qtRefusesPictureInPictureWhereThePageCanSeeIt()
{
    PageServer server(R"HTML(<!doctype html><html><body>
        <video></video>
        <script>
            const enabled = document.pictureInPictureEnabled;
            document.querySelector("video").requestPictureInPicture().then(
                () => { document.title = "opened"; },
                (error) => { document.title = enabled + " " + error.name; });
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(),
        QStringLiteral("false NotSupportedError"), 15000);
}

void QtEngineContractTest::profileAdaptersHandOverNotifications_data()
{
    QTest::addColumn<QString>("path");
    QTest::newRow("UI-lab mock") << QStringLiteral(OMAWEB_MOCK_ENGINE_PROFILE_PATH);
    QTest::newRow("QtWebEngine") << QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH);
}

// A notification arrives from a Space's profile rather than from one page, so
// the profile is where the shell meets it: the origin and the words come out,
// and the answer — shown and clicked, or closed unseen — goes back in. Whether
// the reader is entitled to be interrupted is the shell's to decide, which it
// cannot do if the engine has already shown the notification.
void QtEngineContractTest::profileAdaptersHandOverNotifications()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> profile(component.create());
    QVERIFY2(profile, qPrintable(component.errorString()));

    const auto *metaObject = profile->metaObject();
    const auto presented
        = metaObject->indexOfSignal("notificationPresented(QString,QUrl,QString,QString)");
    QVERIFY2(presented >= 0, "profile does not report notifications to the shell");
    QVERIFY(metaObject->indexOfMethod("activateNotification(QVariant)") >= 0);
    QVERIFY(metaObject->indexOfMethod("dismissNotification(QVariant)") >= 0);
}

void QtEngineContractTest::adaptersTakeTheShellsAutoplayDecision_data()
{
    QTest::addColumn<QString>("path");
    QTest::newRow("UI-lab mock") << QStringLiteral(OMAWEB_MOCK_ENGINE_VIEW_PATH);
    QTest::newRow("QtWebEngine") << QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH);
}

// Whether a page may start playing on its own is the shell's decision, not the
// engine's default: muted playback interrupts nobody, and audible playback
// waits until the reader has dealt with the origin. Every adapter starts out
// requiring a gesture and takes the answer it is given.
void QtEngineContractTest::adaptersTakeTheShellsAutoplayDecision()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    QVERIFY(!adapter->property("autoplayAllowed").toBool());
    QVERIFY(adapter->setProperty("autoplayAllowed", true));
    QVERIFY(adapter->property("autoplayAllowed").toBool());

    // The Qt adapter turns it into Chromium's own policy, which is per view.
    if (auto *view = adapter->findChild<QObject *>(QStringLiteral("qtWebView"))) {
        const auto settings = view->property("settings").value<QObject *>();
        QVERIFY(settings);
        QTRY_VERIFY(!settings->property("playbackRequiresUserGesture").toBool());
        QVERIFY(adapter->setProperty("autoplayAllowed", false));
        QTRY_VERIFY(settings->property("playbackRequiresUserGesture").toBool());
    }
}

// A retained tab holds a renderer the reader cannot see, so the browser has to
// be able to say what it costs. The adapter names the process; the platform
// answers for it.
void QtEngineContractTest::qtReportsTheProcessDrawingThePage()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    // Nothing is loaded, so nothing is drawing and there is no process to name.
    QCOMPARE(adapter->property("renderProcessPid").toInt(), 0);

    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("data:text/html,<title>Costed</title><p>page</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Costed"));
    QTRY_VERIFY(adapter->property("renderProcessPid").toInt() > 0);

    omaweb::ProcessResources resources;
    QVERIFY(resources.available());
    QVERIFY(resources.memoryBytes(adapter->property("renderProcessPid").toInt()) > 0);
    // A process that is not there costs nothing, and is not guessed at.
    QCOMPARE(resources.memoryBytes(0), 0);

    // A page from a site, which opens in a process of its own rather than in
    // the one the view started with. Chromium announces that process before
    // it has started, so the adapter has to read it back once the page is up
    // or every page a reader actually keeps is costed at nothing.
    PageServer server("<!doctype html><title>Served</title><p>page</p>");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("Served"), 20000);
    QTRY_VERIFY(adapter->property("renderProcessPid").toInt() > 0);
    QVERIFY(resources.memoryBytes(adapter->property("renderProcessPid").toInt()) > 0);
}

// A page whose renderer has ended holds nothing, and the process it named is
// not read: its id may already name another process (#997).
void QtEngineContractTest::qtNamesNoProcessForAPageWhoseRendererEnded()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(adapter.get())->setParentItem(window.contentItem());
    window.show();
    QVERIFY(adapter->setProperty(
        "currentUrl", QUrl(QStringLiteral("data:text/html,<title>Ending</title><p>page</p>"))));
    QTRY_COMPARE(adapter->property("pageTitle").toString(), QStringLiteral("Ending"));
    QTRY_VERIFY(adapter->property("renderProcessPid").toInt() > 0);
    QSignalSpy failed(adapter.get(), SIGNAL(rendererFailed(QString)));
    QVERIFY(failed.isValid());

    QTest::ignoreMessage(QtWarningMsg,
        QRegularExpression(
            QStringLiteral("^A page's renderer ended: status \\d+, exit code -?\\d+$")));
    QCOMPARE(::kill(adapter->property("renderProcessPid").toInt(), SIGKILL), 0);
    QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 15000);
    QCOMPARE(adapter->property("renderProcessPid").toInt(), 0);
}

namespace {

// Half a second of tone and three of silence, in one clip that plays the whole
// time, the way a video's quiet scene does. The engine calls a page audible
// for only a moment after its last sound, about a quarter of a second on this
// engine, so the silence outlasts that many times over. The query varies it:
// - `frame` plays the clip in a frame from another site, the way an embedded
//   video does, and `remove` as well takes that frame away during the silence.
// - `pause` pauses the clip during the silence.
// - `silent` makes the clip silence throughout.
// - `muted` mutes the clip and plays a short sound of its own beside it.
const char silentStretchPage[] = R"HTML(<!doctype html><title>loading</title><script>
    const query = new URLSearchParams(location.search);
    if (query.has('frame') && window === window.top) {
        const frame = document.createElement('iframe');
        frame.src = location.href.replace('127.0.0.1', 'localhost');
        addEventListener('message', event => {
            document.title = event.data;
            if (query.has('remove') && event.data === 'playing')
                setTimeout(() => {
                    frame.remove();
                    document.title = 'removed';
                }, 2500);
        });
        document.documentElement.append(frame);
    } else {
        const rate = 8000;
        const clipOf = parts => {
        const samples = parts.reduce((total, part) => total + part[0], 0);
        const wave = new DataView(new ArrayBuffer(44 + samples * 2));
        const text = (offset, value) =>
            [...value].forEach((c, i) => wave.setUint8(offset + i, c.charCodeAt(0)));
        text(0, 'RIFF');
        wave.setUint32(4, 36 + samples * 2, true);
        text(8, 'WAVEfmt ');
        wave.setUint32(16, 16, true);
        wave.setUint16(20, 1, true);
        wave.setUint16(22, 1, true);
        wave.setUint32(24, rate, true);
        wave.setUint32(28, rate * 2, true);
        wave.setUint16(32, 2, true);
        wave.setUint16(34, 16, true);
        text(36, 'data');
        wave.setUint32(40, samples * 2, true);
        let sample = 0;
        for (const [length, sounding] of parts) {
            for (let i = 0; i < length; ++i, ++sample)
                wave.setInt16(44 + sample * 2,
                    sounding ? Math.sin(sample / rate * 2 * Math.PI * 440) * 12000 : 0, true);
        }
        const clip = document.createElement('audio');
        clip.src = URL.createObjectURL(new Blob([wave.buffer], {type: 'audio/wav'}));
        document.documentElement.append(clip);
        return clip;
        };
        const tell = state => window === window.top
            ? document.title = state : window.top.postMessage(state, '*');
        const clip = clipOf([[rate / 2, !query.has('silent') && !query.has('muted')],
            [rate * 3, false]]);
        for (const state of ['playing', 'pause', 'ended'])
            clip.addEventListener(state, () => tell(clip.ended ? 'ended' : state));
        if (query.has('pause'))
            clip.addEventListener('playing', () => setTimeout(() => clip.pause(), 2500));
        if (query.has('muted')) {
            clip.muted = true;
            const sound = clipOf([[rate / 4, true]]);
            sound.addEventListener('ended', () => tell('sounded'));
            clip.addEventListener('playing', () => sound.play());
        }
        clip.play();
    }
</script>)HTML";

} // namespace

namespace {

// Plays the clip named by the query and reports what the engine decoded of it. The page is
// muted: nothing sounds, and the decoders still run.
const char decodedClipPage[] = R"HTML(<!doctype html><title>loading</title><script>
    const clip = document.createElement('video');
    clip.muted = true;
    clip.addEventListener('error', () => document.title = 'error ' + (clip.error && clip.error.code));
    clip.addEventListener('ended', () => {
        const quality = clip.getVideoPlaybackQuality();
        document.title = 'decoded video=' + quality.totalVideoFrames
            + ' audio=' + clip.webkitAudioDecodedByteCount;
    });
    clip.src = '/media/' + new URLSearchParams(location.search).get('clip');
    document.documentElement.append(clip);
    clip.play().catch(error => document.title = 'refused ' + error.name);
</script>)HTML";

} // namespace

void QtEngineContractTest::qtDecodesProprietaryCodecs_data()
{
    QTest::addColumn<QString>("clip");
    QTest::addColumn<QRegularExpression>("decoded");
    QTest::newRow("H.264 video in MP4") << QStringLiteral(
        "h264.mp4") << QRegularExpression(QStringLiteral("^decoded video=[1-9]\\d* audio=0$"));
    QTest::newRow("AAC audio in M4A") << QStringLiteral(
        "aac.m4a") << QRegularExpression(QStringLiteral("^decoded video=0 audio=[1-9]\\d*$"));
    QTest::newRow("H.264 and AAC in one MP4")
        << QStringLiteral("h264-aac.mp4")
        << QRegularExpression(QStringLiteral("^decoded video=[1-9]\\d* audio=[1-9]\\d*$"));
}

// The clips in tests/engine/media are a second long and made with ffmpeg from the sources
// `testsrc=size=64x64:rate=10` and `sine=frequency=440:sample_rate=24000`, encoded with
// `-c:v libx264 -profile:v baseline -pix_fmt yuv420p` and `-c:a aac -b:a 24k`, with
// `-movflags +faststart`.
// Omaweb ships proprietary codecs (ADR 0071), so the engine this build runs on must decode H.264
// and AAC. An engine built without the flag, or whose FFmpeg lacks the decoders,
// gives the page an error where a frame or a sample should be.
void QtEngineContractTest::qtDecodesProprietaryCodecs()
{
    QFETCH(QString, clip);
    QFETCH(QRegularExpression, decoded);
    PageServer server(decodedClipPage);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    ViewInWindow shown;
    QVERIFY(shown.create(QUrl(QStringLiteral("http://127.0.0.1:%1/page.html?clip=%2")
            .arg(server.serverPort())
            .arg(clip))));
    QTRY_VERIFY2_WITH_TIMEOUT(
        decoded.match(shown.adapter->property("pageTitle").toString()).hasMatch(),
        qPrintable(shown.adapter->property("pageTitle").toString()), 20000);
}

void QtEngineContractTest::qtKeepsAPlayingPageAudibleThroughASilence_data()
{
    QTest::addColumn<QString>("query");
    QTest::addColumn<bool>("shown");
    QTest::addColumn<QString>("stop");
    QTest::newRow("clip that ends") << QString() << true << QStringLiteral("ended");
    QTest::newRow("clip the page pauses")
        << QStringLiteral("pause") << true << QStringLiteral("pause");
    QTest::newRow("frame's clip in a hidden view")
        << QStringLiteral("frame") << false << QStringLiteral("ended");
    QTest::newRow("frame the page takes away")
        << QStringLiteral("frame&remove") << true << QStringLiteral("removed");
}

// A page that is playing is making sound through its quiet stretches too. The
// shell keeps the tab's speaker, keeps a hidden page running and keeps the
// tab from being put away on this one answer, so a silence in a video that is
// still playing must not read as the sound having stopped: a hidden page
// frozen there could never make sound again. The answer still goes when the
// playing does.
void QtEngineContractTest::qtKeepsAPlayingPageAudibleThroughASilence()
{
    QFETCH(QString, query);
    QFETCH(bool, shown);
    QFETCH(QString, stop);
    PageServer server(silentStretchPage);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    view->setVisible(shown);
    window.show();
    // Heard by the engine, not by whoever runs the tests.
    QVERIFY(adapter->setProperty("audioMuted", true));
    QVERIFY(adapter->setProperty("autoplayAllowed", true));

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html?%2")
                .arg(server.serverPort())
                .arg(query))));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageAudible").toBool(), 15000);
    QSignalSpy changes(adapter.get(), SIGNAL(pageAudibleChanged()));
    QVERIFY(changes.isValid());

    // Well into the silence, and well short of where the page stops it.
    QTest::qWait(1500);
    QCOMPARE(changes.count(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("pageTitle").toString(), stop, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("pageAudible").toBool(), 5000);
}

// Playing is not sound. A video playing on its own with nothing to hear, as a
// muted one on a page's front does, gives the tab no speaker: only a page that
// has been heard is kept audible through a silence.
void QtEngineContractTest::qtLeavesMediaThatMakesNoSoundQuiet()
{
    PageServer server(silentStretchPage);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    QVERIFY(adapter->setProperty("audioMuted", true));
    QVERIFY(adapter->setProperty("autoplayAllowed", true));

    QSignalSpy changes(adapter.get(), SIGNAL(pageAudibleChanged()));
    QVERIFY(changes.isValid());
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html?silent").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("playing"), 15000);
    QTest::qWait(1500);
    QCOMPARE(changes.count(), 0);
    QVERIFY(!adapter->property("pageAudible").toBool());
}

// Muted media is not what was heard, even when the page made a sound of its
// own beside it: a click or a chime ends, and the muted video playing on does
// not keep the tab's speaker.
void QtEngineContractTest::qtLetsASoundEndBesideMutedMedia()
{
    PageServer server(silentStretchPage);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    QVERIFY(adapter->setProperty("audioMuted", true));
    QVERIFY(adapter->setProperty("autoplayAllowed", true));

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html?muted").arg(server.serverPort()))));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("pageAudible").toBool(), 15000);
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("sounded"), 5000);
    // The muted clip plays on for three seconds more.
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("pageAudible").toBool(), 1500);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("sounded"));
}

namespace {

// Resident memory per frozen tab, in mebibytes, set at twice the first
// measurement and recorded with it in the development guide's performance
// section. Memory moves less between machines than time does, and a Linux
// renderer is the number still to be taken.
constexpr double frozenTabThresholdMebibytes = 200.0;
// How many pages are frozen and costed. Chromium gives each tab its own
// renderer, so the per-tab number is the sum over the distinct processes
// divided by the tabs, which also holds if the engine starts sharing them.
constexpr int frozenTabs = 4;

} // namespace

// What one frozen tab costs, asked of the operating system the way the
// retained-tab report asks: a page the reader cannot see keeps its renderer,
// and this is what that renderer holds once the page has been stopped. The
// pages are ordinary articles rather than empty documents, because an empty
// renderer is not what a reader's away Space is made of.
void QtEngineContractTest::qtKeepsAFrozenTabInsideItsMemoryBudget()
{
    QByteArray article = "<!doctype html><html><head><title>Article</title></head><body>";
    for (int paragraph = 0; paragraph < 200; ++paragraph) {
        article += "<p>A paragraph of the kind a page is made of, kept while the tab is frozen: "
                   "the document stays, the script stops, and the renderer holds it all.</p>";
    }
    article += "</body></html>";
    PageServer server(article);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> profileHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
    }));
    QVERIFY2(profileHost, qPrintable(profileComponent.errorString()));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));

    QQuickWindow window;
    window.resize(1024, 768);
    std::vector<std::unique_ptr<QObject>> adapters;
    for (int tab = 0; tab < frozenTabs; ++tab) {
        // One profile for all four, as a Space's tabs share one.
        std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
            {QStringLiteral("sharedProfile"), profileHost->property("profile")},
        }));
        QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
        auto *item = qobject_cast<QQuickItem *>(adapter.get());
        QVERIFY(item);
        item->setParentItem(window.contentItem());
        item->setSize(QSizeF(1024, 768));
        QVERIFY(adapter->setProperty("currentUrl",
            QUrl(QStringLiteral("http://127.0.0.1:%1/article-%2.html")
                    .arg(server.serverPort())
                    .arg(tab))));
        adapters.push_back(std::move(adapter));
    }
    window.show();
    QVariant activeState;
    for (const auto &adapter : adapters) {
        QTRY_COMPARE_WITH_TIMEOUT(
            adapter->property("pageTitle").toString(), QStringLiteral("Article"), 20000);
        QTRY_VERIFY(adapter->property("renderProcessPid").toInt() > 0);
        auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
        QVERIFY(webView);
        activeState = webView->property("lifecycleState");
        QVERIFY(activeState.isValid());
    }
    const auto frozenState = QVariant::fromValue(activeState.toInt() + 1);

    // Put away the way a Space is put away: hidden, and stopped.
    for (const auto &adapter : adapters) {
        qobject_cast<QQuickItem *>(adapter.get())->setVisible(false);
        QVERIFY(adapter->setProperty("pageFrozen", true));
    }
    for (const auto &adapter : adapters) {
        auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
        QTRY_COMPARE_WITH_TIMEOUT(webView->property("lifecycleState"), frozenState, 20000);
    }
    // A renderer that has just frozen is still letting go of what the running
    // page held; the number is read once it has settled.
    QTest::qWait(1000);

    omaweb::ProcessResources resources;
    QVERIFY(resources.available());
    QSet<qint64> processes;
    for (const auto &adapter : adapters) {
        processes.insert(adapter->property("renderProcessPid").toLongLong());
    }
    qint64 heldBytes = 0;
    for (const auto pid : processes) {
        const auto bytes = resources.memoryBytes(pid);
        QVERIFY2(bytes > 0, qPrintable(QStringLiteral("no resident memory for %1").arg(pid)));
        heldBytes += bytes;
    }
    qInfo("frozen tabs: %d, renderer processes: %lld", frozenTabs,
        static_cast<long long>(processes.size()));
    const auto measured = heldBytes / double(frozenTabs) / (1024.0 * 1024.0);
    QVERIFY2(measured <= frozenTabThresholdMebibytes,
        qPrintable(omaweb::probe::report(QStringLiteral("resident-memory-per-frozen-tab"), measured,
            QStringLiteral("MiB"), frozenTabThresholdMebibytes)));
}

namespace {

// A page served over TLS with a certificate nothing trusts. Self-signed is the
// everyday shape of a local development server's certificate, and Chromium
// reports it as an overridable authority failure rather than a fatal one —
// which is the only failure Omaweb will offer an exception for.
class SecurePageServer final : public QSslServer {
public:
    explicit SecurePageServer(QByteArray body)
        : m_body(std::move(body))
    {
        connect(this, &QTcpServer::pendingConnectionAvailable, this, [this] {
            auto *socket = nextPendingConnection();
            if (!socket) {
                return;
            }
            connect(socket, &QIODevice::readyRead, socket, [this, socket] {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: "
                    + QByteArray::number(m_body.size()) + "\r\nConnection: close\r\n\r\n" + m_body);
                socket->flush();
                socket->disconnectFromHost();
            });
        });
    }

    static QSslConfiguration untrustedConfiguration()
    {
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        QFile certificate(QStringLiteral(OMAWEB_UNTRUSTED_CERTIFICATE_PATH));
        QFile key(QStringLiteral(OMAWEB_UNTRUSTED_KEY_PATH));
        if (!certificate.open(QIODevice::ReadOnly) || !key.open(QIODevice::ReadOnly)) {
            return {};
        }
        configuration.setLocalCertificate(QSslCertificate(&certificate, QSsl::Pem));
        configuration.setPrivateKey(QSslKey(&key, QSsl::Rsa, QSsl::Pem));
        return configuration;
    }

private:
    QByteArray m_body;
};

} // namespace

// The adapter reports what the engine knows and blocks while the shell decides.
// Nothing here judges the failure: the facts travel, the load waits, and a
// refusal leaves the page unreached.
void QtEngineContractTest::qtDefersACertificateFailureWithTheEnginesOwnFacts()
{
    const auto configuration = SecurePageServer::untrustedConfiguration();
    QVERIFY(!configuration.localCertificate().isNull());
    SecurePageServer server(R"HTML(<!doctype html><title>reached</title>)HTML");
    server.setSslConfiguration(configuration);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
    }));
    QVERIFY2(adapter, qPrintable(component.errorString()));
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    QQuickWindow window;
    window.resize(640, 480);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy raised(adapter.get(), SIGNAL(certificateErrorRaised(QString, QVariant)));
    QVERIFY(raised.isValid());
    const auto address = QStringLiteral("https://localhost:%1/page.html").arg(server.serverPort());
    QVERIFY(adapter->setProperty("currentUrl", QUrl(address)));
    QTRY_VERIFY_WITH_TIMEOUT(raised.count() > 0, 20000);

    const auto failure = raised.first().at(1).toMap();
    QCOMPARE(failure.value(QStringLiteral("origin")).toString(),
        QStringLiteral("localhost:%1").arg(server.serverPort()));
    // A certificate nobody signed is overridable, is the frame the reader is
    // looking at, and is none of the failures no engine overrides.
    QVERIFY(failure.value(QStringLiteral("overridable")).toBool());
    QVERIFY(failure.value(QStringLiteral("mainFrame")).toBool());
    QVERIFY(!failure.value(QStringLiteral("fatal")).toBool());
    QVERIFY(!failure.value(QStringLiteral("description")).toString().isEmpty());
    // The certificate it was refused for travels with it, so the reader can
    // judge a Local-development site's self-signed certificate before letting
    // it through. The page on show reports the same chain.
    const auto refused = failure.value(QStringLiteral("certificateChain")).toList();
    QCOMPARE(refused.size(), 1);
    QCOMPARE(refused.first().toMap().value(QStringLiteral("name")).toString(),
        QStringLiteral("localhost"));
    QVERIFY(refused.first().toMap().value(QStringLiteral("selfSigned")).toBool());
    QCOMPARE(adapter->property("certificateChain").toList(), refused);
    // The load is held, not finished: the page has not been reached while the
    // question is open, and the address trigger already says the connection is
    // in error.
    QCOMPARE(adapter->property("pageTitle").toString() == QStringLiteral("reached"), false);
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("certificate-error"));

    // Refusing it leaves the page unreached, and the state stays in error.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToCertificateError",
        Q_ARG(QVariant, raised.first().at(0)), Q_ARG(QVariant, false)));
    QTRY_VERIFY(!adapter->property("loading").toBool());
    QVERIFY(adapter->property("pageTitle").toString() != QStringLiteral("reached"));
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("certificate-error"));

    // The classification of the failures no engine overrides is the adapter's
    // to make, in the engine's own error codes.
    const auto isFatal = [&adapter](int type) {
        QVariant answer;
        const auto invoked = QMetaObject::invokeMethod(adapter.get(), "fatalCertificateError",
            Q_RETURN_ARG(QVariant, answer), Q_ARG(QVariant, QVariant::fromValue(type)));
        return invoked && answer.toBool();
    };
    QVERIFY(isFatal(QWebEngineCertificateError::SslPinnedKeyNotInCertificateChain));
    QVERIFY(isFatal(QWebEngineCertificateError::CertificateKnownInterceptionBlocked));
    QVERIFY(isFatal(QWebEngineCertificateError::CertificateRevoked));
    QVERIFY(!isFatal(QWebEngineCertificateError::CertificateAuthorityInvalid));
    QVERIFY(!isFatal(QWebEngineCertificateError::CertificateDateInvalid));

    // Leaving takes the adapter's own report with it: nothing in the adapter
    // wrote the failure down.
    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("about:blank"))));
    QTRY_COMPARE(adapter->property("connectionState").toString(), QStringLiteral("internal"));

    // A refused failure is asked about again on the next load: the adapter
    // wrote nothing down, so there is nothing to skip the question.
    QVERIFY(adapter->setProperty("currentUrl", QUrl(address)));
    QTRY_VERIFY_WITH_TIMEOUT(raised.count() > 1, 20000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToCertificateError",
        Q_ARG(QVariant, raised.at(1).at(0)), Q_ARG(QVariant, true)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("reached"), 20000);
    // Accepted, and still reported as an error: the check was waived, not
    // passed.
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("certificate-error"));

    // The engine keeps what it was told. An accepted certificate goes into
    // Chromium's per-profile SSL host state, which has no public way back, so
    // the next load of that host raises nothing at all. This is why the shell
    // records a waived check of its own rather than reading the absence of a
    // report as a check that passed.
    // Reading the same page again shows it. The engine raises nothing the
    // second time, so an adapter has no way to tell a certificate that was
    // waived from one that passed — which is why the shell records the waiver
    // rather than reading the absence of a report as a check that held.
    const auto raisedBefore = raised.count();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_VERIFY_WITH_TIMEOUT(adapter->property("loading").toBool(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!adapter->property("loading").toBool(), 20000);
    QCOMPARE(adapter->property("pageTitle").toString(), QStringLiteral("reached"));
    QCOMPARE(raised.count(), raisedBefore);

    // With no failure to carry it, only the engine that reports the chain a
    // page arrived over still has one to show.
#if OMAWEB_PAGE_CERTIFICATES
    // The engine's loading drops as soon as the load has stopped, and the
    // adapter hears of the end, and reads the chain from it, a turn later
    // (#701).
    QTRY_COMPARE(adapter->property("certificateChain").toList(), refused);
#else
    QVERIFY(adapter->property("certificateChain").toList().isEmpty());
#endif
}

// Third-party state is refused by the engine's own filter, which governs a
// site's storage as well as its cookies. The Space's allowance is what lifts
// it, for the one origin the reader named and no other.
void QtEngineContractTest::qtRefusesThirdPartyCookiesUntilAnOriginIsAllowed()
{
    PageServer frameServer(R"HTML(<!doctype html><html><body><script>
        let outcome;
        try {
            localStorage.setItem('flow', 'kept');
            outcome = 'allowed:' + localStorage.getItem('flow');
        } catch (error) {
            outcome = 'blocked';
        }
        parent.postMessage(outcome, '*');
    </script></body></html>)HTML");
    QVERIFY(frameServer.listen(QHostAddress::LocalHost));
    // Two different hosts on the loopback interface: one the page, one a third
    // party inside it.
    const auto thirdParty
        = QStringLiteral("http://127.0.0.1:%1/frame.html").arg(frameServer.serverPort());
    PageServer pageServer(QStringLiteral(R"HTML(<!doctype html><html><body>
        <title>waiting</title>
        <script>addEventListener('message', event => document.title = event.data);</script>
        <iframe src="%1"></iframe>
    </body></html>)HTML")
            .arg(thirdParty)
            .toUtf8());
    QVERIFY(pageServer.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://localhost:%1/page.html").arg(pageServer.serverPort()));

    QTemporaryDir dataRoot;
    QVERIFY(dataRoot.isValid());
    BrowserController browser(SpaceStorage(dataRoot.path(), QStringLiteral("qt")));
    QVERIFY(browser.ready());
    const auto spaceId = browser.activeSpaceId();
    omaweb::QtCookiePolicy policy;

    QTemporaryDir profileRoot;
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), profileRoot.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("engineCookiePolicy"), QVariant::fromValue<QObject *>(&policy)},
        {QStringLiteral("cookieController"), QVariant::fromValue<QObject *>(&browser)},
        {QStringLiteral("spaceId"), spaceId},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    QVERIFY(host->property("thirdPartyCookiesBlocked").toBool());

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("blocked"), 20000);
    QVERIFY(policy.refusedCount() > 0);

    // The reader gives the sign-in the allowance, and only that origin gets it.
    QVERIFY(browser.allowThirdPartyCookies(QUrl(thirdParty), QStringLiteral("authentication")));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("allowed:kept"), 20000);

    // Taking it back puts the refusal straight back.
    QVERIFY(browser.revokeThirdPartyCookieAllowance(QUrl(thirdParty)));
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("blocked"), 20000);
}

// Site information says how many cookies the site on show holds in its
// Space: the ones a request to its host carries, kept as the store adds and
// removes them. A Space knows only its own store.
void QtEngineContractTest::qtCookiePolicyCountsTheCookiesASiteHolds()
{
    PageServer pageServer(R"HTML(<!doctype html><html><body><title>waiting</title><script>
        document.cookie = 'first=1; path=/';
        document.cookie = 'second=1; path=/';
        document.title = 'set';
    </script></body></html>)HTML");
    QVERIFY(pageServer.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://localhost:%1/page.html").arg(pageServer.serverPort()));

    QTemporaryDir dataRoot;
    QVERIFY(dataRoot.isValid());
    BrowserController browser(SpaceStorage(dataRoot.path(), QStringLiteral("qt")));
    QVERIFY(browser.ready());
    const auto spaceId = browser.activeSpaceId();
    omaweb::QtCookiePolicy policy;

    QTemporaryDir profileRoot;
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), profileRoot.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("engineCookiePolicy"), QVariant::fromValue<QObject *>(&policy)},
        {QStringLiteral("cookieController"), QVariant::fromValue<QObject *>(&browser)},
        {QStringLiteral("spaceId"), spaceId},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QCOMPARE(policy.siteCookieCount(spaceId, page), 0);
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("set"), 20000);
    QTRY_COMPARE_WITH_TIMEOUT(policy.siteCookieCount(spaceId, page), 2, 10000);
    // Another host, and another Space, hold none of them.
    QCOMPARE(policy.siteCookieCount(spaceId,
                 QUrl(QStringLiteral("http://127.0.0.1:%1/").arg(pageServer.serverPort()))),
        0);
    QCOMPARE(policy.siteCookieCount(QStringLiteral("another-space"), page), 0);
    QCOMPARE(policy.siteCookieCount(spaceId, QUrl(QStringLiteral("omaweb://start"))), 0);

    // What the store takes away is taken off the count.
    QVERIFY(policy.deleteAllCookies(host->property("profile").value<QObject *>()));
    QTRY_COMPARE_WITH_TIMEOUT(policy.siteCookieCount(spaceId, page), 0, 10000);
}

// The engine names a document's first party by the address its load set out
// from, so a document that arrived elsewhere through a cross-site redirect has
// its own cookies reported as a third party's (#301). The policy judges such
// an access by where the document arrived, for that document, and for no one
// else.
void QtEngineContractTest::qtCookiePolicyJudgesAnArrivalByItsOwnSite()
{
    omaweb::QtCookiePolicy policy;
    QObject view;
    const QUrl setOut(QStringLiteral("https://claude.com/cai/oauth/authorize?code=true#top"));
    const QUrl arrived(QStringLiteral("https://claude.ai/oauth/authorize?code=true"));
    const QUrl cookie(QStringLiteral("https://claude.ai/api/auth/verify_google"));

    // Nothing is said until a view says it.
    QVERIFY(!policy.arrivedAtOwnSite(setOut, cookie));

    // The engine's spelling of the first party drops nothing but the fragment.
    policy.showDocument(&view, setOut, arrived);
    QVERIFY(policy.arrivedAtOwnSite(
        QUrl(QStringLiteral("https://claude.com/cai/oauth/authorize?code=true")), cookie));
    QVERIFY(policy.arrivedAtOwnSite(setOut, QUrl(QStringLiteral("https://api.claude.ai/v1"))));
    // The arrival's site, and not any other, and not the address it set out
    // from with a different path, which is a different document.
    QVERIFY(
        !policy.arrivedAtOwnSite(setOut, QUrl(QStringLiteral("https://tracker.example/pixel"))));
    QVERIFY(!policy.arrivedAtOwnSite(setOut, QUrl(QStringLiteral("https://claude.com/"))));
    QVERIFY(!policy.arrivedAtOwnSite(
        QUrl(QStringLiteral("https://claude.com/cai/oauth/authorize")), cookie));

    // A second view arriving the same way holds its own entry, so the first
    // moving on takes only its own away.
    QObject other;
    policy.showDocument(&other, setOut, arrived);
    policy.showDocument(&view, QUrl(QStringLiteral("https://example.test/")),
        QUrl(QStringLiteral("https://example.test/")));
    QVERIFY(policy.arrivedAtOwnSite(setOut, cookie));
    // A view that goes away takes its entry with it.
    {
        QObject gone;
        policy.showDocument(&gone, setOut, arrived);
    }
    QVERIFY(policy.arrivedAtOwnSite(setOut, cookie));
    policy.showDocument(&other, arrived, arrived);
    QVERIFY(!policy.arrivedAtOwnSite(setOut, cookie));
}

// A page reached through a redirect from another host can set and read its
// own cookie. Two loopback names stand in for two sites: the reader asks for
// one and the engine's own first party stays on it, while the document lives
// on the other.
void QtEngineContractTest::qtKeepsADocumentsOwnCookiesAcrossARedirect()
{
    PageServer pageServer(R"HTML(<!doctype html><html><body><title>waiting</title><script>
        document.cookie = 'flow=kept; path=/';
        document.title = document.cookie.includes('flow=kept') ? 'kept' : 'lost';
    </script></body></html>)HTML");
    QVERIFY(pageServer.listen(QHostAddress::LocalHost));
    const auto page = QStringLiteral("http://localhost:%1/page.html").arg(pageServer.serverPort());
    PageServer bounceServer(QByteArray(), page.toUtf8());
    QVERIFY(bounceServer.listen(QHostAddress::LocalHost));
    const QUrl bounce(
        QStringLiteral("http://127.0.0.1:%1/redirect").arg(bounceServer.serverPort()));

    QTemporaryDir dataRoot;
    QVERIFY(dataRoot.isValid());
    BrowserController browser(SpaceStorage(dataRoot.path(), QStringLiteral("qt")));
    QVERIFY(browser.ready());
    omaweb::QtCookiePolicy policy;

    QTemporaryDir profileRoot;
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), profileRoot.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("engineCookiePolicy"), QVariant::fromValue<QObject *>(&policy)},
        {QStringLiteral("cookieController"), QVariant::fromValue<QObject *>(&browser)},
        {QStringLiteral("spaceId"), browser.activeSpaceId()},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    QVERIFY(host->property("thirdPartyCookiesBlocked").toBool());

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
        {QStringLiteral("engineCookiePolicy"), QVariant::fromValue<QObject *>(&policy)},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl", bounce));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("kept"), 20000);
    // The title can arrive before the address does: CI's clang run read the
    // address of the redirect that had just been left.
    QTRY_COMPARE_WITH_TIMEOUT(adapter->property("currentUrl").toUrl(), QUrl(page), 5000);
    QCOMPARE(policy.refusedCount(), 0);
}

// The shell's policy is written in Omaweb's words, so an engine's own
// permission numbers have to arrive as those words. A capability with no name
// is refused rather than asked about, which is what makes the numbers the
// adapter does not translate safe to leave alone.
void QtEngineContractTest::qtNamesEveryPermissionTheShellHasAPolicyFor()
{
    QQmlEngine engine;
    QQmlComponent component(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    const auto named = [&adapter](QWebEnginePermission::PermissionType type) {
        QVariant answer;
        const auto invoked = QMetaObject::invokeMethod(adapter.get(), "permissionName",
            Q_RETURN_ARG(QVariant, answer),
            Q_ARG(QVariant, QVariant::fromValue(static_cast<int>(type))));
        return invoked ? answer.toString() : QStringLiteral("<not invoked>");
    };
    using Permission = QWebEnginePermission;
    QCOMPARE(named(Permission::PermissionType::MediaAudioCapture), QStringLiteral("microphone"));
    QCOMPARE(named(Permission::PermissionType::MediaVideoCapture), QStringLiteral("camera"));
    QCOMPARE(named(Permission::PermissionType::MediaAudioVideoCapture),
        QStringLiteral("camera-and-microphone"));
    QCOMPARE(named(Permission::PermissionType::Geolocation), QStringLiteral("geolocation"));
    QCOMPARE(named(Permission::PermissionType::Notifications), QStringLiteral("notifications"));
    // Either desktop capture hands over whatever is on the screen at that
    // instant, so both arrive as the one capability the shell asks about every
    // time.
    QCOMPARE(
        named(Permission::PermissionType::DesktopVideoCapture), QStringLiteral("screen-sharing"));
    QCOMPARE(named(Permission::PermissionType::DesktopAudioVideoCapture),
        QStringLiteral("screen-sharing"));
    QCOMPARE(
        named(Permission::PermissionType::ClipboardReadWrite), QStringLiteral("clipboard-read"));
    QCOMPARE(named(Permission::PermissionType::MouseLock), QStringLiteral("pointer-lock"));
    QCOMPARE(named(Permission::PermissionType::LocalFontsAccess), QStringLiteral("local-fonts"));
    QCOMPARE(named(Permission::PermissionType::Unsupported), QString());
}

// An adapter says what the connection is; the shell never works it out from an
// address of its own. Every state has to be reachable, and the state has to
// follow the page as its origin changes.
void QtEngineContractTest::adaptersReportTheConnectionFromTheirOwnFacts_data()
{
    adaptersExposeSharedContract_data();
}

void QtEngineContractTest::adaptersReportTheConnectionFromTheirOwnFacts()
{
    QFETCH(QString, path);
    QQmlEngine engine;
    QQmlComponent component(&engine, QUrl::fromLocalFile(path));
    QVERIFY2(component.isReady(), qPrintable(component.errorString()));
    const std::unique_ptr<QObject> adapter(component.create());
    QVERIFY2(adapter, qPrintable(component.errorString()));

    // A real page, so the state is about a load the adapter actually committed
    // rather than about an address that was only assigned.
    PageServer server(R"HTML(<!doctype html><title>reached</title>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));

    // Omaweb's own furniture is not a connection to anywhere.
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("internal"));

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("connectionState").toString(), QStringLiteral("insecure"), 20000);

    // An origin change carries the answer with it. An https address nothing
    // answers on is a page that never arrived, and no connection to report.
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("https://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QVERIFY(adapter->setProperty("lastLoadFailed", true));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("connectionState").toString(), QStringLiteral("internal"), 20000);

    // A committed https load is the one state that says the connection was
    // verified, and only the engine can put the adapter in it.
    QVERIFY(adapter->setProperty("lastLoadFailed", false));
    QCOMPARE(adapter->property("connectionState").toString(), QStringLiteral("secure"));

    QVERIFY(adapter->setProperty("currentUrl", QUrl(QStringLiteral("about:blank"))));
    QTRY_COMPARE(adapter->property("connectionState").toString(), QStringLiteral("internal"));
}

// Chromium keeps its own permission store and, left to itself, answers a
// second request from it without ever asking the embedder. That would put a
// decision beyond the reach of everything Omaweb offers for taking one back:
// the reader would reset a permission, reload, and never be asked again. The
// engine is told to ask every time, so Omaweb's own store is the only place a
// site's decisions live.
void QtEngineContractTest::qtAsksTheShellAboutEveryPermissionRequest()
{
    PageServer server(R"HTML(<!doctype html><html><body><title>asking</title>
        <script>
            navigator.geolocation.getCurrentPosition(
                () => document.title = "located", () => document.title = "refused");
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    // Loopback is a secure context, which geolocation requires, and asking for
    // a position needs no hardware to reach the permission question.
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    auto *profile = host->property("profile").value<QObject *>();
    QVERIFY(profile);
    // Read back rather than trusted: a profile that stores decisions on disk
    // is one whose grants Omaweb cannot reach.
    QCOMPARE(profile->property("persistentPermissionsPolicy").toInt(),
        static_cast<int>(QQuickWebEngineProfile::PersistentPermissionsPolicy::AskEveryTime));
    QVERIFY(
        qobject_cast<QQuickWebEngineProfile *>(profile)->listPermissionsForOrigin(page).isEmpty());

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy asked(adapter.get(), SIGNAL(sitePermissionRequested(QString, QString, QString)));
    QVERIFY(asked.isValid());
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_VERIFY_WITH_TIMEOUT(asked.count() > 0, 20000);
    QCOMPARE(asked.first().at(2).toString(), QStringLiteral("geolocation"));

    // Granting it answers this request. It does not put the decision anywhere
    // Omaweb cannot see or take back.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToPermission",
        Q_ARG(QVariant, asked.first().at(0)), Q_ARG(QVariant, 2)));
    QVERIFY(
        qobject_cast<QQuickWebEngineProfile *>(profile)->listPermissionsForOrigin(page).isEmpty());

    // What it takes for the question to come back, which the interface has to
    // state correctly. Chromium answers a granted capability from a transient
    // store keyed by the frame that asked, and a reload reuses that frame — so
    // reloading does not bring the question back and must not be offered as
    // the way to take a capability off a page.
    const auto askedBeforeReload = asked.count();
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "reloadPage"));
    QTest::qWait(3000);
    QCOMPARE(asked.count(), askedBeforeReload);

    // Opening the site again is a new document in a new frame, and that asks.
    PageServer elsewhere(R"HTML(<!doctype html><title>elsewhere</title>)HTML");
    QVERIFY(elsewhere.listen(QHostAddress::LocalHost));
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://localhost:%1/page.html").arg(elsewhere.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("elsewhere"), 20000);
    const auto askedBeforeReturn = asked.count();
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_VERIFY_WITH_TIMEOUT(asked.count() > askedBeforeReturn, 20000);
}

// A page reading the clipboard reaches the shell as clipboard read, and once
// the reader has answered for the site, the next read is answered from
// Omaweb's store without a question, as Chrome answers from its own (ADR 0069).
void QtEngineContractTest::qtAnswersAClipboardReadFromTheShellsStandingAnswer()
{
    PageServer server(R"HTML(<!doctype html><html><body><title>reading</title>
        <script>
            // Chromium refuses a clipboard read from a page without focus.
            function read() {
                navigator.clipboard.readText().then(
                    () => document.title = "read", error => document.title = error.name);
            }
            if (document.hasFocus())
                read();
            else
                window.addEventListener("focus", read, {once: true});
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    // Loopback is a secure context, which the asynchronous clipboard requires.
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
    PageServer elsewhere(R"HTML(<!doctype html><title>elsewhere</title>)HTML");
    QVERIFY(elsewhere.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    // The shell's store, keyed by origin as BrowserController's is, holding no
    // answer until the reader gives one.
    QQmlComponent storeComponent(&engine);
    storeComponent.setData(R"QML(
        import QtQml
        QtObject {
            property var answers: ({})
            function permissionDecision(origin, permission, spaceId) {
                return answers[String(origin) + " " + permission] || 0;
            }
        }
    )QML",
        QUrl());
    const std::unique_ptr<QObject> store(storeComponent.create());
    QVERIFY2(store, qPrintable(storeComponent.errorString()));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
        {QStringLiteral("permissionController"), QVariant::fromValue(store.get())},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();
    window.requestActivate();

    QSignalSpy asked(adapter.get(), SIGNAL(sitePermissionRequested(QString, QString, QString)));
    QVERIFY(asked.isValid());
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("reading"), 20000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_VERIFY_WITH_TIMEOUT(asked.count() > 0, 20000);
    QCOMPARE(asked.first().at(2).toString(), QStringLiteral("clipboard-read"));
    // Blocked, this once: the question bar's answer to this request.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToPermission",
        Q_ARG(QVariant, asked.first().at(0)), Q_ARG(QVariant, 3)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("NotAllowedError"), 20000);

    // Once the reader allows the site from now on (AllowPersistently, 2), the
    // store holds it for that origin alone. Opening the site again is a new
    // document in a new frame, which Chromium asks about afresh, and the
    // adapter answers from the store without a question.
    const auto origin = asked.first().at(1).toString();
    QVERIFY(origin.startsWith(QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort())));
    QVERIFY(store->setProperty(
        "answers", QVariantMap {{origin + QStringLiteral(" clipboard-read"), QVariant(2)}}));
    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://localhost:%1/page.html").arg(elsewhere.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("elsewhere"), 20000);
    const auto askedBefore = asked.count();
    // Focus leaves the page, so focusing it again reaches the new document.
    QQuickItem elsewhereInTheWindow(window.contentItem());
    elsewhereInTheWindow.setFlag(QQuickItem::ItemIsFocusScope);
    elsewhereInTheWindow.forceActiveFocus();
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("reading"), 20000);
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "focusPage"));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("read"), 20000);
    QCOMPARE(asked.count(), askedBefore);
}

namespace {

// A Space's profile, with any Known extensions added before it is opened, and
// a view on it in a shown and active window. Blink lets only a focused
// document use the asynchronous clipboard, and grants a write without asking
// only during the transient activation a real click gives, which
// runJavaScript does not.
struct ClipboardWindow final {
    using Files = QList<std::pair<QString, QByteArray>>;

    QTemporaryDir root;
    QVariantList knownExtensions;
    QQmlEngine engine;
    std::unique_ptr<QObject> host;
    QQuickWindow window;
    std::unique_ptr<QObject> adapter;
    std::unique_ptr<QSignalSpy> asked;

    // Writes an extension's files for the profile to host as a Known one.
    bool addExtension(const QString &name, const Files &files)
    {
        QDir extension(root.filePath(name));
        if (!extension.mkpath(QStringLiteral(".")))
            return false;
        for (const auto &[file, contents] : files) {
            QFile out(extension.filePath(file));
            if (!out.open(QIODevice::WriteOnly) || out.write(contents) != contents.size())
                return false;
        }
        knownExtensions.append(QVariantMap {
            {QStringLiteral("key"), name},
            {QStringLiteral("name"), name},
            {QStringLiteral("path"), extension.path()},
        });
        return true;
    }

    bool open()
    {
        QQmlComponent profileComponent(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
        host.reset(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
            {QStringLiteral("privateBrowsing"), false},
            {QStringLiteral("knownExtensions"), knownExtensions},
        }));
        if (!host) {
            qWarning() << profileComponent.errorString();
            return false;
        }
        QQmlComponent viewComponent(
            &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
        adapter.reset(viewComponent.createWithInitialProperties({
            {QStringLiteral("sharedProfile"), host->property("profile")},
        }));
        if (!adapter) {
            qWarning() << viewComponent.errorString();
            return false;
        }
        window.resize(640, 480);
        auto *view = qobject_cast<QQuickItem *>(adapter.get());
        view->setParentItem(window.contentItem());
        view->setSize(QSizeF(640, 480));
        window.show();
        window.requestActivate();
        asked = std::make_unique<QSignalSpy>(
            adapter.get(), SIGNAL(sitePermissionRequested(QString, QString, QString)));
        return true;
    }

    bool load(const QUrl &url) { return url.isValid() && adapter->setProperty("currentUrl", url); }

    // The address of a page of the extension whose manifest has this name,
    // once the profile hosts every extension added.
    QUrl extensionPage(const QString &name, const QString &path) const
    {
        const auto hosted = [this] { return host->property("hostedExtensions").toList(); };
        if (!QTest::qWaitFor([&] { return hosted().size() == knownExtensions.size(); }, 20000))
            return {};
        for (const auto &entry : hosted()) {
            const auto extension = entry.toMap();
            if (extension.value(QStringLiteral("name")).toString() == name)
                return QUrl(QStringLiteral("chrome-extension://%1/%2")
                        .arg(extension.value(QStringLiteral("id")).toString(), path));
        }
        return {};
    }

    QString title() const { return adapter->property("pageTitle").toString(); }

    bool focusPage()
    {
        return QMetaObject::invokeMethod(adapter.get(), "focusPage")
            && QTest::qWaitFor([this] { return adapter->property("pageHasFocus").toBool(); });
    }

    // Runs a script with no user activation behind it.
    bool run(const QString &script)
    {
        auto *webView = adapter->findChild<QObject *>(QStringLiteral("qtWebView"));
        return webView
            && QMetaObject::invokeMethod(webView, "runJavaScript", Q_ARG(QString, script));
    }

    // A click that arrives before the page has drawn its first frame is
    // dropped, so the page is clicked again until it answers.
    bool clickUntil(const std::function<bool()> &answered)
    {
        QDeadlineTimer deadline(20000);
        while (!deadline.hasExpired()) {
            QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier, QPoint(320, 240));
            if (QTest::qWaitFor(answered, 500))
                return true;
        }
        return false;
    }
};

// A page with a button over the whole of it, which says it is ready once
// the script has run.
QByteArray pageWithAButton(const QByteArray &script)
{
    return "<!doctype html><html><body style=\"margin: 0\">"
           "<button style=\"width: 100vw; height: 100vh\">copy</button>"
           "<script>"
        + script + "document.title = \"ready\";</script></body></html>";
}

// Loopback is a secure context, which the asynchronous clipboard requires.
QUrl pageAt(const PageServer &server)
{
    return QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));
}

QString clipboardText() { return QGuiApplication::clipboard()->text(); }

} // namespace

// A copy button writes during the click without a question, as Chrome grants
// the sanitized write by default (ADR 0069). The engine grants it from patch
// 0030 of its series; without it the write reaches the shell as clipboard read.
void QtEngineContractTest::qtLetsAClickWriteToTheClipboardWithoutAsking()
{
#if OMAWEB_KNOWN_EXTENSIONS
    PageServer server(pageWithAButton(R"JS(
        document.querySelector("button").addEventListener("click", () => {
            navigator.clipboard.writeText("copied").then(
                () => document.title = "written", error => document.title = error.name);
        });
    )JS"));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QGuiApplication::clipboard()->clear();
    ClipboardWindow page;
    QVERIFY(page.open());
    QVERIFY(page.load(pageAt(server)));
    QTRY_COMPARE_WITH_TIMEOUT(page.title(), QStringLiteral("ready"), 20000);
    QVERIFY(page.focusPage());
    QVERIFY(page.clickUntil(
        [&page] { return page.title() != QStringLiteral("ready") || page.asked->count() > 0; }));
    QCOMPARE(page.asked->count(), 0);
    QCOMPARE(page.title(), QStringLiteral("written"));
    QCOMPARE(clipboardText(), QStringLiteral("copied"));
#else
    QSKIP("Only Omaweb's own engine grants a clicked write without asking.");
#endif
}

// A write with no click or key press behind it is Chrome's clipboard read
// permission, so it reaches the shell as clipboard read, and a block leaves
// the clipboard as it was (ADR 0069).
void QtEngineContractTest::qtAsksBeforeAWriteWithoutAGesture()
{
    PageServer server(pageWithAButton(R"JS(
        // Chromium refuses the asynchronous clipboard to a page without focus.
        function write() {
            navigator.clipboard.writeText("written").then(
                () => document.title = "written", error => document.title = error.name);
        }
        if (document.hasFocus())
            write();
        else
            window.addEventListener("focus", write, {once: true});
    )JS"));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QGuiApplication::clipboard()->clear();
    ClipboardWindow page;
    QVERIFY(page.open());
    QVERIFY(page.load(pageAt(server)));
    QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), "focusPage"));
    QTRY_VERIFY_WITH_TIMEOUT(page.asked->count() > 0, 20000);
    QCOMPARE(page.asked->first().at(2).toString(), QStringLiteral("clipboard-read"));
    QVERIFY(QMetaObject::invokeMethod(page.adapter.get(), "respondToPermission",
        Q_ARG(QVariant, page.asked->first().at(0)), Q_ARG(QVariant, 3)));
    QTRY_COMPARE_WITH_TIMEOUT(page.title(), QStringLiteral("NotAllowedError"), 20000);
    QCOMPARE(clipboardText(), QString());
}

// document.execCommand("copy") writes only during a click or a key press, as
// in Chrome. The engine would let it write at any time if the shell turned on
// JavascriptCanAccessClipboard, which is why the shell leaves it off.
void QtEngineContractTest::qtCopiesThroughExecCommandOnlyDuringAClick()
{
    PageServer server(pageWithAButton(R"JS(
        document.addEventListener("copy", event => {
            event.clipboardData.setData("text/plain", "copied");
            event.preventDefault();
        });
        document.querySelector("button").addEventListener("click", () => {
            document.title = "clicked " + document.execCommand("copy");
        });
        window.copyWithoutAGesture = () => document.execCommand("copy");
    )JS"));
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QGuiApplication::clipboard()->clear();
    ClipboardWindow page;
    QVERIFY(page.open());
    QVERIFY(page.load(pageAt(server)));
    QTRY_COMPARE_WITH_TIMEOUT(page.title(), QStringLiteral("ready"), 20000);
    QVERIFY(page.run(QStringLiteral("document.title = 'by script ' + copyWithoutAGesture();")));
    QTRY_COMPARE_WITH_TIMEOUT(page.title(), QStringLiteral("by script false"), 20000);
    QCOMPARE(clipboardText(), QString());

    QVERIFY(page.focusPage());
    QVERIFY(page.clickUntil([&page] { return page.title() != QStringLiteral("by script false"); }));
    QCOMPARE(page.title(), QStringLiteral("clicked true"));
    QTRY_COMPARE(clipboardText(), QStringLiteral("copied"));
    QCOMPARE(page.asked->count(), 0);
}

// Bitwarden copies a password from its offscreen document, which has no
// focus and no click behind it, by selecting it in a text area and calling
// document.execCommand("copy"). Chrome lets an extension that declares
// clipboardWrite write from any of its documents, and an offscreen document
// of one that does not declare it cannot (ADR 0069). The engine answers from
// patch 0031 of its series; before patch 0032 the selection took the browser
// down, because the document's view has no delegate.
void QtEngineContractTest::qtLetsAnExtensionWithClipboardWriteCopyFromItsOffscreenDocument()
{
#if OMAWEB_KNOWN_EXTENSIONS
    // Outside any macro: moc misreads a raw string with quotes in a macro's
    // arguments.
    const auto copier = [](const QByteArray &manifest) {
        return ClipboardWindow::Files {
            {QStringLiteral("manifest.json"), manifest},
            {QStringLiteral("page.html"),
                R"HTML(<!doctype html><title>waiting</title><script src="page.js"></script>)HTML"},
            {QStringLiteral("page.js"), R"JS(
                chrome.runtime.onMessage.addListener((message) => document.title = message);
                chrome.offscreen.createDocument({
                    url: "offscreen.html", reasons: ["CLIPBOARD"], justification: "test"
                }).catch((error) => document.title = "failed: " + error.message);
            )JS"},
            {QStringLiteral("offscreen.html"),
                R"HTML(<!doctype html><textarea></textarea>
                    <script src="offscreen.js"></script>)HTML"},
            {QStringLiteral("offscreen.js"), R"JS(
                const area = document.querySelector("textarea");
                area.value = "password";
                area.select();
                chrome.runtime.sendMessage("copied " + document.execCommand("copy"));
            )JS"},
        };
    };
    const QByteArray withClipboardWrite = R"JSON({"manifest_version": 3, "name": "copier",
        "version": "1", "permissions": ["offscreen", "clipboardWrite"]})JSON";
    const QByteArray withoutIt = R"JSON({"manifest_version": 3, "name": "other",
        "version": "1", "permissions": ["offscreen"]})JSON";
    QGuiApplication::clipboard()->clear();
    ClipboardWindow extensions;
    QVERIFY(extensions.addExtension(QStringLiteral("copier"), copier(withClipboardWrite)));
    QVERIFY(extensions.addExtension(QStringLiteral("other"), copier(withoutIt)));
    QVERIFY(extensions.open());

    QVERIFY(extensions.load(
        extensions.extensionPage(QStringLiteral("other"), QStringLiteral("page.html"))));
    QTRY_VERIFY_WITH_TIMEOUT(extensions.title().startsWith(QStringLiteral("copied")), 20000);
    QCOMPARE(extensions.title(), QStringLiteral("copied false"));
    QCOMPARE(clipboardText(), QString());

    QVERIFY(extensions.load(
        extensions.extensionPage(QStringLiteral("copier"), QStringLiteral("page.html"))));
    QTRY_COMPARE_WITH_TIMEOUT(extensions.title(), QStringLiteral("waiting"), 20000);
    QTRY_VERIFY_WITH_TIMEOUT(extensions.title().startsWith(QStringLiteral("copied")), 20000);
    QCOMPARE(extensions.title(), QStringLiteral("copied true"));
    QTRY_COMPARE(clipboardText(), QStringLiteral("password"));
    QCOMPARE(extensions.asked->count(), 0);
#else
    QSKIP("Only Omaweb's own engine hosts a Known extension.");
#endif
}

// An extension that declares clipboardRead reads the clipboard from its own
// page without a question, as in Chrome, and one that does not is asked about
// like any site (ADR 0069). The engine answers from patch 0031 of its series.
void QtEngineContractTest::qtLetsAnExtensionWithClipboardReadReadWithoutAsking()
{
#if OMAWEB_KNOWN_EXTENSIONS
    // Outside any macro: moc misreads a raw string with quotes in a macro's
    // arguments.
    const auto reading = [](const QByteArray &manifest) {
        return ClipboardWindow::Files {
            {QStringLiteral("manifest.json"), manifest},
            {QStringLiteral("page.html"),
                R"HTML(<!doctype html><script src="page.js"></script>)HTML"},
            // The page loads with focus, so a read it started at load could
            // answer before the test saw the page load (#786). It reads when
            // the test asks, after the test gives it focus: Chromium refuses
            // the asynchronous clipboard to a page without focus.
            {QStringLiteral("page.js"), R"JS(
                window.read = () => navigator.clipboard.readText().then(
                    text => document.title = "read " + text,
                    error => document.title = error.name);
                document.title = "ready";
            )JS"},
        };
    };
    const QByteArray withClipboardRead = R"JSON({"manifest_version": 3, "name": "reader",
        "version": "1", "permissions": ["clipboardRead"]})JSON";
    const QByteArray withoutIt = R"JSON({"manifest_version": 3, "name": "other",
        "version": "1"})JSON";
    ClipboardWindow extensions;
    QVERIFY(extensions.addExtension(QStringLiteral("reader"), reading(withClipboardRead)));
    QVERIFY(extensions.addExtension(QStringLiteral("other"), reading(withoutIt)));
    QVERIFY(extensions.open());
    QGuiApplication::clipboard()->setText(QStringLiteral("from the reader"));

    QVERIFY(extensions.load(
        extensions.extensionPage(QStringLiteral("reader"), QStringLiteral("page.html"))));
    QTRY_COMPARE_WITH_TIMEOUT(extensions.title(), QStringLiteral("ready"), 20000);
    QVERIFY(extensions.focusPage());
    QVERIFY(extensions.run(QStringLiteral("read();")));
    QTRY_VERIFY_WITH_TIMEOUT(
        extensions.title() != QStringLiteral("ready") || extensions.asked->count() > 0, 20000);
    QCOMPARE(extensions.asked->count(), 0);
    QCOMPARE(extensions.title(), QStringLiteral("read from the reader"));

    QVERIFY(extensions.load(
        extensions.extensionPage(QStringLiteral("other"), QStringLiteral("page.html"))));
    QTRY_COMPARE_WITH_TIMEOUT(extensions.title(), QStringLiteral("ready"), 20000);
    QVERIFY(extensions.focusPage());
    QVERIFY(extensions.run(QStringLiteral("read();")));
    QTRY_VERIFY_WITH_TIMEOUT(extensions.asked->count() > 0, 20000);
    QCOMPARE(extensions.asked->first().at(2).toString(), QStringLiteral("clipboard-read"));
#else
    QSKIP("Only Omaweb's own engine hosts a Known extension.");
#endif
}

void QtEngineContractTest::qtRejectsAPushSubscriptionWithoutAsking_data()
{
    QTest::addColumn<bool>("privateWindow");
    QTest::newRow("a Space") << false;
    QTest::newRow("a Private window") << true;
}

// Omaweb has no push service (#324), and a Space says so: `subscribe` rejects
// at once and nothing is asked. A Private window answered it differently,
// because Chromium asks for the notifications permission there first and then
// refuses whatever the reader says, so the reader met a question that led
// nowhere and a site could tell the two apart (#421). It needs patch 0029 of
// the engine series, in omaweb-qtwebengine 6.11.2-15, and fails on an earlier
// engine.
void QtEngineContractTest::qtRejectsAPushSubscriptionWithoutAsking()
{
    QFETCH(bool, privateWindow);
    // The answer is patch 0029's, which a build against the distribution's
    // QtWebEngine does not carry.
#if !OMAWEB_KNOWN_EXTENSIONS
    QSKIP("Only Omaweb's own engine rejects a push subscription as a Space does.");
#endif
    PageServer server(R"HTML(<!doctype html><html><body><title>subscribing</title>
        <script>
            const key = new Uint8Array(65);
            key[0] = 4;
            navigator.serviceWorker.register("/worker.js")
                .then(() => navigator.serviceWorker.ready)
                .then(registration => registration.pushManager.subscribe(
                    {userVisibleOnly: true, applicationServerKey: key}))
                .then(() => document.title = "subscribed",
                    error => document.title = error.name + ": " + error.message);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("privateBrowsing"), privateWindow},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy asked(adapter.get(), SIGNAL(sitePermissionRequested(QString, QString, QString)));
    QVERIFY(asked.isValid());
    QVERIFY(adapter->setProperty("currentUrl", page));
    // Either the page has its answer or the engine is waiting on the reader. The
    // title is the page's address until the page has loaded, and "subscribing"
    // until it has its answer.
    const auto answered = [&] {
        const auto title = adapter->property("pageTitle").toString();
        return title == QStringLiteral("subscribed") || title.contains(QStringLiteral("Error: "));
    };
    QTRY_VERIFY_WITH_TIMEOUT(answered() || asked.count() > 0, 20000);
    QCOMPARE(asked.count(), 0);
    QCOMPARE(adapter->property("pageTitle").toString(),
        QStringLiteral("AbortError: Registration failed - push service not available"));
}

// A page that asks to notify still reaches the reader in a Private window. Only
// a push subscription is turned away there, not the notifications it shares a
// permission with.
void QtEngineContractTest::qtAsksForNotificationsInAPrivateWindow()
{
    PageServer server(R"HTML(<!doctype html><html><body><title>asking</title>
        <script>
            Notification.requestPermission().then(
                answer => document.title = "answered " + answer);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const QUrl page(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("private"))},
        {QStringLiteral("privateBrowsing"), true},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy asked(adapter.get(), SIGNAL(sitePermissionRequested(QString, QString, QString)));
    QVERIFY(asked.isValid());
    QVERIFY(adapter->setProperty("currentUrl", page));
    QTRY_VERIFY_WITH_TIMEOUT(asked.count() > 0, 20000);
    QCOMPARE(asked.first().at(2).toString(), QStringLiteral("notifications"));

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "respondToPermission",
        Q_ARG(QVariant, asked.first().at(0)), Q_ARG(QVariant, 2)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("answered granted"), 20000);
}

namespace {

double bytesUnder(const QString &path)
{
    double bytes = 0;
    QDirIterator files(
        path, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (files.hasNext()) {
        files.next();
        bytes += double(files.fileInfo().size());
    }
    return bytes;
}

} // namespace

// Clearing has to actually take something, and say when it has finished. A
// size that has not moved reads as an action that did nothing, and Chromium
// clears asynchronously, so the report is what Site information re-reads on.
void QtEngineContractTest::qtEmptiesTheCacheItWasAskedToClear()
{
    QByteArray body("<!doctype html><title>cached</title><body>");
    // Big enough that the cache holding it is unmistakable next to an empty one.
    body.append(QByteArray(400000, 'x'));
    PageServer server(body);
    QVERIFY(server.listen(QHostAddress::LocalHost));

    QTemporaryDir root;
    QVERIFY(root.isValid());
    const auto profilePath = root.filePath(QStringLiteral("space"));
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), profilePath},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QVERIFY(adapter->setProperty("currentUrl",
        QUrl(QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("cached"), 20000);

    // The cache the engine keeps beside the profile, which is what the reader
    // is shown a size for.
    const auto cachePath = profilePath + QStringLiteral("/cache");
    QTRY_VERIFY_WITH_TIMEOUT(bytesUnder(cachePath) > 100000, 20000);

    QSignalSpy cleared(host.get(), SIGNAL(browsingDataCleared()));
    QVERIFY(cleared.isValid());
    // The engine is given a filter it cannot honour so the reply is checked
    // too: what it could not take has to come back rather than be assumed.
    QVariant untouched;
    QVERIFY(QMetaObject::invokeMethod(host.get(), "clearBrowsingData",
        Q_RETURN_ARG(QVariant, untouched),
        Q_ARG(QVariant,
            QVariant(QStringList {
                QStringLiteral("cookies"), QStringLiteral("storage"), QStringLiteral("cache")})),
        Q_ARG(QVariant, QVariant(qint64(0)))));
    // Local storage has no remover at this boundary, and the engine says so
    // instead of letting the browser claim it went.
    QVERIFY(untouched.toStringList().contains(QStringLiteral("storage")));
    QTRY_VERIFY_WITH_TIMEOUT(cleared.count() > 0, 20000);
    QTRY_VERIFY_WITH_TIMEOUT(bytesUnder(cachePath) < 100000, 20000);

    // The engine names what its clearing takes and what it holds anyway, and
    // the two do not overlap: a byte counted as clearable has to be clearable.
    const auto takes = host->property("siteDataEntries").toStringList();
    const auto keeps = host->property("retainedDataEntries").toStringList();
    QVERIFY(takes.contains(QStringLiteral("cache")));
    QVERIFY(takes.contains(QStringLiteral("Cookies")));
    QVERIFY(!keeps.isEmpty());
    for (const auto &entry : takes) {
        QVERIFY2(!keeps.contains(entry), qPrintable(entry));
    }
}

// The only per-origin removal there is. Engines expose none at their embedding
// boundary, so the ask goes to the page: everything a site keeps for itself is
// reachable from inside its own document.
void QtEngineContractTest::qtEmptiesOneOriginsStorageFromInsideItsPage()
{
    PageServer server(R"HTML(<!doctype html><html><body><title>storing</title>
        <script>
            // Counting only, so asking again never recreates what was cleared.
            const count = async () => {
                const named = indexedDB.databases ? await indexedDB.databases() : [];
                document.title = "stored:" + localStorage.length + ":" + named.length;
            };
            localStorage.setItem("login", "kept");
            const request = indexedDB.open("kept", 1);
            request.onupgradeneeded = () => request.result.createObjectStore("rows");
            request.onsuccess = () => { request.result.close(); count(); };
            addEventListener("hashchange", count);
        </script>
    </body></html>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto address = QStringLiteral("http://127.0.0.1:%1/page.html").arg(server.serverPort());

    QTemporaryDir root;
    QVERIFY(root.isValid());
    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> host(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
    }));
    QVERIFY2(host, qPrintable(profileComponent.errorString()));

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> adapter(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), host->property("profile")},
    }));
    QVERIFY2(adapter, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    window.resize(640, 480);
    auto *view = qobject_cast<QQuickItem *>(adapter.get());
    QVERIFY(view);
    view->setParentItem(window.contentItem());
    view->setSize(QSizeF(640, 480));
    window.show();

    QSignalSpy report(adapter.get(), SIGNAL(pageSiteDataCleared(QString, QVariant, QString)));
    QVERIFY(report.isValid());

    // A page with nothing to clear is answered rather than left waiting.
    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "clearPageSiteData"));
    QCOMPARE(report.count(), 1);
    QVERIFY(!report.takeFirst().at(2).toString().isEmpty());

    QVERIFY(adapter->setProperty("currentUrl", QUrl(address)));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("stored:1:1"), 20000);

    QVERIFY(QMetaObject::invokeMethod(adapter.get(), "clearPageSiteData"));
    QTRY_VERIFY_WITH_TIMEOUT(report.count() > 0, 20000);
    const auto answered = report.takeFirst();
    QCOMPARE(
        answered.at(0).toString(), QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()));
    const auto cleared = answered.at(1).toStringList();
    QVERIFY2(cleared.contains(QStringLiteral("local storage")), qPrintable(cleared.join(u',')));
    QVERIFY2(cleared.contains(QStringLiteral("databases")), qPrintable(cleared.join(u',')));
    QCOMPARE(answered.at(2).toString(), QString());

    // The page says so itself: asking it to look again finds nothing left.
    QVERIFY(adapter->setProperty("currentUrl", QUrl(address + QStringLiteral("#again"))));
    QTRY_COMPARE_WITH_TIMEOUT(
        adapter->property("pageTitle").toString(), QStringLiteral("stored:0:0"), 20000);
}

// A password manager offers passkeys by replacing the page's own
// navigator.credentials, so its script has to run in the page's main world.
// Bitwarden registers that script from its worker, with Bitwarden's own
// matches and timing here; 1Password declares it in its manifest (#561).
void QtEngineContractTest::qtRunsAKnownExtensionsMainWorldScriptInAPage_data()
{
    QTest::addColumn<QByteArray>("manifest");
    QTest::addColumn<QByteArray>("worker");
    QTest::newRow("registered") << QByteArray(
        R"JSON({"manifest_version": 3, "name": "passkeys", "version": "1",
            "permissions": ["scripting"], "host_permissions": ["<all_urls>"],
            "background": {"service_worker": "worker.js"}})JSON")
                                << QByteArray(R"JS(
            const shared = {matches: ["https://*/*", "http://localhost/*"],
                excludeMatches: ["https://*/*.xml*"], allFrames: true, runAt: "document_start"};
            chrome.scripting.registerContentScripts([
                Object.assign({id: "page", js: ["page.js"], world: "MAIN"}, shared),
                Object.assign({id: "content", js: ["content.js"]}, shared),
            ]);
        )JS");
    QTest::newRow("declared") << QByteArray(
        R"JSON({"manifest_version": 3, "name": "passkeys", "version": "1",
            "background": {"service_worker": "worker.js"},
            "content_scripts": [
                {"matches": ["https://*/*", "http://localhost/*"], "all_frames": true,
                 "js": ["content.js"], "run_at": "document_start"},
                {"matches": ["https://*/*", "http://localhost/*"], "all_frames": true,
                 "js": ["page.js"], "run_at": "document_start", "world": "MAIN"}]})JSON")
                              << QByteArray();
}

void QtEngineContractTest::qtRunsAKnownExtensionsMainWorldScriptInAPage()
{
#if OMAWEB_KNOWN_EXTENSIONS
    QTemporaryDir root;
    QDir extension(root.filePath(QStringLiteral("passkeys")));
    QVERIFY(extension.mkpath(QStringLiteral(".")));
    QFETCH(QByteArray, manifest);
    QFETCH(QByteArray, worker);
    const QList<std::pair<QString, QByteArray>> files {
        {QStringLiteral("manifest.json"), manifest},
        {QStringLiteral("worker.js"), worker},
        {QStringLiteral("page.js"), R"JS(
            navigator.credentials.get = function extensionGet() {};
            document.documentElement.dataset.page = "ran";
        )JS"},
        {QStringLiteral("content.js"), R"JS(document.documentElement.dataset.content = "ran";)JS"},
    };
    for (const auto &[name, contents] : files) {
        QFile file(extension.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> spaceHost(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("space"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("knownExtensions"),
            QVariantList {QVariantMap {
                {QStringLiteral("key"), QStringLiteral("passkeys")},
                {QStringLiteral("name"), QStringLiteral("passkeys")},
                {QStringLiteral("path"), extension.path()},
            }}},
    }));
    QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
    QTRY_COMPARE(spaceHost->property("hostedExtensions").toList().size(), 1);

    PageServer server(R"HTML(<!doctype html><title>waiting</title><script>
        document.title = navigator.credentials.get.name + " page=" +
            document.documentElement.dataset.page + " content=" +
            document.documentElement.dataset.content;
    </script>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    window.show();

    // A script registered from the worker reaches pages loaded after the
    // registration lands, and the worker starts on its own time, so the page
    // is loaded again until it has.
    const QUrl page(QStringLiteral("http://localhost:%1/page.html").arg(server.serverPort()));
    const auto title = [&view] { return view->property("pageTitle").toString(); };
    for (int attempt = 0; attempt < 20; ++attempt) {
        QVERIFY(view->setProperty("currentUrl", QUrl(QStringLiteral("about:blank"))));
        QTRY_COMPARE(view->property("currentUrl").toUrl(), QUrl(QStringLiteral("about:blank")));
        QVERIFY(view->setProperty("currentUrl", page));
        QTRY_VERIFY(title().contains(QStringLiteral("page=")));
        if (title().startsWith(QStringLiteral("extensionGet")))
            break;
        QTest::qWait(250);
    }
    QCOMPARE(title(), QStringLiteral("extensionGet page=ran content=ran"));
#else
    QSKIP("Only Omaweb's own engine hosts a Known extension.");
#endif
}

// Chrome keeps a script an extension registers unless it is told not to, so an
// extension that registers once, when it is set up, finds it there at every
// later start (#686). Bitwarden registers again whenever its worker starts, so
// it would not notice; this fixture registers only when its page is opened,
// and that page is opened in the first session only.
void QtEngineContractTest::qtKeepsAKnownExtensionsRegisteredScriptAcrossARestart()
{
#if OMAWEB_KNOWN_EXTENSIONS
    QTemporaryDir root;
    QDir extension(root.filePath(QStringLiteral("kept")));
    QVERIFY(extension.mkpath(QStringLiteral(".")));
    const QList<std::pair<QString, QByteArray>> files {
        {QStringLiteral("manifest.json"),
            R"JSON({"manifest_version": 3, "name": "kept", "version": "1",
                "permissions": ["scripting"], "host_permissions": ["<all_urls>"]})JSON"},
        {QStringLiteral("register.html"),
            R"HTML(<!doctype html><title>waiting</title><script src="register.js"></script>)HTML"},
        {QStringLiteral("register.js"), R"JS(
            chrome.scripting.registerContentScripts([{id: "kept",
                matches: ["http://localhost/*"], js: ["kept.js"], runAt: "document_end"}])
                .then(() => document.title = "registered",
                      (error) => document.title = "failed: " + error.message);
        )JS"},
        {QStringLiteral("kept.js"), R"JS(document.title = "kept";)JS"},
    };
    for (const auto &[name, contents] : files) {
        QFile file(extension.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    QQuickWindow window;
    window.show();
    const QString space = root.filePath(QStringLiteral("space"));
    std::unique_ptr<QObject> spaceHost;
    std::unique_ptr<QObject> view;
    // One start of the Space: its profile with the extension on, and a view of
    // it. The view goes before the profile it shows.
    const auto start = [&] {
        view.reset();
        spaceHost.reset();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        spaceHost.reset(profileComponent.createWithInitialProperties({
            {QStringLiteral("profilePath"), space},
            {QStringLiteral("privateBrowsing"), false},
            {QStringLiteral("knownExtensions"),
                QVariantList {QVariantMap {
                    {QStringLiteral("key"), QStringLiteral("kept")},
                    {QStringLiteral("name"), QStringLiteral("kept")},
                    {QStringLiteral("path"), extension.path()},
                }}},
        }));
        QVERIFY2(spaceHost, qPrintable(profileComponent.errorString()));
        QTRY_COMPARE(spaceHost->property("hostedExtensions").toList().size(), 1);
        view.reset(viewComponent.createWithInitialProperties({
            {QStringLiteral("sharedProfile"), spaceHost->property("profile")},
        }));
        QVERIFY2(view, qPrintable(viewComponent.errorString()));
        qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    };
    const auto title = [&view] { return view->property("pageTitle").toString(); };

    start();
    if (QTest::currentTestFailed())
        return;
    const auto id = spaceHost->property("hostedExtensions")
                        .toList()
                        .constFirst()
                        .toMap()
                        .value(QStringLiteral("id"))
                        .toString();
    QVERIFY(view->setProperty(
        "currentUrl", QUrl(QStringLiteral("chrome-extension://%1/register.html").arg(id))));
    QTRY_COMPARE(title(), QStringLiteral("registered"));
    // Written on the engine's own file thread; waited for so the restart below
    // is about what is kept, not how soon.
    QTRY_VERIFY(QDir(QDir(space).filePath(QStringLiteral("Extension Scripts"))).exists());

    start();
    if (QTest::currentTestFailed())
        return;
    PageServer server(R"HTML(<!doctype html><title>waiting</title>)HTML");
    QVERIFY(server.listen(QHostAddress::LocalHost));
    // Loaded once, as a restored tab is, as soon as the extension is on. The
    // extension is still reading what it kept, and the engine holds the load
    // until it has, so the first load already runs the script.
    QVERIFY(view->setProperty("currentUrl",
        QUrl(QStringLiteral("http://localhost:%1/page.html").arg(server.serverPort()))));
    QTRY_COMPARE(title(), QStringLiteral("kept"));
#else
    QSKIP("Only Omaweb's own engine hosts a Known extension.");
#endif
}

int main(int argc, char *argv[])
{
    // A renderer that crashes is reported once its process is gone, and a
    // process that dumps core is gone once the core is written: gigabytes of
    // reserved address space on a machine whose cores go to systemd-coredump,
    // long after the test that crashed it has finished. Renderers inherit
    // this limit, so a crash is reported at once.
    const rlimit noCore {.rlim_cur = 0, .rlim_max = 0};
    if (setrlimit(RLIMIT_CORE, &noCore) != 0) {
        qWarning("Renderers keep their core dumps, so a crash may be reported too late to fail "
                 "the test that caused it");
    }
    // A build machine has no camera, and a capture that never starts would
    // prove nothing about what freezing does to one. Chromium's fake device is
    // a synthetic camera that draws a test pattern, so the page's capture is a
    // real capture as far as the engine's own bookkeeping is concerned.
    // `upgrade.example` stands for a site that is not a local-development
    // one, for HTTPS-only mode to upgrade, and is this machine.
    // A darkened page is drawn by colour role, as the browser starts it.
    qputenv("QTWEBENGINE_CHROMIUM_FLAGS",
        "--use-fake-device-for-media-stream "
        "--host-resolver-rules=\"MAP upgrade.example 127.0.0.1\" "
            + omaweb::pageDarkeningEngineFlags({}).join(u' ').toLatin1());
    // Every test builds a QML engine of its own, and each reads the import
    // path from the environment, so a private engine's QML module is named
    // there once rather than in each.
    const QString engineQmlDirectory = omaweb::announceQtEnginePaths();
    if (!engineQmlDirectory.isEmpty()) {
        const QByteArray inherited = qgetenv("QML_IMPORT_PATH");
        qputenv("QML_IMPORT_PATH",
            QFile::encodeName(engineQmlDirectory)
                + (inherited.isEmpty() ? QByteArray {} : ':' + inherited));
    }
    omaweb::QtContentBlocker::registerSubstituteScheme();
    QtWebEngineQuick::initialize();
    QGuiApplication application(argc, argv);
    omaweb::registerEngineCapabilities();
    omaweb::registerEngineBuild();
    omaweb::registerQtCertificates();
    omaweb::registerQtAgentInput();
    omaweb::registerQtAgentNetwork();
    omaweb::registerQtPageScripts();
    omaweb::QtPageGlide pageGlide;
    omaweb::QtHistorySwipeDispatcher historySwipeDispatcher;
    omaweb::registerQtPageGlide(&pageGlide);
    omaweb::registerQtHistorySwipe();
    omaweb::registerWindowExposure();
    omaweb::registerPageSnapshot();
    omaweb::registerPageImages();
    omaweb::registerBrowserController();
    omaweb::registerExternalProtocolHandler();
    QtEngineContractTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_qtenginecontract.moc"

namespace {

class DownloadServer final : public QTcpServer {
public:
    DownloadServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto *socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket] {
                const auto request = socket->readAll();
                const auto fields = request.split(' ');
                const auto path = fields.size() > 1 ? fields.at(1) : QByteArray();
                QByteArray headers;
                QByteArray body;
                if (path.startsWith("/install.sh")) {
                    body = "#!/bin/sh\nexit 0\n";
                    headers = "Content-Type: application/x-shellscript\r\n"
                              "Content-Disposition: attachment; filename=\"install.sh\"\r\n";
                } else {
                    body = "<!doctype html><title>downloads</title>"
                           "<a href=\"/install.sh\">install</a>";
                    headers = "Content-Type: text/html\r\n";
                }
                socket->write("HTTP/1.1 200 OK\r\n" + headers + "Content-Length: "
                    + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->flush();
                socket->disconnectFromHost();
            });
        });
    }
};

} // namespace

void QtEngineContractTest::qtHoldsARiskyDownloadUntilTheShellHasAnswered()
{
    DownloadServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost));
    const auto base = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());

    QTemporaryDir root;
    QVERIFY(root.isValid());
    const auto downloads = root.filePath(QStringLiteral("downloads"));
    QVERIFY(QDir().mkpath(downloads));

    BrowserController controller(
        SpaceStorage(root.filePath(QStringLiteral("data")), QStringLiteral("qt")));
    controller.recordOriginInteraction(QUrl(base));
    omaweb::QtHeldDownloads heldDownloads;

    QQmlEngine engine;
    QQmlComponent profileComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> profile(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("acceptDownloads"), true},
        {QStringLiteral("downloadDirectory"), downloads},
        {QStringLiteral("downloadNamespace"), QStringLiteral("space-1")},
        {QStringLiteral("downloads"), QVariant::fromValue<QObject *>(controller.downloads())},
        {QStringLiteral("downloadHolds"), QVariant::fromValue<QObject *>(&heldDownloads)},
    }));
    QVERIFY2(profile, qPrintable(profileComponent.errorString()));

    QQmlComponent viewComponent(
        &engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_VIEW_PATH)));
    const std::unique_ptr<QObject> view(viewComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), root.filePath(QStringLiteral("profile"))},
        {QStringLiteral("sharedProfile"), profile->property("profile")},
    }));
    QVERIFY2(view, qPrintable(viewComponent.errorString()));

    QQuickWindow window;
    window.resize(640, 480);
    qobject_cast<QQuickItem *>(view.get())->setParentItem(window.contentItem());
    window.show();

    QSignalSpy heldSpy(
        profile.get(), SIGNAL(downloadHeld(QString, int, QString, QUrl, QString, QString)));
    QVERIFY(heldSpy.isValid());
    QSignalSpy startedSpy(profile.get(),
        SIGNAL(downloadStarted(QString, QUrl, QUrl, QString, QString, double, double)));
    QVERIFY(startedSpy.isValid());

    QVERIFY(view->setProperty("currentUrl", QUrl(base + QStringLiteral("/page"))));
    QTRY_COMPARE(view->property("pageTitle").toString(), QStringLiteral("downloads"));

    QVERIFY(view->setProperty("currentUrl", QUrl(base + QStringLiteral("/install.sh"))));
    QTRY_COMPARE(heldSpy.count(), 1);
    QCOMPARE(startedSpy.count(), 0);
    QCOMPARE(QDir(downloads).entryList(QDir::Files | QDir::NoDotAndDotDot), QStringList {});
    QCOMPARE(heldDownloads.heldCount(), 1);

    const auto held = heldSpy.first();
    QCOMPARE(held.at(1).toInt(), BrowserController::ConfirmDownload);
    QCOMPARE(held.at(2).toString(), base);
    QCOMPARE(held.at(4).toString(), QStringLiteral("install.sh"));
    QCOMPARE(held.at(5).toString(), QStringLiteral("script"));

    QVERIFY(QMetaObject::invokeMethod(profile.get(), "releaseHeldDownload",
        Q_ARG(QVariant, held.at(0).toString()), Q_ARG(QVariant, QString())));
    QTRY_COMPARE(startedSpy.count(), 1);
    QCOMPARE(heldSpy.count(), 1);
    QCOMPARE(heldDownloads.heldCount(), 0);
    const auto landed = QDir(downloads).filePath(QStringLiteral("install.sh"));
    QTRY_VERIFY(QFileInfo::exists(landed));

    QVERIFY(view->setProperty("currentUrl", QUrl(base + QStringLiteral("/install.sh"))));
    QTRY_COMPARE(heldSpy.count(), 2);
    QCOMPARE(heldSpy.at(1).at(1).toInt(), BrowserController::ConfirmDownload);
    QVERIFY(QMetaObject::invokeMethod(profile.get(), "releaseHeldDownload",
        Q_ARG(QVariant, heldSpy.at(1).at(0).toString()), Q_ARG(QVariant, QString())));
    QTRY_COMPARE(heldSpy.count(), 3);
    QCOMPARE(heldSpy.at(2).at(1).toInt(), BrowserController::SaveDownloadAs);
    QCOMPARE(startedSpy.count(), 1);

    const auto chosen = QDir(downloads).filePath(QStringLiteral("install-2.sh"));
    QVERIFY(QMetaObject::invokeMethod(profile.get(), "releaseHeldDownload",
        Q_ARG(QVariant, heldSpy.at(2).at(0).toString()), Q_ARG(QVariant, chosen)));
    QTRY_COMPARE(startedSpy.count(), 2);
    QCOMPARE(heldSpy.count(), 3);
    QTRY_VERIFY(QFileInfo::exists(chosen));
    QVERIFY(QFileInfo::exists(landed));
}

// A JS dialog in an Agent tab is the Agent's: never put in front of the
// reader, reported by `look` while the page waits on it, and answered by a
// `dialog` step. Once no Agent holds the tab, a dialog is the reader's again.
void QtEngineContractTest::qtAgentAnswersThePagesDialogs()
{
    AgentSite site;
    AgentPage page;
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    QVERIFY(page.load(site.url(QStringLiteral("dialogs.html"))));
    QSignalSpy prompts(page.adapter.get(), SIGNAL(browserPromptRequested(QString, QVariant)));
    QTRY_COMPARE(page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Dialogs"));
    const auto look = page.look();
    const auto ask = labelNamed(look, QStringLiteral("Ask"));
    const auto name = labelNamed(look, QStringLiteral("Name"));
    const auto later = labelNamed(look, QStringLiteral("Later"));
    QVERIFY(!ask.isEmpty() && !name.isEmpty() && !later.isEmpty());
    const auto said = [&page] {
        return page.evaluate(QStringLiteral("document.getElementById('said').textContent"));
    };

    // The click that opens it settles, and its look is the dialog.
    const auto asked = page.batch({QStringLiteral("click ") + ask});
    QVERIFY2(asked.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(asked).toJson(QJsonDocument::Compact).constData());
    const auto dialog
        = asked.value(QStringLiteral("look")).toObject().value(QStringLiteral("dialog")).toObject();
    QCOMPARE(dialog.value(QStringLiteral("kind")).toString(), QStringLiteral("confirm"));
    QCOMPARE(dialog.value(QStringLiteral("message")).toString(), QStringLiteral("Delete it?"));
    QCOMPARE(page.look().value(QStringLiteral("dialog")).toObject(), dialog);
    // The page runs nothing until it is answered, and says so.
    QCOMPARE(page.ask(QStringLiteral("eval"), {{QStringLiteral("expression"), QStringLiteral("1")}})
                 .value(QStringLiteral("code"))
                 .toString(),
        QStringLiteral("dialog"));
    const auto blocked = page.batch({QStringLiteral("click ") + name});
    QCOMPARE(blocked.value(QStringLiteral("code")).toString(), QStringLiteral("dialog"));
    QCOMPARE(blocked.value(QStringLiteral("failedStep")).toInt(), 1);

    QVERIFY(page.batch({QStringLiteral("dialog accept")}).value(QStringLiteral("ok")).toBool());
    QCOMPARE(said(), QJsonValue(QStringLiteral("yes")));
    QVERIFY(!page.look().contains(QStringLiteral("dialog")));

    // A prompt takes the text given, or keeps its own; a dismissal refuses.
    QVERIFY(page.batch({QStringLiteral("click ") + name, QStringLiteral("dialog accept 'Ada L'")})
            .value(QStringLiteral("ok"))
            .toBool());
    QCOMPARE(said(), QJsonValue(QStringLiteral("name Ada L")));
    const auto named = page.batch({QStringLiteral("click ") + name});
    QCOMPARE(named.value(QStringLiteral("look"))
                 .toObject()
                 .value(QStringLiteral("dialog"))
                 .toObject()
                 .value(QStringLiteral("defaultText"))
                 .toString(),
        QStringLiteral("Reader"));
    QVERIFY(page.batch({QStringLiteral("dialog accept")}).value(QStringLiteral("ok")).toBool());
    QCOMPARE(said(), QJsonValue(QStringLiteral("name Reader")));
    QVERIFY(page.batch({QStringLiteral("click ") + ask, QStringLiteral("dialog dismiss")})
            .value(QStringLiteral("ok"))
            .toBool());
    QCOMPARE(said(), QJsonValue(QStringLiteral("no")));

    // A dialog a moment after the click is waited for; none at all is said.
    QVERIFY(page.batch({QStringLiteral("click ") + later, QStringLiteral("dialog accept")})
            .value(QStringLiteral("ok"))
            .toBool());
    QTRY_COMPARE(said(), QJsonValue(QStringLiteral("alerted")));
    QCOMPARE(page.batch({QStringLiteral("dialog accept")}, {{QStringLiteral("timeout"), 300}})
                 .value(QStringLiteral("code"))
                 .toString(),
        QStringLiteral("no-dialog"));
    QCOMPARE(prompts.count(), 0);

    // A navigation dismisses the dialog of the document it leaves, which
    // would otherwise hold it back, and the page it arrives at answers the
    // Agent again.
    page.batch({QStringLiteral("click ") + ask});
    QVERIFY(page.look().contains(QStringLiteral("dialog")));
    QVERIFY(
        page.adapter->setProperty("currentUrl", site.url(QStringLiteral("dialogs.html?again"))));
    QTRY_VERIFY(!page.look().contains(QStringLiteral("dialog")));
    QTRY_COMPARE(said(), QJsonValue(QStringLiteral("none")));
    // A label names its element for as long as the document lives.
    const auto askAgain = labelNamed(page.look(), QStringLiteral("Ask"));

    // The Agent lets go with a dialog up: nobody is left to answer, so the
    // page goes on as if it was dismissed.
    page.batch({QStringLiteral("click ") + askAgain});
    QVERIFY(page.adapter->setProperty("agentOwned", false));
    QTRY_COMPARE(said(), QJsonValue(QStringLiteral("no")));
    QCOMPARE(prompts.count(), 0);
    // And the next one is the reader's.
    page.batch({QStringLiteral("click ") + askAgain}, {{QStringLiteral("timeout"), 300}});
    QTRY_COMPARE(prompts.count(), 1);
    QMetaObject::invokeMethod(page.adapter.get(), "respondToBrowserPrompt",
        Q_ARG(QVariant, prompts.at(0).at(0)), Q_ARG(QVariant, true),
        Q_ARG(QVariant, QVariantMap {}));
    QTRY_COMPARE(said(), QJsonValue(QStringLiteral("yes")));
}

// A file chooser in an Agent tab takes the files an `upload` step names and
// nothing else: the reader's dialog is never opened for it, and a chooser the
// Agent did not ask for is refused.
void QtEngineContractTest::qtAgentUploadsOnlyTheFilesItNames()
{
    AgentSite site;
    AgentPage page;
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    QVERIFY(page.load(site.url(QStringLiteral("upload.html"))));
    QSignalSpy choosers(page.adapter.get(), SIGNAL(fileSelectionRequested(QString, QVariant)));
    QTRY_COMPARE(page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Upload"));
    const auto look = page.look();
    const auto report = labelNamed(look, QStringLiteral("Report"));
    const auto photos = labelNamed(look, QStringLiteral("Photos"));
    QVERIFY2(!report.isEmpty() && !photos.isEmpty(),
        QJsonDocument(look).toJson(QJsonDocument::Compact).constData());

    QTemporaryDir files;
    const auto write = [&files](const QString &name, const QByteArray &content) {
        const auto path = QDir(files.path()).filePath(name);
        QFile file(path);
        if (file.open(QIODevice::WriteOnly)) {
            file.write(content);
        }
        return path;
    };
    const auto first = write(QStringLiteral("a.txt"), "hello");
    const auto second = write(QStringLiteral("b.txt"), "hi");
    const auto got = [&page] {
        return page.evaluate(QStringLiteral("document.getElementById('got').textContent"))
            .toString();
    };

    const auto uploaded = page.batch({QStringLiteral("upload ") + report + u' ' + first});
    QVERIFY2(uploaded.value(QStringLiteral("ok")).toBool(),
        QJsonDocument(uploaded).toJson(QJsonDocument::Compact).constData());
    QTRY_COMPARE(got(), QStringLiteral("report: a.txt 5"));

    // Two files for a field that takes one are refused, not cut down.
    const auto two
        = page.batch({QStringLiteral("upload ") + report + u' ' + first + u' ' + second});
    QCOMPARE(two.value(QStringLiteral("code")).toString(), QStringLiteral("refused"));
    QVERIFY(page.batch({QStringLiteral("upload ") + photos + u' ' + first + u' ' + second})
            .value(QStringLiteral("ok"))
            .toBool());
    QTRY_COMPARE(got(), QStringLiteral("photos: a.txt 5, b.txt 2"));

    // A click on the field is not an upload: the chooser it opens is refused.
    QVERIFY(page.batch({QStringLiteral("click ") + report}).value(QStringLiteral("ok")).toBool());
    QTest::qWait(300);
    QCOMPARE(got(), QStringLiteral("photos: a.txt 5, b.txt 2"));
    QCOMPARE(choosers.count(), 0);
}

// A download from an Agent tab lands in the connection's own directory and
// the Agent hears the path; a High-risk file waits for the reader, and lands
// there once they confirm it.
void QtEngineContractTest::qtAgentDownloadsIntoItsOwnDirectory()
{
    AgentSite site;
    AgentPage page;
    QTemporaryDir root;
    const auto readers = root.filePath(QStringLiteral("downloads"));
    const auto agents = root.filePath(QStringLiteral("downloads/Agents/claude"));
    QVERIFY(QDir().mkpath(readers));
    BrowserController controller(
        SpaceStorage(root.filePath(QStringLiteral("data")), QStringLiteral("qt")));
    omaweb::QtHeldDownloads heldDownloads;
    QQmlComponent profileComponent(
        &page.engine, QUrl::fromLocalFile(QStringLiteral(OMAWEB_QT_ENGINE_PROFILE_PATH)));
    const std::unique_ptr<QObject> profile(profileComponent.createWithInitialProperties({
        {QStringLiteral("profilePath"), page.profiles.filePath(QStringLiteral("agent"))},
        {QStringLiteral("privateBrowsing"), false},
        {QStringLiteral("acceptDownloads"), true},
        {QStringLiteral("downloadDirectory"), readers},
        {QStringLiteral("downloadNamespace"), QStringLiteral("space-1")},
        {QStringLiteral("downloads"), QVariant::fromValue<QObject *>(controller.downloads())},
        {QStringLiteral("downloadHolds"), QVariant::fromValue<QObject *>(&heldDownloads)},
    }));
    QVERIFY2(profile, qPrintable(profileComponent.errorString()));
    QSignalSpy held(
        profile.get(), SIGNAL(downloadHeld(QString, int, QString, QUrl, QString, QString)));
    page.adapterProperties.insert(QStringLiteral("sharedProfile"), profile->property("profile"));
    page.adapterProperties.insert(QStringLiteral("agentOwned"), true);
    page.adapterProperties.insert(QStringLiteral("agentDownloadDirectory"), agents);
    QVERIFY(page.load(site.url(QStringLiteral("downloads.html"))));
    QTRY_COMPARE(
        page.look().value(QStringLiteral("title")).toString(), QStringLiteral("Downloads"));
    const auto look = page.look();

    // What the batch and the looks after it report, since a download can be
    // asked for a moment after the click has settled.
    QJsonArray reported;
    const auto collect = [&reported](const QJsonObject &seen) {
        for (const auto &download : seen.value(QStringLiteral("downloads")).toArray()) {
            reported.append(download);
        }
    };
    const auto hear = [&](qsizetype count) {
        return QTest::qWaitFor([&] {
            if (reported.size() < count) {
                collect(page.look());
            }
            return reported.size() >= count;
        });
    };
    const auto click = [&](const QString &name) {
        const auto answer = page.batch({QStringLiteral("click ") + labelNamed(look, name)});
        collect(answer.value(QStringLiteral("look")).toObject());
    };

    click(QStringLiteral("Notes"));
    QVERIFY(hear(1));
    const auto notes = QDir(agents).filePath(QStringLiteral("notes.txt"));
    QCOMPARE(reported.at(0).toObject().value(QStringLiteral("path")).toString(), notes);
    QTRY_VERIFY(QFileInfo(notes).size() > 0);
    click(QStringLiteral("Notes"));
    QVERIFY(hear(2));
    QCOMPARE(reported.at(1).toObject().value(QStringLiteral("path")).toString(),
        QDir(agents).filePath(QStringLiteral("notes (2).txt")));
    // Nothing reached the reader's own downloads.
    QCOMPARE(QDir(readers).entryList(QDir::Files), QStringList {});

    click(QStringLiteral("Installer"));
    QVERIFY(hear(3));
    const auto waiting = reported.at(2).toObject();
    QCOMPARE(waiting.value(QStringLiteral("held")).toBool(), true);
    QCOMPARE(waiting.value(QStringLiteral("risk")).toString(), QStringLiteral("script"));
    QCOMPARE(held.count(), 1);
    QCOMPARE(held.at(0).at(1).toInt(), BrowserController::ConfirmDownload);
    QVERIFY(!QFileInfo::exists(QDir(agents).filePath(QStringLiteral("install.sh"))));

    // The reader confirms it, and it goes where the Agent's downloads go.
    QVERIFY(QMetaObject::invokeMethod(profile.get(), "releaseHeldDownload",
        Q_ARG(QVariant, held.at(0).at(0).toString()), Q_ARG(QVariant, QString())));
    QTRY_VERIFY(QFileInfo::exists(QDir(agents).filePath(QStringLiteral("install.sh"))));
    QVERIFY(hear(4));
    QCOMPARE(reported.at(3).toObject().value(QStringLiteral("path")).toString(),
        QDir(agents).filePath(QStringLiteral("install.sh")));
}
