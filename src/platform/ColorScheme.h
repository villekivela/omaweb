#pragma once

#include <Qt>

namespace omaweb {

// Tells Qt the colour scheme the browser is drawn in, and through Qt every
// page, which reads `QStyleHints::colorScheme()` for `prefers-color-scheme`.
// `Qt::ColorScheme::Unknown` hands the answer back to the desktop.
//
// Qt passes the request to the platform theme, and a theme may drop it: the
// base `QPlatformTheme` does, and so does `qtengine`, which Omarchy 4.6 sets
// for every application (#1003). On Linux the theme is wrapped so the request
// holds whichever theme the desktop chose, and the answer arrives the way a
// theme's own change does, as `QStyleHints::colorSchemeChanged`.
void setColorScheme(Qt::ColorScheme scheme);

} // namespace omaweb
