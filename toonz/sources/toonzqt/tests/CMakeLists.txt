# Standalone test project. From the repository root, run
# cmake -S toonz/sources/toonzqt/tests -B build/tabbar
# cmake --build build/tabbar --config Release
# ctest --test-dir build/tabbar -C Release --output-on-failure
cmake_minimum_required(VERSION 3.20)
project(TabBarTests LANGUAGES CXX)

set(TABBAR_QT_MAJOR 5 CACHE STRING "Qt major version for the standalone test")
find_package(Qt${TABBAR_QT_MAJOR} REQUIRED COMPONENTS Widgets)

add_executable(tabbar_test
    tabbar_test.cpp
    tabbar_test.qrc
    ../tabbar.cpp
    ../../include/toonzqt/tabbar.h
)
set_target_properties(tabbar_test PROPERTIES AUTOMOC ON AUTORCC ON)
target_compile_features(tabbar_test PRIVATE cxx_std_17)
target_include_directories(tabbar_test PRIVATE ../../include)
# Keep vector bounds checks active on libstdc++ even in Release builds.
target_compile_definitions(tabbar_test PRIVATE TOONZQT_EXPORTS
    $<$<PLATFORM_ID:Linux>:_GLIBCXX_ASSERTIONS>
    $<$<PLATFORM_ID:Linux>:LINUX>
    $<$<PLATFORM_ID:Darwin>:MACOSX>
    $<$<PLATFORM_ID:FreeBSD>:FREEBSD>
)
target_link_libraries(tabbar_test PRIVATE Qt${TABBAR_QT_MAJOR}::Widgets)

enable_testing()
add_test(NAME tabbar-repaint COMMAND tabbar_test)
set_tests_properties(tabbar-repaint PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
    TIMEOUT 15
)
