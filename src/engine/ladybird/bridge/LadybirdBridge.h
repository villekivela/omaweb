#pragma once

#include "PageBackend.h"

#include <QtCore/qglobal.h>

#if defined(OMAWEB_LADYBIRD_BRIDGE_BUILD)
#define OMAWEB_LADYBIRD_BRIDGE_EXPORT Q_DECL_EXPORT
#else
#define OMAWEB_LADYBIRD_BRIDGE_EXPORT Q_DECL_IMPORT
#endif

class QCoreApplication;

// The one library built inside Ladybird's tree (ADR 0074). It speaks Ladybird's
// Hub protocol through Ladybird's own client and says the rest in Qt types, so
// nothing of Ladybird's headers, allocator or compile flags reaches Omaweb.
namespace omaweb::bridge {

// Starts Ladybird's side of this process, with its command line: the Hub, and
// the Qt application the Ladybird client owns. Returns that application, or
// null when Ladybird refused to start, having said why on stderr.
OMAWEB_LADYBIRD_BRIDGE_EXPORT QCoreApplication *start(int argc, char **argv);

// Runs Ladybird's event loop until the application quits.
OMAWEB_LADYBIRD_BRIDGE_EXPORT int run();

// Ends what start() began. Every page must be gone first.
OMAWEB_LADYBIRD_BRIDGE_EXPORT void shutdown();

// A page of the Hub's current profile. The caller owns it, and it must be gone
// before the application is.
OMAWEB_LADYBIRD_BRIDGE_EXPORT PageBackend *createPage(const QString &profilePath, QObject *parent);

} // namespace omaweb::bridge
