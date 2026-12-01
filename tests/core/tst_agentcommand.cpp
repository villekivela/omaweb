#include "AgentClient.h"
#include "AgentCommand.h"
#include "DiagnosticOverrides.h"

#include <QDir>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTest>

using omaweb::agentAnswerTimeoutMs;
using omaweb::AgentCommand;
using omaweb::formatAgentAnswer;
using omaweb::isAgentCommand;
using omaweb::isAgentHelpCommand;
using omaweb::misplacedAgentOption;
using omaweb::misplacedAgentOptionMessage;
using omaweb::readAgentCommand;
using omaweb::readAgentHelp;

class AgentCommandTest final : public QObject {
    Q_OBJECT

private slots:
    void tellsAVerbFromAnAddressToOpen();
    void readsEachVerbIntoARequest_data();
    void readsEachVerbIntoARequest();
    void readsOptionsBeforeTheVerbAsAfterIt_data();
    void readsOptionsBeforeTheVerbAsAfterIt();
    void readsTheClientsOptionsBeforeTheVerb();
    void refusesAnAgentOptionThatLeadsNoVerb_data();
    void refusesAnAgentOptionThatLeadsNoVerb();
    void leavesTheBrowsersOwnArgumentsAlone();
    void answersWhatNeedsNoBrowserBeforeOneStarts_data();
    void answersWhatNeedsNoBrowserBeforeOneStarts();
    void readsThePickerAsATabsRequestForEverySpace();
    void refusesAMalformedCommand_data();
    void refusesAMalformedCommand();
    void namesTheConnectionAfterItsParentUnlessTold();
    void namesTheArgumentItDoesNotTake();
    void printsOneLinePerRowForAScript();
    void readsTheStepsOfABatch();
    void printsWhatAPageVerbSaw();
    void readsTheStepsThatAnswerAPage();
    void printsWhatAPageAsksOfTheAgent();
    void waitsForTheReaderToGrantASpace();
    void answersHelpWithTheVerbsAndHowToLaunch_data();
    void answersHelpWithTheVerbsAndHowToLaunch();
    void doesNotTakeAnAddressOrAVerbForHelp();
    void listsTheOptionsOfAVerbFromItsGrammar_data();
    void listsTheOptionsOfAVerbFromItsGrammar();
    void helpsEveryVerbTheCliTakes_data();
    void helpsEveryVerbTheCliTakes();
    void saysWhenHelpIsAskedOfNoVerb();
};

void AgentCommandTest::tellsAVerbFromAnAddressToOpen()
{
    const auto program = QStringLiteral("omaweb");
    QVERIFY(isAgentCommand({program, QStringLiteral("tabs")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("space"), QStringLiteral("new")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("space"), QStringLiteral("work")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("run"), QStringLiteral("toggle-sidebar")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("focus"), QStringLiteral("github")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("commands")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("dev")}));
#ifdef OMAWEB_FILM_HOOKS
    QVERIFY(isAgentCommand({program, QStringLiteral("film-hover"), QStringLiteral("Work")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("film-row"), QStringLiteral("tab-1")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("film-site"), QStringLiteral("button")}));
    QVERIFY(isAgentCommand({program, QStringLiteral("film-omnibar")}));
#else
    // The introductory film's hook is not a verb of a browser built to ship.
    QVERIFY(!isAgentCommand({program, QStringLiteral("film-hover"), QStringLiteral("Work")}));
    QVERIFY(!isAgentCommand({program, QStringLiteral("film-row"), QStringLiteral("tab-1")}));
    QVERIFY(!isAgentCommand({program, QStringLiteral("film-site"), QStringLiteral("button")}));
    QVERIFY(!isAgentCommand({program, QStringLiteral("film-omnibar")}));
#endif
    QVERIFY(!isAgentCommand({program}));
    QVERIFY(!isAgentCommand({program, QStringLiteral("https://example.com/")}));
    QVERIFY(!isAgentCommand({program, QStringLiteral("--version")}));
}

