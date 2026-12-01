#include "ContentBlocker.h"
#include "RuntimeSecurity.h"
#include "SyncLauncher.h"
#include "Translations.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTest>
#include <QTranslator>

namespace {

// The catalogue the build compiled, which the tests copy into directories of
// their own so a test chooses where each one is found.
QString compiledFinnishCatalogue()
{
    return QDir(QStringLiteral(OMAWEB_TRANSLATIONS_DIRECTORY))
        .filePath(QStringLiteral("omaweb_fi.qm"));
}

bool provide(const QTemporaryDir &directory)
{
    return QFile::copy(
        compiledFinnishCatalogue(), directory.filePath(QStringLiteral("omaweb_fi.qm")));
}

void clearLocaleEnvironment()
{
    qunsetenv("LC_ALL");
    qunsetenv("LC_MESSAGES");
    qunsetenv("LANG");
}

} // namespace

class TranslationsTests final : public QObject {
    Q_OBJECT

private slots:
    void init() { clearLocaleEnvironment(); }
    void cleanup() { clearLocaleEnvironment(); }

    void lcAllOutranksLcMessagesAndLang();
    void lcMessagesOutranksLang();
    void langIsReadWhenNothingOutranksIt();
    void aCodesetAndRegionAreAcceptedInTheLocaleName();
    void theRegionlessCatalogueAnswersARegionalLocale();
    void theFirstDirectoryWithACatalogueWins();
    void aLocaleWithoutACatalogueInstallsNothing();
    void theLadybirdBuildStageHasAFinnishText();
    void theInstalledDirectoryComesBeforeTheBuildTree();
    void eachInstalledBrowserFindsTheCataloguesItsPackageInstalls_data();
    void eachInstalledBrowserFindsTheCataloguesItsPackageInstalls();
    void theVariableThatChoseTheLocaleIsNamed();
    void aLocaleFromNoVariableNamesNone();
    void aLocaleIsTitledInItsOwnLanguageWithItsCode();
    void theShippedLanguagesAreNamedInTheirOwnLanguage();
    void aRefusalFromCppReachesTheUiInFinnish();
    void aLogLineStaysEnglishUnderFinnish();
    void theOnDiskFormatStaysEnglishUnderFinnish();
    void theAcceptLanguageIsTheReadersFirstLanguage_data();
    void theAcceptLanguageIsTheReadersFirstLanguage();
};

// One language, the reader's first, as current Chrome sends it (#735): the language with its
// region, the language alone where the locale has none, and English for the C locale. No
// q-values and nothing after the first.
void TranslationsTests::theAcceptLanguageIsTheReadersFirstLanguage_data()
{
    QTest::addColumn<QString>("locale");
    QTest::addColumn<QString>("expected");
    QTest::newRow("Finnish") << "fi_FI" << "fi-FI";
    QTest::newRow("a codeset is not part of it") << "fi_FI.UTF-8" << "fi-FI";
    QTest::newRow("American English") << "en_US" << "en-US";
    QTest::newRow("British English") << "en_GB" << "en-GB";
    QTest::newRow("a language with no region") << "eo" << "eo";
    QTest::newRow("a region Qt completes") << "fi" << "fi-FI";
    QTest::newRow("C") << "C" << "en-US";
    QTest::newRow("POSIX") << "POSIX" << "en-US";
}

void TranslationsTests::theAcceptLanguageIsTheReadersFirstLanguage()
{
    QFETCH(QString, locale);
    QFETCH(QString, expected);
    QCOMPARE(omaweb::acceptLanguage(QLocale(locale)), expected);
}

void TranslationsTests::lcAllOutranksLcMessagesAndLang()
{
    qputenv("LC_ALL", "fi_FI.UTF-8");
    qputenv("LC_MESSAGES", "de_DE.UTF-8");
    qputenv("LANG", "sv_SE.UTF-8");
    QCOMPARE(omaweb::requestedLocale().language(), QLocale::Finnish);
}

