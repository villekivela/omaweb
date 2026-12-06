cmake_minimum_required(VERSION 3.30)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(OmawebVersion)
omaweb_resolve_version()

project(Omaweb VERSION ${OMAWEB_VERSION} LANGUAGES CXX)

include(GNUInstallDirs)

omaweb_watch_git_head()
message(STATUS "Omaweb version ${OMAWEB_VERSION_STRING} (build ${OMAWEB_BUILD_NUMBER})")

include(CTest)

option(OMAWEB_BUILD_BROWSER "Build the QtWebEngine application" ON)
option(OMAWEB_BUILD_LADYBIRD "Configure the experimental Ladybird variant" OFF)
option(OMAWEB_BUILD_UI_LAB "Build the engine-free QML UI runner" ON)
option(OMAWEB_SOURCE_QML "Load QML from the source tree for fast iteration" ON)
if(UNIX AND NOT APPLE)
    set(omaweb_build_sync_default ON)
else()
    set(omaweb_build_sync_default OFF)
endif()
option(OMAWEB_BUILD_SYNC "Build the Linux Sync Feature module" ${omaweb_build_sync_default})
# A Known extension needs the patched engine ADR 0049 ships, not the
# distribution's QtWebEngine. packaging/PKGBUILD, which builds against that
# engine, turns this on; every other build leaves the capability unreported, so
# the surfaces are absent rather than dead.
option(OMAWEB_KNOWN_EXTENSIONS "Report that the engine can host a Known extension" OFF)
# The introductory film is recorded without a pointer, so its build takes verbs
# that do what a pointer would (scripts/record_film.py). `film-hover` holds a
# Space's name on show in the footer. `film-row` holds an Agent tab's row with
# Stop on show and presses Stop. `film-site` presses Site information.
# `film-omnibar` says which row the Omnibar has selected. Only the film's own
# builds turn it on; a browser built to ship has none of them.
option(OMAWEB_FILM_HOOKS "Take the verbs the introductory film's recording needs" OFF)
if(OMAWEB_FILM_HOOKS)
    add_compile_definitions(OMAWEB_FILM_HOOKS)
endif()
# The runtime budget's browser logs each key it is given, what it would type
# and where the focus went, so a failed attempt at a Space says where its keys
# went (#795). Only CI's budget job turns it on; a browser built to ship cannot
# write what its reader typed, whatever logging rules they set.
option(OMAWEB_KEY_EVENT_LOG "Log keys and focus for the runtime budget" OFF)
if(OMAWEB_KEY_EVENT_LOG)
    add_compile_definitions(OMAWEB_KEY_EVENT_LOG)
endif()
set(OMAWEB_GITHUB_APP_CLIENT_ID "Iv23liYr7TPLsmgsxLfl" CACHE STRING
    "Public client ID of the Omaweb GitHub App")
set(OMAWEB_GITHUB_APP_SLUG "omaweb-sync" CACHE STRING
    "Public slug of the Omaweb GitHub App")
# The small client alone, for a machine that reaches a browser over its Agent
# socket and has no browser of its own: a sandbox, a container, another host.
# It needs Qt's Core and Network and nothing else, so this stops before
# anything that asks for more.
option(OMAWEB_CLIENT_ONLY "Build only the small omaweb client" OFF)
if(OMAWEB_CLIENT_ONLY)
    set(OMAWEB_BUILD_BROWSER OFF)
    set(OMAWEB_BUILD_UI_LAB OFF)
    set(OMAWEB_BUILD_SYNC OFF)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No source here is a C++ module. Scanning for them adds a step before each
# compile, and under GCC puts `-fmodules-ts` on the compile line, which ccache
# will not cache (#604).
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

function(omaweb_strict_target target)
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:AppleClang,Clang,GNU>:-Wall;-Wextra;-Wpedantic>
    )
endfunction()

set(omaweb_client_qt_components Core Network)
if(BUILD_TESTING)
    list(APPEND omaweb_client_qt_components Test)
endif()
find_package(Qt6 6.11 REQUIRED COMPONENTS ${omaweb_client_qt_components})
qt_standard_project_setup(REQUIRES 6.11)

# What the `omaweb` command does with a verb (ADR 0051): the CLI, the MCP
# server and the protocol both speak on the Agent socket. The browser links it
# too, so a verb reads the same whichever binary runs it.
add_library(omaweb-agent-client STATIC
    src/core/AgentClient.cpp
    src/core/AgentClient.h
    src/core/AgentCommand.cpp
    src/core/AgentCommand.h
    src/core/AgentConsole.cpp
    src/core/AgentConsole.h
    src/core/AgentNetwork.cpp
    src/core/AgentNetwork.h
    src/core/AgentMcp.cpp
    src/core/AgentMcp.h
    src/core/AgentPick.cpp
    src/core/AgentPick.h
    src/core/AgentProtocol.cpp
    src/core/AgentProtocol.h
    src/core/DiagnosticOverrides.cpp
    src/core/DiagnosticOverrides.h
    src/core/EngineVariant.cpp
    src/core/EngineVariant.h
    src/core/LaunchRequest.cpp
    src/core/LaunchRequest.h
    src/core/ProblemReport.cpp
    src/core/ProblemReport.h
)
set_target_properties(omaweb-agent-client PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(omaweb-agent-client PUBLIC src/core)
target_link_libraries(omaweb-agent-client PUBLIC Qt6::Core Qt6::Network)
omaweb_strict_target(omaweb-agent-client)

# The browser is installed beside its own libraries rather than on the PATH,
# where this client stands in for it. Relative to the client, for the same
# reason the browser's runpath is relative: a package sets its own prefix.
file(RELATIVE_PATH omaweb_browser_from_client "${CMAKE_INSTALL_FULL_BINDIR}"
    "${CMAKE_INSTALL_FULL_LIBDIR}/omaweb/omaweb-browser")
qt_add_executable(omaweb "src/cli/main.cpp")
target_link_libraries(omaweb PRIVATE omaweb-agent-client)
target_compile_definitions(omaweb PRIVATE
    OMAWEB_VERSION="${OMAWEB_VERSION_STRING}"
    OMAWEB_BROWSER_FROM_CLIENT="${omaweb_browser_from_client}"
)
omaweb_strict_target(omaweb)

if(UNIX AND NOT APPLE)
    install(TARGETS omaweb RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}" COMPONENT cli)
    # An Agent skill is a directory named for the skill, which the reader
    # links into their agent's skills directory. It teaches the client, so it
    # comes with the client.
    install(DIRECTORY "integrations/agent/omaweb"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/omaweb/skills"
        COMPONENT cli)
    install(FILES "LICENSE"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/omaweb-cli"
        COMPONENT cli)
endif()

if(BUILD_TESTING)
    qt_add_executable(omaweb-agent-command-tests tests/core/tst_agentcommand.cpp)
    target_link_libraries(omaweb-agent-command-tests PRIVATE omaweb-agent-client Qt6::Test)
    omaweb_strict_target(omaweb-agent-command-tests)
    add_test(NAME omaweb-agent-command COMMAND omaweb-agent-command-tests)

    qt_add_executable(omaweb-agent-pick-tests tests/core/tst_agentpick.cpp)
    target_link_libraries(omaweb-agent-pick-tests PRIVATE omaweb-agent-client Qt6::Test)
    omaweb_strict_target(omaweb-agent-pick-tests)
    add_test(NAME omaweb-agent-pick COMMAND omaweb-agent-pick-tests)

    qt_add_executable(omaweb-problem-report-tests tests/core/tst_problemreport.cpp)
    target_link_libraries(omaweb-problem-report-tests PRIVATE omaweb-agent-client Qt6::Test)
    omaweb_strict_target(omaweb-problem-report-tests)
    add_test(NAME omaweb-problem-report COMMAND omaweb-problem-report-tests)

    qt_add_executable(omaweb-diagnostic-overrides-tests tests/core/tst_diagnosticoverrides.cpp)
    target_link_libraries(omaweb-diagnostic-overrides-tests PRIVATE omaweb-agent-client Qt6::Test)
    omaweb_strict_target(omaweb-diagnostic-overrides-tests)
    add_test(NAME omaweb-diagnostic-overrides COMMAND omaweb-diagnostic-overrides-tests)

    qt_add_executable(omaweb-agent-mcp-tests tests/core/tst_agentmcp.cpp)
    target_link_libraries(omaweb-agent-mcp-tests PRIVATE omaweb-agent-client Qt6::Test)
    # The skill is checked against the verbs it teaches.
    target_compile_definitions(omaweb-agent-mcp-tests PRIVATE
        OMAWEB_AGENT_SKILL_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/agent/omaweb/SKILL.md"
    )
    omaweb_strict_target(omaweb-agent-mcp-tests)
    add_test(NAME omaweb-agent-mcp COMMAND omaweb-agent-mcp-tests)

    # The client as a reader runs it, and the browser where one is built: every
    # verb has to reach the socket the same through both.
    qt_add_executable(omaweb-agent-client-tests "tests/cli/tst_agentclient.cpp")
    target_link_libraries(omaweb-agent-client-tests PRIVATE omaweb-agent-client Qt6::Test)
    target_compile_definitions(omaweb-agent-client-tests PRIVATE
        OMAWEB_CLIENT_PATH="$<TARGET_FILE:omaweb>"
        OMAWEB_VERSION="${OMAWEB_VERSION_STRING}"
    )
    if(OMAWEB_BUILD_BROWSER)
        target_compile_definitions(omaweb-agent-client-tests PRIVATE
            OMAWEB_BROWSER_PATH="$<TARGET_FILE:omaweb-browser>")
    endif()
    add_dependencies(omaweb-agent-client-tests omaweb)
    omaweb_strict_target(omaweb-agent-client-tests)
    add_test(NAME omaweb-agent-client COMMAND omaweb-agent-client-tests)

    # A sandbox has Qt's base and no more, so the client must not need more.
    add_test(NAME omaweb-client-links
        COMMAND ${CMAKE_COMMAND}
            "-DOMAWEB_CLIENT=$<TARGET_FILE:omaweb>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_client_links.cmake"
    )

    # The package installs the Agent skill, and the reader links the
    # directory it lands in, so where it lands is checked as installed.
    if(UNIX AND NOT APPLE)
        add_test(NAME omaweb-agent-skill-installed
            COMMAND ${CMAKE_COMMAND}
                -DOMAWEB_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}
                -DOMAWEB_SKILL=${CMAKE_CURRENT_SOURCE_DIR}/integrations/agent/omaweb/SKILL.md
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_agent_skill_installed.cmake
        )
    endif()
endif()

if(OMAWEB_CLIENT_ONLY)
    return()
endif()
# Everything from here on is the browser's package rather than the client's.
set(CMAKE_INSTALL_DEFAULT_COMPONENT_NAME browser)

set(OMAWEB_CONTENT_BLOCKER_CACHE "${CMAKE_CURRENT_SOURCE_DIR}/.cache/content-blocker/release"
    CACHE PATH "Directory containing the bootstrapped content-blocker shared library")
if(APPLE)
    set(omaweb_content_blocker_library
        "${OMAWEB_CONTENT_BLOCKER_CACHE}/libomaweb_content_blocker.dylib")
elseif(UNIX)
    set(omaweb_content_blocker_library
        "${OMAWEB_CONTENT_BLOCKER_CACHE}/libomaweb_content_blocker.so")
else()
    message(FATAL_ERROR "The content-blocker bootstrap currently supports macOS and Linux")
endif()
if(NOT EXISTS "${omaweb_content_blocker_library}")
    message(FATAL_ERROR
        "Missing bootstrapped content blocker. Run scripts/bootstrap_content_blocker.sh")
endif()
if(NOT EXISTS "${omaweb_content_blocker_library}.sha256")
    message(FATAL_ERROR "Missing checksum for the bootstrapped content blocker")
endif()
file(STRINGS "${omaweb_content_blocker_library}.sha256" omaweb_content_blocker_checksum_line
    LIMIT_COUNT 1)
string(REGEX MATCH "^[0-9a-fA-F]+" omaweb_content_blocker_expected_checksum
    "${omaweb_content_blocker_checksum_line}")
file(SHA256 "${omaweb_content_blocker_library}" omaweb_content_blocker_actual_checksum)
if(NOT omaweb_content_blocker_expected_checksum STREQUAL omaweb_content_blocker_actual_checksum)
    message(FATAL_ERROR "The bootstrapped content-blocker checksum does not match")
endif()
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/content-blocker/LADYBIRD_REVISION"
    omaweb_ladybird_revision LIMIT_COUNT 1)

# uBlock Origin's scriptlet library and substitute resources. The content
# blocker builds their descriptor files into its own binary, so the pin belongs
# to the bootstrap rather than to this build; the integrity test below is what
# keeps the copies honest.
set(omaweb_ubo_scriptlets_root "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ubo-scriptlets")

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/security/baseline.json" omaweb_security_baseline)
string(JSON omaweb_approved_qtwebengine GET "${omaweb_security_baseline}" qtwebengine)
string(JSON omaweb_approved_chromium GET "${omaweb_security_baseline}" chromium)
string(JSON omaweb_approved_chromium_security_patch
    GET "${omaweb_security_baseline}" chromiumSecurityPatch)
message(STATUS "Omaweb approved engine baseline: QtWebEngine "
    "${omaweb_approved_qtwebengine} / Chromium ${omaweb_approved_chromium_security_patch}")

# `CorePrivate` is one header in `ExtensionPackage.cpp`: `QZipReader`, which
# Qt ships privately and which is what reads a store package's archive. Writing
# a ZIP reader by hand, or taking a dependency for one, would both be worse
# than a header that has been in the same place since Qt 5.
# `NetworkPrivate` is `qIsEffectiveTLD` in `LinkRules.cpp`, the public suffix
# list Qt compiles in for its own cookie jar. A whole-site Link rule names a
# registrable domain, and a second copy of the list would go stale apart from
# the one Qt already ships and updates.
# `LinguistTools` is a build tool only: it refreshes and compiles the translation
# catalogues under translations/.
# `ShaderTools` is a build tool only: it compiles the Start page's CRT glass
# (src/ui/shaders) to the shader packs Qt Quick loads at runtime.
set(omaweb_qt_components
    Concurrent Core CorePrivate Gui LinguistTools Network NetworkPrivate Qml Quick QuickControls2
    ShaderTools Sql
)
if(UNIX AND NOT APPLE)
    # The desktop's notification service is a session-bus service, so the Linux
    # platform layer needs D-Bus. macOS reaches its own through AppKit.
    #
    # `GuiPrivate` is one call in `LinuxPortalWindow.cpp`, which says why it is
    # the only route to the name a portal takes for a parent window.
    list(APPEND omaweb_qt_components DBus GuiPrivate)
endif()
if(OMAWEB_BUILD_BROWSER)
    # `WebEngineQuickPrivate` is for `QtProfileSettings.cpp`; its target says why.
    list(APPEND omaweb_qt_components WebEngineCore WebEngineQuick WebEngineQuickPrivate)
endif()
if(BUILD_TESTING)
    # `GuiPrivate` for the UI tests' frame-time probe, which reads a frame's
    # GPU time off the window's `QRhi`, a header Qt ships as private. Only the
    # test links it; a Qt that moves it breaks the probe's build, not the
    # browser.
    list(APPEND omaweb_qt_components Test QuickTest GuiPrivate)
endif()

# Qt warns on every configure that a private module ties the build to one Qt
# version and may crash against another. The warning is right about what it
# describes and does not describe how Omaweb is built: it is compiled from
# source against the Qt it links, and the package depends on that Qt, so the
# two cannot come apart in a distributed build. Left on, it is a warning nobody
# can act on, printed every time, which is how people learn to read past CMake
# warnings that do matter. It is turned off for this call and turned back on
# after it, so a private module added later is warned about the same way this
# one was.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 6.11 REQUIRED COMPONENTS ${omaweb_qt_components})
set(QT_NO_PRIVATE_MODULE_WARNING OFF)

