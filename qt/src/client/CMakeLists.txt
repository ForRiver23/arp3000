cmake_minimum_required(VERSION 3.5)
project(arp_run LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

add_subdirectory(/workspace/arp3000-wt/pr17-canvas/qt/src/canvas canvas_ext)
add_subdirectory(/workspace/arp3000-wt/pr29-realtime/qt/src/realtime realtime_ext)

add_executable(arp_run_demo
    main.cpp
    run_window.cpp
    sld_view.cpp
    alarm_window.cpp
    login_dialog.cpp
    run_check.cpp
)
target_include_directories(arp_run_demo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(arp_run_demo PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_run_demo PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_run_demo PRIVATE arp_canvas arp_realtime Qt5::Widgets Qt5::Core)