void TranslationsTests::lcMessagesOutranksLang()
{
    qputenv("LC_MESSAGES", "de_DE.UTF-8");
    qputenv("LANG", "fi_FI.UTF-8");
    QCOMPARE(omaweb::requestedLocale().language(), QLocale::German);
}

void TranslationsTests::langIsReadWhenNothingOutranksIt()
{
    qputenv("LANG", "sv_SE.UTF-8");
    QCOMPARE(omaweb::requestedLocale().language(), QLocale::Swedish);
}

void TranslationsTests::aCodesetAndRegionAreAcceptedInTheLocaleName()
{
    qputenv("LANG", "fi_FI.UTF-8");
    const auto locale = omaweb::requestedLocale();
    QCOMPARE(locale.language(), QLocale::Finnish);
    QCOMPARE(locale.territory(), QLocale::Finland);
}

void TranslationsTests::theLadybirdBuildStageHasAFinnishText()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(provide(directory));
    const auto *translator = omaweb::installCatalogue(
        QCoreApplication::instance(), QLocale(QStringLiteral("fi_FI")), {directory.path()});
    QVERIFY(translator != nullptr);
    // The source text is the one the Ladybird build passes, in the context
    // the shell translates it in.
    const auto source = QStringLiteral(
        "Experimental. This build runs pages on Ladybird, which is still in development. "
        "Content blocking, find in page, zoom, printing and Private windows are not available "
        "yet, and all Spaces share one profile.");
    const auto text = QCoreApplication::translate("BuildStage", source.toUtf8().constData());
    QVERIFY(text != source);
    QVERIFY(text.startsWith(QStringLiteral("Kokeellinen.")));
    // The approved wording: Spaces are Tilat, capitalised as the product term.
    QVERIFY(text.contains(QStringLiteral("kaikki Tilat jakavat yhden profiilin")));
    delete translator;
}

void TranslationsTests::theRegionlessCatalogueAnswersARegionalLocale()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(provide(directory));
    const auto *translator = omaweb::installCatalogue(
        QCoreApplication::instance(), QLocale(QStringLiteral("fi_FI")), {directory.path()});
    QVERIFY(translator != nullptr);
    QCOMPARE(QFileInfo(translator->filePath()).fileName(), QStringLiteral("omaweb_fi.qm"));
    QCOMPARE(
        QCoreApplication::translate("ShortcutsCue", "shortcuts"), QStringLiteral("pikanäppäimet"));
    delete translator;
    QCOMPARE(QCoreApplication::translate("ShortcutsCue", "shortcuts"), QStringLiteral("shortcuts"));
}

void TranslationsTests::theFirstDirectoryWithACatalogueWins()
{
    QTemporaryDir empty;
    QTemporaryDir first;
    QTemporaryDir second;
    QVERIFY(empty.isValid() && first.isValid() && second.isValid());
    QVERIFY(provide(first));
    QVERIFY(provide(second));
    const auto *translator = omaweb::installCatalogue(QCoreApplication::instance(),
        QLocale(QStringLiteral("fi")), {empty.path(), first.path(), second.path()});
    QVERIFY(translator != nullptr);
    QCOMPARE(QFileInfo(translator->filePath()).absolutePath(), first.path());
    delete translator;
}

void TranslationsTests::aLocaleWithoutACatalogueInstallsNothing()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(provide(directory));
    QVERIFY(omaweb::installCatalogue(
                QCoreApplication::instance(), QLocale(QStringLiteral("de_DE")), {directory.path()})
        == nullptr);
    QCOMPARE(QCoreApplication::translate("ShortcutsCue", "shortcuts"), QStringLiteral("shortcuts"));
}

