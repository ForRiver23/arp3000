cmake_minimum_required(VERSION 3.5)

# 本目录可单独配置。根工程用 add_subdirectory 引入时，不重复 project()。
# 译文：由 studio 对 SymbolCatalog 上下文运行 lupdate，产出置于 qt/i18n/。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_symbols LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_symbols
    symbol_canvas_display.cpp
    symbol_catalog.cpp
)

set_target_properties(arp_symbols PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(arp_symbols PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_symbols PUBLIC Qt5::Core)
