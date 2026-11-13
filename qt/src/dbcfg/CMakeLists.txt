# 单独配置本目录时才声明工程。被上级 add_subdirectory 接入时不再调用 project()，避免嵌套工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(arp_dbcfg LANGUAGES CXX)
    set(ARP_DBCFG_STANDALONE ON)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

function(arp_dbcfg_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
endfunction()

set(ARP_DBCFG_SOURCES
    dbcfg_schema.cpp
    dbcfg_column_header.cpp
    dbcfg_table_model.cpp
    dbcfg_connection_ini.cpp
    dbcfg_connect_worker.cpp
    dbcfg_connection_widget.cpp
    dbcfg_browse_widget.cpp
    dbcfg_page.cpp
    dbcfg_write_worker.cpp
    dbcfg_backend_fake.cpp
)

add_library(arp_dbcfg STATIC ${ARP_DBCFG_SOURCES})
target_include_directories(arp_dbcfg PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(arp_dbcfg PUBLIC arp_ui Qt5::Core Qt5::Widgets)
arp_dbcfg_cxx11(arp_dbcfg)

if(ARP_DBCFG_STANDALONE)
    add_executable(arp_dbcfg_app standalone_main.cpp dbcfg_backend_arp.cpp)
    target_link_libraries(arp_dbcfg_app PRIVATE arp_dbcfg Qt5::Widgets)
    # 函数在 src/ui 里定义，单独配置本目录时没有它。
    if(COMMAND arp_ui_app_icon)
        arp_ui_app_icon(arp_dbcfg_app dbcfg)
    endif()

    set(ARP_OPERATE_DB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../operate/db")
    if(EXISTS "${ARP_OPERATE_DB_DIR}/arp_db.cpp")
        add_library(arp_db_operate STATIC "${ARP_OPERATE_DB_DIR}/arp_db.cpp")
        target_include_directories(arp_db_operate PUBLIC "${ARP_OPERATE_DB_DIR}")
        target_link_libraries(arp_db_operate PUBLIC Qt5::Core)
        arp_dbcfg_cxx11(arp_db_operate)
        target_link_libraries(arp_dbcfg_app PRIVATE arp_db_operate)
        target_compile_definitions(arp_dbcfg_app PRIVATE ARP_DBCFG_WITH_ARP_DB=1)
    endif()

    arp_dbcfg_cxx11(arp_dbcfg_app)
endif()
