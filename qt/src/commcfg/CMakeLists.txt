# 通讯组态分区 arp_commcfg_studio：由 arp_studio 链接。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_commcfg_studio 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/commcfg。")
endif()

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

add_library(arp_commcfg_studio SHARED
    studio/include/arp/commcfg/studio_export.h
    studio/include/arp/commcfg/register_studio.h
    studio/include/arp/commcfg/comm_tree_editor.h
    studio/include/arp/commcfg/comm_validator.h
    studio/src/comm_conventions.h
    studio/src/comm_section.cpp
    studio/src/comm_tree_editor.cpp
    studio/src/comm_validator.cpp
)
target_include_directories(arp_commcfg_studio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/studio/include)
target_link_libraries(arp_commcfg_studio PUBLIC arp_studio_core arp_config arp_protocol Qt5::Widgets Qt5::Core)
arp_target_defaults(arp_commcfg_studio)
arp_shared_export(arp_commcfg_studio ARP_COMMCFG_STUDIO)

# 通讯组态树的数据操作自检：临时 SQLite 库上建板卡、端口、挂接、规约参数、撤销，从库里重读核对。ctest 名 commcfg_tree。
if(ARP_BUILD_TESTS AND TARGET arp_db_sqlite)
    add_executable(arp_commcfg_tree_check tests/tree_check.cpp)
    target_link_libraries(arp_commcfg_tree_check PRIVATE arp_commcfg_studio arp_config arp_db arp_core Qt5::Core)
    add_dependencies(arp_commcfg_tree_check arp_db_sqlite)
    target_compile_definitions(arp_commcfg_tree_check PRIVATE
        ARP_COMMCFG_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
        ARP_COMMCFG_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
        ARP_COMMCFG_DB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/tree_fixture.sql")
    arp_target_defaults(arp_commcfg_tree_check)
    add_test(NAME commcfg_tree COMMAND arp_commcfg_tree_check)
endif()