void AgentCommandTest::readsEachVerbIntoARequest_data()
{
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<QJsonObject>("request");
    QTest::addColumn<bool>("json");

    const auto base = [](const QString &verb, QJsonObject fields = {}) {
        fields.insert(QStringLiteral("verb"), verb);
        fields.insert(QStringLiteral("name"), QStringLiteral("claude"));
        return fields;
    };
    QTest::newRow("spaces") << QStringList {QStringLiteral("spaces")}
                            << base(QStringLiteral("spaces")) << false;
    QTest::newRow("report") << QStringList {QStringLiteral("report")}
                            << base(QStringLiteral("report")) << false;
    QTest::newRow("tabs in a space")
        << QStringList {QStringLiteral("tabs"), QStringLiteral("--space"), QStringLiteral("Work"),
               QStringLiteral("--json")}
        << base(QStringLiteral("tabs"), {{QStringLiteral("space"), QStringLiteral("Work")}})
        << true;
    QTest::newRow("every space's tabs")
        << QStringList {QStringLiteral("tabs"), QStringLiteral("--all"), QStringLiteral("--json")}
        << base(QStringLiteral("tabs"), {{QStringLiteral("all"), true}}) << true;
    QTest::newRow("open in a tab") << QStringList {QStringLiteral("open"),
        QStringLiteral("example.com"), QStringLiteral("--tab=t1")}
                                   << base(QStringLiteral("open"),
                                          {{QStringLiteral("url"), QStringLiteral("example.com")},
                                              {QStringLiteral("tab"), QStringLiteral("t1")}})
                                   << false;
    QTest::newRow("open a new tab")
        << QStringList {QStringLiteral("open"), QStringLiteral("--new"),
               QStringLiteral("http://localhost:3000/")}
        << base(QStringLiteral("open"),
               {{QStringLiteral("url"), QStringLiteral("http://localhost:3000/")},
                   {QStringLiteral("new"), true}})
        << false;
    QTest::newRow("close") << QStringList {QStringLiteral("close")} << base(QStringLiteral("close"))
                           << false;
    QTest::newRow("space new with a name")
        << QStringList {QStringLiteral("space"), QStringLiteral("new"), QStringLiteral("Checks")}
        << base(QStringLiteral("space new"), {{QStringLiteral("space"), QStringLiteral("Checks")}})
        << false;
    QTest::newRow("space new temporary")
        << QStringList {QStringLiteral("space"), QStringLiteral("new"),
               QStringLiteral("--temporary")}
        << base(QStringLiteral("space new"), {{QStringLiteral("temporary"), true}}) << false;
    QTest::newRow("space new without one")
        << QStringList {QStringLiteral("space"), QStringLiteral("new")}
        << base(QStringLiteral("space new")) << false;
    QTest::newRow("console") << QStringList {QStringLiteral("console")}
                             << base(QStringLiteral("console")) << false;
    QTest::newRow("console errors since a cursor")
        << QStringList {QStringLiteral("console"), QStringLiteral("--level"),
               QStringLiteral("error"), QStringLiteral("--since=12"), QStringLiteral("--json")}
        << base(QStringLiteral("console"),
               {{QStringLiteral("level"), QStringLiteral("error")}, {QStringLiteral("since"), 12}})
        << true;
    QTest::newRow("network") << QStringList {QStringLiteral("network")}
                             << base(QStringLiteral("network")) << false;
    QTest::newRow("failed requests since a cursor")
        << QStringList {QStringLiteral("network"), QStringLiteral("--failed"),
               QStringLiteral("--since=12"), QStringLiteral("--tab"), QStringLiteral("t1")}
        << base(QStringLiteral("network"),
               {{QStringLiteral("failed"), true}, {QStringLiteral("since"), 12},
                   {QStringLiteral("tab"), QStringLiteral("t1")}})
        << false;
    QTest::newRow("a request's headers")
        << QStringList {QStringLiteral("request"), QStringLiteral("42")}
        << base(QStringLiteral("request"), {{QStringLiteral("id"), 42}}) << false;
    QTest::newRow("a response body to a file")
        << QStringList {QStringLiteral("request"), QStringLiteral("42"), QStringLiteral("--body"),
               QStringLiteral("--output"), QStringLiteral("page.html")}
        << base(QStringLiteral("request"),
               {{QStringLiteral("id"), 42}, {QStringLiteral("body"), true},
                   {QStringLiteral("output"), QStringLiteral("page.html")}})
        << false;
    QTest::newRow("what the page sent")
        << QStringList {QStringLiteral("request"), QStringLiteral("42"), QStringLiteral("--sent"),
               QStringLiteral("--json")}
        << base(QStringLiteral("request"),
               {{QStringLiteral("id"), 42}, {QStringLiteral("sent"), true}})
        << true;
    QTest::newRow("space delete") << QStringList {QStringLiteral("space"), QStringLiteral("delete"),
        QStringLiteral("s1")}
                                  << base(QStringLiteral("space delete"),
                                         {{QStringLiteral("space"), QStringLiteral("s1")}})
                                  << false;
    QTest::newRow("switch space") << QStringList {QStringLiteral("space"), QStringLiteral("work")}
                                  << base(QStringLiteral("space"),
                                         {{QStringLiteral("space"), QStringLiteral("work")}})
                                  << false;
    QTest::newRow("focus a tab by its address")
        << QStringList {QStringLiteral("focus"), QStringLiteral("github.com")}
        << base(QStringLiteral("focus"), {{QStringLiteral("target"), QStringLiteral("github.com")}})
        << false;
    QTest::newRow("focus a tab and raise the window")
        << QStringList {QStringLiteral("focus"), QStringLiteral("--raise"), QStringLiteral("--"),
               QStringLiteral("t1")}
        << base(QStringLiteral("focus"),
               {{QStringLiteral("target"), QStringLiteral("t1")}, {QStringLiteral("raise"), true}})
        << false;
    // `dev` names the folder it runs in, which the browser cannot know.
    const auto here = QDir::currentPath();
    QTest::newRow("dev with an address")
        << QStringList {QStringLiteral("dev"), QStringLiteral("localhost:5173")}
        << base(QStringLiteral("dev"),
               {{QStringLiteral("address"), QStringLiteral("localhost:5173")},
                   {QStringLiteral("directory"), here}})
        << false;
    QTest::newRow("bare dev") << QStringList {QStringLiteral("dev")}
                              << base(QStringLiteral("dev"), {{QStringLiteral("directory"), here}})
                              << false;
    QTest::newRow("dev with the project's agent")
        << QStringList {QStringLiteral("dev"), QStringLiteral("--agent"),
               QStringLiteral("ssh -t devbox \"cd {dir} && claude\"")}
        << base(QStringLiteral("dev"),
               {{QStringLiteral("agent"), QStringLiteral("ssh -t devbox \"cd {dir} && claude\"")},
                   {QStringLiteral("directory"), here}})
        << false;
    QTest::newRow("commands") << QStringList {QStringLiteral("commands"), QStringLiteral("--json")}
                              << base(QStringLiteral("commands")) << true;
    QTest::newRow("run a command")
        << QStringList {QStringLiteral("run"), QStringLiteral("toggle-sidebar")}
        << base(QStringLiteral("run"),
               {{QStringLiteral("command"), QStringLiteral("toggle-sidebar")}})
        << false;
    QTest::newRow("run a command with a position")
        << QStringList {QStringLiteral("run"), QStringLiteral("select-tab"), QStringLiteral("3")}
        << base(QStringLiteral("run"),
               {{QStringLiteral("command"), QStringLiteral("select-tab")},
                   {QStringLiteral("argument"), 3}})
        << false;
    QTest::newRow("run a command on a tab")
        << QStringList {QStringLiteral("run"), QStringLiteral("pop-out-tab"),
               QStringLiteral("a1b2c3")}
        << base(QStringLiteral("run"),
               {{QStringLiteral("command"), QStringLiteral("pop-out-tab")},
                   {QStringLiteral("argument"), QStringLiteral("a1b2c3")}})
        << false;
    QTest::newRow("look at the whole page")
        << QStringList {QStringLiteral("look"), QStringLiteral("--all")}
        << base(QStringLiteral("look"), {{QStringLiteral("all"), true}}) << false;
    QTest::newRow("read a part") << QStringList {QStringLiteral("read"), QStringLiteral("main")}
                                 << base(QStringLiteral("read"),
                                        {{QStringLiteral("selector"), QStringLiteral("main")}})
                                 << false;
    QTest::newRow("shot the whole page of a tab")
        << QStringList {QStringLiteral("shot"), QStringLiteral("--full"), QStringLiteral("--tab"),
               QStringLiteral("t1")}
        << base(QStringLiteral("shot"),
               {{QStringLiteral("full"), true}, {QStringLiteral("tab"), QStringLiteral("t1")}})
        << false;
    QTest::newRow("eval an expression in words")
        << QStringList {QStringLiteral("eval"), QStringLiteral("document.title"),
               QStringLiteral("+"), QStringLiteral("'!'")}
        << base(QStringLiteral("eval"),
               {{QStringLiteral("expression"), QStringLiteral("document.title + '!'")}})
        << false;
    QTest::newRow("eval in the page's own world")
        << QStringList {QStringLiteral("eval"), QStringLiteral("--main-world"),
               QStringLiteral("app.state")}
        << base(QStringLiteral("eval"),
               {{QStringLiteral("expression"), QStringLiteral("app.state")},
                   {QStringLiteral("mainWorld"), true}})
        << false;
    QTest::newRow("eval after the options end")
        << QStringList {QStringLiteral("eval"), QStringLiteral("--json"), QStringLiteral("--"),
               QStringLiteral("--count"), QStringLiteral("--")}
        << base(QStringLiteral("eval"),
               {{QStringLiteral("expression"), QStringLiteral("--count --")}})
        << true;
#ifdef OMAWEB_FILM_HOOKS
    QTest::newRow("film hover") << QStringList {QStringLiteral("film-hover"),
        QStringLiteral("Work"), QStringLiteral("--json")}
                                << base(QStringLiteral("film-hover"),
                                       {{QStringLiteral("space"), QStringLiteral("Work")}})
                                << true;
    QTest::newRow("film hover let go") << QStringList {QStringLiteral("film-hover")}
                                       << base(QStringLiteral("film-hover")) << false;
    QTest::newRow("film row stop")
        << QStringList {QStringLiteral("film-row"), QStringLiteral("tab-1"),
               QStringLiteral("--stop")}
        << base(QStringLiteral("film-row"),
               {{QStringLiteral("tab"), QStringLiteral("tab-1")}, {QStringLiteral("stop"), true}})
        << false;
    QTest::newRow("film row where")
        << QStringList {QStringLiteral("film-row"), QStringLiteral("tab-1"),
               QStringLiteral("--where"), QStringLiteral("--json")}
        << base(QStringLiteral("film-row"),
               {{QStringLiteral("tab"), QStringLiteral("tab-1")}, {QStringLiteral("where"), true}})
        << true;
    QTest::newRow("film row let go")
        << QStringList {QStringLiteral("film-row")} << base(QStringLiteral("film-row")) << false;
    QTest::newRow("film site press") << QStringList {QStringLiteral("film-site"),
        QStringLiteral("button"), QStringLiteral("--press")}
                                     << base(QStringLiteral("film-site"),
                                            {{QStringLiteral("target"), QStringLiteral("button")},
                                                {QStringLiteral("press"), true}})
                                     << false;
    QTest::newRow("film site shown")
        << QStringList {QStringLiteral("film-site"), QStringLiteral("--json")}
        << base(QStringLiteral("film-site")) << true;
    QTest::newRow("film omnibar") << QStringList {QStringLiteral("film-omnibar"),
        QStringLiteral("--json")} << base(QStringLiteral("film-omnibar"))
                                  << true;
#endif
}