void TranslationsTests::theInstalledDirectoryComesBeforeTheBuildTree()
{
    const auto directories = omaweb::catalogueDirectories(
        QStringLiteral("/build/tree"), QStringLiteral("../share/x"), QStringLiteral("/opt/bin"));
    QCOMPARE(directories.size(), 2);
    QVERIFY(directories.first().endsWith(QStringLiteral("../share/x")));
    QCOMPARE(directories.last(), QStringLiteral("/build/tree"));
    QCOMPARE(omaweb::catalogueDirectories({}, QStringLiteral("../share/x")).size(), 1);
    QCOMPARE(omaweb::catalogueDirectories(QStringLiteral("/build/tree")).size(), 1);
}

void TranslationsTests::eachInstalledBrowserFindsTheCataloguesItsPackageInstalls_data()
{
    QTest::addColumn<QString>("executableDirectory");
    QTest::addColumn<QString>("fromExecutable");
    QTest::addColumn<QString>("installedDirectory");

    QTest::newRow("the Qt browser") << QStringLiteral(OMAWEB_LIBDIR "/omaweb")
                                    << QStringLiteral(OMAWEB_QT_TRANSLATIONS_FROM_BROWSER)
                                    << QStringLiteral(OMAWEB_DATADIR "/omaweb/translations");
    QTest::newRow("the Ladybird browser")
        << QStringLiteral(OMAWEB_LIBDIR "/omaweb-ladybird/bin")
        << QStringLiteral(OMAWEB_LADYBIRD_TRANSLATIONS_FROM_BROWSER)
        << QStringLiteral(OMAWEB_DATADIR "/omaweb-ladybird/translations");
}

void TranslationsTests::eachInstalledBrowserFindsTheCataloguesItsPackageInstalls()
{
    QFETCH(QString, executableDirectory);
    QFETCH(QString, fromExecutable);
    QFETCH(QString, installedDirectory);

    // A package laid out under a prefix, with the catalogue where its install
    // rules put it and the executable where its install rules put that.
    QTemporaryDir prefix;
    QVERIFY(prefix.isValid());
    QVERIFY(QDir().mkpath(prefix.filePath(executableDirectory)));
    QVERIFY(QDir().mkpath(prefix.filePath(installedDirectory)));
    QVERIFY(QFile::copy(compiledFinnishCatalogue(),
        prefix.filePath(installedDirectory + QStringLiteral("/omaweb_fi.qm"))));

    const auto directories
        = omaweb::catalogueDirectories({}, fromExecutable, prefix.filePath(executableDirectory));
    QCOMPARE(directories.size(), 1);
    QVERIFY(QFileInfo::exists(QDir(directories.first()).filePath(QStringLiteral("omaweb_fi.qm"))));
}

void TranslationsTests::theVariableThatChoseTheLocaleIsNamed()
{
    qputenv("LANG", "sv_SE.UTF-8");
    QCOMPARE(omaweb::localeChoice().variable, QStringLiteral("LANG"));
    qputenv("LC_MESSAGES", "de_DE.UTF-8");
    QCOMPARE(omaweb::localeChoice().variable, QStringLiteral("LC_MESSAGES"));
    qputenv("LC_ALL", "fi_FI.UTF-8");
    const auto choice = omaweb::localeChoice();
    QCOMPARE(choice.variable, QStringLiteral("LC_ALL"));
    QCOMPARE(choice.locale.name(), QStringLiteral("fi_FI"));
}

void TranslationsTests::aLocaleFromNoVariableNamesNone()
{
    QCOMPARE(omaweb::localeChoice().variable, QString());
    QCOMPARE(omaweb::localeChoice().locale, QLocale::system());
}

void TranslationsTests::aLocaleIsTitledInItsOwnLanguageWithItsCode()
{
    QCOMPARE(
        omaweb::localeTitle(QLocale(QStringLiteral("fi_FI"))), QStringLiteral("Suomi (fi_FI)"));
    QCOMPARE(
        omaweb::localeTitle(QLocale(QStringLiteral("en_US"))), QStringLiteral("English (en_US)"));
    QCOMPARE(omaweb::localeTitle(QLocale(QStringLiteral("C"))), QStringLiteral("English (C)"));
}

