# 单独配置本目录时才声明工程。被上级 add_subdirectory 接入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(arp_report LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

function(arp_report_use_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
endfunction()

# 报表编辑与运行库。外观用 arp_ui 的共享调色板，零 QSS。
add_library(arp_report STATIC
    src/report_cell.cpp
    src/report_db_callbacks.cpp
    src/report_document.cpp
    src/report_exporter.cpp
    src/report_formula_engine.cpp
    src/report_formula_sheet.cpp
    src/report_grid_model.cpp
    src/report_history_fetcher.cpp
    src/report_memory_db.cpp
    src/report_page.cpp
    src/report_public.cpp
    src/report_repository.cpp
    src/report_run_engine.cpp
    src/report_signal_mapper.cpp
    include/arp/report/report_cell.h
    include/arp/report/report_constants.h
    include/arp/report/report_db_callbacks.h
    include/arp/report/report_document.h
    include/arp/report/report_exporter.h
    include/arp/report/report_formula_engine.h
    include/arp/report/report_formula_sheet.h
    include/arp/report/report_grid_model.h
    include/arp/report/report_history_fetcher.h
    include/arp/report/report_memory_db.h
    include/arp/report/report_page.h
    include/arp/report/report_public.h
    include/arp/report/report_repository.h
    include/arp/report/report_run_engine.h
    include/arp/report/report_schema.h
    include/arp/report/report_signal_mapper.h)
target_include_directories(arp_report PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_report PUBLIC arp_ui Qt5::Core Qt5::Widgets)
arp_report_use_cxx11(arp_report)

# 演示程序只在 ARP_BUILD_DEMOS 下编。
if(ARP_BUILD_DEMOS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_report_demo demo/report_demo_main.cpp)
    target_link_libraries(arp_report_demo PRIVATE arp_report Qt5::Core Qt5::Widgets)
    arp_report_use_cxx11(arp_report_demo)
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时注册；单独配置本目录时也注册。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    add_executable(arp_report_formula_check tests/formula_check.cpp)
    target_link_libraries(arp_report_formula_check PRIVATE arp_report arp_core Qt5::Core)
    arp_report_use_cxx11(arp_report_formula_check)
    add_test(NAME report_formula COMMAND arp_report_formula_check)
endif()