void AgentCommandTest::readsEachVerbIntoARequest()
{
    QFETCH(QStringList, arguments);
    QFETCH(QJsonObject, request);
    QFETCH(bool, json);
    arguments.prepend(QStringLiteral("omaweb"));
    const auto command = readAgentCommand(arguments, QStringLiteral("claude"));
    QVERIFY2(command.error.isEmpty(), qPrintable(command.error));
    QCOMPARE(command.request, request);
    QCOMPARE(command.json, json);
}

void AgentCommandTest::readsOptionsBeforeTheVerbAsAfterIt_data()
{
    QTest::addColumn<QStringList>("before");
    QTest::addColumn<QStringList>("after");
    const auto url = QStringLiteral("http://localhost:8561/");
    QTest::newRow("a name") << QStringList {"--name", "x", "open", url}
                            << QStringList {"open", url, "--name", "x"};
    QTest::newRow("a name with its value inline")
        << QStringList {"--name=x", "tabs"} << QStringList {"tabs", "--name=x"};
    QTest::newRow("json and a name before a two-word verb") << QStringList {"--json", "--name", "x",
        "space", "new", "probe"} << QStringList {"space", "new", "probe", "--json", "--name", "x"};
    QTest::newRow("a tab") << QStringList {"--tab", "t", "look"}
                           << QStringList {"look", "--tab", "t"};
    QTest::newRow("a space and a flag") << QStringList {"--space", "work", "--all", "tabs"}
                                        << QStringList {"tabs", "--space", "work", "--all"};
    QTest::newRow("options on both sides") << QStringList {"--tab", "t", "do", "--settle", "5",
        "click 3"} << QStringList {"do", "--tab", "t", "--settle", "5", "click 3"};
    QTest::newRow("a flag before the verb") << QStringList {"--temporary", "space", "new"}
                                            << QStringList {"space", "new", "--temporary"};
    QTest::newRow("a badly valued option") << QStringList {"--settle", "soon", "do", "click 3"}
                                           << QStringList {"do", "--settle", "soon", "click 3"};
    QTest::newRow("an option the verb does not take")
        << QStringList {"--tab", "t", "spaces"} << QStringList {"spaces", "--tab", "t"};
    QTest::newRow("the picker with json")
        << QStringList {"--json", "--pick", "tabs"} << QStringList {"tabs", "--pick", "--json"};
}

// The options a verb takes, the values they take and the errors they give are the same wherever
// they stand (#683).
void AgentCommandTest::readsOptionsBeforeTheVerbAsAfterIt()
{
    QFETCH(QStringList, before);
    QFETCH(QStringList, after);
    const auto program = QStringLiteral("omaweb");

    QVERIFY(isAgentCommand(QStringList {program} + before));
    const auto early = readAgentCommand(QStringList {program} + before, QStringLiteral("claude"));
    const auto late = readAgentCommand(QStringList {program} + after, QStringLiteral("claude"));

    QCOMPARE(early.error, late.error);
    QCOMPARE(early.request, late.request);
    QCOMPARE(early.json, late.json);
    QCOMPARE(early.pick, late.pick);
}

void AgentCommandTest::readsTheClientsOptionsBeforeTheVerb()
{
    const auto command = readAgentCommand(
        {QStringLiteral("omaweb"), QStringLiteral("--name"), QStringLiteral("p561"),
            QStringLiteral("open"), QStringLiteral("http://localhost:8561/")},
        QStringLiteral("claude"));
    QCOMPARE(command.error, QString());
    QCOMPARE(command.request,
        (QJsonObject {{QStringLiteral("verb"), QStringLiteral("open")},
            {QStringLiteral("url"), QStringLiteral("http://localhost:8561/")},
            {QStringLiteral("name"), QStringLiteral("p561")}}));

    const auto tab = readAgentCommand({QStringLiteral("omaweb"), QStringLiteral("--tab"),
                                          QStringLiteral("t"), QStringLiteral("look")},
        QStringLiteral("claude"));
    QCOMPARE(tab.error, QString());
    QCOMPARE(tab.request,
        (QJsonObject {{QStringLiteral("verb"), QStringLiteral("look")},
            {QStringLiteral("tab"), QStringLiteral("t")},
            {QStringLiteral("name"), QStringLiteral("claude")}}));
}

void AgentCommandTest::refusesAnAgentOptionThatLeadsNoVerb_data()
{
    QTest::addColumn<QStringList>("arguments");
    QTest::addColumn<QString>("option");
    const auto url = QStringLiteral("https://example.com");
    QTest::newRow("json and an address") << QStringList {"--json", url} << "--json";
    QTest::newRow("a name and an address") << QStringList {"--name", "x", url} << "--name";
    QTest::newRow("a name alone") << QStringList {"--name", "x"} << "--name";
    QTest::newRow("json alone") << QStringList {"--json"} << "--json";
    QTest::newRow("a name without its value") << QStringList {"--name"} << "--name";
    QTest::newRow("a tab and a launch") << QStringList {"--tab=t"} << "--tab=t";
    QTest::newRow("a verb's flag") << QStringList {"--all", url} << "--all";
}

void AgentCommandTest::refusesAnAgentOptionThatLeadsNoVerb()
{
    QFETCH(QStringList, arguments);
    QFETCH(QString, option);
    arguments.prepend(QStringLiteral("omaweb"));

    QVERIFY(!isAgentCommand(arguments));
    QCOMPARE(misplacedAgentOption(arguments), option);
    const auto message = misplacedAgentOptionMessage(option);
    QVERIFY(message.contains(option));
    QVERIFY(message.contains(QStringLiteral("Agent verb")));
    // An example would put a verb where a valued option reads it as its value.
    QVERIFY2(!message.contains(QStringLiteral("spaces")), qPrintable(message));
}

// What is no Agent option is the browser's, and still launches it.
void AgentCommandTest::leavesTheBrowsersOwnArgumentsAlone()
{
    const auto program = QStringLiteral("omaweb");
    for (const auto &arguments : QList<QStringList> {
             {program},
             {program, QStringLiteral("--version")},
             {program, QStringLiteral("--validate-qml")},
             {program, QStringLiteral("--remote-debugging=9222"), QStringLiteral("--version")},
             {program, QStringLiteral("https://example.com/")},
             {program, QStringLiteral("mcp")},
         }) {
        QVERIFY2(misplacedAgentOption(arguments).isEmpty(), qPrintable(arguments.join(u' ')));
    }
    // An option ahead of a verb, or of `mcp`, has somewhere to go.
    QVERIFY(misplacedAgentOption({program, QStringLiteral("--json"), QStringLiteral("tabs")})
            .isEmpty());
    QVERIFY(misplacedAgentOption(
        {program, QStringLiteral("--name"), QStringLiteral("x"), QStringLiteral("mcp")})
            .isEmpty());
}

