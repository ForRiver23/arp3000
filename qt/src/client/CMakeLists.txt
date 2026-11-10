cmake_minimum_required(VERSION 3.5)

# 单独配置本目录时才声明工程。被 qt 根工程 add_subdirectory 接入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_run LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

# 上级已经纳入这些目标时直接链接。单独配置本目录时用相对路径纳入同仓库模块。
if(NOT TARGET arp_canvas)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../canvas ${CMAKE_CURRENT_BINARY_DIR}/arp_canvas_dep)
endif()
if(NOT TARGET arp_draw)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../draw ${CMAKE_CURRENT_BINARY_DIR}/arp_draw_dep)
endif()
if(NOT TARGET arp_realtime)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../realtime ${CMAKE_CURRENT_BINARY_DIR}/arp_realtime_dep)
endif()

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
target_link_libraries(arp_run_demo PRIVATE arp_canvas arp_draw arp_realtime Qt5::Widgets Qt5::Core)

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_test(NAME arp_run_demo_check COMMAND arp_run_demo --check)
    set_tests_properties(arp_run_demo_check PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
