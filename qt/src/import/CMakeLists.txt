cmake_minimum_required(VERSION 3.5)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 可单独在本目录配置；被 qt/ 纳入时由顶层 project() 守卫，不重复 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_import LANGUAGES CXX)
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(ARP_IMPORT_SOURCES
    import_allowed_tables.cpp
    import_row.cpp
    import_memory_db.cpp
    import_db_backend.cpp
    import_version_sync.cpp
    import_session.cpp
    csv_parser.cpp
    excel_parser.cpp
    scl_parser.cpp
    import_document.cpp
    column_mapper.cpp
    mapping_validator.cpp
    import_worker.cpp
    import_styles.cpp
    preview_table_model.cpp
    mapping_table_model.cpp
    import_wizard.cpp
    import_wizard_pages.cpp
    resources/import_resources.qrc
)

add_library(arp_import ${ARP_IMPORT_SOURCES})
add_library(arp::import ALIAS arp_import)

target_include_directories(arp_import
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_import
    PUBLIC
        Qt5::Core
        Qt5::Widgets
)

target_compile_features(arp_import PUBLIC cxx_std_11)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_import_demo demo/import_demo_main.cpp)
    target_link_libraries(arp_import_demo PRIVATE arp_import)
endif()