# CNAME uncloaking needs the engine patch that lets a request interceptor ask
# for the host's DNS aliases (ADR 0050). Unlike a Known extension, the patch is
# visible in the engine's own headers, so the build asks them rather than being
# told: an Omaweb built against a stock QtWebEngine reports the capability absent.
set(OMAWEB_CNAME_UNCLOAKING OFF)
set(OMAWEB_PAGE_CERTIFICATES OFF)
set(OMAWEB_EXTENSION_WINDOW_GEOMETRY OFF)
set(OMAWEB_AGENT_NETWORK OFF)
if(OMAWEB_BUILD_BROWSER)
    include(CheckCXXSourceCompiles)
    # The same Qt the adapter links, in the same order, so the probe reads the
    # header the adapter will be compiled against. On a machine that also has a
    # stock QtWebEngine beside the rest of Qt, the rest of Qt's search path
    # finds that one first.
    set(CMAKE_REQUIRED_LIBRARIES Qt6::Core Qt6::Qml Qt6::Quick Qt6::WebEngineCore
        Qt6::WebEngineQuick)
    check_cxx_source_compiles([=[
        #include <QtWebEngineCore/qwebengineurlrequestinfo.h>
        int main()
        {
            void (QWebEngineUrlRequestInfo::*ask)() = &QWebEngineUrlRequestInfo::requestDnsAliases;
            QStringList (QWebEngineUrlRequestInfo::*read)() const = &QWebEngineUrlRequestInfo::dnsAliases;
            return ask && read ? 0 : 1;
        }
    ]=] OMAWEB_ENGINE_OFFERS_DNS_ALIASES)
    # The certificate view reads the chain a page arrived over from a finished
    # load, which is another patch in the series. The chain a certificate
    # failure carries is stock Qt, so without the patch the view still shows
    # the certificate the interstitial refused.
    check_cxx_source_compiles([=[
        #include <QtWebEngineCore/qwebengineloadinginfo.h>
        int main()
        {
            QList<QSslCertificate> (QWebEngineLoadingInfo::*read)() const
                = &QWebEngineLoadingInfo::certificateChain;
            return read ? 0 : 1;
        }
    ]=] OMAWEB_ENGINE_OFFERS_PAGE_CERTIFICATES)
    # An extension reads where its window is through chrome.windows, and only
    # the application knows, which another patch in the series lets it say
    # (#684). Without the patch the engine reports no position or size, and an
    # extension that places a window from them opens none.
    check_cxx_source_compiles([=[
        #include <QtWebEngineCore/qwebengineextensionmanager.h>
        int main()
        {
            void (QWebEngineExtensionManager::*answer)(std::function<QRect(const QObject *)>)
                = &QWebEngineExtensionManager::setWindowGeometryProvider;
            return answer ? 0 : 1;
        }
    ]=] OMAWEB_ENGINE_OFFERS_WINDOW_GEOMETRY)
    # An Agent reads a tab's network through a debugging session of that page
    # alone, which another patch in the series gives Qt (#373). Without it,
    # `network` and `request` are refused as unsupported.
    check_cxx_source_compiles([=[
        #include <QtWebEngineCore/qwebenginedevtoolssession.h>
        int main()
        {
            bool (QWebEngineDevToolsSession::*attach)(const QString &)
                = &QWebEngineDevToolsSession::attach;
            return attach ? 0 : 1;
        }
    ]=] OMAWEB_ENGINE_OFFERS_DEVTOOLS_SESSION)
    unset(CMAKE_REQUIRED_LIBRARIES)
    if(OMAWEB_ENGINE_OFFERS_DNS_ALIASES)
        set(OMAWEB_CNAME_UNCLOAKING ON)
    endif()
    if(OMAWEB_ENGINE_OFFERS_PAGE_CERTIFICATES)
        set(OMAWEB_PAGE_CERTIFICATES ON)
    endif()
    if(OMAWEB_ENGINE_OFFERS_WINDOW_GEOMETRY)
        set(OMAWEB_EXTENSION_WINDOW_GEOMETRY ON)
    endif()
    if(OMAWEB_ENGINE_OFFERS_DEVTOOLS_SESSION)
        set(OMAWEB_AGENT_NETWORK ON)
    endif()
endif()

add_library(omaweb-adblock-rust SHARED IMPORTED GLOBAL)
set_target_properties(omaweb-adblock-rust PROPERTIES
    IMPORTED_LOCATION "${omaweb_content_blocker_library}"
    # The bootstrapped library carries no soname, so linking it by path would
    # record that path as the dependency itself and no runpath would ever be
    # consulted. An installed copy would then look for the library in whatever
    # directory happened to build it. Saying so makes CMake link it by name and
    # leave finding it to the runpath.
    IMPORTED_NO_SONAME TRUE
)

add_library(omaweb-content-blocking STATIC
    src/content-blocking/ContentMatcher.cpp
    src/content-blocking/ContentMatcher.h
    src/content-blocking/omaweb_blocker.h
)
set_target_properties(omaweb-content-blocking PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(omaweb-content-blocking PUBLIC src/content-blocking)
target_link_libraries(omaweb-content-blocking PUBLIC
    Qt6::Core
    Qt6::Network
    PRIVATE Qt6::Concurrent omaweb-adblock-rust
)

function(omaweb_declarative_fixture_target target)
    # Fixture declarations intentionally omit fields whose domain defaults are under test.
    target_compile_options(${target} PRIVATE
        $<$<CXX_COMPILER_ID:Clang>:-Wno-missing-designated-field-initializers>
    )
endfunction()

omaweb_strict_target(omaweb-content-blocking)

add_library(omaweb-core STATIC
    src/content-blocking/ContentBlocker.cpp
    src/content-blocking/ContentBlocker.h
    src/core/AddressWatch.cpp
    src/core/AddressWatch.h
    src/core/AgentActivityLog.cpp
    src/core/AgentActivityLog.h
    src/core/AgentControl.cpp
    src/core/AgentControl.h
    src/core/AgentSetup.cpp
    src/core/AgentSetup.h
    src/core/BrowserStateExchange.cpp
    src/core/BrowserStateExchange.h
    src/core/BrowserController.cpp
    src/core/BrowserController.h
    src/core/ControlSocket.cpp
    src/core/ControlSocket.h
    src/core/DevelopmentLaunch.cpp
    src/core/DevelopmentLaunch.h
    src/core/DownloadPolicy.cpp
    src/core/DownloadPolicy.h
    src/core/Downloads.cpp
    src/core/Downloads.h
    src/core/FontSettings.cpp
    src/core/FontSettings.h
    src/core/GlobalPrivacyControl.cpp
    src/core/HttpsOnly.cpp
    src/core/HttpsOnly.h
    src/core/PageDarkening.cpp
    src/core/PageDarkening.h
    src/core/SiteStyles.cpp
    src/core/SiteStyles.h
    src/core/GlobalPrivacyControl.h
    src/core/SecureDns.cpp
    src/core/SecureDns.h
    src/core/HardwareVideoDecode.cpp
    src/core/HardwareVideoDecode.h
    src/core/HistoryQuery.cpp
    src/core/HistoryQuery.h
    src/core/EnginePaths.cpp
    src/core/EnginePaths.h
    src/core/EngineSuggestions.cpp
    src/core/EngineSuggestions.h
    src/core/ExtensionInstaller.cpp
    src/core/ExtensionInstaller.h
    src/core/ExtensionPackage.cpp
    src/core/ExtensionPackage.h
    src/core/KnownExtensions.cpp
    src/core/KnownExtensions.h
    src/core/HistorySearch.cpp
    src/core/HistorySearch.h
    src/core/KeyboardNavigation.cpp
    src/core/KeyboardNavigation.h
    src/core/LinkRules.cpp
    src/core/LinkRules.h
    src/core/LocaleReport.cpp
    src/core/LocaleReport.h
    src/core/PaymentCardKeyring.cpp
    src/core/PaymentCardKeyring.h
    src/core/PaymentCards.cpp
    src/core/PaymentCards.h
    src/core/RetainedTab.h
    src/core/SessionSiteState.cpp
    src/core/SessionSiteState.h
    src/core/ReleaseCheck.cpp
    src/core/ReleaseCheck.h
    src/core/ReleaseWatch.cpp
    src/core/ReleaseWatch.h
    src/core/AgentsFile.cpp
    src/core/AgentsFile.h
    src/core/SettingsFile.cpp
    src/core/SettingsFile.h
    src/core/SettingsMigration.cpp
    src/core/SettingsMigration.h
    src/core/PageScale.cpp
    src/core/PageScale.h
    src/core/ProblemRecording.cpp
    src/core/ProblemRecording.h
    src/core/ProblemReporter.cpp
    src/core/ProblemReporter.h
    src/core/SidebarOpacity.cpp
    src/core/SidebarOpacity.h
    src/core/GestureSettings.cpp
    src/core/GestureSettings.h
    src/core/PrivateSessionStore.cpp
    src/core/PrivateSessionStore.h
    src/core/SessionStore.h
    src/core/SqliteSessionStore.cpp
    src/core/SqliteSessionStore.h
    src/core/StartupPhases.cpp
    src/core/StartupPhases.h
    src/core/StoredFavicons.cpp
    src/core/StoredFavicons.h
    src/core/ThreadedSessionStore.cpp
    src/core/ThreadedSessionStore.h
    src/core/Translations.cpp
    src/core/Translations.h
    src/core/SoundingTabs.cpp
    src/core/SoundingTabs.h
    src/core/NeighbourSpace.cpp
    src/core/NeighbourSpace.h
    src/core/SidebarRowModel.cpp
    src/core/SidebarRowModel.h
    src/core/SpaceListModel.cpp
    src/core/SpaceListModel.h
    src/core/SpaceProject.cpp
    src/core/SpaceProject.h
    src/core/SpaceStorage.cpp
    src/core/SpaceStorage.h
    src/core/SyncFeature.h
    src/core/SyncLauncher.cpp
    src/core/SyncLauncher.h
    src/core/FolderState.h
    src/core/TabListModel.cpp
    src/core/TabListModel.h
    src/core/WindowCapabilities.h
    src/core/WebRtcPolicy.cpp
    src/core/WebRtcPolicy.h
    src/core/WindowManager.cpp
    src/core/WindowManager.h
)
set_target_properties(omaweb-core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(omaweb-core PUBLIC src/core src/content-blocking)
# OpenSSL verifies a store package's publisher signature. Qt links it already
# for TLS but exposes no signing, and a browser that installs signed packages
# needs to check the signature itself rather than trust the transport.
find_package(PkgConfig REQUIRED)
pkg_check_modules(LIBCRYPTO REQUIRED IMPORTED_TARGET libcrypto)
target_link_libraries(omaweb-core
    PUBLIC omaweb-agent-client Qt6::Core Qt6::Network Qt6::Qml Qt6::Sql
    PRIVATE Qt6::Concurrent Qt6::CorePrivate Qt6::NetworkPrivate PkgConfig::LIBCRYPTO
    omaweb-content-blocking)
# Payment cards are kept in the desktop's Secret Service (ADR 0053), which the
# core reaches through libsecret on Linux. Elsewhere the core builds without
# it, and a machine with no Secret Service has no payment cards.
if(UNIX AND NOT APPLE)
    pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
    target_sources(omaweb-core PRIVATE src/core/SecretServiceKeyring.cpp)
    target_compile_definitions(omaweb-core PRIVATE OMAWEB_SECRET_SERVICE)
    target_link_libraries(omaweb-core PRIVATE PkgConfig::LIBSECRET)
endif()
omaweb_strict_target(omaweb-core)
# The page-side half of procedural cosmetic filtering (ADR 0052): Brave's
# vendored matcher and the dispatch that acts on what it finds. Built into the
# library, as the scriptlets are into the content blocker, so no build reads
# them off disk at runtime.
qt_add_resources(omaweb-core "omaweb_procedural_filters"
    PREFIX "/omaweb/content-blocking"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}"
    FILES
        third_party/brave-procedural-filters/procedural_filters.js
        src/content-blocking/procedural-actions.js
)

if(OMAWEB_BUILD_SYNC)
    if(NOT UNIX OR APPLE)
        message(FATAL_ERROR "The Sync Feature module currently supports Linux only")
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium)
    set(omaweb_sync_installed_askpass
        "${CMAKE_INSTALL_FULL_LIBEXECDIR}/omaweb/omaweb-sync-askpass")
    add_executable(omaweb-sync-askpass modules/sync/AskPass.cpp)
    omaweb_strict_target(omaweb-sync-askpass)
    add_library(omaweb-sync SHARED
        modules/sync/ForgeProvider.h
        modules/sync/GitHubForge.cpp
        modules/sync/GitHubForge.h
        modules/sync/LinuxSecretStore.cpp
        modules/sync/LinuxSecretStore.h
        modules/sync/LocalSyncState.cpp
        modules/sync/LocalSyncState.h
        modules/sync/SecretStore.h
        modules/sync/SyncError.h
        modules/sync/SyncSetup.cpp
        modules/sync/SyncSetup.h
        modules/sync/SyncModule.cpp
        modules/sync/SyncModule.h
    )
    target_include_directories(omaweb-sync PUBLIC modules/sync)
    target_link_libraries(omaweb-sync PUBLIC omaweb-core PRIVATE
        PkgConfig::LIBSECRET
        PkgConfig::SODIUM
    )
    target_compile_definitions(omaweb-sync PRIVATE
        OMAWEB_GITHUB_APP_CLIENT_ID="${OMAWEB_GITHUB_APP_CLIENT_ID}"
        OMAWEB_GITHUB_APP_SLUG="${OMAWEB_GITHUB_APP_SLUG}"
        OMAWEB_SYNC_ASKPASS_PATH="$<TARGET_FILE:omaweb-sync-askpass>"
        OMAWEB_SYNC_INSTALLED_ASKPASS_PATH="${omaweb_sync_installed_askpass}"
    )
    add_dependencies(omaweb-sync omaweb-sync-askpass)
    set_target_properties(omaweb-sync PROPERTIES AUTOMOC ON)
    set_target_properties(omaweb-sync PROPERTIES INSTALL_RPATH "$ORIGIN:$ORIGIN/..")
    omaweb_strict_target(omaweb-sync)
    qt_add_plugin(omaweb-sync-plugin
        CLASS_NAME SyncPlugin
        PLUGIN_TYPE omaweb
        modules/sync/SyncAccount.cpp
        modules/sync/SyncAccount.h
        modules/sync/SyncController.cpp
        modules/sync/SyncController.h
        modules/sync/SyncPlugin.cpp
        modules/sync/SyncPlugin.h
    )
    target_link_libraries(omaweb-sync-plugin PRIVATE omaweb-sync omaweb-core Qt6::Concurrent)
    target_include_directories(omaweb-sync-plugin PRIVATE modules/sync src/core)
    target_compile_definitions(omaweb-sync-plugin PRIVATE
        OMAWEB_GITHUB_APP_CLIENT_ID="${OMAWEB_GITHUB_APP_CLIENT_ID}"
        OMAWEB_GITHUB_APP_SLUG="${OMAWEB_GITHUB_APP_SLUG}"
    )
    set_target_properties(omaweb-sync-plugin PROPERTIES INSTALL_RPATH "$ORIGIN:$ORIGIN/..")
    omaweb_strict_target(omaweb-sync-plugin)
    install(TARGETS omaweb-sync omaweb-sync-plugin omaweb-sync-askpass
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/omaweb/modules"
        RUNTIME DESTINATION "${CMAKE_INSTALL_LIBEXECDIR}/omaweb"
    )
endif()

add_library(omaweb-ui STATIC
    src/ui/CssHighlighter.cpp
    src/ui/CssHighlighter.h
    src/ui/FaviconTint.cpp
    src/ui/FaviconTint.h
    src/ui/KitTheme.cpp
    src/ui/KitTheme.h
    src/ui/LifeBoard.cpp
    src/ui/LifeBoard.h
    src/ui/InputOrigin.cpp
    src/ui/InputOrigin.h
    src/ui/SpaceSwipe.cpp
    src/ui/SpaceSwipe.h
    src/ui/WindowSwipe.cpp
    src/ui/WindowSwipe.h
    src/ui/PrimaryHold.cpp
    src/ui/PrimaryHold.h
    src/ui/Scenes.cpp
    src/ui/Scenes.h
    src/ui/StoredFaviconProvider.cpp
    src/ui/StoredFaviconProvider.h
    src/ui/SystemClipboard.cpp
    src/ui/SystemClipboard.h
    src/ui/ThemeController.cpp
    src/ui/ThemeController.h
)
target_include_directories(omaweb-ui PUBLIC src/ui)
if(OMAWEB_KEY_EVENT_LOG)
    target_sources(omaweb-ui PRIVATE src/ui/KeyEventLog.cpp src/ui/KeyEventLog.h)
endif()
target_link_libraries(omaweb-ui PUBLIC omaweb-core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick)
omaweb_strict_target(omaweb-ui)
# The Scenes' parameter files, shared with the website, which reads them from
# the same directory.
qt_add_resources(omaweb-ui "omaweb_scenes"
    PREFIX "/omaweb/scenes"
    BASE "share/scenes"
    FILES
        "share/scenes/crt-road.json"
        "share/scenes/game-of-life.json"
        "share/scenes/night-sky.json"
        "share/scenes/vector-terrain.json"
        "share/scenes/radar.json"
        "share/scenes/hyperspace.json"
        "share/scenes/telemetry.json"
)
qt_add_shaders(omaweb-ui "omaweb_shaders"
    PREFIX "/omaweb/shaders"
    BASE "src/ui/shaders"
    FILES
        "src/ui/shaders/crtglass.frag"
        "src/ui/shaders/dither.frag"
        "src/ui/shaders/grade.frag"
        "src/ui/shaders/halation.frag"
        "src/ui/shaders/rimlight.frag"
        "src/ui/shaders/trail.frag"
)

# The vendored Omarchy component kit imports Quickshell types. Omaweb supplies
# the small subset the kit's shared components need instead of patching the
# copies, so a sync stays a review of upstream's diff. See
# third_party/omarchy-shell/README.md.
add_library(omaweb-quickshell-shim STATIC
    src/ui/quickshell-shim/Quickshell.cpp
    src/ui/quickshell-shim/Quickshell.h
    src/ui/quickshell-shim/QuickshellHyprland.cpp
    src/ui/quickshell-shim/QuickshellHyprland.h
    src/ui/quickshell-shim/QuickshellIo.cpp
    src/ui/quickshell-shim/QuickshellIo.h
    src/ui/quickshell-shim/QuickshellPipewire.cpp
    src/ui/quickshell-shim/QuickshellPipewire.h
)
target_include_directories(omaweb-quickshell-shim PUBLIC src/ui/quickshell-shim)
target_link_libraries(omaweb-quickshell-shim PUBLIC Qt6::Core Qt6::Qml Qt6::QuickControls2)
set_target_properties(omaweb-quickshell-shim PROPERTIES AUTOMOC ON)

