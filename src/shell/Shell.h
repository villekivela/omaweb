#pragma once

#include "DiagnosticOverrides.h"
#include "EngineVariant.h"

#include <QString>
#include <QStringList>
#include <QUrl>

#include <functional>
#include <memory>

class QGuiApplication;
class QQmlApplicationEngine;
class QQuickWindow;

namespace omaweb {

class BrowserController;
class ContentBlocker;
class EngineSuggestions;
class FontSettings;
class GlobalPrivacyControl;
class HttpsOnly;
class SecureDns;
class SpaceStorage;
class WebRtcPolicy;

// What the build knows and the shell cannot: where its files are and what it
// is called. Every path is a resource or a directory the executable's target
// defines, so they arrive here as values rather than as macros of this library.
struct ShellConfiguration {
    EngineVariant::Kind variant = EngineVariant::Qt;
    // The directory a Space keeps this engine's profile in, under
    // `spaces/<id>/engines/`.
    QString engineId;
    QString version;
    bool versionDerived = false;
    QString translationsDirectory;
    // Where the package installs the catalogues, relative to the executable's
    // directory. Empty for a build that is not installed.
    QString translationsFromExecutable;
    QString themePath;
    QString defaultKeybindingsPath;
    QString keyboardNavigationScriptPath;
    QString omarchyTemplatePath;
    QString omarchyIconTemplatePath;
    QString syncModulePath;
    QString syncInstalledModulePath;
    // Where an installed agent skill is found from the executable, if one is.
    QString agentSkillFromBrowser;
    QString uiDirectory;
    QString omarchyImportPath;
    QString mainQmlUrl;
    QString engineViewUrl;
    QString engineProfileUrl;
    QString iconFontUrl;
    // A private engine's QML module directory, ahead of Qt's own. Empty for an
    // engine that is part of Qt.
    QString engineQmlDirectory;
    // The lines the Problem report prints for the engine, after Omaweb's own.
    QStringList engineVersions;
    // Whether the engine can read an Agent tab's network.
    bool networkInspection = false;
    bool privateWindowsAvailable = true;
    // What About says in place of the Alpha caption, for a build whose engine
    // lacks things the reader would expect, as the English source of a message
    // in the `BuildStage` context. Empty keeps the caption.
    QString buildStage;
    // Whether About offers to make this browser the one that opens links. A
    // build whose launcher entry is not a handler for them offers nothing.
    bool offersDefaultBrowser = true;
    DiagnosticOverrides diagnosticOverrides;
    QStringList arguments;
    // What runs the event loop, where the engine owns it. Empty runs the
    // application's own.
    std::function<int()> execute;
};

// The part of a browser that does not depend on the engine under it: the
// reader's Spaces, settings, theme, fonts, windows, Agent socket and the one
// running instance. An engine's own main builds what its engine needs around
// it, before `load()`, through the accessors below.
//
// The shell and the objects it owns live until it is destroyed, and what the
// caller builds after `start()` is destroyed first.
class Shell final {
public:
    // Builds the shell, or answers for it: a launch that only carries a link
    // for the browser already running, or that must not run, sets `exitCode`
    // and gives no shell.
    static std::unique_ptr<Shell> start(
        QGuiApplication &application, ShellConfiguration configuration, int &exitCode);
    ~Shell();
    Shell(const Shell &) = delete;
    Shell &operator=(const Shell &) = delete;

    // Whether this process is the browser the reader's launches reach, and so
    // may touch what the engine keeps on disk.
    bool isPrimary() const;
    bool validatingQml() const;
    const SpaceStorage &spaceStorage() const;

    BrowserController &browser();
    ContentBlocker &contentBlocker();
    EngineSuggestions &engineSuggestions();
    FontSettings &fontSettings();
    GlobalPrivacyControl &globalPrivacyControl();
    HttpsOnly &httpsOnly();
    SecureDns &secureDns();
    WebRtcPolicy &webRtcPolicy();
    QQmlApplicationEngine &qml();

    // Loads the shell's QML and gives its first window, or nothing when it
    // did not load.
    QQuickWindow *load();
    // Opens what the launch asked for and runs until the reader quits. The
    // QML engine is destroyed before this returns, so nothing the caller
    // built after `start()` is gone while a window still uses it.
    int exec();

private:
    class State;
    explicit Shell(std::unique_ptr<State> state);
    std::unique_ptr<State> m_state;
};

} // namespace omaweb