// The picker is the CLI's own: what goes over the socket is the list of every Space's tabs, and
// the choice is made here.
void AgentCommandTest::readsThePickerAsATabsRequestForEverySpace()
{
    const auto command = readAgentCommand(
        {QStringLiteral("omaweb"), QStringLiteral("tabs"), QStringLiteral("--pick"),
            QStringLiteral("--name"), QStringLiteral("hypr")},
        QStringLiteral("fish"));

    QCOMPARE(command.error, QString());
    QVERIFY(command.pick);
    QCOMPARE(command.request,
        (QJsonObject {{QStringLiteral("verb"), QStringLiteral("tabs")},
            {QStringLiteral("all"), true}, {QStringLiteral("name"), QStringLiteral("hypr")}}));
    QVERIFY(
        !readAgentCommand({QStringLiteral("omaweb"), QStringLiteral("tabs")}, QStringLiteral("x"))
            .pick);
}

void AgentCommandTest::refusesAMalformedCommand_data()
{
    QTest::addColumn<QStringList>("arguments");
    QTest::newRow("open without an address") << QStringList {QStringLiteral("open")};
    QTest::newRow("an option without its value")
        << QStringList {QStringLiteral("tabs"), QStringLiteral("--space")};
    QTest::newRow("an unknown option")
        << QStringList {QStringLiteral("spaces"), QStringLiteral("--all")};
    QTest::newRow("space without a space") << QStringList {QStringLiteral("space")};
    QTest::newRow("space with two")
        << QStringList {QStringLiteral("space"), QStringLiteral("Work"), QStringLiteral("Home")};
    QTest::newRow("focus without a tab") << QStringList {QStringLiteral("focus")};
    QTest::newRow("dev with two addresses") << QStringList {
        QStringLiteral("dev"), QStringLiteral("localhost:5173"), QStringLiteral("localhost:3000")};
    QTest::newRow("dev with an agent and no command")
        << QStringList {QStringLiteral("dev"), QStringLiteral("--agent")};
    QTest::newRow("the picker beside a space") << QStringList {QStringLiteral("tabs"),
        QStringLiteral("--pick"), QStringLiteral("--space"), QStringLiteral("work")};
    QTest::newRow("the picker beside json")
        << QStringList {QStringLiteral("tabs"), QStringLiteral("--pick"), QStringLiteral("--json")};
    QTest::newRow("the picker on another verb")
        << QStringList {QStringLiteral("spaces"), QStringLiteral("--pick")};
    QTest::newRow("commands takes no argument")
        << QStringList {QStringLiteral("commands"), QStringLiteral("tabs")};
    QTest::newRow("run without a command") << QStringList {QStringLiteral("run")};
    QTest::newRow("a position that is not a number") << QStringList {
        QStringLiteral("run"), QStringLiteral("select-tab"), QStringLiteral("first")};
    QTest::newRow("run with two arguments") << QStringList {QStringLiteral("run"),
        QStringLiteral("select-tab"), QStringLiteral("1"), QStringLiteral("2")};
    QTest::newRow("space delete without a space")
        << QStringList {QStringLiteral("space"), QStringLiteral("delete")};
    QTest::newRow("a level that is not one") << QStringList {
        QStringLiteral("console"), QStringLiteral("--level"), QStringLiteral("loud")};
    QTest::newRow("an empty level")
        << QStringList {QStringLiteral("console"), QStringLiteral("--level=")};
    QTest::newRow("a cursor that is not one") << QStringList {
        QStringLiteral("console"), QStringLiteral("--since"), QStringLiteral("soon")};
    QTest::newRow("console takes no argument")
        << QStringList {QStringLiteral("console"), QStringLiteral("errors")};
    QTest::newRow("network takes no argument")
        << QStringList {QStringLiteral("network"), QStringLiteral("failed")};
    QTest::newRow("a network cursor that is not one") << QStringList {
        QStringLiteral("network"), QStringLiteral("--since"), QStringLiteral("soon")};
    QTest::newRow("request without an id") << QStringList {QStringLiteral("request")};
    QTest::newRow("an id that is not one")
        << QStringList {QStringLiteral("request"), QStringLiteral("first")};
    QTest::newRow("an id of nothing")
        << QStringList {QStringLiteral("request"), QStringLiteral("0")};
    QTest::newRow("two ids") << QStringList {
        QStringLiteral("request"), QStringLiteral("1"), QStringLiteral("2")};
    QTest::newRow("an output without a body") << QStringList {QStringLiteral("request"),
        QStringLiteral("1"), QStringLiteral("--output"), QStringLiteral("a.txt")};
    QTest::newRow("two addresses") << QStringList {
        QStringLiteral("open"), QStringLiteral("a.example"), QStringLiteral("b.example")};
    QTest::newRow("do without a step") << QStringList {QStringLiteral("do")};
    QTest::newRow("a step that is not one")
        << QStringList {QStringLiteral("do"), QStringLiteral("dance 3")};
    QTest::newRow("click without a label")
        << QStringList {QStringLiteral("do"), QStringLiteral("click")};
    QTest::newRow("a quote left open")
        << QStringList {QStringLiteral("do"), QStringLiteral("fill 3 \"half")};
    QTest::newRow("wait for nothing")
        << QStringList {QStringLiteral("do"), QStringLiteral("wait 3")};
    QTest::newRow("a settle that is not a number") << QStringList {QStringLiteral("do"),
        QStringLiteral("back"), QStringLiteral("--settle"), QStringLiteral("soon")};
    // As `omaweb mcp` refuses them: a wait is never shorter than none.
    QTest::newRow("a settle before now") << QStringList {
        QStringLiteral("do"), QStringLiteral("back"), QStringLiteral("--settle=-5")};
    QTest::newRow("a timeout before now") << QStringList {QStringLiteral("do"),
        QStringLiteral("back"), QStringLiteral("--timeout"), QStringLiteral("-1")};
    QTest::newRow("eval of nothing") << QStringList {QStringLiteral("eval")};
    QTest::newRow("look at one part")
        << QStringList {QStringLiteral("look"), QStringLiteral("main")};
}

void AgentCommandTest::refusesAMalformedCommand()
{
    QFETCH(QStringList, arguments);
    arguments.prepend(QStringLiteral("omaweb"));
    QVERIFY(!readAgentCommand(arguments, QStringLiteral("claude")).error.isEmpty());
}

void AgentCommandTest::namesTheArgumentItDoesNotTake()
{
    const auto command = readAgentCommand(
        {QStringLiteral("omaweb"), QStringLiteral("space"), QStringLiteral("new"),
            QStringLiteral("Checks"), QStringLiteral("Extra")},
        QStringLiteral("claude"));
    QCOMPARE(command.error, QStringLiteral("`space new` takes no argument Extra."));
}