void TranslationsTests::theShippedLanguagesAreNamedInTheirOwnLanguage()
{
    QTemporaryDir empty;
    QTemporaryDir first;
    QTemporaryDir second;
    QVERIFY(empty.isValid() && first.isValid() && second.isValid());
    QVERIFY(provide(first));
    QVERIFY(provide(second));
    QCOMPARE(omaweb::shippedLanguages({empty.path()}), QStringList {QStringLiteral("English")});
    QCOMPARE(omaweb::shippedLanguages({empty.path(), first.path(), second.path()}),
        (QStringList {QStringLiteral("English"), QStringLiteral("Suomi")}));
}

// The UI reads errorMessage as a property, so what it shows is what C++ composed. The same
// refusal under no catalogue is the English source, which the other tests rely on.
void TranslationsTests::aRefusalFromCppReachesTheUiInFinnish()
{
    const auto refusal = [] {
        omaweb::SyncLauncher launcher(nullptr, nullptr, nullptr, {}, {}, {});
        [[maybe_unused]] const auto loaded = launcher.load();
        return launcher.errorMessage();
    };
    QCOMPARE(refusal(), QStringLiteral("The Sync Feature module is not installed"));

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(provide(directory));
    const auto *translator = omaweb::installCatalogue(
        QCoreApplication::instance(), QLocale(QStringLiteral("fi_FI")), {directory.path()});
    QVERIFY(translator != nullptr);
    QCOMPARE(refusal(), QStringLiteral("Synkronointimoduulia ei ole asennettu"));
    delete translator;
}

// The startup refusal is printed as a log line. It reads in the reader's language only where the
// reader is meant to read it.
void TranslationsTests::aLogLineStaysEnglishUnderFinnish()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QVERIFY(provide(directory));
    const auto *translator = omaweb::installCatalogue(
        QCoreApplication::instance(), QLocale(QStringLiteral("fi_FI")), {directory.path()});
    QVERIFY(translator != nullptr);
    const omaweb::SandboxHost superuser {QStringLiteral("/proc"), true};
    const auto english = QStringLiteral(
        "Omaweb is running as the superuser. Chromium will not sandbox a renderer as "
        "root, and Omaweb does not run renderers without a sandbox. Start Omaweb as an "
        "ordinary user.");
    QCOMPARE(omaweb::sandboxDiagnostic(superuser, false), english);
    QVERIFY(omaweb::sandboxDiagnostic(superuser) != english);
    delete translator;
}

// The Content blocker keeps its update status as an English code in settings.json, and only the
// report to the UI is translated.
void TranslationsTests::theOnDiskFormatStaysEnglishUnderFinnish()
{
    QTemporaryDir directory;
    QTemporaryDir data;
    QVERIFY(directory.isValid() && data.isValid());
    QVERIFY(provide(directory));
    const auto *translator = omaweb::installCatalogue(
        QCoreApplication::instance(), QLocale(QStringLiteral("fi_FI")), {directory.path()});
    QVERIFY(translator != nullptr);
    {
        omaweb::ContentBlocker blocker(data.path(), omaweb::ContentBlocker::DefaultLists::Seed);
        const auto shown = blocker.subscriptions().first().toMap();
        QCOMPARE(shown.value(QStringLiteral("updateStatus")).toString(),
            QStringLiteral("ei päivitetty"));
    }
    QFile file(QDir(data.path()).filePath(QStringLiteral("content-blocking/settings.json")));
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto stored = file.readAll();
    QVERIFY(stored.contains("\"updateStatus\": \"not updated\"")
        || stored.contains("\"updateStatus\":\"not updated\""));
    QVERIFY(!stored.contains("ei päivitetty"));
    delete translator;
}

QTEST_MAIN(TranslationsTests)
#include "tst_translations.moc"
