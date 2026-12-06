#include "ColorScheme.h"

#include <QGuiApplication>
#include <QStyleHints>
#include <QtGlobal>

// Qt asks the platform theme for the scheme and stores what it answers, and
// nothing in its public API stores a scheme the theme dropped. The theme is
// Qt's to own and its pointer is private, so this is the one place Omaweb
// stands in front of it.
//
// Replacing the theme instead, as `QT_QPA_PLATFORMTHEME` does, would also
// replace the fonts, palette, icons and dialogs the desktop chose for every Qt
// application (ADR 0070).
#include <QtGui/private/qguiapplication_p.h>
#include <qpa/qplatformtheme.h>
#include <qpa/qplatformtheme_p.h>
#include <qpa/qwindowsysteminterface.h>

#include <memory>

namespace {

// The desktop's theme in every answer but the colour scheme, which is the one
// asked for while one is. A theme that takes the request itself, such as
// `gtk3`, is asked as well, so it draws what it owns in the same scheme.
class SchemeHoldingTheme final : public QPlatformTheme {
public:
    explicit SchemeHoldingTheme(QPlatformTheme *desktop)
        : QPlatformTheme(namedAfter(desktop))
        , m_desktop(desktop)
    {
    }

    QPlatformMenuItem *createPlatformMenuItem() const override
    {
        return m_desktop->createPlatformMenuItem();
    }
    QPlatformMenu *createPlatformMenu() const override { return m_desktop->createPlatformMenu(); }
    QPlatformMenuBar *createPlatformMenuBar() const override
    {
        return m_desktop->createPlatformMenuBar();
    }
    void showPlatformMenuBar() override { m_desktop->showPlatformMenuBar(); }
    bool usePlatformNativeDialog(DialogType type) const override
    {
        return m_desktop->usePlatformNativeDialog(type);
    }
    QPlatformDialogHelper *createPlatformDialogHelper(DialogType type) const override
    {
        return m_desktop->createPlatformDialogHelper(type);
    }
#ifndef QT_NO_SYSTEMTRAYICON
    QPlatformSystemTrayIcon *createPlatformSystemTrayIcon() const override
    {
        return m_desktop->createPlatformSystemTrayIcon();
    }
#endif
    Qt::ColorScheme colorScheme() const override
    {
        return m_requested == Qt::ColorScheme::Unknown ? m_desktop->colorScheme() : m_requested;
    }
    const QPalette *palette(Palette type) const override { return m_desktop->palette(type); }
    const QFont *font(Font type) const override { return m_desktop->font(type); }
    QVariant themeHint(ThemeHint hint) const override { return m_desktop->themeHint(hint); }
    QPixmap standardPixmap(StandardPixmap sp, const QSizeF &size) const override
    {
        return m_desktop->standardPixmap(sp, size);
    }
    QIcon fileIcon(const QFileInfo &fileInfo, IconOptions iconOptions) const override
    {
        return m_desktop->fileIcon(fileInfo, iconOptions);
    }
    QIconEngine *createIconEngine(const QString &iconName) const override
    {
        return m_desktop->createIconEngine(iconName);
    }
#if QT_CONFIG(shortcut)
    QList<QKeySequence> keyBindings(QKeySequence::StandardKey key) const override
    {
        return m_desktop->keyBindings(key);
    }
#endif
    QString standardButtonText(int button) const override
    {
        return m_desktop->standardButtonText(button);
    }
#if QT_CONFIG(shortcut)
    QKeySequence standardButtonShortcut(int button) const override
    {
        return m_desktop->standardButtonShortcut(button);
    }
#endif
    void requestColorScheme(Qt::ColorScheme scheme) override
    {
        m_requested = scheme;
        m_desktop->requestColorScheme(scheme);
    }
    Qt::ContrastPreference contrastPreference() const override
    {
        return m_desktop->contrastPreference();
    }
    Qt::MotionPreference motionPreference() const override { return m_desktop->motionPreference(); }

private:
    // `QPlatformTheme::name()` is the theme plugin's key, which only Qt's
    // theme factory sets, so it is carried over.
    static QPlatformThemePrivate *namedAfter(const QPlatformTheme *desktop)
    {
        auto *named = new QPlatformThemePrivate;
        named->name = desktop->name();
        return named;
    }

    std::unique_ptr<QPlatformTheme> m_desktop;
    Qt::ColorScheme m_requested = Qt::ColorScheme::Unknown;
};

// The theme's class is laid out by the Qt it was compiled against, and private
// Qt keeps no ABI between builds, so only that exact Qt is stood in front of.
// Any other is asked the plain way, as before #1003.
bool canHoldTheScheme()
{
    return QString::fromLatin1(qVersion()) == QStringLiteral(QT_VERSION_STR)
        && QGuiApplicationPrivate::platform_theme;
}

} // namespace

namespace omaweb {

void setColorScheme(Qt::ColorScheme scheme)
{
    if (!canHoldTheScheme()) {
        QGuiApplication::styleHints()->setColorScheme(scheme);
        return;
    }
    auto *&theme = QGuiApplicationPrivate::platform_theme;
    if (!dynamic_cast<SchemeHoldingTheme *>(theme)) {
        theme = new SchemeHoldingTheme(theme);
    }
    QGuiApplication::styleHints()->setColorScheme(scheme);
    // Qt reads the scheme back from the theme only when told the theme
    // changed. Told at once, so a page the engine makes next reads it.
    QWindowSystemInterface::handleThemeChange<QWindowSystemInterface::SynchronousDelivery>();
}

} // namespace omaweb