# The shim's qmldir files ride in the shim's own resource, so every target that
# links it resolves `import Quickshell` the same way whether the rest of the QML
# comes from the source tree or from a resource.
qt_add_resources(omaweb-quickshell-shim "omaweb_quickshell_shim_qml"
    PREFIX "/omaweb/quickshell-shim"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/quickshell-shim/qml"
    FILES
        src/ui/quickshell-shim/qml/Quickshell/qmldir
        src/ui/quickshell-shim/qml/Quickshell/Hyprland/qmldir
        src/ui/quickshell-shim/qml/Quickshell/Io/qmldir
        src/ui/quickshell-shim/qml/Quickshell/Services/Pipewire/qmldir
)
omaweb_strict_target(omaweb-quickshell-shim)

# The manifest is the single list of vendored files: the resource build, the
# integrity test, and scripts/sync_omarchy_ui.py all read it.
set(omaweb_omarchy_root "${CMAKE_CURRENT_SOURCE_DIR}/third_party/omarchy-shell")
file(READ "${omaweb_omarchy_root}/MANIFEST.json" omaweb_omarchy_manifest)
string(JSON omaweb_omarchy_manifest_files GET "${omaweb_omarchy_manifest}" files)
string(JSON omaweb_omarchy_file_count LENGTH "${omaweb_omarchy_manifest_files}")
set(omaweb_omarchy_commons_files "")
set(omaweb_omarchy_ui_files "")
if(omaweb_omarchy_file_count GREATER 0)
    math(EXPR omaweb_omarchy_last_file "${omaweb_omarchy_file_count} - 1")
    foreach(index RANGE 0 ${omaweb_omarchy_last_file})
        string(JSON omaweb_omarchy_file MEMBER "${omaweb_omarchy_manifest_files}" ${index})
        # Only the QML module tree is built, one module per directory; the
        # manifest also tracks upstream's license text. The qmldir files are
        # the module boundary and travel with their module separately.
        if(omaweb_omarchy_file MATCHES "^qs/Commons/.*\\.(qml|js)$")
            list(APPEND omaweb_omarchy_commons_files
                "third_party/omarchy-shell/${omaweb_omarchy_file}")
        elseif(omaweb_omarchy_file MATCHES "^qs/Ui/.*\\.(qml|js)$")
            list(APPEND omaweb_omarchy_ui_files "third_party/omarchy-shell/${omaweb_omarchy_file}")
        endif()
    endforeach()
endif()

add_library(omaweb-engine-api STATIC
    "src/engine/api/EngineCapabilities.cpp"
    src/engine/api/ContentBlockerContract.cpp
    src/engine/api/ContentBlockerContract.h
    src/engine/api/EngineCapabilities.h
    src/engine/api/EngineViewContract.cpp
    src/engine/api/EngineViewContract.h
    src/engine/api/CertificateChain.cpp
    src/engine/api/CertificateChain.h
    src/engine/api/EngineBuild.cpp
    src/engine/api/EngineBuild.h
    src/engine/api/PageImages.cpp
    src/engine/api/PageImages.h
    src/engine/api/QmlContract.cpp
    src/engine/api/QmlContract.h
)
target_include_directories(omaweb-engine-api PUBLIC src/engine/api)
target_link_libraries(omaweb-engine-api PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml)
target_compile_definitions(omaweb-engine-api PUBLIC
    OMAWEB_KNOWN_EXTENSIONS=$<BOOL:${OMAWEB_KNOWN_EXTENSIONS}>
    OMAWEB_CNAME_UNCLOAKING=$<BOOL:${OMAWEB_CNAME_UNCLOAKING}>
    OMAWEB_PAGE_CERTIFICATES=$<BOOL:${OMAWEB_PAGE_CERTIFICATES}>
    OMAWEB_EXTENSION_WINDOW_GEOMETRY=$<BOOL:${OMAWEB_EXTENSION_WINDOW_GEOMETRY}>
    OMAWEB_AGENT_NETWORK=$<BOOL:${OMAWEB_AGENT_NETWORK}>)
omaweb_strict_target(omaweb-engine-api)

# The pool belongs to engines that paint on the GPU, so the Qt browser does
# not link it: only this test, and the Ladybird variant, do.
pkg_check_modules(OMAWEB_EGL QUIET IMPORTED_TARGET egl glesv2)
pkg_check_modules(GBM QUIET IMPORTED_TARGET gbm)
if(TARGET PkgConfig::OMAWEB_EGL AND TARGET PkgConfig::GBM)
    add_library(omaweb-dmabuf-frames STATIC
        src/engine/dmabuf/DmaBufFrame.h
        src/engine/dmabuf/DmaBufTexturePool.cpp
        src/engine/dmabuf/DmaBufTexturePool.h
    )
    target_include_directories(omaweb-dmabuf-frames PUBLIC src/engine/dmabuf)
    target_link_libraries(omaweb-dmabuf-frames PUBLIC Qt6::Core PkgConfig::OMAWEB_EGL)
    omaweb_strict_target(omaweb-dmabuf-frames)
    if(BUILD_TESTING)
        qt_add_executable(omaweb-dmabuf-texture-pool-tests tests/engine/tst_dmabuftexturepool.cpp)
        target_link_libraries(omaweb-dmabuf-texture-pool-tests PRIVATE
            omaweb-dmabuf-frames PkgConfig::GBM Qt6::Test)
        omaweb_strict_target(omaweb-dmabuf-texture-pool-tests)
        add_test(NAME omaweb-dmabuf-texture-pool COMMAND omaweb-dmabuf-texture-pool-tests)
    endif()
endif()

# The Ladybird variant is its own build (ADR 0073). Nothing of it is configured
# unless a preset asks, so a Qt edit never reaches it. It follows the engine API
# and the Qt packages it builds on.
if(OMAWEB_BUILD_LADYBIRD)
    add_subdirectory(src/engine/ladybird)
endif()

if(OMAWEB_BUILD_BROWSER)
    add_library(omaweb-engine-qt STATIC
        src/engine/qt/PageGlide.cpp
        src/engine/qt/PageGlide.h
        src/engine/qt/QtHistorySwipe.cpp
        src/engine/qt/QtHistorySwipe.h
        src/engine/qt/QtAgentInput.cpp
        src/engine/qt/QtAgentInput.h
        src/engine/qt/QtAgentNetwork.cpp
        src/engine/qt/QtAgentNetwork.h
        src/engine/qt/QtPageScripts.cpp
        src/engine/qt/QtPageScripts.h
        src/engine/qt/QtCertificates.cpp
        src/engine/qt/QtCertificates.h
        src/engine/qt/QtNetworkEvents.cpp
        src/engine/qt/QtNetworkEvents.h
        src/engine/qt/QtContentBlocker.cpp
        src/engine/qt/QtContentBlocker.h
        src/engine/qt/QtCookiePolicy.cpp
        src/engine/qt/QtCookiePolicy.h
        src/engine/qt/QtDiagnosticOverrides.cpp
        src/engine/qt/QtDiagnosticOverrides.h
        src/engine/qt/QtDrawnFavicons.cpp
        src/engine/qt/QtDrawnFavicons.h
        src/engine/qt/QtEnginePaths.cpp
        src/engine/qt/QtEnginePaths.h
        src/engine/qt/QtExtensionWindows.cpp
        src/engine/qt/QtExtensionWindows.h
        src/engine/qt/QtHeldDownloads.cpp
        src/engine/qt/QtHeldDownloads.h
        src/engine/qt/QtPageFonts.cpp
        src/engine/qt/QtPageFonts.h
        src/engine/qt/QtPageGlide.cpp
        src/engine/qt/QtPageGlide.h
        src/engine/qt/QtPageInput.h
        src/engine/qt/QtProfileSettings.cpp
        src/engine/qt/QtProfileSettings.h
        src/engine/qt/QtWebRtcPolicy.cpp
        src/engine/qt/QtWebRtcPolicy.h
        src/engine/qt/QtSecureDns.cpp
        src/engine/qt/QtSecureDns.h
    )
    target_sources(omaweb-engine-qt PUBLIC src/engine/qt/EngineView.qml)
    target_include_directories(omaweb-engine-qt PUBLIC src/engine/qt)
    # `Qt6::WebEngineQuickPrivate` is here for one member, and `QtProfileSettings.cpp`
    # says why: the settings a Quick profile carries are Qt's to reach and Qt
    # does not offer them publicly. `Qt6::CorePrivate` is what its header
    # includes. The same terms as `Qt6::GuiPrivate` below apply, and the call
    # checks the running Qt is the compiled one.
    target_link_libraries(omaweb-engine-qt PUBLIC
        omaweb-core
        omaweb-engine-api
        Qt6::WebEngineCore
        Qt6::WebEngineQuick
        PRIVATE
        Qt6::CorePrivate
        Qt6::WebEngineQuickPrivate
    )
    omaweb_strict_target(omaweb-engine-qt)
    # The page verbs' own script travels with the adapter that runs it, in
    # whichever way the QML is shipped.
    qt_add_resources(omaweb-engine-qt "omaweb_agent_page_script"
        PREFIX "/omaweb/engine-qt"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/api"
        FILES src/engine/api/agent-page.js src/engine/api/site-style-picker.js
    )
endif()

add_library(omaweb-platform STATIC
    src/platform/AppIcon.cpp
    src/platform/AppIcon.h
    src/platform/BrowserTheme.cpp
    src/platform/BrowserTheme.h
    src/platform/ColorScheme.h
    src/platform/DefaultBrowser.cpp
    src/platform/DefaultBrowser.h
    src/platform/DesktopTextScaling.cpp
    src/platform/DesktopTextScaling.h
    src/platform/ExternalProtocolHandler.cpp
    src/platform/ExternalProtocolHandler.h
    src/platform/FileChooser.cpp
    src/platform/FileChooser.h
    src/platform/InputMethod.cpp
    src/platform/InputMethod.h
    src/platform/MediaAnnouncer.cpp
    src/platform/MediaAnnouncer.h
    src/platform/OmarchyTheme.cpp
    src/platform/OmarchyTheme.h
    src/platform/PagePrinter.cpp
    src/platform/PagePrinter.h
    src/platform/PageSnapshot.cpp
    src/platform/PageSnapshot.h
    src/platform/PortalWindow.h
    src/platform/ProcessResources.cpp
    src/platform/ProcessResources.h
    src/platform/RunningBrowser.h
    src/platform/RuntimeSecurity.cpp
    src/platform/RuntimeSecurity.h
    src/platform/SavedDownload.cpp
    src/platform/SavedDownload.h
    src/platform/SystemMotion.cpp
    src/platform/SystemMotion.h
    src/platform/SystemNotifier.cpp
    src/platform/SystemNotifier.h
    src/platform/TelemetrySampler.cpp
    src/platform/TelemetrySampler.h
    src/platform/TouchpadHold.h
    src/platform/WindowActivation.cpp
    src/platform/WindowActivation.h
    src/platform/WindowAppId.cpp
    src/platform/WindowAppId.h
    src/platform/WindowChrome.h
    src/platform/WindowExposure.cpp
    src/platform/WindowExposure.h
)
target_include_directories(omaweb-platform PUBLIC src/platform)
target_link_libraries(omaweb-platform PUBLIC Qt6::Gui Qt6::Qml Qt6::Quick PRIVATE Qt6::Concurrent)
target_compile_definitions(omaweb-platform PUBLIC
    OMAWEB_APPROVED_QTWEBENGINE="${omaweb_approved_qtwebengine}"
    OMAWEB_APPROVED_CHROMIUM="${omaweb_approved_chromium}"
    OMAWEB_APPROVED_CHROMIUM_SECURITY_PATCH="${omaweb_approved_chromium_security_patch}"
)
if(APPLE)
    enable_language(OBJCXX)
    find_library(OMAWEB_APPKIT_FRAMEWORK AppKit REQUIRED)
    find_library(OMAWEB_QUARTZCORE_FRAMEWORK QuartzCore REQUIRED)
    # Quartz is the umbrella that carries PDFKit, which draws and prints the
    # PDF the engine renders a page into.
    find_library(OMAWEB_QUARTZ_FRAMEWORK Quartz REQUIRED)
    # The desktop's notification service, which is a bundle service: it
    # identifies the notifying application by its bundle identifier.
    find_library(OMAWEB_USER_NOTIFICATIONS_FRAMEWORK UserNotifications REQUIRED)
    target_sources(omaweb-platform PRIVATE
        src/platform/RunningBrowser.cpp
        src/platform/MacColorScheme.cpp
        src/platform/MacDesktopTextScaling.cpp
        src/platform/MacExternalProtocolHandler.mm
        src/platform/MacFileChooser.cpp
        src/platform/MacPagePrinter.mm
        src/platform/MacSystemMotion.mm
        src/platform/MacSystemNotifier.mm
        src/platform/MacTouchpadHold.cpp
        src/platform/MacWindowAppId.cpp
        src/platform/MacWindowChrome.mm
    )
    target_link_libraries(omaweb-platform PRIVATE
        ${OMAWEB_APPKIT_FRAMEWORK}
        ${OMAWEB_QUARTZCORE_FRAMEWORK}
        ${OMAWEB_QUARTZ_FRAMEWORK}
        ${OMAWEB_USER_NOTIFICATIONS_FRAMEWORK}
    )
else()
    target_sources(omaweb-platform PRIVATE
        src/platform/LinuxColorScheme.cpp
        src/platform/LinuxDefaultBrowser.cpp
        src/platform/LinuxDesktopTextScaling.cpp
        src/platform/LinuxFileChooser.cpp
        src/platform/LinuxPagePrinter.cpp
        src/platform/LinuxPortalSettings.cpp
        src/platform/LinuxPortalSettings.h
        src/platform/LinuxPortalWindow.cpp
        src/platform/LinuxMediaAnnouncer.cpp
        src/platform/LinuxRunningBrowser.cpp
        src/platform/LinuxSystemMotion.cpp
        src/platform/LinuxSystemNotifier.cpp
        src/platform/LinuxTouchpadHold.cpp
        src/platform/LinuxWindowAppId.cpp
        src/platform/ReturnPrefetch.cpp
        src/platform/ReturnPrefetch.h
        src/platform/WindowChrome.cpp
    )
    # `Qt6::GuiPrivate` is here for one call, and `LinuxPortalWindow.cpp` says
    # why: the name a portal takes for a parent window is Qt's to give and Qt
    # does not offer it publicly.
    #
    # A Qt that renames or removes it breaks the build, which is the harmless
    # case. A Qt that keeps the name and moves it in the vtable does not, and
    # printing would then call whatever took its place. That is the real cost
    # of the private call, it is confined to printing, and the answer to it is
    # a rebuild against the Qt in front of it rather than anything in the code.
    #
    # `LinuxWindowAppId.cpp` is the other use, for the same reason: the name a
    # Tab window gives the compositor (ADR 0062). It reads the window's
    # `xdg_toplevel` through Qt's private Wayland window interface and is
    # guarded the same way. It sends the request with libwayland-client
    # itself, which `qt6-base` already depends on. `LinuxTouchpadHold.cpp`
    # binds a protocol Qt leaves unbound with it too, through Qt's public
    # Wayland application interface.
    #
    # `LinuxColorScheme.cpp` stands in front of the platform theme so a colour
    # scheme the desktop's theme drops still reaches pages (#1003). It subclasses
    # a QPA class, so it stands there only on the Qt it was compiled against.
    target_link_libraries(omaweb-platform PRIVATE Qt6::DBus Qt6::GuiPrivate Qt6::Network)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
    target_link_libraries(omaweb-platform PRIVATE PkgConfig::WAYLAND_CLIENT)
endif()
omaweb_strict_target(omaweb-platform)