void AgentCommandTest::namesTheConnectionAfterItsParentUnlessTold()
{
    const auto told = readAgentCommand({QStringLiteral("omaweb"), QStringLiteral("spaces"),
                                           QStringLiteral("--name"), QStringLiteral("checker")},
        QStringLiteral("zsh"));
    QCOMPARE(told.request.value(QStringLiteral("name")).toString(), QStringLiteral("checker"));
    const auto untold
        = readAgentCommand({QStringLiteral("omaweb"), QStringLiteral("spaces")}, QString {});
    QVERIFY(!untold.request.value(QStringLiteral("name")).toString().isEmpty());
}

void AgentCommandTest::printsOneLinePerRowForAScript()
{
    const QJsonObject spaces {
        {QStringLiteral("ok"), true},
        {QStringLiteral("spaces"),
            QJsonArray {
                QJsonObject {{QStringLiteral("id"), QStringLiteral("s1")},
                    {QStringLiteral("name"), QStringLiteral("Personal")},
                    {QStringLiteral("onShow"), true}, {QStringLiteral("agent"), false}},
                QJsonObject {{QStringLiteral("id"), QStringLiteral("s2")},
                    {QStringLiteral("name"), QStringLiteral("Agent")},
                    {QStringLiteral("onShow"), false}, {QStringLiteral("agent"), true}},
            }},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("spaces"), spaces),
        QStringLiteral("s1\tPersonal\ton-show\ns2\tAgent\tagent\n"));

    const QJsonObject tabs {
        {QStringLiteral("ok"), true},
        {QStringLiteral("tabs"),
            QJsonArray {QJsonObject {{QStringLiteral("id"), QStringLiteral("t1")},
                {QStringLiteral("url"), QStringLiteral("https://example.com/")},
                {QStringLiteral("title"), QStringLiteral("Example")},
                {QStringLiteral("pinned"), false}, {QStringLiteral("current"), true}}}},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("tabs"), tabs),
        QStringLiteral("t1\thttps://example.com/\tExample\tcurrent\n"));

    // A tab's zoom and the Page scale beneath it are two values, and each is
    // named only where it enlarges anything.
    const QJsonObject zoomed {
        {QStringLiteral("ok"), true},
        {QStringLiteral("pageScale"), 1.3636},
        {QStringLiteral("tabs"),
            QJsonArray {QJsonObject {{QStringLiteral("id"), QStringLiteral("t1")},
                            {QStringLiteral("url"), QStringLiteral("https://example.com/")},
                            {QStringLiteral("title"), QStringLiteral("Example")},
                            {QStringLiteral("zoom"), 1.25}, {QStringLiteral("current"), true}},
                QJsonObject {{QStringLiteral("id"), QStringLiteral("t2")},
                    {QStringLiteral("url"), QStringLiteral("https://example.org/")},
                    {QStringLiteral("title"), QStringLiteral("Other")},
                    {QStringLiteral("zoom"), 1.0}}}},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("tabs"), zoomed),
        QStringLiteral("t1\thttps://example.com/\tExample\tcurrent,zoom 125%,page scale 136%\n"
                       "t2\thttps://example.org/\tOther\tpage scale 136%\n"));

    const QJsonObject commands {
        {QStringLiteral("ok"), true},
        {QStringLiteral("commands"),
            QJsonArray {QJsonObject {{QStringLiteral("command"), QStringLiteral("toggle-sidebar")},
                {QStringLiteral("title"), QStringLiteral("Hide or show the sidebar")},
                {QStringLiteral("group"), QStringLiteral("interface")}}}},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("commands"), commands),
        QStringLiteral("toggle-sidebar\tHide or show the sidebar\n"));
    QCOMPARE(formatAgentAnswer(QStringLiteral("run"), {{QStringLiteral("ok"), true}}), QString());
    QCOMPARE(formatAgentAnswer(QStringLiteral("report"),
                 {{QStringLiteral("ok"), true},
                     {QStringLiteral("report"), QStringLiteral("Versions\n- Omaweb 0.17.0\n")}}),
        QStringLiteral("Versions\n- Omaweb 0.17.0\n"));
    QCOMPARE(formatAgentAnswer(QStringLiteral("focus"),
                 {{QStringLiteral("ok"), true}, {QStringLiteral("tab"), QStringLiteral("t1")}}),
        QStringLiteral("t1\n"));

    // `dev` says which Space it opened and the address it is showing there.
    QCOMPARE(formatAgentAnswer(QStringLiteral("dev"),
                 {{QStringLiteral("ok"), true}, {QStringLiteral("space"), QStringLiteral("s1")},
                     {QStringLiteral("spaceName"), QStringLiteral("shop")},
                     {QStringLiteral("directory"), QStringLiteral("/home/reader/shop")},
                     {QStringLiteral("address"), QStringLiteral("http://localhost:5173")}}),
        QStringLiteral("shop\thttp://localhost:5173\n"));

    const QJsonObject opened {{QStringLiteral("ok"), true},
        {QStringLiteral("tab"), QJsonObject {{QStringLiteral("id"), QStringLiteral("t2")}}}};
    QCOMPARE(formatAgentAnswer(QStringLiteral("open"), opened), QStringLiteral("t2\n"));

    const QJsonObject console {
        {QStringLiteral("ok"), true},
        {QStringLiteral("messages"),
            QJsonArray {
                QJsonObject {{QStringLiteral("level"), QStringLiteral("error")},
                    {QStringLiteral("message"), QStringLiteral("boom\nat app.js\r\tcol 3")},
                    {QStringLiteral("source"), QStringLiteral("http://localhost/app.js")},
                    {QStringLiteral("line"), 42}},
                QJsonObject {{QStringLiteral("level"), QStringLiteral("info")},
                    {QStringLiteral("message"), QStringLiteral("hi")},
                    {QStringLiteral("source"), QString {}}, {QStringLiteral("line"), 0}},
            }},
        {QStringLiteral("cursor"), 17},
        {QStringLiteral("truncated"), true},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("console"), console),
        QStringLiteral("truncated\tolder messages were dropped before this call\n"
                       "error\thttp://localhost/app.js:42\tboom\\nat app.js\\r\\tcol 3\n"
                       "info\t\thi\n"
                       "cursor\t17\n"));

    // One request to a line: id, method, status or why it failed, type,
    // address and size.
    const QJsonObject network {
        {QStringLiteral("ok"), true},
        {QStringLiteral("requests"),
            QJsonArray {
                QJsonObject {{QStringLiteral("id"), 3},
                    {QStringLiteral("method"), QStringLiteral("GET")},
                    {QStringLiteral("status"), 200}, {QStringLiteral("failure"), QString {}},
                    {QStringLiteral("type"), QStringLiteral("Document")},
                    {QStringLiteral("url"), QStringLiteral("http://localhost:3000/")},
                    {QStringLiteral("size"), 5120}},
                QJsonObject {{QStringLiteral("id"), 4},
                    {QStringLiteral("method"), QStringLiteral("POST")},
                    {QStringLiteral("status"), 0},
                    {QStringLiteral("failure"), QStringLiteral("net::ERR_CONNECTION_REFUSED")},
                    {QStringLiteral("type"), QStringLiteral("Fetch")},
                    {QStringLiteral("url"), QStringLiteral("http://localhost:4000/api")},
                    {QStringLiteral("size"), -1}},
                QJsonObject {{QStringLiteral("id"), 5},
                    {QStringLiteral("method"), QStringLiteral("GET")},
                    {QStringLiteral("status"), 0}, {QStringLiteral("failure"), QString {}},
                    {QStringLiteral("type"), QStringLiteral("Image")},
                    {QStringLiteral("url"), QStringLiteral("http://localhost:3000/a\tb.png")},
                    {QStringLiteral("size"), -1}},
            }},
        {QStringLiteral("cursor"), 5},
        {QStringLiteral("truncated"), true},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("network"), network),
        QStringLiteral("truncated\tolder requests were dropped before this call\n"
                       "3\tGET\t200\tDocument\thttp://localhost:3000/\t5120\n"
                       "4\tPOST\tnet::ERR_CONNECTION_REFUSED\tFetch\thttp://localhost:4000/api\t-\n"
                       "5\tGET\tpending\tImage\thttp://localhost:3000/a%09b.png\t-\n"
                       "cursor\t5\n"));

    // A request's headers, a line each, under the line `network` gave it.
    const QJsonObject request {
        {QStringLiteral("ok"), true},
        {QStringLiteral("request"),
            QJsonObject {{QStringLiteral("id"), 3},
                {QStringLiteral("method"), QStringLiteral("GET")}, {QStringLiteral("status"), 200},
                {QStringLiteral("statusText"), QStringLiteral("OK")},
                {QStringLiteral("failure"), QString {}},
                {QStringLiteral("type"), QStringLiteral("Document")},
                {QStringLiteral("url"), QStringLiteral("http://localhost:3000/")},
                {QStringLiteral("size"), 5120}, {QStringLiteral("sentBody"), false},
                {QStringLiteral("requestHeaders"),
                    QJsonArray {QJsonArray {
                        QStringLiteral("Cookie"), QStringLiteral("<redacted, 3 values>")}}},
                {QStringLiteral("responseHeaders"),
                    QJsonArray {
                        QJsonArray {QStringLiteral("Set-Cookie"), QStringLiteral("a=1\nb=2")},
                        QJsonArray {
                            QStringLiteral("Content-Type"), QStringLiteral("text/html")}}}}},
        {QStringLiteral("redacted"), true},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("request"), request),
        QStringLiteral("3\tGET\t200\tDocument\thttp://localhost:3000/\t5120\n"
                       "request\n"
                       "  Cookie: <redacted, 3 values>\n"
                       "response 200 OK\n"
                       "  Set-Cookie: a=1\n"
                       "  Set-Cookie: b=2\n"
                       "  Content-Type: text/html\n"));

    // A body is a file, and the answer says where and whether it was cut.
    QCOMPARE(
        formatAgentAnswer(QStringLiteral("request"),
            {{QStringLiteral("ok"), true}, {QStringLiteral("path"), QStringLiteral("/d/r.body")},
                {QStringLiteral("bytes"), 10000000}, {QStringLiteral("size"), 12000000},
                {QStringLiteral("cut"), true}}),
        QStringLiteral(
            "/d/r.body\ncut\tthe body is 12000000 bytes, and the first 10000000 were written\n"));
    QCOMPARE(
        formatAgentAnswer(QStringLiteral("request"),
            {{QStringLiteral("ok"), true}, {QStringLiteral("path"), QStringLiteral("/d/r.body")},
                {QStringLiteral("bytes"), 7}, {QStringLiteral("size"), 7},
                {QStringLiteral("cut"), false}}),
        QStringLiteral("/d/r.body\n"));
}

