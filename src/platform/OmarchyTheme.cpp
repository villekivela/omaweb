#include "OmarchyTheme.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimer>

namespace omaweb {

namespace {

    QString directoryFromEnvironment(const char *variable, const QString &fallback)
    {
        const auto configured = qEnvironmentVariable(variable);
        return configured.isEmpty() ? QDir::home().filePath(fallback) : configured;
    }

} // namespace

QByteArray readFile(const QString &path)
{
    if (path.isEmpty()) {
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.readAll();
}

bool writeReaderFile(const QString &path, const QByteArray &contents)
{
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    if (file.write(contents) != contents.size() || !file.commit()) {
        return false;
    }
    // A saved file keeps the private permissions of the temporary it was
    // written through, and this one is the reader's to edit.
    return QFile::setPermissions(path,
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup
            | QFileDevice::ReadOther);
}

OmarchyThemePaths OmarchyThemePaths::fromEnvironment(const QString &name)
{
    OmarchyThemePaths paths;
    paths.name = name;
    paths.configuration
        = QDir(directoryFromEnvironment("XDG_CONFIG_HOME", QStringLiteral(".config")))
              .filePath(QStringLiteral("omarchy"));
    paths.state = QDir(directoryFromEnvironment("XDG_STATE_HOME", QStringLiteral(".local/state")))
                      .filePath(QStringLiteral("omarchy"));
    return paths;
}

QString OmarchyThemePaths::userTemplate() const
{
    return QDir(configuration).filePath(QStringLiteral("themed/%1.json.tpl").arg(name));
}

QString OmarchyThemePaths::renderedTheme() const
{
    return QDir(state).filePath(QStringLiteral("current/theme/%1.json").arg(name));
}

void renderActiveOmarchyTheme()
{
    // Every template Omaweb installs on one start asks for a render, and one
    // `theme set` renders them all. Each is a whole theme switch on the
    // desktop, so the requests made before the event loop next runs are one.
    static bool requested = false;
    if (requested) {
        return;
    }
    requested = true;
    QTimer::singleShot(0, QCoreApplication::instance(), [] {
        requested = false;
        const auto omarchy = QStandardPaths::findExecutable(QStringLiteral("omarchy"));
        if (omarchy.isEmpty()) {
            return;
        }
        // Detached, because Omarchy re-renders every template a desktop has
        // and Omaweb is not waiting for a window to appear. Whatever was
        // rendered is watched for, so it is picked up whenever it lands. A
        // shell because the theme to set is the one Omarchy reports as
        // current, and `$1` is the executable already found rather than a
        // second path lookup. Skipping the background, because `theme set`
        // otherwise advances the reader's wallpaper to the theme's next one.
        QProcess::startDetached(QStringLiteral("/bin/sh"),
            {QStringLiteral("-c"),
                QStringLiteral(
                    R"SH(OMARCHY_THEME_SKIP_BACKGROUND=1 "$1" theme set "$("$1" theme current)")SH"),
                QStringLiteral("sh"), omarchy});
    });
}

OmarchyTemplateOutcome followOmarchyTheme(
    const OmarchyThemePaths &paths, const QString &shippedTemplate)
{
    if (qEnvironmentVariableIsSet("OMAWEB_NO_OMARCHY_TEMPLATE")) {
        return OmarchyTemplateOutcome::Declined;
    }
    // The state directory is Omarchy's own output, so its absence is the one
    // reliable answer to "is this an Omarchy desktop". Everything below writes
    // into the reader's configuration, and none of it happens without that.
    if (!QFileInfo::exists(paths.state)) {
        return OmarchyTemplateOutcome::Absent;
    }

    const auto shipped = readFile(shippedTemplate);
    if (shipped.isEmpty()) {
        qWarning("Omaweb could not read its own Omarchy theme template at %s.",
            qPrintable(shippedTemplate));
        return OmarchyTemplateOutcome::Failed;
    }

    auto outcome = OmarchyTemplateOutcome::Kept;
    const auto installed = paths.userTemplate();
    if (!QFileInfo::exists(installed)) {
        if (!writeReaderFile(installed, shipped)) {
            qWarning("Omaweb could not install its Omarchy theme template at %s. "
                     "Following the desktop's theme needs it, or set "
                     "OMAWEB_NO_OMARCHY_TEMPLATE to stop asking.",
                qPrintable(installed));
            return OmarchyTemplateOutcome::Failed;
        }
        qInfo("Omaweb installed its Omarchy theme template at %s, so the browser follows the "
              "desktop's theme. Set OMAWEB_NO_OMARCHY_TEMPLATE to manage that directory "
              "yourself.",
            qPrintable(installed));
        outcome = OmarchyTemplateOutcome::Installed;
    } else if (readFile(installed) != shipped) {
        // Someone's customisation, or a theme's. It is the palette Omaweb is
        // asked to draw in, and an upgrade does not overrule it — but a reader
        // chasing a colour the new template names deserves to know why it is
        // not there.
        qInfo("Omaweb kept the Omarchy theme template already at %s, which differs from the "
              "one this version ships. Delete it to take the shipped template.",
            qPrintable(installed));
    }

    // Omarchy renders templates when a theme is set, and the reader has
    // already set theirs. Asking for the active theme again is what turns the
    // template into a palette. A template just installed always wants that,
    // even where an older one left a palette behind, because the palette on
    // disk was rendered from a template that is no longer there.
    const auto wantsRender
        = outcome == OmarchyTemplateOutcome::Installed || !QFileInfo::exists(paths.renderedTheme());
    if (wantsRender) {
        renderActiveOmarchyTheme();
    }
    return outcome;
}

} // namespace omaweb