set(omaweb_ui_files
    src/ui/Main.qml
    src/ui/AgentActivityPage.qml
    src/ui/AuxiliaryWindow.qml
    src/ui/BrowserCommands.qml
    src/ui/ChromeButton.qml
    src/ui/ChromeMenu.qml
    src/ui/ChromeScrollBar.qml
    src/ui/Omnibar.qml
    src/ui/DeveloperToolsDock.qml
    src/ui/SiteStylePanel.qml
    src/ui/AddressTrigger.mjs
    src/ui/DevicePixels.mjs
    src/ui/PageDarkening.mjs
    src/ui/SiteStyleRule.mjs
    src/ui/LinkRuleTargets.mjs
    src/ui/SceneColour.mjs
    src/ui/SettingsAttention.mjs
    src/ui/SidebarFill.mjs
    src/ui/SiteChip.mjs
    src/ui/SpaceColour.mjs
    src/ui/DownloadBar.qml
    src/ui/DownloadMark.qml
    src/ui/ExtensionMark.qml
    src/ui/FindBar.qml
    src/ui/FormSuggestions.qml
    src/ui/Glance.qml
    src/ui/HistoryPage.qml
    src/ui/HistorySwipeFeedback.qml
    src/ui/KeyCap.qml
    src/ui/KeyCaps.qml
    src/ui/KeyMap.qml
    src/ui/MediaAnnouncement.qml
    src/ui/KeyLabel.qml
    src/ui/OmnibarHints.qml
    src/ui/ShortcutsCue.qml
    src/ui/NoticeBox.qml
    src/ui/ActionButton.qml
    src/ui/AgentMark.qml
    src/ui/AgentCaption.qml
    src/ui/AgentStopButton.qml
    src/ui/AgentWindowBar.qml
    src/ui/CommandDialog.qml
    src/ui/DarkeningFollow.qml
    src/ui/SiteStyleFollow.qml
    src/ui/DiagnosticBanner.qml
    src/ui/DialogPanel.qml
    src/ui/FolderRow.qml
    src/ui/FilePicker.qml
    src/ui/PageBackdrop.qml
    src/ui/PageLoadingIndicator.qml
    src/ui/PageNotice.qml
    src/ui/PageQuestionBar.qml
    src/ui/PageToolTip.qml
    src/ui/PagePromptBar.qml
    src/ui/RefusalTally.qml
    src/ui/RetainedEngines.qml
    src/ui/SectionLabel.qml
    src/ui/SheetFloor.qml
    src/ui/SheetInsets.qml
    src/ui/SheetLift.qml
    src/ui/SiteInformationCard.qml
    src/ui/PermissionDropdown.qml
    src/ui/MultilineField.qml
    src/ui/CertificateDetail.qml
    src/ui/ClearBrowsingDataDialog.qml
    src/ui/SettingCheckbox.qml
    src/ui/SettingChoice.qml
    src/ui/SettingDropdown.qml
    src/ui/SettingField.qml
    src/ui/SettingRow.qml
    src/ui/SettingSlider.qml
    src/ui/GestureCard.qml
    src/ui/GestureDrawing.qml
    src/ui/SettingStepper.qml
    src/ui/SettingToggle.qml
    src/ui/SettingsButton.qml
    src/ui/SettingsPage.qml
    src/ui/PanelResizer.qml
    src/ui/SiteNotifications.qml
    src/ui/SiteTile.qml
    src/ui/StatusIsland.qml
    src/ui/ProblemMark.qml
    src/ui/ReleaseMark.qml
    src/ui/SpaceNotice.qml
    src/ui/SpaceOutline.qml
    src/ui/SpaceProfiles.qml
    src/ui/HttpsOnlyPage.qml
    src/ui/NightRoad.qml
    src/ui/NightSky.qml
    src/ui/GameOfLife.qml
    src/ui/VectorTerrain.qml
    src/ui/Radar.qml
    src/ui/Hyperspace.qml
    src/ui/Telemetry.qml
    src/ui/RimLight.qml
    src/ui/GroundDither.qml
    src/ui/SceneHost.qml
    src/ui/SceneLayer.qml
    src/ui/ScenePicker.qml
    src/ui/SecurityKeyBar.qml
    src/ui/ShortcutSheet.qml
    src/ui/StartPage.qml
    src/ui/SuggestionList.qml
    src/ui/TabEngineHost.qml
    src/ui/TabMarks.qml
    src/ui/TabRow.qml
    src/ui/TabWindow.qml
    src/ui/ThemeDropdown.qml
)

# One QML module compiled ahead of time into a static library named after its
# URI. Qt binds a module to a single target, so every module is a library of
# its own. The value handed back is the module's plugin: the plugin's
# constructor names the compiled units and the resource, which is what keeps
# an archive's otherwise unreferenced objects in the executable's link.
#
# A module that carries its own qmldir hands it in as QMLDIR and it rides
# along unchanged; the others get one generated from their file list. Nothing
# in either case is written back to the source tree.
function(omaweb_compiled_qml_module out_target uri)
    cmake_parse_arguments(PARSE_ARGV 2 arg "" "QMLDIR" "QML_FILES")
    string(TOLOWER "${uri}" module_name)
    string(REPLACE "." "-" module_name "${module_name}")
    set(target "omaweb-qml-${module_name}")
    set("${out_target}" "${target}plugin" PARENT_SCOPE)
    # Every executable that embeds QML asks for the same modules, and a module
    # is built once. A second request has to be the same request, or one
    # executable would silently ship the other's file list.
    if(TARGET "${target}")
        get_target_property(existing_files "${target}" OMAWEB_QML_FILES)
        if(NOT existing_files STREQUAL arg_QML_FILES)
            message(FATAL_ERROR "QML module ${uri} was already defined with different files")
        endif()
        return()
    endif()

    # Every file sits at the module root in the resource, whatever its source
    # path, and the module's qmldir refers to each by that name.
    foreach(file IN LISTS arg_QML_FILES arg_QMLDIR)
        get_filename_component(file_name "${file}" NAME)
        set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${file_name}")
    endforeach()
    set(qmldir_arguments "")
    if(arg_QMLDIR)
        set(qmldir_arguments NO_GENERATE_QMLDIR RESOURCES "${arg_QMLDIR}")
    endif()

    # Qt places a library's module at the binary directory itself, and two
    # modules cannot share one. The tooling copies live under `qml/` instead,
    # laid out by URI, so the compiler resolves one module's imports of another.
    string(REPLACE "." "/" module_path "${uri}")
    add_library("${target}" STATIC)
    qt_add_qml_module("${target}"
        URI "${uri}"
        VERSION 1.0
        OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/qml/${module_path}"
        NO_LINT
        QML_FILES ${arg_QML_FILES}
        ${qmldir_arguments}
    )
    set_target_properties("${target}" PROPERTIES OMAWEB_QML_FILES "${arg_QML_FILES}")
endfunction()

# The chrome's catalogues. translations/omaweb_<locale>.ts is what a translator
# edits and what `update_translations` refreshes from the sources; the build
# compiles each to a .qm beside the binary, and the package installs them under
# share/omaweb/translations, where an installed Omaweb finds them relative to
# itself. -locations none and -no-obsolete keep a refresh from rewriting lines
# a change did not touch, so two branches adding strings merge cleanly.
set(omaweb_translation_files translations/omaweb_fi.ts)
file(GLOB_RECURSE omaweb_translatable_sources CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.qml"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/modules/*.h")
qt_add_lupdate(
    TS_FILES ${omaweb_translation_files}
    SOURCES ${omaweb_translatable_sources}
    OPTIONS -locations none -no-obsolete
)
set(omaweb_translations_directory "${CMAKE_CURRENT_BINARY_DIR}")
# Where each browser finds the catalogues it installs, from its own directory:
# the Qt browser sits in lib/omaweb and the Ladybird one in
# lib/omaweb-ladybird/bin, so the way to share/ differs.
file(RELATIVE_PATH omaweb_qt_translations_from_browser
    "${CMAKE_INSTALL_FULL_LIBDIR}/omaweb" "${CMAKE_INSTALL_FULL_DATADIR}/omaweb/translations")
file(RELATIVE_PATH omaweb_ladybird_translations_from_browser
    "${CMAKE_INSTALL_FULL_LIBDIR}/omaweb-ladybird/bin"
    "${CMAKE_INSTALL_FULL_DATADIR}/omaweb-ladybird/translations")
qt_add_lrelease(
    TS_FILES ${omaweb_translation_files}
    QM_FILES_OUTPUT_VARIABLE omaweb_qm_files
)
add_custom_target(omaweb-translations ALL DEPENDS ${omaweb_qm_files})

function(omaweb_configure_qml target engine_view engine_profile engine_module)
    target_compile_definitions(${target} PRIVATE
        OMAWEB_VERSION="${OMAWEB_VERSION_STRING}"
        OMAWEB_VERSION_DERIVED=$<BOOL:${OMAWEB_VERSION_DERIVED}>
        OMAWEB_UI_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
        OMAWEB_TRANSLATIONS_DIRECTORY="${omaweb_translations_directory}"
    )
    add_dependencies(${target} omaweb-translations)

    if(OMAWEB_SOURCE_QML)
        target_compile_definitions(${target} PRIVATE
            OMAWEB_OMARCHY_IMPORT_PATH="${omaweb_omarchy_root}"
            OMAWEB_MAIN_QML_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/src/ui/Main.qml"
            OMAWEB_ENGINE_VIEW_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/${engine_view}"
            OMAWEB_ENGINE_PROFILE_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/${engine_profile}"
            OMAWEB_THEME_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/themes/default.json"
            OMAWEB_OMARCHY_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb.json.tpl"
            OMAWEB_OMARCHY_ICON_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb-icon.svg.tpl"
            OMAWEB_ICON_FONT_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/material-symbols-rounded.ttf"
            OMAWEB_DEFAULT_KEYBINDINGS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/keybindings/default.json"
            OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/engine/api/keyboard-navigation.js"
        )
    else()
        # The QML ships compiled: bytecode for every file, and C++ for the
        # bindings the compiler can type. A module lands under `/qt/qml`, which
        # is already on the engine's import path, so the vendored `qs.Commons`
        # and `qs.Ui` resolve by name and the shell and engine view load by URL.
        omaweb_compiled_qml_module(omaweb_ui_module "Omaweb.Ui" QML_FILES ${omaweb_ui_files})
        omaweb_compiled_qml_module(omaweb_commons_module "qs.Commons"
            QMLDIR "${omaweb_omarchy_root}/qs/Commons/qmldir"
            QML_FILES ${omaweb_omarchy_commons_files}
        )
        omaweb_compiled_qml_module(omaweb_kit_module "qs.Ui"
            QMLDIR "${omaweb_omarchy_root}/qs/Ui/qmldir"
            QML_FILES ${omaweb_omarchy_ui_files}
        )
        omaweb_compiled_qml_module(omaweb_engine_module "${engine_module}"
            QML_FILES "${engine_view}" "${engine_profile}"
        )
        string(REPLACE "." "/" engine_module_path "${engine_module}")
        if(engine_module STREQUAL "Omaweb.Engine.Qt")
            qt_add_resources(${target} "omaweb_history_swipe"
                PREFIX "/qt/qml/${engine_module_path}"
                BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/qt"
                FILES src/engine/qt/history-swipe.js
            )
        endif()
        target_link_libraries(${target} PRIVATE
            ${omaweb_ui_module}
            ${omaweb_commons_module}
            ${omaweb_kit_module}
            ${omaweb_engine_module}
        )
        qt_add_resources(${target} "omaweb_theme"
            PREFIX "/omaweb/themes"
            BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/themes"
            FILES assets/themes/default.json
        )
        # The Omarchy templates travel in the binary, because the reader's
        # copies of them are written by the browser: the theme's on the first
        # start of a new install, the icon's when the reader chooses it.
        qt_add_resources(${target} "omaweb_omarchy_template"
            PREFIX "/omaweb/omarchy"
            BASE "${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy"
            FILES integrations/omarchy/omaweb.json.tpl integrations/omarchy/omaweb-icon.svg.tpl
        )
        qt_add_resources(${target} "omaweb_fonts"
            PREFIX "/omaweb/fonts"
            BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
            FILES assets/fonts/material-symbols-rounded.ttf
        )
        qt_add_resources(${target} "omaweb_keybindings"
            PREFIX "/omaweb/keybindings"
            BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/keybindings"
            FILES assets/keybindings/default.json
        )
        qt_add_resources(${target} "omaweb_keyboard_navigation_script"
            PREFIX "/omaweb/engine-api"
            BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/api"
            FILES src/engine/api/keyboard-navigation.js
        )
        target_compile_definitions(${target} PRIVATE
            OMAWEB_OMARCHY_IMPORT_PATH="qrc:/qt/qml"
            OMAWEB_MAIN_QML_URL="qrc:/qt/qml/Omaweb/Ui/Main.qml"
            OMAWEB_ENGINE_VIEW_URL="qrc:/qt/qml/${engine_module_path}/EngineView.qml"
            OMAWEB_ENGINE_PROFILE_URL="qrc:/qt/qml/${engine_module_path}/EngineProfile.qml"
            OMAWEB_THEME_PATH=":/omaweb/themes/default.json"
            OMAWEB_OMARCHY_TEMPLATE_PATH=":/omaweb/omarchy/omaweb.json.tpl"
            OMAWEB_OMARCHY_ICON_TEMPLATE_PATH=":/omaweb/omarchy/omaweb-icon.svg.tpl"
            OMAWEB_ICON_FONT_URL="qrc:/omaweb/fonts/material-symbols-rounded.ttf"
            OMAWEB_DEFAULT_KEYBINDINGS_PATH=":/omaweb/keybindings/default.json"
            OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH=":/omaweb/engine-api/keyboard-navigation.js"
        )
    endif()
endfunction()

# What a browser needs whatever engine draws its pages: Spaces, settings, theme,
# windows and the one running instance. An engine's own main builds around it.
if(OMAWEB_BUILD_BROWSER OR OMAWEB_BUILD_LADYBIRD)
    add_library(omaweb-shell STATIC src/shell/Shell.cpp src/shell/Shell.h)
    target_include_directories(omaweb-shell PUBLIC src/shell)
    target_link_libraries(omaweb-shell PUBLIC
        omaweb-core
        omaweb-ui
        omaweb-quickshell-shim
        omaweb-engine-api
        omaweb-platform
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
    )
    omaweb_strict_target(omaweb-shell)
endif()

if(OMAWEB_BUILD_LADYBIRD AND COMMAND omaweb_add_ladybird_browser)
    omaweb_add_ladybird_browser()
endif()

