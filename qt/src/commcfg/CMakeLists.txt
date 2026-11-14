cmake_minimum_required(VERSION 3.16)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_commcfg LANGUAGES CXX)
    set(ARP_COMMcfg_STANDALONE ON)
else()
    set(ARP_COMMcfg_STANDALONE OFF)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

add_library(arp_commcfg STATIC
    commcfg_fake_data.cpp
    commcfg_style.cpp
    commcfg_port_table_model.cpp
    commcfg_unit_table_model.cpp
    commcfg_protocol_delegate.cpp
    commcfg_header_view.cpp
    commcfg_node_panel.cpp
    commcfg_sys_net_panel.cpp
    commcfg_page.cpp
)

target_include_directories(arp_commcfg PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_commcfg
    PUBLIC arp_ui Qt5::Core Qt5::Widgets
)

if(ARP_BUILD_DEMOS)
    add_executable(arp_commcfg_demo commcfg_standalone_main.cpp)
    target_link_libraries(arp_commcfg_demo PRIVATE arp_commcfg arp_core)
endif()

# 组态工具的通讯组态分区，由 arp_studio 链接。单独配置本目录时没有 arp_studio_core，不建这个库。
if(NOT ARP_COMMcfg_STANDALONE)
    add_library(arp_commcfg_studio STATIC
        studio/include/arp/commcfg/register_studio.h
        studio/include/arp/commcfg/comm_tree_editor.h
        studio/src/comm_conventions.h
        studio/src/comm_section.cpp
        studio/src/comm_tree_editor.cpp
    )
    target_include_directories(arp_commcfg_studio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/studio/include)
    target_link_libraries(arp_commcfg_studio PUBLIC arp_studio_core arp_config Qt5::Widgets Qt5::Core)
    target_compile_options(arp_commcfg_studio PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
    set_target_properties(arp_commcfg_studio PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    # 通讯组态树的数据操作自检：临时 SQLite 库上建板卡、端口、挂接、规约参数、撤销，从库里重读核对。ctest 名 commcfg_tree。
    if(ARP_BUILD_TESTS AND TARGET arp_db_sqlite)
        add_executable(arp_commcfg_tree_check tests/tree_check.cpp)
        target_link_libraries(arp_commcfg_tree_check PRIVATE arp_commcfg_studio arp_config arp_db arp_core Qt5::Core)
        add_dependencies(arp_commcfg_tree_check arp_db_sqlite)
        target_compile_definitions(arp_commcfg_tree_check PRIVATE
            ARP_COMMCFG_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_COMMCFG_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
            ARP_COMMCFG_DB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/tree_fixture.sql")
        target_compile_options(arp_commcfg_tree_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
        set_target_properties(arp_commcfg_tree_check PROPERTIES
            CXX_STANDARD 11
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF
        )
        add_test(NAME commcfg_tree COMMAND arp_commcfg_tree_check)
    endif()
endif()
