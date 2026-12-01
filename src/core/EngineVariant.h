#pragma once

#include <QString>

namespace omaweb {

// Which engine a browser was built around, and the names that keep the Qt and
// Ladybird browsers apart on disk. Each variant has its own settings, Spaces,
// bookmarks and history, so the two never write the same file and an alpha
// engine cannot reach the reader's real profile (ADR 0073). Sync can carry
// bookmarks between them if the reader turns it on.
//
// Nothing here touches the filesystem.
class EngineVariant {
public:
    enum Kind { Qt, Ladybird };

    // Qt derives the application data directory from this name, so the two
    // variants' data roots are siblings, not one inside the other.
    static QString applicationName(Kind kind);
    // Where the Ladybird variant's Hub keeps its one profile, under
    // `dataHome` (XDG_DATA_HOME or ~/.local/share): inside the application's
    // own data directory, so it is neither stock Ladybird's profile nor shared
    // with it. Ladybird takes it as `--profile-path`.
    static QString engineProfilePath(Kind kind, const QString &dataHome);
    // The variant's configuration directory under `configHome`, which is
    // XDG_CONFIG_HOME or ~/.config.
    static QString configRoot(Kind kind, const QString &configHome);

    // What each browser is called to the desktop and to a second launch, so
    // both can run at once and neither answers for the other. The desktop file
    // name is also the Wayland app id and the X11 window class, which a
    // desktop's window rules are written against.
    static QString desktopFileName(Kind kind);
    // The session bus name and object path a launch hands an address to.
    static QString busName(Kind kind);
    static QString busObjectPath(Kind kind);
    // The Agent socket's place under the runtime directory.
    static QString controlSocketRelativePath(Kind kind);

    // The variant this process is. A browser sets it once, before it claims a
    // name or a path; the Qt browser, which never does, is the default.
    static Kind current();
    static void setCurrent(Kind kind);
};

} // namespace omaweb