if(OMAWEB_BUILD_BROWSER)
    qt_add_executable(omaweb-browser MACOSX_BUNDLE src/main.cpp)
    target_link_libraries(omaweb-browser PRIVATE
        omaweb-core
        omaweb-ui
        omaweb-shell
        omaweb-quickshell-shim
        omaweb-engine-qt
        omaweb-platform
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
    )
    omaweb_configure_qml(omaweb-browser "src/engine/qt/EngineView.qml"
        "src/engine/qt/EngineProfile.qml" "Omaweb.Engine.Qt")
    omaweb_strict_target(omaweb-browser)
    if(TARGET omaweb-sync-plugin)
        set(omaweb_sync_installed_module
            "${CMAKE_INSTALL_FULL_LIBDIR}/omaweb/modules/$<TARGET_FILE_NAME:omaweb-sync-plugin>")
        add_dependencies(omaweb-browser omaweb-sync-plugin)
        target_compile_definitions(omaweb-browser PRIVATE
            OMAWEB_SYNC_MODULE_PATH="$<TARGET_FILE:omaweb-sync-plugin>"
            OMAWEB_SYNC_INSTALLED_MODULE_PATH="${omaweb_sync_installed_module}"
        )
    else()
        target_compile_definitions(omaweb-browser PRIVATE
            OMAWEB_SYNC_MODULE_PATH=""
            OMAWEB_SYNC_INSTALLED_MODULE_PATH=""
        )
    endif()

    set_target_properties(omaweb-browser PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Omaweb"
        MACOSX_BUNDLE_GUI_IDENTIFIER "dev.omaweb.browser"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${OMAWEB_BUILD_NUMBER}"
        WIN32_EXECUTABLE TRUE
    )

    if(UNIX AND NOT APPLE)
        # Two directories an installed copy has to find for itself. The content
        # blocker is a shared library the build resolves out of the bootstrap
        # cache, so the build-tree runpath names a directory on the machine that
        # compiled it and nowhere else. The engine is Omaweb's own patched
        # QtWebEngine (ADR 0049), a separate package under a prefix nothing else
        # on the machine reads; without it on the runpath the dynamic linker
        # answers with the distribution's engine and no extension works.
        # Relative to the binary rather than to a prefix. `CMAKE_INSTALL_FULL_*`
        # bakes in whatever prefix configuring used, and a package sets its own
        # when it installs, which would leave the runpath naming a directory the
        # package never wrote to.
        # The engine's QML plugin needs no path of its own: Omaweb links
        # WebEngineQuick directly, so the patched library is loaded first and
        # the plugin's request for that SONAME is already answered.
        set_target_properties(omaweb-browser PROPERTIES INSTALL_RPATH "$ORIGIN;$ORIGIN/lib")

        # The skill `omaweb-cli` installs, which Allow agents links into the
        # reader's agents. Relative to the binary, because a package sets its
        # own prefix when it installs, and a build run from its own tree finds
        # no skill there and offers none.
        file(RELATIVE_PATH omaweb_agent_skill_from_browser
            "${CMAKE_INSTALL_FULL_LIBDIR}/omaweb" "${CMAKE_INSTALL_FULL_DATADIR}/omaweb/skills/omaweb")
        target_compile_definitions(omaweb-browser PRIVATE
            OMAWEB_AGENT_SKILL_FROM_BROWSER="${omaweb_agent_skill_from_browser}"
            OMAWEB_TRANSLATIONS_FROM_BROWSER="${omaweb_qt_translations_from_browser}")

        # Off the PATH: `omaweb` there is the small client, which hands
        # everything that is not a verb to this.
        install(TARGETS omaweb-browser RUNTIME DESTINATION "${CMAKE_INSTALL_LIBDIR}/omaweb")
        install(FILES "${omaweb_content_blocker_library}"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}/omaweb")
        install(FILES ${omaweb_qm_files}
            DESTINATION "${CMAKE_INSTALL_DATADIR}/omaweb/translations")
        # The entry's own name is the Wayland app id and X11 window class, which
        # a desktop's window rules are written against, so it stays `omaweb`
        # rather than taking the bus name the way a `DBusActivatable` entry
        # would have to. See src/platform/LinuxRunningBrowser.cpp.
        install(FILES packaging/omaweb.desktop
            DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
        # The launcher draws a hicolor icon as it comes, so the icon carries its
        # own rounded corners. It is installed as `omaweb.svg` because the
        # desktop entry names `Icon=omaweb`.
        install(FILES assets/icons/omaweb-mono-rounded.svg
            DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
            RENAME omaweb.svg)
        install(FILES LICENSE THIRD_PARTY_NOTICES.md
            DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/omaweb")
    endif()
endif()

if(OMAWEB_BUILD_UI_LAB)
    qt_add_executable(omaweb-ui-lab MACOSX_BUNDLE src/ui-lab/main.cpp)
    target_link_libraries(omaweb-ui-lab PRIVATE
        omaweb-core
        omaweb-content-blocking
        omaweb-ui
        omaweb-quickshell-shim
        omaweb-engine-api
        omaweb-platform
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
    )
    omaweb_configure_qml(omaweb-ui-lab "src/ui-lab/MockEngineView.qml"
        "src/ui-lab/MockEngineProfile.qml" "Omaweb.Engine.Mock")
    omaweb_strict_target(omaweb-ui-lab)
    set_target_properties(omaweb-ui-lab PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Omaweb UI Lab"
        MACOSX_BUNDLE_GUI_IDENTIFIER "dev.omaweb.browser.ui-lab"
    )
endif()

if(BUILD_TESTING)
    qt_add_executable(omaweb-engine-contract-tests
        "tests/engine/tst_enginecontract.cpp"
    )
    target_link_libraries(omaweb-engine-contract-tests PRIVATE
        omaweb-engine-api
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
        Qt6::Test
    )
    target_compile_definitions(omaweb-engine-contract-tests PRIVATE
        OMAWEB_MOCK_ENGINE_VIEW_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/ui-lab/MockEngineView.qml"
    )
    omaweb_strict_target(omaweb-engine-contract-tests)
    add_test(NAME omaweb-engine-contract COMMAND omaweb-engine-contract-tests)
    set_tests_properties(omaweb-engine-contract PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    add_test(NAME omaweb-ladybird-isolated
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_ladybird_isolated.cmake
    )

    add_test(NAME omaweb-shared-qml-boundary
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_UI_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/src/ui
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_shared_qml.cmake
    )

    # A QML file on disk and not in the module is invisible until the release
    # preset compiles one, because a source build reads the directory. This
    # says so in every preset, and names the file.
    add_test(NAME omaweb-qml-registered
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_UI_DIRECTORY=${CMAKE_CURRENT_SOURCE_DIR}/src/ui
            "-DOMAWEB_REGISTERED=${omaweb_ui_files}"
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_qml_registered.cmake
    )

    # The release build ships compiled QML and the source-tree builds ship
    # none, so both configurations check their own build graph. The graph is
    # the generator's own, named by the generator rather than by one file, so
    # a Make build is checked the same as a Ninja one;
    # scripts/check_generators.sh is what says both still are.
    if(OMAWEB_SOURCE_QML)
        set(omaweb_expected_qml_build "source")
    else()
        set(omaweb_expected_qml_build "compiled")
    endif()
    add_test(NAME omaweb-qml-build-graph
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_BUILD_DIRECTORY=${CMAKE_BINARY_DIR}
            -DOMAWEB_GENERATOR=${CMAKE_GENERATOR}
            -DOMAWEB_EXPECTED=${omaweb_expected_qml_build}
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_qml_aot.cmake
    )

    add_test(NAME omaweb-vendored-omarchy-ui
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_VENDOR_ROOT=${omaweb_omarchy_root}
            -DOMAWEB_VENDOR_TRACKED=qs/*
            -DOMAWEB_VENDOR_NAME=Omarchy\ kit
            "-DOMAWEB_VENDOR_ADVICE=Adapt in src/ui, or run scripts/sync_omarchy_ui.py --sync to restore them."
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_vendored_tree.cmake
    )

    add_test(NAME omaweb-vendored-procedural-filters
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_VENDOR_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/third_party/brave-procedural-filters
            -DOMAWEB_VENDOR_TRACKED=src/*
            -DOMAWEB_VENDOR_NAME=procedural\ filters
            "-DOMAWEB_VENDOR_ADVICE=Run scripts/sync_procedural_filters.py --sync to restore them."
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_vendored_tree.cmake
    )

    add_test(NAME omaweb-vendored-ubo-scriptlets
        COMMAND ${CMAKE_COMMAND}
            -DOMAWEB_VENDOR_ROOT=${omaweb_ubo_scriptlets_root}
            -DOMAWEB_VENDOR_TRACKED=src/*
            -DOMAWEB_VENDOR_NAME=uBO\ scriptlets
            "-DOMAWEB_VENDOR_ADVICE=Run scripts/sync_ubo_scriptlets.py --sync to restore them."
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_vendored_tree.cmake
    )

    # The rules the page-load budget measures against. A copy that drifted would
    # move the budget's numbers with nothing in the diff to say why.
    add_test(NAME omaweb-vendored-filter-lists
        COMMAND "${CMAKE_COMMAND}"
            "-DOMAWEB_VENDOR_ROOT=${CMAKE_CURRENT_SOURCE_DIR}/third_party/filter-lists"
            "-DOMAWEB_VENDOR_TRACKED=*.txt"
            "-DOMAWEB_VENDOR_NAME=filter-list snapshot"
            "-DOMAWEB_VENDOR_ADVICE=Run scripts/sync_filter_lists.py --sync to replace them."
            -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/check_vendored_tree.cmake"
    )

    # The drift report and the issue it turns into, with GitHub stubbed out.
    # Python is the sync script's language, not a build dependency, so the test
    # only exists where an interpreter is already present.
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        # The translation gate: every reader-facing literal in the chrome's QML
        # and C++ is wrapped, and the Finnish catalogue holds every wrapped
        # string, translated. The refresh it compares against is the build's own
        # `lupdate`, so the check does not depend on one being on the PATH.
        add_test(NAME omaweb-wrapped-strings
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_wrapped_strings.py
        )
        set_tests_properties(omaweb-wrapped-strings PROPERTIES
            ENVIRONMENT "OMAWEB_LUPDATE=$<TARGET_FILE:Qt6::lupdate>")
        add_test(NAME omaweb-omarchy-drift
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_omarchy_drift.py
        )
        # The release notes group Conventional Commit subjects, and a grouping
        # that drops the scoped half still produces notes that read as whole.
        add_test(NAME omaweb-release-notes
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_release_notes.py
        )
        # The notes a model rewrites publish unattended, so what is checked is
        # what nothing reviews in between: the compare URL survives, and a
        # failure publishes the generated notes rather than none.
        add_test(NAME omaweb-rewrite-release-notes
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_rewrite_release_notes.py
        )
        # Moves the branch the live site is built from, and asks for the build
        # only where the push did not.
        add_test(NAME omaweb-publish-website
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_publish_website.py
        )
        # Which pushes Vercel builds a website preview for: those that change
        # what the site serves, and every production build.
        add_test(NAME omaweb-website-unchanged
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_website_unchanged.py
        )
        # The website's policy check, on a site it is pointed at: markup and
        # loads the policy blocks, from the pages and from the scripts that
        # build them.
        add_test(NAME omaweb-check-website-csp
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_check_website_csp.py
        )
        # The website's theme rules, as the shots' generator writes them.
        add_test(NAME omaweb-build-website-themes
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_build_website_themes.py
        )
        # The introductory film's fixture sites, the server that answers them
        # and the checks that stop a recording whose beat did not happen.
        add_test(NAME omaweb-record-film
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_record_film.py
        )
        # Which pages the page-load budget loads, which hosts each reaches and
        # what the DNS server answers for them: the parts that could be wrong
        # and still produce a number.
        add_test(NAME omaweb-benchmark-pageload
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_benchmark_pageload.py"
        )
        # The budget job builds and measures the release build a reader runs,
        # and every note in the budget says which build it was recorded on.
        add_test(NAME omaweb-budget-build
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_budget_build.py"
        )
        # The filter-list refresh writes the snapshots and the manifest the
        # vendored-tree check reads, so the two have to agree.
        add_test(NAME omaweb-sync-filter-lists
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_sync_filter_lists.py"
        )
        # When the freezing budget's frozen reading is taken: once the process
        # tree has stopped moving after the Space switch, or at a limit for a
        # page that never stops.
        add_test(NAME omaweb-benchmark-freezing
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_benchmark_freezing.py"
        )
        # Which kind of process holds the memory budget's reading: the browser's
        # own, or which of the engine's.
        add_test(NAME omaweb-benchmark-memory
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_benchmark_memory.py"
        )
        # The startup phases read from a launch's log, the pages that fill the
        # lived-in profile, and the ceiling the lived-in launch is held to.
        add_test(NAME omaweb-benchmark-startup
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_benchmark_startup.py"
        )
        # Which tabs the live-tabs budget opens in which Space, what each is
        # served, and the arithmetic over its memory and CPU readings.
        add_test(NAME omaweb-benchmark-livetabs
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_benchmark_livetabs.py"
        )
        # The Chromium comparison's run order, ratios, matched build, history
        # lines and plot: what it reports is decided by code that runs no
        # browser.
        add_test(NAME omaweb-benchmark-chromium
            COMMAND "${Python3_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_benchmark_chromium.py"
        )
        # CI skips the build jobs when a range is prose only, so this decides
        # whether a ten-minute build runs at all. The direction of its mistakes
        # is the property: an unrecognised path has to build.
        add_test(NAME omaweb-source-changed
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_source_changed.py
        )
        # The verdict CI's required `arch-linux` check gives over the jobs it
        # stands for: a skipped job passes, a failed or cancelled one does not.
        add_test(NAME omaweb-check-job-results
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_check_job_results.py
        )
        # The engine the package depends on and the capability its build
        # reports, which v0.7.1 shipped apart (#365).
        add_test(NAME omaweb-release-pkgbuild
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_release_pkgbuild.py
        )
        # What a release may publish and in what order, which both workflows
        # that publish one ask.
        add_test(NAME omaweb-release-packages
            COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_release_packages.py"
        )
        # What CI's `arch-linux` job reads to know it built on Omaweb's engine
        # rather than a stock one it cannot tell apart by compiling (#394).
        add_test(NAME omaweb-check-omaweb-engine
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_check_omaweb_engine.py
        )
        # What the Release workflow reads to know a package starts on the Qt it was built
        # against, rather than needing a newer one readers do not have yet (#674).
        add_test(NAME omaweb-check-qt-symbol-versions
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_check_qt_symbol_versions.py
        )
        # The engine-free UI lab builds no browser to check.
        if(OMAWEB_BUILD_BROWSER AND NOT OMAWEB_KEY_EVENT_LOG)
            add_test(NAME omaweb-ships-no-key-log
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_ships_no_key_log.py
                    $<TARGET_FILE:omaweb-browser>
            )
        endif()
        add_test(NAME omaweb-security-baseline
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_security_baseline.py
        )
        # The baseline an engine release offers from its per-architecture files, and the
        # refusal when they disagree (#846).
        add_test(NAME omaweb-offer-engine-baseline
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_offer_engine_baseline.py
        )
        # The fingerprint read out of the signing key, which is what decides
        # whether a release trusts the key a reader was told to check.
        add_test(NAME omaweb-repository-instructions
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_repository_instructions.py
        )
        # The one-line install, against a stand-in root with pacman stubbed out:
        # a first run, a second that changes nothing, and a key that is not ours.
        add_test(NAME omaweb-install
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_install.py
        )
        # The Ladybird packages share no path, name or relation with Omaweb's,
        # so both are installed and both run.
        add_test(NAME omaweb-ladybird-packaging
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_ladybird_packaging.py
        )
        # Which construct each terminal colour is read as -- the same claim the
        # Omarchy template makes for a desktop that renders the palette itself.
        add_test(NAME omaweb-terminal-theme-import
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_terminal_theme_import.py
        )
    endif()

    qt_add_executable(omaweb-core-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_browsercontroller.cpp"
    )
    target_link_libraries(omaweb-core-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-core-tests)
    omaweb_declarative_fixture_target(omaweb-core-tests)
    add_test(NAME omaweb-core COMMAND omaweb-core-tests)

    # Writes the session of the lived-in profile scripts/benchmark_runtime.py
    # launches the browser on, through the store the browser reads.
    qt_add_executable(omaweb-lived-in-session "tests/benchmarks/lived_in_session.cpp")
    target_link_libraries(omaweb-lived-in-session PRIVATE omaweb-core)
    omaweb_strict_target(omaweb-lived-in-session)

    qt_add_executable(omaweb-startup-phases-tests "tests/core/tst_startupphases.cpp")
    target_link_libraries(omaweb-startup-phases-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-startup-phases-tests)
    add_test(NAME omaweb-startup-phases COMMAND omaweb-startup-phases-tests)

    # Built from the source whatever OMAWEB_KEY_EVENT_LOG says, so the log is
    # tested in every build and shipped in none.
    qt_add_executable(omaweb-key-event-log-tests
        "tests/ui/tst_keyeventlog.cpp"
        "src/ui/KeyEventLog.cpp"
    )
    target_include_directories(omaweb-key-event-log-tests PRIVATE src/ui)
    target_link_libraries(omaweb-key-event-log-tests PRIVATE Qt6::Gui Qt6::Test)
    omaweb_strict_target(omaweb-key-event-log-tests)
    add_test(NAME omaweb-key-event-log COMMAND omaweb-key-event-log-tests)
    set_tests_properties(omaweb-key-event-log PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Built from the source in every build, the engine-free one too: the glide reads and sends
    # Qt's own wheel events, and the item it sends them to is told apart by its class name.
    qt_add_executable(omaweb-page-glide-tests
        "tests/engine/tst_pageglide.cpp"
        "src/engine/qt/PageGlide.cpp"
    )
    target_include_directories(omaweb-page-glide-tests PRIVATE src/engine/qt)
    target_link_libraries(omaweb-page-glide-tests PRIVATE Qt6::Gui Qt6::Test)
    omaweb_strict_target(omaweb-page-glide-tests)
    add_test(NAME omaweb-page-glide COMMAND omaweb-page-glide-tests)
    set_tests_properties(omaweb-page-glide PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    qt_add_executable(omaweb-qt-page-glide-tests
        "tests/engine/tst_qtpageglide.cpp"
        "src/engine/qt/PageGlide.cpp"
        "src/engine/qt/QtPageGlide.cpp"
    )
    target_include_directories(omaweb-qt-page-glide-tests PRIVATE src/engine/qt)
    target_link_libraries(omaweb-qt-page-glide-tests PRIVATE Qt6::Qml Qt6::Quick Qt6::Test)
    omaweb_strict_target(omaweb-qt-page-glide-tests)
    add_test(NAME omaweb-qt-page-glide COMMAND omaweb-qt-page-glide-tests)
    set_tests_properties(omaweb-qt-page-glide PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    qt_add_executable(omaweb-qt-history-swipe-tests
        "tests/engine/tst_qthistoryswipe.cpp"
        "src/engine/qt/QtHistorySwipe.cpp"
    )
    target_include_directories(omaweb-qt-history-swipe-tests PRIVATE src/engine/qt)
    target_link_libraries(omaweb-qt-history-swipe-tests PRIVATE Qt6::Qml Qt6::Quick Qt6::Test)
    omaweb_strict_target(omaweb-qt-history-swipe-tests)
    add_test(NAME omaweb-qt-history-swipe COMMAND omaweb-qt-history-swipe-tests)
    set_tests_properties(omaweb-qt-history-swipe PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    qt_add_executable(omaweb-window-swipe-tests
        "tests/ui/tst_windowswipe.cpp"
        "src/ui/WindowSwipe.cpp"
    )
    target_include_directories(omaweb-window-swipe-tests PRIVATE src/ui)
    target_link_libraries(omaweb-window-swipe-tests PRIVATE Qt6::Qml Qt6::Quick Qt6::Test)
    omaweb_strict_target(omaweb-window-swipe-tests)
    add_test(NAME omaweb-window-swipe COMMAND omaweb-window-swipe-tests)
    set_tests_properties(omaweb-window-swipe PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    find_program(OMAWEB_NODE_EXECUTABLE NAMES node)
    if(OMAWEB_NODE_EXECUTABLE)
        add_test(NAME omaweb-history-swipe-boundary
            COMMAND "${OMAWEB_NODE_EXECUTABLE}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_historyswipe.mjs")
    endif()

    qt_add_executable(omaweb-payment-cards-tests
        "tests/core/tst_paymentcards.cpp"
    )
    target_link_libraries(omaweb-payment-cards-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-payment-cards-tests)
    add_test(NAME omaweb-payment-cards COMMAND omaweb-payment-cards-tests)

    # The desktop keyring against a Secret Service of the test's own, on a
    # session bus the test starts, so it never reaches the reader's keyring.
    if(UNIX AND NOT APPLE)
        qt_add_executable(omaweb-fake-secret-service "tests/core/FakeSecretService.cpp")
        target_link_libraries(omaweb-fake-secret-service PRIVATE Qt6::Core Qt6::DBus)
        omaweb_strict_target(omaweb-fake-secret-service)
        qt_add_executable(omaweb-secret-service-keyring-tests
            "tests/core/tst_secretservicekeyring.cpp"
        )
        target_link_libraries(omaweb-secret-service-keyring-tests
            PRIVATE omaweb-core Qt6::DBus Qt6::Test)
        target_compile_definitions(omaweb-secret-service-keyring-tests PRIVATE
            OMAWEB_FAKE_SECRET_SERVICE_PATH="$<TARGET_FILE:omaweb-fake-secret-service>"
        )
        add_dependencies(omaweb-secret-service-keyring-tests omaweb-fake-secret-service)
        omaweb_strict_target(omaweb-secret-service-keyring-tests)
        add_test(NAME omaweb-secret-service-keyring COMMAND omaweb-secret-service-keyring-tests)
    endif()

    qt_add_executable(omaweb-folders-tests
        "tests/core/tst_folders.cpp"
    )
    target_link_libraries(omaweb-folders-tests PRIVATE omaweb-core Qt6::Test)
    target_include_directories(omaweb-folders-tests PRIVATE "tests/core")
    omaweb_strict_target(omaweb-folders-tests)
    add_test(NAME omaweb-folders COMMAND omaweb-folders-tests)

    qt_add_executable(omaweb-put-away-tabs-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_putawaytabs.cpp"
    )
    target_link_libraries(omaweb-put-away-tabs-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-put-away-tabs-tests)
    omaweb_declarative_fixture_target(omaweb-put-away-tabs-tests)
    add_test(NAME omaweb-put-away-tabs COMMAND omaweb-put-away-tabs-tests)

    qt_add_executable(omaweb-tab-windows-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_tabwindows.cpp"
    )
    target_link_libraries(omaweb-tab-windows-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-tab-windows-tests)
    omaweb_declarative_fixture_target(omaweb-tab-windows-tests)
    add_test(NAME omaweb-tab-windows COMMAND omaweb-tab-windows-tests)

    qt_add_executable(omaweb-agent-control-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_agentcontrol.cpp"
    )
    target_link_libraries(omaweb-agent-control-tests PRIVATE omaweb-core Qt6::Test)
    # The public commands are checked against the registry they come from.
    target_compile_definitions(omaweb-agent-control-tests PRIVATE
        OMAWEB_BROWSER_COMMANDS_QML="${CMAKE_CURRENT_SOURCE_DIR}/src/ui/BrowserCommands.qml"
    )
    omaweb_strict_target(omaweb-agent-control-tests)
    omaweb_declarative_fixture_target(omaweb-agent-control-tests)
    add_test(NAME omaweb-agent-control COMMAND omaweb-agent-control-tests)

    qt_add_executable(omaweb-temporary-agent-spaces-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_temporaryagentspaces.cpp"
    )
    target_link_libraries(omaweb-temporary-agent-spaces-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-temporary-agent-spaces-tests)
    omaweb_declarative_fixture_target(omaweb-temporary-agent-spaces-tests)
    add_test(NAME omaweb-temporary-agent-spaces COMMAND omaweb-temporary-agent-spaces-tests)

    qt_add_executable(omaweb-dev-projects-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_devprojects.cpp"
    )
    target_link_libraries(omaweb-dev-projects-tests PRIVATE omaweb-core Qt6::Network Qt6::Test)
    # An HTTPS dev server's own certificate is what the wait hears from it.
    target_compile_definitions(omaweb-dev-projects-tests PRIVATE
        OMAWEB_UNTRUSTED_CERTIFICATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/certificates/untrusted-local.crt"
        OMAWEB_UNTRUSTED_KEY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/certificates/untrusted-local.key"
    )
    omaweb_strict_target(omaweb-dev-projects-tests)
    omaweb_declarative_fixture_target(omaweb-dev-projects-tests)
    add_test(NAME omaweb-dev-projects COMMAND omaweb-dev-projects-tests)

    qt_add_executable(omaweb-space-colours-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_spacecolours.cpp"
    )
    target_link_libraries(omaweb-space-colours-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-space-colours-tests)
    omaweb_declarative_fixture_target(omaweb-space-colours-tests)
    add_test(NAME omaweb-space-colours COMMAND omaweb-space-colours-tests)

    qt_add_executable(omaweb-agent-console-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_agentconsole.cpp"
    )
    target_link_libraries(omaweb-agent-console-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-agent-console-tests)
    omaweb_declarative_fixture_target(omaweb-agent-console-tests)
    add_test(NAME omaweb-agent-console COMMAND omaweb-agent-console-tests)

    qt_add_executable(omaweb-agent-network-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_agentnetwork.cpp"
    )
    target_link_libraries(omaweb-agent-network-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-agent-network-tests)
    omaweb_declarative_fixture_target(omaweb-agent-network-tests)
    add_test(NAME omaweb-agent-network COMMAND omaweb-agent-network-tests)

    qt_add_executable(omaweb-agent-activity-log-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_agentactivitylog.cpp"
    )
    target_link_libraries(omaweb-agent-activity-log-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-agent-activity-log-tests)
    omaweb_declarative_fixture_target(omaweb-agent-activity-log-tests)
    add_test(NAME omaweb-agent-activity-log COMMAND omaweb-agent-activity-log-tests)

    qt_add_executable(omaweb-session-store-tests tests/core/tst_sessionstore.cpp)
    target_link_libraries(omaweb-session-store-tests PRIVATE omaweb-core Qt6::Test)
    target_include_directories(omaweb-session-store-tests PRIVATE "tests")
    omaweb_strict_target(omaweb-session-store-tests)
    add_test(NAME omaweb-session-store COMMAND omaweb-session-store-tests)
    # The threaded writes are held to 2 ms, so nothing runs beside them.
    set_tests_properties(omaweb-session-store PROPERTIES RUN_SERIAL TRUE)

    if(TARGET omaweb-sync)
        qt_add_executable(omaweb-sync-tests tests/sync/tst_syncmodule.cpp)
        target_link_libraries(omaweb-sync-tests PRIVATE omaweb-sync Qt6::Test)
        omaweb_strict_target(omaweb-sync-tests)
        add_test(NAME omaweb-sync COMMAND omaweb-sync-tests)
    endif()

    qt_add_executable(omaweb-session-fixture-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_sessionfixture.cpp"
    )
    target_link_libraries(omaweb-session-fixture-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-session-fixture-tests)
    omaweb_declarative_fixture_target(omaweb-session-fixture-tests)
    add_test(NAME omaweb-session-fixture COMMAND omaweb-session-fixture-tests)

    qt_add_executable(omaweb-translations-tests tests/core/tst_translations.cpp)
    target_link_libraries(omaweb-translations-tests PRIVATE omaweb-core omaweb-platform Qt6::Test)
    target_compile_definitions(omaweb-translations-tests PRIVATE
        OMAWEB_TRANSLATIONS_DIRECTORY="${omaweb_translations_directory}"
        OMAWEB_QT_TRANSLATIONS_FROM_BROWSER="${omaweb_qt_translations_from_browser}"
        OMAWEB_LADYBIRD_TRANSLATIONS_FROM_BROWSER="${omaweb_ladybird_translations_from_browser}"
        OMAWEB_LIBDIR="${CMAKE_INSTALL_LIBDIR}"
        OMAWEB_DATADIR="${CMAKE_INSTALL_DATADIR}"
    )
    add_dependencies(omaweb-translations-tests omaweb-translations)
    omaweb_strict_target(omaweb-translations-tests)
    add_test(NAME omaweb-translations COMMAND omaweb-translations-tests)
    set_tests_properties(omaweb-translations PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME="
    )

    qt_add_executable(omaweb-engine-paths-tests tests/core/tst_enginepaths.cpp)
    target_link_libraries(omaweb-engine-paths-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-engine-paths-tests)
    add_test(NAME omaweb-engine-paths COMMAND omaweb-engine-paths-tests)

    qt_add_executable(omaweb-extension-package-tests tests/core/tst_extensionpackage.cpp)
    target_link_libraries(omaweb-extension-package-tests PRIVATE omaweb-core Qt6::Test
        Qt6::CorePrivate PkgConfig::LIBCRYPTO)
    omaweb_strict_target(omaweb-extension-package-tests)
    add_test(NAME omaweb-extension-package COMMAND omaweb-extension-package-tests)

    qt_add_executable(omaweb-known-extensions-tests tests/core/tst_knownextensions.cpp)
    target_link_libraries(omaweb-known-extensions-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-known-extensions-tests)
    add_test(NAME omaweb-known-extensions COMMAND omaweb-known-extensions-tests)

    qt_add_executable(omaweb-space-storage-tests tests/core/tst_spacestorage.cpp)
    target_link_libraries(omaweb-space-storage-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-space-storage-tests)
    add_test(NAME omaweb-space-storage COMMAND omaweb-space-storage-tests)

    qt_add_executable(omaweb-engine-variant-tests tests/core/tst_enginevariant.cpp)
    target_link_libraries(omaweb-engine-variant-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-engine-variant-tests)
    add_test(NAME omaweb-engine-variant COMMAND omaweb-engine-variant-tests)

    qt_add_executable(omaweb-sounding-tabs-tests tests/core/tst_soundingtabs.cpp)
    target_link_libraries(omaweb-sounding-tabs-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-sounding-tabs-tests)
    add_test(NAME omaweb-sounding-tabs COMMAND omaweb-sounding-tabs-tests)

    qt_add_executable(omaweb-keyboard-navigation-tests
        tests/core/tst_keyboardnavigation.cpp
    )
    target_link_libraries(omaweb-keyboard-navigation-tests PRIVATE omaweb-core Qt6::Test)
    target_compile_definitions(omaweb-keyboard-navigation-tests PRIVATE
        OMAWEB_DEFAULT_KEYBINDINGS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/keybindings/default.json"
    )
    omaweb_strict_target(omaweb-keyboard-navigation-tests)
    add_test(NAME omaweb-keyboard-navigation COMMAND omaweb-keyboard-navigation-tests)

    qt_add_executable(omaweb-development-launch-tests
        tests/core/tst_developmentlaunch.cpp
    )
    target_link_libraries(omaweb-development-launch-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-development-launch-tests)
    add_test(NAME omaweb-development-launch COMMAND omaweb-development-launch-tests)

    qt_add_executable(omaweb-hardware-video-decode-tests
        tests/core/tst_hardwarevideodecode.cpp
    )
    target_link_libraries(omaweb-hardware-video-decode-tests PRIVATE omaweb-core Qt6::Test)
    # The feature name Omaweb asks Chromium for is a claim about one engine, so
    # the test reads the approved baseline rather than a copy of its version.
    target_compile_definitions(omaweb-hardware-video-decode-tests PRIVATE
        OMAWEB_SECURITY_BASELINE="${CMAKE_CURRENT_SOURCE_DIR}/security/baseline.json"
    )
    omaweb_strict_target(omaweb-hardware-video-decode-tests)
    add_test(NAME omaweb-hardware-video-decode COMMAND omaweb-hardware-video-decode-tests)

    qt_add_executable(omaweb-launch-request-tests
        tests/core/tst_launchrequest.cpp
    )
    target_link_libraries(omaweb-launch-request-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-launch-request-tests)
    add_test(NAME omaweb-launch-request COMMAND omaweb-launch-request-tests)

    qt_add_executable(omaweb-downloads-tests
        tests/core/tst_downloads.cpp
    )
    target_link_libraries(omaweb-downloads-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-downloads-tests)
    add_test(NAME omaweb-downloads COMMAND omaweb-downloads-tests)

    qt_add_executable(omaweb-download-policy-tests
        tests/core/tst_downloadpolicy.cpp
    )
    target_link_libraries(omaweb-download-policy-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-download-policy-tests)
    add_test(NAME omaweb-download-policy COMMAND omaweb-download-policy-tests)

    qt_add_executable(omaweb-release-check-tests
        tests/core/tst_releasecheck.cpp
    )
    target_link_libraries(omaweb-release-check-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-release-check-tests)
    add_test(NAME omaweb-release-check COMMAND omaweb-release-check-tests)

    qt_add_executable(omaweb-release-watch-tests
        tests/core/tst_releasewatch.cpp
    )
    target_link_libraries(omaweb-release-watch-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-release-watch-tests)
    add_test(NAME omaweb-release-watch COMMAND omaweb-release-watch-tests)

    qt_add_executable(omaweb-global-privacy-control-tests
        tests/core/tst_globalprivacycontrol.cpp
    )
    target_link_libraries(omaweb-global-privacy-control-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-global-privacy-control-tests)
    add_test(NAME omaweb-global-privacy-control COMMAND omaweb-global-privacy-control-tests)

    qt_add_executable(omaweb-page-darkening-tests tests/core/tst_pagedarkening.cpp)
    target_link_libraries(omaweb-page-darkening-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-page-darkening-tests)
    add_test(NAME omaweb-page-darkening COMMAND omaweb-page-darkening-tests)

    qt_add_executable(omaweb-site-styles-tests tests/core/tst_sitestyles.cpp)
    target_link_libraries(omaweb-site-styles-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-site-styles-tests)
    add_test(NAME omaweb-site-styles COMMAND omaweb-site-styles-tests)

    qt_add_executable(omaweb-engine-suggestions-tests tests/core/tst_enginesuggestions.cpp)
    target_link_libraries(omaweb-engine-suggestions-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-engine-suggestions-tests)
    add_test(NAME omaweb-engine-suggestions COMMAND omaweb-engine-suggestions-tests)

    qt_add_executable(omaweb-https-only-tests tests/core/tst_httpsonly.cpp)
    target_link_libraries(omaweb-https-only-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-https-only-tests)
    add_test(NAME omaweb-https-only COMMAND omaweb-https-only-tests)

    qt_add_executable(omaweb-secure-dns-tests tests/core/tst_securedns.cpp)
    target_link_libraries(omaweb-secure-dns-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-secure-dns-tests)
    add_test(NAME omaweb-secure-dns COMMAND omaweb-secure-dns-tests)

    qt_add_executable(omaweb-webrtc-policy-tests tests/core/tst_webrtcpolicy.cpp)
    target_link_libraries(omaweb-webrtc-policy-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-webrtc-policy-tests)
    add_test(NAME omaweb-webrtc-policy COMMAND omaweb-webrtc-policy-tests)

    qt_add_executable(omaweb-agent-setup-tests tests/core/tst_agentsetup.cpp)
    target_link_libraries(omaweb-agent-setup-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-agent-setup-tests)
    add_test(NAME omaweb-agent-setup COMMAND omaweb-agent-setup-tests)

    qt_add_executable(omaweb-settings-file-tests tests/core/tst_settingsfile.cpp)
    target_link_libraries(omaweb-settings-file-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-settings-file-tests)
    add_test(NAME omaweb-settings-file COMMAND omaweb-settings-file-tests)

    qt_add_executable(omaweb-link-rules-tests
        "tests/core/SessionFixture.cpp"
        "tests/core/SessionFixture.h"
        "tests/core/tst_linkrules.cpp"
    )
    target_link_libraries(omaweb-link-rules-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-link-rules-tests)
    omaweb_declarative_fixture_target(omaweb-link-rules-tests)
    add_test(NAME omaweb-link-rules COMMAND omaweb-link-rules-tests)

    qt_add_executable(omaweb-settings-migration-tests tests/core/tst_settingsmigration.cpp)
    target_link_libraries(omaweb-settings-migration-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-settings-migration-tests)
    add_test(NAME omaweb-settings-migration COMMAND omaweb-settings-migration-tests)

    qt_add_executable(omaweb-font-settings-tests tests/core/tst_fontsettings.cpp)
    target_link_libraries(omaweb-font-settings-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-font-settings-tests)
    add_test(NAME omaweb-font-settings COMMAND omaweb-font-settings-tests)

    qt_add_executable(omaweb-sidebar-opacity-tests tests/core/tst_sidebaropacity.cpp)
    target_link_libraries(omaweb-sidebar-opacity-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-sidebar-opacity-tests)
    add_test(NAME omaweb-sidebar-opacity COMMAND omaweb-sidebar-opacity-tests)

    qt_add_executable(omaweb-gesture-settings-tests tests/core/tst_gesturesettings.cpp)
    target_link_libraries(omaweb-gesture-settings-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-gesture-settings-tests)
    add_test(NAME omaweb-gesture-settings COMMAND omaweb-gesture-settings-tests)

    qt_add_executable(omaweb-page-scale-tests tests/core/tst_pagescale.cpp)
    target_link_libraries(omaweb-page-scale-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-page-scale-tests)
    add_test(NAME omaweb-page-scale COMMAND omaweb-page-scale-tests)

    qt_add_executable(omaweb-problem-recording-tests tests/core/tst_problemrecording.cpp)
    target_link_libraries(omaweb-problem-recording-tests PRIVATE omaweb-core Qt6::Test)
    omaweb_strict_target(omaweb-problem-recording-tests)
    add_test(NAME omaweb-problem-recording COMMAND omaweb-problem-recording-tests)

    qt_add_executable(omaweb-certificate-chain-tests tests/engine/tst_certificatechain.cpp)
    target_link_libraries(omaweb-certificate-chain-tests PRIVATE
        omaweb-engine-api Qt6::Network Qt6::Test)
    target_compile_definitions(omaweb-certificate-chain-tests PRIVATE
        OMAWEB_CHAIN_CERTIFICATES_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/certificates/chain.pem"
        OMAWEB_UNTRUSTED_CERTIFICATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/certificates/untrusted-local.crt"
    )
    omaweb_strict_target(omaweb-certificate-chain-tests)
    add_test(NAME omaweb-certificate-chain COMMAND omaweb-certificate-chain-tests)

    qt_add_executable(omaweb-page-images-tests tests/engine/tst_pageimages.cpp)
    target_link_libraries(omaweb-page-images-tests PRIVATE omaweb-engine-api Qt6::Gui Qt6::Test)
    omaweb_strict_target(omaweb-page-images-tests)
    add_test(NAME omaweb-page-images COMMAND omaweb-page-images-tests)

    qt_add_executable(omaweb-content-blocker-tests
        tests/content-blocking/tst_contentmatcher.cpp
    )
    target_link_libraries(omaweb-content-blocker-tests PRIVATE
        omaweb-content-blocking
        Qt6::Test
    )
    target_compile_definitions(omaweb-content-blocker-tests PRIVATE
        OMAWEB_CONTENT_BLOCKER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/content-blocking/fixtures.json"
        OMAWEB_PROCEDURAL_RULES="${CMAKE_CURRENT_SOURCE_DIR}/tests/content-blocking/procedural-rules.json"
    )
    omaweb_strict_target(omaweb-content-blocker-tests)
    add_test(NAME omaweb-content-blocker COMMAND omaweb-content-blocker-tests)

    qt_add_executable(omaweb-content-blocker-service-tests
        tests/content-blocking/tst_contentblocker.cpp
    )
    target_link_libraries(omaweb-content-blocker-service-tests PRIVATE
        omaweb-core
        Qt6::Test
    )
    target_compile_definitions(omaweb-content-blocker-service-tests PRIVATE
        OMAWEB_PROCEDURAL_RULES="${CMAKE_CURRENT_SOURCE_DIR}/tests/content-blocking/procedural-rules.json"
    )
    omaweb_strict_target(omaweb-content-blocker-service-tests)
    add_test(NAME omaweb-content-blocker-service COMMAND omaweb-content-blocker-service-tests)

    if(OMAWEB_BUILD_BROWSER)
        qt_add_executable(omaweb-content-blocker-report
            tests/content-blocking/content_blocking_report.cpp
        )
        target_link_libraries(omaweb-content-blocker-report PRIVATE omaweb-engine-qt)
        target_compile_definitions(omaweb-content-blocker-report PRIVATE
            OMAWEB_CONTENT_BLOCKER_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/content-blocking/fixtures.json"
            OMAWEB_LADYBIRD_REVISION="${omaweb_ladybird_revision}"
        )
        omaweb_strict_target(omaweb-content-blocker-report)
        add_test(NAME omaweb-content-blocker-report
            COMMAND omaweb-content-blocker-report
                "${CMAKE_CURRENT_BINARY_DIR}/content-blocking-compatibility.json"
        )
    endif()

    qt_add_executable(omaweb-platform-services-tests
        tests/platform/tst_platformservices.cpp
    )
    target_link_libraries(omaweb-platform-services-tests PRIVATE
        omaweb-platform
        Qt6::Gui
        Qt6::Test
    )
    omaweb_strict_target(omaweb-platform-services-tests)
    add_test(NAME omaweb-platform-services COMMAND omaweb-platform-services-tests)

    qt_add_executable(omaweb-system-motion-tests
        tests/platform/tst_systemmotion.cpp
    )
    target_link_libraries(omaweb-system-motion-tests PRIVATE
        omaweb-platform
        Qt6::Test
    )
    omaweb_strict_target(omaweb-system-motion-tests)
    add_test(NAME omaweb-system-motion COMMAND omaweb-system-motion-tests)

    qt_add_executable(omaweb-telemetry-sampler-tests
        tests/platform/tst_telemetrysampler.cpp
    )
    target_link_libraries(omaweb-telemetry-sampler-tests PRIVATE
        omaweb-platform
        Qt6::Test
    )
    omaweb_strict_target(omaweb-telemetry-sampler-tests)
    add_test(NAME omaweb-telemetry-sampler COMMAND omaweb-telemetry-sampler-tests)

    qt_add_executable(omaweb-window-exposure-tests
        tests/platform/tst_windowexposure.cpp
    )
    target_link_libraries(omaweb-window-exposure-tests PRIVATE
        omaweb-platform
        Qt6::Test
    )
    omaweb_strict_target(omaweb-window-exposure-tests)
    add_test(NAME omaweb-window-exposure COMMAND omaweb-window-exposure-tests)
    set_tests_properties(omaweb-window-exposure PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    qt_add_executable(omaweb-touchpad-hold-tests
        tests/platform/tst_touchpadhold.cpp
    )
    target_link_libraries(omaweb-touchpad-hold-tests PRIVATE
        omaweb-platform
        Qt6::Test
    )
    omaweb_strict_target(omaweb-touchpad-hold-tests)
    add_test(NAME omaweb-touchpad-hold COMMAND omaweb-touchpad-hold-tests)
    set_tests_properties(omaweb-touchpad-hold PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    qt_add_executable(omaweb-window-app-id-tests
        tests/platform/tst_windowappid.cpp
    )
    target_link_libraries(omaweb-window-app-id-tests PRIVATE
        omaweb-platform
        Qt6::Test
    )
    omaweb_strict_target(omaweb-window-app-id-tests)
    add_test(NAME omaweb-window-app-id COMMAND omaweb-window-app-id-tests)
    set_tests_properties(omaweb-window-app-id PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
    # The seam's contract is what it does on a desktop that offers no
    # notification service, so the test is given one. Which service is missing
    # differs by platform: macOS asks a window server, Linux asks the session
    # bus, so both are taken away rather than only the one this host uses.
    set_tests_properties(omaweb-platform-services PROPERTIES
        ENVIRONMENT
            "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
    )

    if(UNIX AND NOT APPLE)
        qt_add_executable(omaweb-return-prefetch-tests tests/platform/tst_returnprefetch.cpp)
        target_link_libraries(omaweb-return-prefetch-tests PRIVATE
            omaweb-platform
            Qt6::Test
        )
        omaweb_strict_target(omaweb-return-prefetch-tests)
        add_test(NAME omaweb-return-prefetch COMMAND omaweb-return-prefetch-tests)
        set_tests_properties(omaweb-return-prefetch PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )

        # The default browser is read and set by running the desktop's own
        # tools, so the test puts stubs of them first on `PATH`.
        qt_add_executable(omaweb-default-browser-tests tests/platform/tst_defaultbrowser.cpp)
        target_link_libraries(omaweb-default-browser-tests PRIVATE
            omaweb-platform
            Qt6::Test
        )
        omaweb_strict_target(omaweb-default-browser-tests)
        add_test(NAME omaweb-default-browser COMMAND omaweb-default-browser-tests)

        # The Linux notification seam talks to a session-bus service, so the
        # test supplies one of its own and drives the answers a reader would
        # give. `dbus-run-session` puts it on a private bus, which keeps the
        # test off the developer's desktop and out of their notification
        # history. Qt itself depends on D-Bus, so the binary is present
        # wherever these tests build.
        qt_add_executable(omaweb-notification-service-tests
            tests/platform/tst_notificationservice.cpp
        )
        target_link_libraries(omaweb-notification-service-tests PRIVATE
            omaweb-platform
            Qt6::DBus
            Qt6::Test
        )
        omaweb_strict_target(omaweb-notification-service-tests)
        add_test(NAME omaweb-notification-service
            COMMAND dbus-run-session -- $<TARGET_FILE:omaweb-notification-service-tests>
        )
        set_tests_properties(omaweb-notification-service PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )

        # The MPRIS export is a conversation with the session bus rather than
        # a value a test can read off the object, so the test holds one of its
        # own and reads the player back the way a bar's media widget would.
        qt_add_executable(omaweb-media-announcer-tests
            tests/platform/tst_mediaannouncer.cpp
        )
        target_link_libraries(omaweb-media-announcer-tests PRIVATE
            omaweb-platform
            Qt6::DBus
            Qt6::Test
        )
        omaweb_strict_target(omaweb-media-announcer-tests)
        add_test(NAME omaweb-media-announcer
            COMMAND dbus-run-session -- $<TARGET_FILE:omaweb-media-announcer-tests>
        )
        set_tests_properties(omaweb-media-announcer PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )

        # A later launch reaches the running browser over the session bus, so
        # the test holds the browser's name on a private bus and reads what
        # the launch sends it, and sends what a launcher would.
        qt_add_executable(omaweb-running-browser-tests tests/platform/tst_runningbrowser.cpp)
        target_link_libraries(omaweb-running-browser-tests PRIVATE
            omaweb-core
            omaweb-platform
            Qt6::DBus
            Qt6::Test
        )
        omaweb_strict_target(omaweb-running-browser-tests)
        add_test(NAME omaweb-running-browser
            COMMAND dbus-run-session -- $<TARGET_FILE:omaweb-running-browser-tests>
        )
        set_tests_properties(omaweb-running-browser PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )

        # Printing goes out through the desktop portal, so the test stands one
        # up on the same kind of private bus. It is what covers the document
        # surviving the spooled copy being taken away, which is the part of the
        # exchange a live portal would only reveal by printing something.
        qt_add_executable(omaweb-print-portal-tests tests/platform/tst_printportal.cpp)
        target_link_libraries(omaweb-print-portal-tests PRIVATE
            omaweb-platform
            Qt6::DBus
            Qt6::Test
        )
        omaweb_strict_target(omaweb-print-portal-tests)
        add_test(NAME omaweb-print-portal
            COMMAND dbus-run-session -- $<TARGET_FILE:omaweb-print-portal-tests>
        )
        # Qt reaching for the desktop portal itself would start the real one on
        # the private bus, racing the stub for the name it needs to own.
        set_tests_properties(omaweb-print-portal PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_NO_XDG_DESKTOP_PORTAL=1"
        )

        # Files and folders are chosen in the desktop's own dialog through the
        # file chooser portal, so the test stands one up on a private bus and
        # answers in the reader's place. The bus activates nothing: once the
        # stub is gone, a standard one would start the real portal, and the
        # real portal opens a real dialog.
        qt_add_executable(omaweb-file-chooser-portal-tests tests/platform/tst_filechooserportal.cpp)
        target_link_libraries(omaweb-file-chooser-portal-tests PRIVATE
            omaweb-platform
            Qt6::DBus
            Qt6::Test
        )
        omaweb_strict_target(omaweb-file-chooser-portal-tests)
        add_test(NAME omaweb-file-chooser-portal
            COMMAND dbus-run-session
                "--config-file=${CMAKE_CURRENT_SOURCE_DIR}/tests/platform/fixtures/bare-session-bus.conf"
                -- $<TARGET_FILE:omaweb-file-chooser-portal-tests>
        )
        set_tests_properties(omaweb-file-chooser-portal PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_NO_XDG_DESKTOP_PORTAL=1"
        )

        # Qt's base platform theme, which the offscreen platform uses, drops a
        # colour scheme request the way Omarchy's `qtengine` does (#1003).
        qt_add_executable(omaweb-color-scheme-tests tests/platform/tst_colorscheme.cpp)
        target_link_libraries(omaweb-color-scheme-tests PRIVATE omaweb-platform Qt6::Test)
        omaweb_strict_target(omaweb-color-scheme-tests)
        add_test(NAME omaweb-color-scheme COMMAND omaweb-color-scheme-tests)
        set_tests_properties(omaweb-color-scheme PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )

        # The Desktop text scaling is read from the settings portal and
        # followed as it changes, so the test stands one up on a bus of its
        # own and changes the factor the way `omarchy-display-text-size` does.
        qt_add_executable(omaweb-desktop-text-scaling-tests
            tests/platform/tst_desktoptextscaling.cpp
        )
        target_link_libraries(omaweb-desktop-text-scaling-tests PRIVATE
            omaweb-platform
            Qt6::DBus
            Qt6::Test
        )
        omaweb_strict_target(omaweb-desktop-text-scaling-tests)
        add_test(NAME omaweb-desktop-text-scaling COMMAND omaweb-desktop-text-scaling-tests)
    endif()

    # What the desktop asked Qt for by way of an input method against what it
    # installed to answer with. Both halves are the host's, so the seam takes
    # them as arguments and the test states the pairs rather than the machine
    # it happens to run on.
    qt_add_executable(omaweb-input-method-tests tests/platform/tst_inputmethod.cpp)
    target_link_libraries(omaweb-input-method-tests PRIVATE omaweb-platform Qt6::Test)
    omaweb_strict_target(omaweb-input-method-tests)
    add_test(NAME omaweb-input-method COMMAND omaweb-input-method-tests)
    # The GTK platform theme a desktop may have selected opens a display of its
    # own and cannot, which is noise on a suite that states its own pairs.
    set_tests_properties(omaweb-input-method PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME="
    )

    # Following the desktop's theme writes into the reader's Omarchy
    # configuration, so the seam takes its directories as arguments and the
    # test hands it a temporary home. That runs on macOS too, which is where
    # the shipped template is reviewed.
    qt_add_executable(omaweb-runtime-security-tests tests/platform/tst_runtimesecurity.cpp)
    target_link_libraries(omaweb-runtime-security-tests PRIVATE omaweb-platform Qt6::Test)
    omaweb_strict_target(omaweb-runtime-security-tests)
    add_test(NAME omaweb-runtime-security COMMAND omaweb-runtime-security-tests)
    set_tests_properties(omaweb-runtime-security PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_PLATFORMTHEME="
    )

    qt_add_executable(omaweb-omarchy-theme-tests tests/platform/tst_omarchytheme.cpp)
    target_link_libraries(omaweb-omarchy-theme-tests PRIVATE omaweb-platform Qt6::Test)
    target_compile_definitions(omaweb-omarchy-theme-tests PRIVATE
        OMAWEB_OMARCHY_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb.json.tpl"
    )
    omaweb_strict_target(omaweb-omarchy-theme-tests)
    add_test(NAME omaweb-omarchy-theme COMMAND omaweb-omarchy-theme-tests)

    # A browser theme is rendered from the colours Omarchy resolves, which the
    # suite hands it from fixtures, so it runs where Omarchy is not installed.
    qt_add_executable(omaweb-browser-theme-tests tests/platform/tst_browsertheme.cpp)
    target_link_libraries(omaweb-browser-theme-tests PRIVATE omaweb-platform Qt6::Test)
    target_compile_definitions(omaweb-browser-theme-tests PRIVATE
        OMAWEB_BROWSER_THEME_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/tests/platform/fixtures"
        OMAWEB_OMARCHY_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb.json.tpl"
    )
    omaweb_strict_target(omaweb-browser-theme-tests)
    add_test(NAME omaweb-browser-theme COMMAND omaweb-browser-theme-tests)

    qt_add_executable(omaweb-app-icon-tests tests/platform/tst_appicon.cpp)
    target_link_libraries(omaweb-app-icon-tests PRIVATE omaweb-platform Qt6::Test)
    target_compile_definitions(omaweb-app-icon-tests PRIVATE
        OMAWEB_OMARCHY_ICON_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb-icon.svg.tpl"
        OMAWEB_OMARCHY_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb.json.tpl"
    )
    omaweb_strict_target(omaweb-app-icon-tests)
    add_test(NAME omaweb-app-icon COMMAND omaweb-app-icon-tests)

    qt_add_executable(omaweb-css-highlighter-tests tests/ui/tst_csshighlighter.cpp)
    target_link_libraries(omaweb-css-highlighter-tests PRIVATE omaweb-ui Qt6::Gui Qt6::Test)
    omaweb_strict_target(omaweb-css-highlighter-tests)
    add_test(NAME omaweb-css-highlighter COMMAND omaweb-css-highlighter-tests)
    set_tests_properties(omaweb-css-highlighter PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    qt_add_executable(omaweb-favicon-tint-tests tests/ui/tst_favicontint.cpp)
    target_link_libraries(omaweb-favicon-tint-tests PRIVATE omaweb-ui Qt6::Gui Qt6::Test)
    omaweb_strict_target(omaweb-favicon-tint-tests)
    add_test(NAME omaweb-favicon-tint COMMAND omaweb-favicon-tint-tests)
    set_tests_properties(omaweb-favicon-tint PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    qt_add_executable(omaweb-stored-favicons-tests tests/ui/tst_storedfavicons.cpp)
    target_link_libraries(omaweb-stored-favicons-tests PRIVATE omaweb-ui Qt6::Gui Qt6::Network
        Qt6::Test)
    omaweb_strict_target(omaweb-stored-favicons-tests)
    add_test(NAME omaweb-stored-favicons COMMAND omaweb-stored-favicons-tests)
    set_tests_properties(omaweb-stored-favicons PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    qt_add_executable(omaweb-theme-tests tests/ui/tst_themecontroller.cpp)
    target_link_libraries(omaweb-theme-tests PRIVATE omaweb-ui Qt6::Gui Qt6::Test)
    # The palette an Omarchy desktop hands Omaweb is the shipped template
    # rendered, so the suite reads the template rather than a copy of what it
    # is believed to say.
    target_compile_definitions(omaweb-theme-tests PRIVATE
        OMAWEB_OMARCHY_TEMPLATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/integrations/omarchy/omaweb.json.tpl"
        OMAWEB_BUNDLED_THEMES_CSS="${CMAKE_CURRENT_SOURCE_DIR}/website/assets/shots/themes.css"
    )
    omaweb_strict_target(omaweb-theme-tests)
    add_test(NAME omaweb-theme COMMAND omaweb-theme-tests)
    # Resolving the theme's type family reads the host's font database, which
    # needs a GUI application and therefore a platform plugin.
    set_tests_properties(omaweb-theme PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    if(APPLE)
        qt_add_executable(omaweb-window-chrome-tests tests/platform/tst_windowchrome.mm)
        target_link_libraries(omaweb-window-chrome-tests PRIVATE
            omaweb-platform
            Qt6::Quick
            Qt6::Test
            ${OMAWEB_APPKIT_FRAMEWORK}
        )
        omaweb_strict_target(omaweb-window-chrome-tests)
        add_test(NAME omaweb-window-chrome COMMAND omaweb-window-chrome-tests)
    endif()

    qt_add_executable(omaweb-qml-smoke src/ui-lab/main.cpp)
    target_link_libraries(omaweb-qml-smoke PRIVATE
        omaweb-core
        omaweb-content-blocking
        omaweb-ui
        omaweb-quickshell-shim
        omaweb-engine-api
        omaweb-platform
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
    )
    omaweb_configure_qml(omaweb-qml-smoke "src/ui-lab/MockEngineView.qml"
        "src/ui-lab/MockEngineProfile.qml" "Omaweb.Engine.Mock")
    omaweb_strict_target(omaweb-qml-smoke)
    add_test(NAME omaweb-qml-load COMMAND omaweb-qml-smoke --validate-qml)
    set_tests_properties(omaweb-qml-load PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    # The shell's own lifetime, on a scratch home and no session bus, so a
    # test never reaches the reader's browser or profile.
    if(TARGET omaweb-shell)
        qt_add_executable(omaweb-shell-tests tests/shell/tst_shell.cpp)
        target_link_libraries(omaweb-shell-tests PRIVATE omaweb-shell Qt6::Test)
        omaweb_configure_qml(omaweb-shell-tests "src/ui-lab/MockEngineView.qml"
            "src/ui-lab/MockEngineProfile.qml" "Omaweb.Engine.Mock")
        omaweb_strict_target(omaweb-shell-tests)
        add_test(NAME omaweb-shell COMMAND omaweb-shell-tests)
        set(omaweb_shell_test_home "${CMAKE_CURRENT_BINARY_DIR}/shell-test-home")
        set_tests_properties(omaweb-shell PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent;HOME=${omaweb_shell_test_home};XDG_CONFIG_HOME=${omaweb_shell_test_home}/config;XDG_DATA_HOME=${omaweb_shell_test_home}/data;XDG_CACHE_HOME=${omaweb_shell_test_home}/cache;XDG_RUNTIME_DIR=${omaweb_shell_test_home}/run"
        )
    endif()

    # The same load with a decoy Quickshell on the import path, which is the
    # shape of an Omarchy host: the shim's qmldir has to win over a real module
    # sitting in Qt's qml directory, or the kit's imports go looking for a
    # plugin that is not there.
    add_test(NAME omaweb-qml-load-over-quickshell COMMAND omaweb-qml-smoke --validate-qml)
    set_tests_properties(omaweb-qml-load-over-quickshell PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QML_IMPORT_PATH=${CMAKE_CURRENT_SOURCE_DIR}/tests/qml/quickshell-decoy;QML2_IMPORT_PATH=${CMAKE_CURRENT_SOURCE_DIR}/tests/qml/quickshell-decoy"
    )

    # The chrome is launched under a locale and a surface's text read back, so
    # the catalogue is shown to reach the screen and not only to compile.
    qt_add_executable(omaweb-localization-tests "tests/ui/tst_localization.cpp")
    target_link_libraries(omaweb-localization-tests PRIVATE Qt6::Test)
    target_compile_definitions(omaweb-localization-tests PRIVATE
        OMAWEB_UI_LAB_EXECUTABLE="$<TARGET_FILE:omaweb-qml-smoke>"
    )
    add_dependencies(omaweb-localization-tests omaweb-qml-smoke)
    omaweb_strict_target(omaweb-localization-tests)
    add_test(NAME omaweb-localization COMMAND omaweb-localization-tests)
    set_tests_properties(omaweb-localization PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )

    # Startup and session restore are measured on the lab as a process, from
    # `main` to the frame that drew the window, so the probes launch it rather
    # than loading Main.qml into themselves.
    qt_add_executable(omaweb-startup-probes "tests/ui/tst_startup.cpp")
    target_link_libraries(omaweb-startup-probes PRIVATE
        omaweb-core
        Qt6::Test
    )
    target_include_directories(omaweb-startup-probes PRIVATE "tests")
    target_compile_definitions(omaweb-startup-probes PRIVATE
        OMAWEB_UI_LAB_EXECUTABLE="$<TARGET_FILE:omaweb-qml-smoke>"
    )
    add_dependencies(omaweb-startup-probes omaweb-qml-smoke)
    omaweb_strict_target(omaweb-startup-probes)
    add_test(NAME omaweb-startup-probes COMMAND omaweb-startup-probes)
    set_tests_properties(omaweb-startup-probes PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        RUN_SERIAL TRUE
    )

    if(OMAWEB_BUILD_UI_LAB)
        # The glide is compiled in from its source, as its own tests take it: the chrome's
        # scrolling glides through it, and it needs Qt Quick alone, not the engine.
        qt_add_executable(omaweb-ui-tests
            "tests/ui/tst_ui.cpp"
            "tests/ui/ProbeClock.cpp"
            "tests/ui/ProbeClock.h"
            "src/engine/qt/PageGlide.cpp"
            "src/engine/qt/QtPageGlide.cpp"
        )
        target_link_libraries(omaweb-ui-tests PRIVATE
            omaweb-core
            omaweb-content-blocking
            omaweb-engine-api
            omaweb-ui
            omaweb-platform
            omaweb-quickshell-shim
            Qt6::Gui
            Qt6::GuiPrivate
            Qt6::Qml
            Qt6::Quick
            Qt6::QuickTest
        )
        target_compile_definitions(omaweb-ui-tests PRIVATE
            OMAWEB_VERSION="${OMAWEB_VERSION_STRING}"
            OMAWEB_VERSION_DERIVED=$<BOOL:${OMAWEB_VERSION_DERIVED}>
            OMAWEB_DEFAULT_KEYBINDINGS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/keybindings/default.json"
            QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/ui"
            OMAWEB_SCENE_KEY_COLOURS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/scenes/crt-road-key-colours.json"
            OMAWEB_MOCK_ENGINE_VIEW_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/src/ui-lab/MockEngineView.qml"
            OMAWEB_MOCK_ENGINE_PROFILE_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/src/ui-lab/MockEngineProfile.qml"
            OMAWEB_THEME_PATH="${CMAKE_CURRENT_SOURCE_DIR}/assets/themes/default.json"
            OMAWEB_FILTER_LIST_FIXTURES_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/ui/filter-lists"
            OMAWEB_ICON_FONT_URL="file://${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/material-symbols-rounded.ttf"
            OMAWEB_UI_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
            OMAWEB_OMARCHY_IMPORT_PATH="${omaweb_omarchy_root}"
        )
        if(TARGET Qt6::DBus)
            target_link_libraries(omaweb-ui-tests PRIVATE Qt6::DBus)
        endif()
        target_include_directories(omaweb-ui-tests PRIVATE "tests" "src/engine/qt")
        omaweb_strict_target(omaweb-ui-tests)
        # The suite is every `tst_*.qml` under `tests/ui`. The performance
        # probes are in a directory of their own and run as tests of their
        # own below, because they measure time and these take minutes beside
        # other tests.
        add_test(NAME omaweb-ui
            COMMAND omaweb-ui-tests -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui")
        # The chrome is checked against a desktop that offers nothing, so the
        # commands standing on a platform service report themselves unavailable
        # and the shell's own wording for that is what gets tested. On Linux
        # those services are on the session bus, so it is taken away alongside
        # the window server rather than left to whatever the host happens to
        # be running.
        set_tests_properties(omaweb-ui PROPERTIES
            ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
        )
        # The same suite on a desktop with an Omarchy theme applied. The kit
        # reads the theme from the reader's home, CI has none, and a test that
        # measured the desktop's theme rather than one it states passed there
        # and failed on the maintainer's machine (#277). The home is a copy in
        # the build tree, because the suite may write under it.
        set(omaweb_ui_themed_home "${CMAKE_CURRENT_BINARY_DIR}/ui-themed-home")
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/tests/ui/desktop-theme-shell.toml"
            "${omaweb_ui_themed_home}/.local/state/omarchy/current/theme/shell.toml" COPYONLY)
        add_test(NAME omaweb-ui-themed
            COMMAND omaweb-ui-tests -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui")
        set_tests_properties(omaweb-ui-themed PROPERTIES
            ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
            ENVIRONMENT_MODIFICATION "HOME=set:${omaweb_ui_themed_home}"
        )
        # The runtime probes and frame intervals of `tst_performance.qml`, on
        # both desktops, with the machine to themselves.
        add_test(NAME omaweb-ui-performance
            COMMAND omaweb-ui-tests -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui-performance")
        set_tests_properties(omaweb-ui-performance PROPERTIES
            ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
            RUN_SERIAL TRUE
        )
        add_test(NAME omaweb-ui-themed-performance
            COMMAND omaweb-ui-tests -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui-performance")
        set_tests_properties(omaweb-ui-themed-performance PROPERTIES
            ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
            ENVIRONMENT_MODIFICATION "HOME=set:${omaweb_ui_themed_home}"
            RUN_SERIAL TRUE
        )
        # The chrome rests on whole pixels of the display, which at a scale
        # Omarchy offers is not always a whole logical pixel (#571). The runs
        # above are at one, so the whole-pixel tests run again at the
        # fractional scales and at two. Only those: the rest of the suite
        # measures in logical pixels and was not written for another scale.
        set(omaweb_ui_whole_pixel_tests
            BrowserChrome::test_aPopupSizedGlanceRestsOnWholePixels
            BrowserChrome::test_centredChromeRestsOnWholePixels
            BrowserChrome::test_aSplitsHandleAndMarkRestOnWholePixels
            BrowserChrome::test_aPinnedTabsIconRestsOnWholePixels
            BrowserChrome::test_aSuggestionsTextRestsOnWholePixels
            BrowserChrome::test_thePageAreaRestsOnWholePixelsBesideTheSidebar
            BrowserChrome::test_aRightSidebarRestsOnWholePixels
            BrowserChrome::test_aSplitsPanesRestOnWholePixelsAtAnOddDivider
            BrowserChrome::test_thePageEndsOnWholePixelsBesideDeveloperTools
        )
        foreach(scale IN ITEMS 1.25 1.6 2)
            add_test(NAME omaweb-ui-whole-pixels-at-${scale}
                COMMAND omaweb-ui-tests ${omaweb_ui_whole_pixel_tests})
            set_tests_properties(omaweb-ui-whole-pixels-at-${scale} PROPERTIES
                ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=${scale};DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
            )
        endforeach()
        # At one, a device pixel is a logical one, so whether the Telemetry
        # Scene is taken at the display's own pixels shows only at another
        # scale: 1.5, where the road's scanlines also stand 6 device pixels
        # apart.
        add_test(NAME omaweb-ui-telemetry-at-1.5
            COMMAND omaweb-ui-tests -input "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui/tst_telemetry.qml"
                Telemetry::test_theHostDrawsTelemetryAtDevicePixels)
        set_tests_properties(omaweb-ui-telemetry-at-1.5 PROPERTIES
            ENVIRONMENT
                "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5;DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
        )

        # The sidebar's Sync avatar is a Canvas drawn in the display's own
        # pixels, so whether its circle holds shows only at a fractional scale.
        foreach(scale IN ITEMS 1.25 1.6)
            add_test(NAME omaweb-ui-sync-avatar-at-${scale}
                COMMAND omaweb-ui-tests BrowserChrome::test_syncAvatarPhotoDrawsAsACircle)
            set_tests_properties(omaweb-ui-sync-avatar-at-${scale} PROPERTIES
                ENVIRONMENT
                    "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=${scale};DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/omaweb"
            )
        endforeach()

        # CI runs the suite a job per processor, and the tests that measure
        # time have to have the machine to themselves while they do.
        if(Python3_Interpreter_FOUND)
            add_test(NAME omaweb-probes-run-alone
                COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/scripts/tst_probes_run_alone.py
                    ${CMAKE_CTEST_COMMAND} ${CMAKE_CURRENT_BINARY_DIR}
            )
        endif()
    endif()

    if(OMAWEB_BUILD_BROWSER)
        qt_add_executable(omaweb-qt-network-events-tests
            tests/engine/tst_qtnetworkevents.cpp
        )
        target_link_libraries(omaweb-qt-network-events-tests PRIVATE omaweb-engine-qt Qt6::Test)
        omaweb_strict_target(omaweb-qt-network-events-tests)
        add_test(NAME omaweb-qt-network-events COMMAND omaweb-qt-network-events-tests)

        qt_add_executable(omaweb-qt-engine-contract-tests
            tests/engine/tst_qtenginecontract.cpp
        )
        target_link_libraries(omaweb-qt-engine-contract-tests PRIVATE
            omaweb-engine-qt
            omaweb-content-blocking
            omaweb-platform
            Qt6::Gui
            Qt6::Network
            Qt6::Qml
            Qt6::Quick
            Qt6::Test
        )
        target_compile_definitions(omaweb-qt-engine-contract-tests PRIVATE
            OMAWEB_MOCK_ENGINE_VIEW_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/ui-lab/MockEngineView.qml"
            OMAWEB_QT_ENGINE_VIEW_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/engine/qt/EngineView.qml"
            OMAWEB_QT_ENGINE_PROFILE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/engine/qt/EngineProfile.qml"
            OMAWEB_MOCK_ENGINE_PROFILE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/ui-lab/MockEngineProfile.qml"
            OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH="${CMAKE_CURRENT_SOURCE_DIR}/src/engine/api/keyboard-navigation.js"
            OMAWEB_PROCEDURAL_FILTERS_PATH="${CMAKE_CURRENT_SOURCE_DIR}/third_party/brave-procedural-filters/procedural_filters.js"
            OMAWEB_PROCEDURAL_RULES_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/content-blocking/procedural-rules.json"
            OMAWEB_CODEC_MEDIA_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/media"
            OMAWEB_UI_DIRECTORY="${CMAKE_CURRENT_SOURCE_DIR}/src/ui"
            OMAWEB_UNTRUSTED_CERTIFICATE_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/certificates/untrusted-local.crt"
            OMAWEB_UNTRUSTED_KEY_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/engine/certificates/untrusted-local.key"
        )
        target_include_directories(omaweb-qt-engine-contract-tests PRIVATE "tests")
        omaweb_strict_target(omaweb-qt-engine-contract-tests)
        add_test(NAME omaweb-qt-engine-contract COMMAND omaweb-qt-engine-contract-tests)
        set_tests_properties(omaweb-qt-engine-contract PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        )
        # A screenshot is taken at the display's pixel density, which is one
        # in the run above and so cannot tell a capture at the page's own size
        # from one at the density. The captures run again at two.
        add_test(NAME omaweb-qt-engine-capture-at-double-density
            COMMAND omaweb-qt-engine-contract-tests
                qtCapturesThePageAreaAsTheEngineDrewIt
                qtCapturesTheWholePageAndLeavesTheReaderWhereTheyWere
                qtRefusesAPageTallerThanAScreenshotBeforeScrollingIt
        )
        set_tests_properties(omaweb-qt-engine-capture-at-double-density PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=2"
        )
    endif()
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/tests/benchmarks/CosmeticBenchmark.cmake")

# The vendored kit imports Quickshell, which omaweb-quickshell-shim registers
# from C++. On a host that also has the real Quickshell installed in Qt's qml
# directory, qmlimportscanner finds those qmldir files and Qt warns that the
# plugin link targets they name are missing from this scope. Only static plugin
# targets are ever linked, so the scan has nothing to do on a shared Qt build.
# Qt runs the scan from a finalizer, so setting the property here still takes
# effect for every executable declared above.
get_property(omaweb_directory_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(omaweb_target IN LISTS omaweb_directory_targets)
    get_target_property(omaweb_target_type ${omaweb_target} TYPE)
    if(omaweb_target_type STREQUAL "EXECUTABLE")
        set_target_properties(${omaweb_target} PROPERTIES QT_QML_MODULE_NO_IMPORT_SCAN TRUE)
    endif()
endforeach()