// Each argument is a step, or several separated by `;`, and a quoted run is
// one word with its spacing kept.
void AgentCommandTest::readsTheStepsOfABatch()
{
    const auto command = readAgentCommand(
        {QStringLiteral("omaweb"), QStringLiteral("do"), QStringLiteral("click 3"),
            QStringLiteral("fill 5 \"two  words\"; press Control+a"),
            QStringLiteral("select 7 New Zealand"),
            QStringLiteral("scroll down; back; wait text 'Thank you'; wait url /done"),
            QStringLiteral("fill 9 ''"), QStringLiteral("--settle"), QStringLiteral("500"),
            QStringLiteral("--timeout=2000")},
        QStringLiteral("claude"));
    QVERIFY2(command.error.isEmpty(), qPrintable(command.error));
    const auto step = [](QJsonObject fields) { return fields; };
    const QJsonArray expected {
        step({{QStringLiteral("action"), QStringLiteral("click")},
            {QStringLiteral("target"), QStringLiteral("3")}}),
        step({{QStringLiteral("action"), QStringLiteral("fill")},
            {QStringLiteral("target"), QStringLiteral("5")},
            {QStringLiteral("text"), QStringLiteral("two  words")}}),
        step({{QStringLiteral("action"), QStringLiteral("press")},
            {QStringLiteral("key"), QStringLiteral("Control+a")}}),
        step({{QStringLiteral("action"), QStringLiteral("select")},
            {QStringLiteral("target"), QStringLiteral("7")},
            {QStringLiteral("text"), QStringLiteral("New Zealand")}}),
        step({{QStringLiteral("action"), QStringLiteral("scroll")},
            {QStringLiteral("target"), QStringLiteral("down")}}),
        step({{QStringLiteral("action"), QStringLiteral("back")}}),
        step({{QStringLiteral("action"), QStringLiteral("wait")},
            {QStringLiteral("text"), QStringLiteral("Thank you")}}),
        step({{QStringLiteral("action"), QStringLiteral("wait")},
            {QStringLiteral("url"), QStringLiteral("/done")}}),
        step({{QStringLiteral("action"), QStringLiteral("fill")},
            {QStringLiteral("target"), QStringLiteral("9")}, {QStringLiteral("text"), QString()}}),
    };
    QCOMPARE(command.request.value(QStringLiteral("steps")).toArray(), expected);
    QCOMPARE(command.request.value(QStringLiteral("settle")).toInt(), 500);
    QCOMPARE(command.request.value(QStringLiteral("timeout")).toInt(), 2000);

    // A screenshot's file is named as given. The browser writes it in its own
    // directory, and refuses a name that is a path.
    const auto shot = readAgentCommand({QStringLiteral("omaweb"), QStringLiteral("shot"),
                                           QStringLiteral("--output"), QStringLiteral("page.png")},
        QStringLiteral("claude"));
    QCOMPARE(shot.request.value(QStringLiteral("output")).toString(), QStringLiteral("page.png"));
}

