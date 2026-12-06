#include "ColorScheme.h"

#include <QGuiApplication>
#include <QSignalSpy>
#include <QStyleHints>
#include <QTest>

// The offscreen platform's theme is Qt's base one, which drops a colour scheme
// request the way `qtengine` does, so nothing here announces a scheme itself.
class ColorSchemeTest final : public QObject {
    Q_OBJECT

private slots:
    void theRequestedSchemeIsTheOneQtGives();
    void unknownHandsTheSchemeBackToTheDesktop();
};

void ColorSchemeTest::theRequestedSchemeIsTheOneQtGives()
{
    auto *styleHints = QGuiApplication::styleHints();
    QCOMPARE(styleHints->colorScheme(), Qt::ColorScheme::Unknown);
    QSignalSpy changes(styleHints, &QStyleHints::colorSchemeChanged);

    omaweb::setColorScheme(Qt::ColorScheme::Dark);
    QTRY_COMPARE(styleHints->colorScheme(), Qt::ColorScheme::Dark);
    QCOMPARE(changes.count(), 1);
    QCOMPARE(changes.takeFirst().at(0).value<Qt::ColorScheme>(), Qt::ColorScheme::Dark);

    omaweb::setColorScheme(Qt::ColorScheme::Light);
    QTRY_COMPARE(styleHints->colorScheme(), Qt::ColorScheme::Light);
    QCOMPARE(changes.count(), 1);
    QCOMPARE(changes.takeFirst().at(0).value<Qt::ColorScheme>(), Qt::ColorScheme::Light);
}

void ColorSchemeTest::unknownHandsTheSchemeBackToTheDesktop()
{
    auto *styleHints = QGuiApplication::styleHints();
    omaweb::setColorScheme(Qt::ColorScheme::Dark);
    QTRY_COMPARE(styleHints->colorScheme(), Qt::ColorScheme::Dark);

    omaweb::setColorScheme(Qt::ColorScheme::Unknown);
    QTRY_COMPARE(styleHints->colorScheme(), Qt::ColorScheme::Unknown);
}

QTEST_MAIN(ColorSchemeTest)

#include "tst_colorscheme.moc"
