# The Ladybird variant, configured only by the `ladybird` preset (ADR 0073).
# This is the one place its adapter is added.
message(STATUS "Ladybird variant: pinned at ${omaweb_ladybird_revision}")

add_library(omaweb-engine-ladybird STATIC
    LadybirdPage.cpp
    LadybirdPage.h
    LadybirdPageItem.cpp
    LadybirdPageItem.h
    PageBackend.h
)
target_include_directories(omaweb-engine-ladybird PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(omaweb-engine-ladybird PUBLIC
    omaweb-engine-api
    omaweb-dmabuf-frames
    Qt6::Core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
)
omaweb_strict_target(omaweb-engine-ladybird)

if(BUILD_TESTING)
    qt_add_executable(omaweb-ladybird-engine-view-tests
        "${CMAKE_SOURCE_DIR}/tests/engine/tst_ladybirdengineview.cpp"
        "${CMAKE_SOURCE_DIR}/tests/engine/FakePageBackend.h"
    )
    target_link_libraries(omaweb-ladybird-engine-view-tests PRIVATE
        omaweb-engine-ladybird
        Qt6::Gui
        Qt6::Quick
        Qt6::Test
    )
    target_include_directories(omaweb-ladybird-engine-view-tests PRIVATE
        "${CMAKE_SOURCE_DIR}/tests/engine")
    target_compile_definitions(omaweb-ladybird-engine-view-tests PRIVATE
        OMAWEB_LADYBIRD_ENGINE_VIEW_PATH="${CMAKE_CURRENT_SOURCE_DIR}/EngineView.qml"
    )
    omaweb_strict_target(omaweb-ladybird-engine-view-tests)
    add_test(NAME omaweb-ladybird-engine-view COMMAND omaweb-ladybird-engine-view-tests)
    set_tests_properties(omaweb-ladybird-engine-view PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    )
endif()

# The browser itself, which needs the shell target the root file defines after
# this directory, so the root calls this once that exists. It is built only
# where the bridge has been built inside Ladybird's tree and is named here.
option(OMAWEB_LADYBIRD_CONFORMANCE "Build the shared engine test set against the real Hub" OFF)
set(OMAWEB_LADYBIRD_BRIDGE_LIBRARY "" CACHE FILEPATH
    "libomaweb_ladybird_bridge.so, built inside Ladybird's tree")
function(omaweb_add_ladybird_browser)
    if(NOT OMAWEB_LADYBIRD_BRIDGE_LIBRARY)
        return()
    endif()
    add_library(omaweb-ladybird-bridge SHARED IMPORTED)
    set_target_properties(omaweb-ladybird-bridge PROPERTIES
        IMPORTED_LOCATION "${OMAWEB_LADYBIRD_BRIDGE_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/src/engine/ladybird/bridge")
    qt_add_executable(omaweb-ladybird "${CMAKE_SOURCE_DIR}/src/engine/ladybird/main.cpp")
    target_link_libraries(omaweb-ladybird PRIVATE
        omaweb-core
        omaweb-ui
        omaweb-shell
        omaweb-quickshell-shim
        omaweb-engine-ladybird
        omaweb-ladybird-bridge
        omaweb-platform
        Qt6::Gui
        Qt6::Qml
        Qt6::Quick
    )
    # The cases every adapter is held to, run on this one over the real Hub. It
    # is built only on request, where the bridge is, since it starts Ladybird.
    if(OMAWEB_LADYBIRD_CONFORMANCE)
        find_package(Qt6 REQUIRED COMPONENTS Test)
        qt_add_executable(omaweb-ladybird-conformance-tests
            "${CMAKE_SOURCE_DIR}/tests/engine/tst_ladybirdconformance.cpp")
        target_link_libraries(omaweb-ladybird-conformance-tests PRIVATE
            omaweb-engine-ladybird
            omaweb-engine-api
            omaweb-ladybird-bridge
            # The vcpkg libcurl would shadow the system one (see the bridge).
            "/usr/lib/libcurl.so.4"
            Qt6::Gui
            Qt6::Qml
            Qt6::Quick
            Qt6::Test
        )
        target_compile_definitions(omaweb-ladybird-conformance-tests PRIVATE
            OMAWEB_LADYBIRD_ENGINE_VIEW_PATH="${CMAKE_SOURCE_DIR}/src/engine/ladybird/EngineView.qml"
            OMAWEB_KEYBOARD_NAVIGATION_SCRIPT_PATH="${CMAKE_SOURCE_DIR}/src/engine/api/keyboard-navigation.js"
        )
        omaweb_strict_target(omaweb-ladybird-conformance-tests)
    endif()
    omaweb_configure_qml(omaweb-ladybird "src/engine/ladybird/EngineView.qml"
        "src/engine/ladybird/EngineProfile.qml" "Omaweb.Engine.Ladybird")
    target_compile_definitions(omaweb-ladybird PRIVATE
        OMAWEB_LADYBIRD_REVISION="${omaweb_ladybird_revision}"
        OMAWEB_TRANSLATIONS_FROM_BROWSER="${omaweb_ladybird_translations_from_browser}")
    omaweb_strict_target(omaweb-ladybird)

    # Into the engine's own tree, beside the Hub and WebContent it starts from
    # the executable's directory, and under a name no Qt package owns.
    set_target_properties(omaweb-ladybird PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    set(omaweb_ladybird_root "${CMAKE_INSTALL_LIBDIR}/omaweb-ladybird")
    install(TARGETS omaweb-ladybird RUNTIME DESTINATION "${omaweb_ladybird_root}/bin"
        COMPONENT ladybird)
    install(FILES "${omaweb_content_blocker_library}" DESTINATION "${omaweb_ladybird_root}/lib"
        COMPONENT ladybird)
    install(FILES ${omaweb_qm_files}
        DESTINATION "${CMAKE_INSTALL_DATADIR}/omaweb-ladybird/translations" COMPONENT ladybird)
    install(FILES "${CMAKE_SOURCE_DIR}/packaging/ladybird/omaweb-ladybird.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications" COMPONENT ladybird)
    install(FILES "${CMAKE_SOURCE_DIR}/assets/icons/omaweb-mono-rounded.svg"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
        RENAME omaweb-ladybird.svg COMPONENT ladybird)
    install(FILES "${CMAKE_SOURCE_DIR}/LICENSE" "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/omaweb-ladybird" COMPONENT ladybird)
    # The command a launcher runs.
    install(CODE "
        set(link_directory \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_BINDIR}\")
        file(MAKE_DIRECTORY \"\${link_directory}\")
        file(CREATE_LINK \"../lib/omaweb-ladybird/bin/omaweb-ladybird\"
            \"\${link_directory}/omaweb-ladybird\" SYMBOLIC)"
        COMPONENT ladybird)
endfunction()