void AgentCommandTest::printsWhatAPageVerbSaw()
{
    const QJsonObject look {
        {QStringLiteral("title"), QStringLiteral("Sign up")},
        {QStringLiteral("url"), QStringLiteral("http://localhost:3000/join")},
        {QStringLiteral("outline"), QStringLiteral("# Join us")},
        {QStringLiteral("targets"),
            QJsonArray {
                QJsonObject {{QStringLiteral("label"), QStringLiteral("1")},
                    {QStringLiteral("kind"), QStringLiteral("email")},
                    {QStringLiteral("name"), QStringLiteral("Email")},
                    {QStringLiteral("value"), QStringLiteral("a@b.example")}},
                QJsonObject {{QStringLiteral("label"), QStringLiteral("2")},
                    {QStringLiteral("kind"), QStringLiteral("checkbox")},
                    {QStringLiteral("name"), QStringLiteral("Terms")},
                    {QStringLiteral("checked"), true}},
            }},
        {QStringLiteral("above"), 0},
        {QStringLiteral("below"), 41},
    };
    const auto seen = QStringLiteral("Sign up\nhttp://localhost:3000/join\n\n# Join us\n\n"
                                     "[1] email \"Email\" = \"a@b.example\"\n"
                                     "[2] checkbox \"Terms\" (checked)\n41 more below\n");
    QCOMPARE(formatAgentAnswer(QStringLiteral("look"),
                 {{QStringLiteral("ok"), true}, {QStringLiteral("look"), look}}),
        seen);

    const QJsonObject batch {
        {QStringLiteral("ok"), false},
        {QStringLiteral("steps"),
            QJsonArray {QJsonObject {{QStringLiteral("step"), QStringLiteral("click 2")},
                            {QStringLiteral("ok"), true}, {QStringLiteral("settled"), true}},
                QJsonObject {{QStringLiteral("step"), QStringLiteral("click 9")},
                    {QStringLiteral("ok"), false},
                    {QStringLiteral("error"),
                        QStringLiteral("Label 9 names an element that has gone.")}}}},
        {QStringLiteral("look"), look},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("do"), batch),
        QStringLiteral("ok click 2\nfailed click 9: Label 9 names an element that has gone.\n\n")
            + seen);

    QCOMPARE(formatAgentAnswer(QStringLiteral("eval"),
                 {{QStringLiteral("ok"), true},
                     {QStringLiteral("value"), QJsonObject {{QStringLiteral("n"), 1}}}}),
        QStringLiteral("{\"n\":1}\n"));
    QCOMPARE(formatAgentAnswer(QStringLiteral("eval"),
                 {{QStringLiteral("ok"), true}, {QStringLiteral("value"), 42}}),
        QStringLiteral("42\n"));
}

// A dialog is answered and a file chooser given files by steps of their own.
// An upload's paths are the Agent's, so one relative to where it runs is made
// whole before it leaves.
void AgentCommandTest::readsTheStepsThatAnswerAPage()
{
    const auto command = readAgentCommand(
        {QStringLiteral("omaweb"), QStringLiteral("do"), QStringLiteral("dialog accept"),
            QStringLiteral("dialog accept 'New York'; dialog dismiss"),
            QStringLiteral("upload 4 report.pdf /tmp/photo.jpg")},
        QStringLiteral("claude"));
    QVERIFY2(command.error.isEmpty(), qPrintable(command.error));
    const QJsonArray expected {
        QJsonObject {{QStringLiteral("action"), QStringLiteral("dialog")},
            {QStringLiteral("answer"), QStringLiteral("accept")}},
        QJsonObject {{QStringLiteral("action"), QStringLiteral("dialog")},
            {QStringLiteral("answer"), QStringLiteral("accept")},
            {QStringLiteral("text"), QStringLiteral("New York")}},
        QJsonObject {{QStringLiteral("action"), QStringLiteral("dialog")},
            {QStringLiteral("answer"), QStringLiteral("dismiss")}},
        QJsonObject {{QStringLiteral("action"), QStringLiteral("upload")},
            {QStringLiteral("target"), QStringLiteral("4")},
            {QStringLiteral("files"),
                QJsonArray {QDir::current().absoluteFilePath(QStringLiteral("report.pdf")),
                    QStringLiteral("/tmp/photo.jpg")}}},
    };
    QCOMPARE(command.request.value(QStringLiteral("steps")).toArray(), expected);

    for (const auto &malformed : {QStringLiteral("dialog"), QStringLiteral("dialog maybe"),
             QStringLiteral("dialog dismiss now"), QStringLiteral("upload 4")}) {
        const auto refused = readAgentCommand(
            {QStringLiteral("omaweb"), QStringLiteral("do"), malformed}, QStringLiteral("claude"));
        QVERIFY2(!refused.error.isEmpty(), qPrintable(malformed));
    }
}

void AgentCommandTest::printsWhatAPageAsksOfTheAgent()
{
    const QJsonObject stopped {
        {QStringLiteral("title"), QStringLiteral("Shop")},
        {QStringLiteral("url"), QStringLiteral("https://shop.example/")},
        {QStringLiteral("dialog"),
            QJsonObject {{QStringLiteral("kind"), QStringLiteral("prompt")},
                {QStringLiteral("message"), QStringLiteral("Your city?")},
                {QStringLiteral("defaultText"), QStringLiteral("Oulu")}}},
        {QStringLiteral("downloads"),
            QJsonArray {QJsonObject {{QStringLiteral("path"), QStringLiteral("/d/Agents/c/a.pdf")},
                            {QStringLiteral("state"), QStringLiteral("completed")}},
                QJsonObject {{QStringLiteral("held"), true},
                    {QStringLiteral("fileName"), QStringLiteral("setup.sh")},
                    {QStringLiteral("risk"), QStringLiteral("script")}}}},
    };
    const QJsonObject batch {
        {QStringLiteral("ok"), true},
        {QStringLiteral("steps"),
            QJsonArray {QJsonObject {{QStringLiteral("step"), QStringLiteral("click 2")},
                {QStringLiteral("ok"), true}, {QStringLiteral("settled"), true}}}},
        {QStringLiteral("opened"), QJsonArray {QStringLiteral("window-1")}},
        {QStringLiteral("look"), stopped},
    };
    QCOMPARE(formatAgentAnswer(QStringLiteral("do"), batch),
        QStringLiteral("ok click 2\nOpened window-1\n\nShop\nhttps://shop.example/\n\n"
                       "Dialog (prompt) \"Your city?\" = \"Oulu\"\n"
                       "The page waits for `dialog accept` or `dialog dismiss`.\n"
                       "Download completed: /d/Agents/c/a.pdf\n"
                       "Download held for the reader: setup.sh (script)\n"));

    const QJsonObject tabs {{QStringLiteral("ok"), true},
        {QStringLiteral("tabs"),
            QJsonArray {QJsonObject {{QStringLiteral("id"), QStringLiteral("window-1")},
                {QStringLiteral("window"), true},
                {QStringLiteral("opener"), QStringLiteral("t2")}}}}};
    QCOMPARE(formatAgentAnswer(QStringLiteral("tabs"), tabs),
        QStringLiteral("window-1\t\t\twindow of t2\n"));
}

// A verb that can reach one of the reader's Spaces may wait a minute for the
// reader's grant before the page is asked, and the CLI waits that long too,
// so the browser's answer is the one heard. A browser command never waits.
void AgentCommandTest::waitsForTheReaderToGrantASpace()
{
    const auto wait = [](const QString &verb) {
        return agentAnswerTimeoutMs({{QStringLiteral("verb"), verb}});
    };
    for (const auto &verb : {QStringLiteral("look"), QStringLiteral("read"), QStringLiteral("shot"),
             QStringLiteral("eval"), QStringLiteral("console"), QStringLiteral("network"),
             QStringLiteral("request")}) {
        QVERIFY2(wait(verb) >= 60000 + 10000, qPrintable(verb));
    }
    QVERIFY(agentAnswerTimeoutMs({{QStringLiteral("verb"), QStringLiteral("do")},
                {QStringLiteral("steps"), QJsonArray {QJsonObject {}}}})
        > 60000 + 65000);
    QVERIFY(wait(QStringLiteral("look")) > 60000 + 60000);
    QCOMPARE(wait(QStringLiteral("tabs")), 10000);
}

void AgentCommandTest::answersHelpWithTheVerbsAndHowToLaunch_data()
{
    QTest::addColumn<QStringList>("arguments");
    QTest::newRow("help") << QStringList {QStringLiteral("omaweb"), QStringLiteral("help")};
    QTest::newRow("--help") << QStringList {QStringLiteral("omaweb"), QStringLiteral("--help")};
    QTest::newRow("-h") << QStringList {QStringLiteral("omaweb"), QStringLiteral("-h")};
}

