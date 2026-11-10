cmake_minimum_required(VERSION 3.5)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_draw LANGUAGES CXX)
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

add_library(arp_draw
    arp_db_session.cpp
    draw_schema.cpp
    sql_text.cpp
    memory_session.cpp
    symbol_painter.cpp
    draw_repository.cpp
    draw_style.cpp
    sample_seed.cpp
    diagram_canvas.cpp
    quick_edit_window.cpp
)

target_include_directories(arp_draw PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(arp_draw PUBLIC Qt5::Widgets Qt5::Core)

function(arp_draw_use_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    endif()
endfunction()

arp_draw_use_cxx11(arp_draw)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_draw_editor main.cpp)
    target_link_libraries(arp_draw_editor PRIVATE arp_draw)
    arp_draw_use_cxx11(arp_draw_editor)

    add_executable(arp_draw_writeback_check writeback_check.cpp)
    target_link_libraries(arp_draw_writeback_check PRIVATE arp_draw)
    arp_draw_use_cxx11(arp_draw_writeback_check)

    enable_testing()
    add_test(NAME writeback COMMAND arp_draw_writeback_check)
endif()
