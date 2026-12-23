cmake_minimum_required(VERSION 3.21)
project(Typix VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

if(APPLE)
    enable_language(OBJCXX)
endif()

# Smaller and tighter release builds: optimised across files, unused code dropped.
if(APPLE AND CMAKE_BUILD_TYPE STREQUAL "Release")
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    add_link_options(-Wl,-dead_strip)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Test)

# YAML reader, built from source into the app (third_party/yaml-cpp, MIT).
file(GLOB YAML_SOURCES third_party/yaml-cpp/src/*.cpp third_party/yaml-cpp/src/contrib/*.cpp)
add_library(yaml STATIC ${YAML_SOURCES})
target_include_directories(yaml PUBLIC third_party/yaml-cpp/include)
target_compile_definitions(yaml PUBLIC YAML_CPP_STATIC_DEFINE)
target_compile_options(yaml PRIVATE -w)

# Config, matching and variables: no interface, shared with a future Windows version.
add_library(typix_core STATIC
    core/Model.h core/KeyFilter.h
    core/Lang.cpp core/Lang.h
    core/Config.cpp core/Config.h
    core/DateFormat.cpp core/DateFormat.h
    core/Renderer.cpp core/Renderer.h
    core/Matcher.cpp core/Matcher.h
)
target_include_directories(typix_core PUBLIC core)
target_link_libraries(typix_core PUBLIC Qt6::Core PRIVATE yaml)

# Address and undefined-behaviour checks for the tests: cmake -DTYPIX_SANITIZE=ON
option(TYPIX_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
if(TYPIX_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

enable_testing()
add_executable(tst_core tests/tst_core.cpp)
target_link_libraries(tst_core PRIVATE typix_core Qt6::Test)
add_test(NAME core COMMAND tst_core)
add_executable(tst_matcher tests/tst_matcher.cpp tests/reference/ReferenceMatcher.cpp tests/reference/ReferenceMatcher.h)
target_include_directories(tst_matcher PRIVATE tests)
target_link_libraries(tst_matcher PRIVATE typix_core Qt6::Test)
add_test(NAME matcher COMMAND tst_matcher)
add_executable(tst_security tests/tst_security.cpp)
target_link_libraries(tst_security PRIVATE typix_core Qt6::Test)
add_test(NAME security COMMAND tst_security)
add_executable(tst_ui tests/tst_ui.cpp app/Picker.cpp app/Picker.h)
target_include_directories(tst_ui PRIVATE app)
target_link_libraries(tst_ui PRIVATE typix_core Qt6::Widgets Qt6::Test)
add_test(NAME ui COMMAND tst_ui)
if(APPLE)
    add_executable(tst_network tests/tst_network.cpp platform/macos/Lockdown_mac.cpp)
    target_include_directories(tst_network PRIVATE platform)
    target_link_libraries(tst_network PRIVATE typix_core Qt6::Test)
    add_test(NAME network COMMAND tst_network)
    add_executable(tst_listener tests/tst_listener.cpp platform/Platform.h platform/macos/Platform_mac.mm)
    target_include_directories(tst_listener PRIVATE platform)
    target_link_libraries(tst_listener PRIVATE typix_core Qt6::Widgets Qt6::Test
        "-framework AppKit" "-framework ApplicationServices" "-framework Carbon")
    add_test(NAME listener COMMAND tst_listener)
endif()

add_executable(makeicon tools/makeicon.cpp app/Logo.cpp)
target_include_directories(makeicon PRIVATE app)
target_link_libraries(makeicon PRIVATE Qt6::Gui)

set(TYPIX_APP_SOURCES
    app/main.cpp
    app/App.cpp app/App.h
    app/Picker.cpp app/Picker.h
    app/Logo.cpp app/Logo.h
    app/Donate.cpp app/Donate.h
    platform/Platform.h platform/Lockdown.h
    resources/resources.qrc
)
if(APPLE)
    list(APPEND TYPIX_APP_SOURCES platform/macos/Platform_mac.mm platform/macos/Lockdown_mac.cpp)
    set_source_files_properties(platform/macos/Platform_mac.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")

    set(ICONS_DIR ${CMAKE_CURRENT_BINARY_DIR}/icons)
    set(APP_ICNS ${ICONS_DIR}/AppIcon.icns)
    add_custom_command(
        OUTPUT ${APP_ICNS}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${ICONS_DIR}
        COMMAND $<TARGET_FILE:makeicon> ${ICONS_DIR}/AppIcon-1024.png 1024
        COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/tools/png_to_icns.sh ${ICONS_DIR}/AppIcon-1024.png ${APP_ICNS}
        DEPENDS makeicon tools/png_to_icns.sh
        COMMENT "Building AppIcon.icns")
    set_source_files_properties(${APP_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources GENERATED TRUE)

    add_executable(Typix MACOSX_BUNDLE ${TYPIX_APP_SOURCES} ${APP_ICNS})
    set_target_properties(Typix PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/resources/Info.plist.in
        MACOSX_BUNDLE_BUNDLE_NAME Typix
        MACOSX_BUNDLE_GUI_IDENTIFIER com.umid.typix
        MACOSX_BUNDLE_ICON_FILE AppIcon.icns
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
    target_link_libraries(Typix PRIVATE "-framework AppKit" "-framework ApplicationServices" "-framework Carbon")
else()
    # Windows: the .exe icon comes from the same drawing as the Mac one.
    set(ICONS_DIR ${CMAKE_CURRENT_BINARY_DIR}/icons)
    set(APP_ICO ${ICONS_DIR}/typix.ico)
    add_custom_command(
        OUTPUT ${APP_ICO}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${ICONS_DIR}
        COMMAND $<TARGET_FILE:makeicon> ${ICONS_DIR}/typix-1024.png 1024 ${APP_ICO}
        DEPENDS makeicon
        COMMENT "Building typix.ico")
    configure_file(resources/typix.rc.in ${CMAKE_CURRENT_BINARY_DIR}/typix.rc @ONLY)
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/typix.rc PROPERTIES OBJECT_DEPENDS ${APP_ICO})
    add_executable(Typix WIN32 ${TYPIX_APP_SOURCES} platform/windows/Platform_win.cpp platform/windows/Lockdown_win.cpp ${CMAKE_CURRENT_BINARY_DIR}/typix.rc)
    target_link_libraries(Typix PRIVATE user32 shell32)
    add_custom_command(TARGET Typix POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy ${APP_ICO} $<TARGET_FILE_DIR:Typix>/typix.ico)
endif()

target_include_directories(Typix PRIVATE app platform)
target_compile_definitions(Typix PRIVATE TYPIX_VERSION="${PROJECT_VERSION}")
target_link_libraries(Typix PRIVATE typix_core Qt6::Widgets)

# Development helper: draws resources/donate/kitten.png (kept in the repository, replaceable).
add_executable(makekitten EXCLUDE_FROM_ALL tools/makekitten.cpp)
target_link_libraries(makekitten PRIVATE Qt6::Gui)