void AgentCommandTest::answersHelpWithTheVerbsAndHowToLaunch()
{
    QFETCH(QStringList, arguments);
    QVERIFY(isAgentHelpCommand(arguments));
    // Help is not a verb, so no socket is reached for it.
    QVERIFY(!isAgentCommand(arguments));
    const auto help = readAgentHelp(arguments);
    QCOMPARE(help.status, 0);
    // Every verb the parser takes has its line, so a new one cannot ship unlisted.
    for (const auto &verb : omaweb::agentVerbNames()) {
        QVERIFY2(help.text.contains(QRegularExpression(
                     QStringLiteral("^  %1 ").arg(verb), QRegularExpression::MultilineOption)),
            qPrintable(verb));
    }
    QVERIFY(help.text.contains(QStringLiteral("omaweb [address]")));
    QVERIFY(help.text.contains(QStringLiteral("omaweb help <verb>")));
    // Both spellings of a Private window, Chromium's and Firefox's.
    QVERIFY(help.text.contains(QStringLiteral("omaweb --incognito [address]")));
    QVERIFY(help.text.contains(QStringLiteral("omaweb --private-window [address]")));
    // A run with Diagnostic overrides, and every override there is.
    QVERIFY(help.text.contains(QStringLiteral("omaweb --diagnose <name>=<value> [address]")));
    for (const auto &form : omaweb::diagnosticOverrideForms()) {
        QVERIFY2(help.text.contains(form), qPrintable(form));
    }
    QVERIFY(!omaweb::diagnosticOverrideForms().isEmpty());
}

void AgentCommandTest::doesNotTakeAnAddressOrAVerbForHelp()
{
    const auto program = QStringLiteral("omaweb");
    QVERIFY(!isAgentHelpCommand({program}));
    QVERIFY(!isAgentHelpCommand({program, QStringLiteral("https://example.com")}));
    QVERIFY(!isAgentHelpCommand({program, QStringLiteral("tabs"), QStringLiteral("help")}));
    QVERIFY(!isAgentHelpCommand({program, QStringLiteral("open"), QStringLiteral("-h")}));
    // An Agent option may lead, as it may before a verb.
    QVERIFY(isAgentHelpCommand({program, QStringLiteral("--json"), QStringLiteral("help")}));
    QVERIFY(!isAgentCommand({program, QStringLiteral("--json"), QStringLiteral("help")}));
}

void AgentCommandTest::listsTheOptionsOfAVerbFromItsGrammar_data()
{
    QTest::addColumn<QStringList>("words");
    QTest::addColumn<QStringList>("options");
    QTest::newRow("tabs") << QStringList {QStringLiteral("tabs")}
                          << QStringList {QStringLiteral("--space <value>"),
                                 QStringLiteral("--all"), QStringLiteral("--pick")};
    QTest::newRow("open") << QStringList {QStringLiteral("open")}
                          << QStringList {QStringLiteral("--space <value>"),
                                 QStringLiteral("--tab <value>"), QStringLiteral("--new")};
    QTest::newRow("space new") << QStringList {QStringLiteral("space"), QStringLiteral("new")}
                               << QStringList {QStringLiteral("--temporary")};
    QTest::newRow("shot") << QStringList {QStringLiteral(
        "shot")} << QStringList {QStringLiteral("--full"), QStringLiteral("--output <value>")};
}

void AgentCommandTest::listsTheOptionsOfAVerbFromItsGrammar()
{
    QFETCH(QStringList, words);
    QFETCH(QStringList, options);
    const auto help
        = readAgentHelp(QStringList {QStringLiteral("omaweb"), QStringLiteral("help")} + words);
    QCOMPARE(help.status, 0);
    for (const auto &option : options) {
        QVERIFY2(help.text.contains(option), qPrintable(option));
    }
    // Every verb takes these.
    QVERIFY(help.text.contains(QStringLiteral("--json")));
    QVERIFY(help.text.contains(QStringLiteral("--name <value>")));
    // And not one of another verb's.
    QVERIFY(!help.text.contains(QStringLiteral("--level")));
}

void AgentCommandTest::helpsEveryVerbTheCliTakes_data()
{
    QTest::addColumn<QString>("verb");
    for (const auto &verb : omaweb::agentVerbNames()) {
        QTest::newRow(qPrintable(verb)) << verb;
    }
}

void AgentCommandTest::helpsEveryVerbTheCliTakes()
{
    QFETCH(QString, verb);
    const auto help = readAgentHelp({QStringLiteral("omaweb"), QStringLiteral("help"), verb});
    QCOMPARE(help.status, 0);
    QVERIFY(help.text.startsWith(QStringLiteral("omaweb %1").arg(verb)));
    const auto deleted = readAgentHelp({QStringLiteral("omaweb"), QStringLiteral("help"),
        QStringLiteral("space"), QStringLiteral("delete")});
    QCOMPARE(deleted.status, 0);
    QVERIFY(deleted.text.startsWith(QStringLiteral("omaweb space delete")));
}

void AgentCommandTest::saysWhenHelpIsAskedOfNoVerb()
{
    const auto help = readAgentHelp(
        {QStringLiteral("omaweb"), QStringLiteral("help"), QStringLiteral("frobnicate")});
    QCOMPARE(help.status, 2);
    QVERIFY(help.text.contains(QStringLiteral("frobnicate")));
}

void AgentCommandTest::answersWhatNeedsNoBrowserBeforeOneStarts_data()
{
    QTest::addColumn<QStringList>("commandLine");
    QTest::addColumn<bool>("answered");
    QTest::addColumn<int>("code");

    // Version, help and a verb are answered where they are asked. Nothing is
    // listening on the socket, so the verb fails rather than starting a browser.
    QTest::newRow("version") << QStringList {"omaweb", "--version"} << true << 0;
    QTest::newRow("help") << QStringList {"omaweb", "help"} << true << 0;
    QTest::newRow("a verb with no browser") << QStringList {"omaweb", "tabs"} << true << 3;
    QTest::newRow("an Agent option with no verb") << QStringList {"omaweb", "--json"} << true << 2;
    QTest::newRow("an address") << QStringList {"omaweb", "https://example.com/"} << false << 0;
    QTest::newRow("no arguments") << QStringList {"omaweb"} << false << 0;
}

void AgentCommandTest::answersWhatNeedsNoBrowserBeforeOneStarts()
{
    QFETCH(QStringList, commandLine);
    QFETCH(bool, answered);
    QFETCH(int, code);

    qputenv("OMAWEB_CONTROL_SOCKET",
        QDir::temp().filePath(QStringLiteral("omaweb-no-such.sock")).toLocal8Bit());
    std::vector<QByteArray> storage;
    std::vector<char *> argv;
    for (const auto &argument : commandLine) {
        storage.push_back(argument.toLocal8Bit());
    }
    for (auto &argument : storage) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    int argc = static_cast<int>(commandLine.size());

    const auto result = omaweb::answerWithoutBrowser(
        argc, argv.data(), QStringLiteral("Omaweb 0\nEngine"), QStringLiteral("0"));
    QCOMPARE(result.has_value(), answered);
    if (answered) {
        QCOMPARE(*result, code);
    }
}

QTEST_GUILESS_MAIN(AgentCommandTest)
#include "tst_agentcommand.moc"
