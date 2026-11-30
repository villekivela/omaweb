#pragma once

#include "PageBackend.h"

#include <QStringList>

namespace omaweb::test {

// A page that draws nothing and does what a test tells it, recording what the
// view asked of it.
class FakePageBackend final : public PageBackend {
    Q_OBJECT

public:
    using PageBackend::PageBackend;

    void load(const QUrl &url) override
    {
        commands << QStringLiteral("load %1").arg(url.toString());
    }
    void goBack() override { commands << QStringLiteral("back"); }
    void goForward() override { commands << QStringLiteral("forward"); }
    void reload() override { commands << QStringLiteral("reload"); }
    void stop() override { commands << QStringLiteral("stop"); }

    void report(const PageState &state) { setState(state); }
    void crash(const QString &reason) { emit crashed(reason); }

    QStringList commands;
};

} // namespace omaweb::test
