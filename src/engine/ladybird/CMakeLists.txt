# The Ladybird variant, configured only by the `ladybird` preset (ADR 0073).
# This is the one place its adapter is added.
message(STATUS "Ladybird variant: pinned at ${omaweb_ladybird_revision}")

add_library(omaweb-engine-ladybird STATIC
    LadybirdPage.cpp
    LadybirdPage.h
    PageBackend.h
)
target_include_directories(omaweb-engine-ladybird PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(omaweb-engine-ladybird PUBLIC omaweb-engine-api Qt6::Core Qt6::Qml)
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
