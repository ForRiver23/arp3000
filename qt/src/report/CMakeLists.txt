if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.5)
    include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cxx11.cmake")
    project(arp_report LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

set(ARP_REPORT_SOURCES
    report_cell.cpp
    report_db_callbacks.cpp
    report_document.cpp
    report_engine.cpp
    report_export.cpp
    report_formula.cpp
    report_grid_model.cpp
    report_history.cpp
    report_mapper.cpp
    report_memory_db.cpp
    report_page.cpp
    report_public.cpp
    report_repository.cpp
    report_theme.cpp
    report.qrc
)

add_library(arp_report STATIC ${ARP_REPORT_SOURCES})
target_include_directories(arp_report PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(arp_report PUBLIC Qt5::Core Qt5::Widgets)

function(arp_report_use_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
endfunction()

arp_report_use_cxx11(arp_report)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_report_demo standalone_main.cpp)
    target_link_libraries(arp_report_demo PRIVATE arp_report Qt5::Core Qt5::Widgets)
    arp_report_use_cxx11(arp_report_demo)
endif()
