#include "EngineVariant.h"

#include <QDir>

namespace omaweb {

QString EngineVariant::applicationName(Kind kind)
{
    return kind == Ladybird ? QStringLiteral("Omaweb-Ladybird") : QStringLiteral("Omaweb");
}

QString EngineVariant::engineProfilePath(Kind kind, const QString &dataHome)
{
    return QDir(dataHome).filePath(
        QStringLiteral("Omaweb/%1/engine-profile").arg(applicationName(kind)));
}

QString EngineVariant::configRoot(Kind kind, const QString &configHome)
{
    return QDir(configHome)
        .filePath(kind == Ladybird ? QStringLiteral("omaweb-ladybird") : QStringLiteral("omaweb"));
}

QString EngineVariant::desktopFileName(Kind kind)
{
    return kind == Ladybird ? QStringLiteral("omaweb-ladybird") : QStringLiteral("omaweb");
}

QString EngineVariant::busName(Kind kind)
{
    return kind == Ladybird ? QStringLiteral("dev.omaweb.ladybird")
                            : QStringLiteral("dev.omaweb.browser");
}

QString EngineVariant::busObjectPath(Kind kind)
{
    return kind == Ladybird ? QStringLiteral("/dev/omaweb/ladybird")
                            : QStringLiteral("/dev/omaweb/browser");
}

QString EngineVariant::controlSocketRelativePath(Kind kind)
{
    return kind == Ladybird ? QStringLiteral("omaweb-ladybird/control.sock")
                            : QStringLiteral("omaweb/control.sock");
}

namespace {
    EngineVariant::Kind currentKind = EngineVariant::Qt;
} // namespace

EngineVariant::Kind EngineVariant::current() { return currentKind; }

void EngineVariant::setCurrent(Kind kind) { currentKind = kind; }

} // namespace omaweb
