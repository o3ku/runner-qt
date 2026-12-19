cmake_minimum_required(VERSION 3.21)
project(runner-qt CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Svg)

# Rust protocol core, built by cargo before cmake (see CI / README).
# Override with -DRQ_CORE_LIB=/path/to/librunner_qt_core.a if needed.
if(NOT RQ_CORE_LIB)
    if(WIN32)
        set(RQ_CORE_LIB "${CMAKE_SOURCE_DIR}/target/release/runner_qt_core.lib")
    else()
        set(RQ_CORE_LIB "${CMAKE_SOURCE_DIR}/target/release/librunner_qt_core.a")
    endif()
endif()

add_executable(runner-qt app/main.cpp app/terminal.cpp app/sidebar.h app/icons.qrc)
target_include_directories(runner-qt PRIVATE include)
target_link_libraries(runner-qt PRIVATE Qt6::Widgets Qt6::Svg "${RQ_CORE_LIB}")
if(WIN32)
    file(WRITE "${CMAKE_BINARY_DIR}/runner-qt.rc"
         "IDI_ICON1 ICON \"${CMAKE_SOURCE_DIR}/app/icons/app-icon.ico\"\n")
    target_sources(runner-qt PRIVATE "${CMAKE_BINARY_DIR}/runner-qt.rc")
    target_link_libraries(runner-qt PRIVATE ws2_32 userenv bcrypt ntdll dwmapi comctl32)
    set_target_properties(runner-qt PROPERTIES WIN32_EXECUTABLE ON)
endif()

# Pure-logic test for panel width math (no Qt widgets needed).
enable_testing()
add_executable(panel-layout-test tests/panel_layout_test.cpp)
target_include_directories(panel-layout-test PRIVATE app)
add_test(NAME panel-layout COMMAND panel-layout-test)

# Pure-logic test for notification transition detection (no Qt needed).
add_executable(notify-logic-test tests/notify_logic_test.cpp)
target_include_directories(notify-logic-test PRIVATE app)
add_test(NAME notify-logic COMMAND notify-logic-test)

add_executable(sidebar-model-test tests/sidebar_model_test.cpp app/sidebar.h app/icons.qrc)
target_include_directories(sidebar-model-test PRIVATE app)
target_link_libraries(sidebar-model-test PRIVATE Qt6::Widgets Qt6::Svg)
add_test(NAME sidebar-model COMMAND sidebar-model-test)
