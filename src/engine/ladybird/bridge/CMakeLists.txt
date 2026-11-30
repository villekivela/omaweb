# Built inside Ladybird's tree, not Omaweb's: Ladybird's patched build adds this
# directory with add_subdirectory(), after its own targets exist. It is the only
# part of Omaweb that sees Ladybird's headers (ADR 0074).
get_filename_component(omaweb_source "${CMAKE_CURRENT_LIST_DIR}/../../../.." ABSOLUTE)

add_library(omaweb_ladybird_bridge SHARED
    LadybirdBridge.cpp
    LadybirdBridge.h
    # Header-only, with a QObject in it: this library moc-compiles its own copy,
    # and hides it, so the one in the browser stays the browser's.
    "${CMAKE_CURRENT_LIST_DIR}/../PageBackend.h"
)
target_include_directories(omaweb_ladybird_bridge PUBLIC
    "${CMAKE_CURRENT_LIST_DIR}"
    "${CMAKE_CURRENT_LIST_DIR}/.."
    "${omaweb_source}/src/engine/dmabuf"
)
target_compile_definitions(omaweb_ladybird_bridge PRIVATE OMAWEB_LADYBIRD_BRIDGE_BUILD)
target_link_libraries(omaweb_ladybird_bridge PRIVATE ladybird_impl)
# The vcpkg libcurl is unversioned and would shadow the system one that Qt and
# libproxy link; naming the system one keeps OpenSSL 3 and 4 apart. Arch puts
# it there, and the package builds on Arch.
target_link_libraries(omaweb_ladybird_bridge PRIVATE "/usr/lib/libcurl.so.4")
set_target_properties(omaweb_ladybird_bridge PROPERTIES
    AUTOMOC ON
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    INSTALL_RPATH "$ORIGIN"
)
install(TARGETS omaweb_ladybird_bridge LIBRARY DESTINATION lib)

find_package(Qt6 REQUIRED COMPONENTS Test)

# The Hub and WebContent are driven through the real bridge, so this is how
# the pages are shown to browse and to survive a dead WebContent.
add_executable(omaweb_ladybird_bridge_tests
    "${omaweb_source}/tests/engine/tst_ladybirdbridge.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../PageBackend.h"
)
target_link_libraries(omaweb_ladybird_bridge_tests PRIVATE omaweb_ladybird_bridge Qt::Test Qt::Gui)
target_compile_definitions(omaweb_ladybird_bridge_tests PRIVATE
    OMAWEB_PAGES_DIRECTORY="${omaweb_source}/tests/engine/pages"
)
set_target_properties(omaweb_ladybird_bridge_tests PROPERTIES AUTOMOC ON)
