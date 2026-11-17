cmake_minimum_required(VERSION 3.16)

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
    import_table_schema.cpp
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
if(TARGET arp_db)
    target_link_libraries(arp_import PUBLIC arp_db)
endif()
# 目标表的列、可空和缺省值取数据库维护的表目录（由 oracle_structure.sql 生成），按目标名链接。
target_link_libraries(arp_import PUBLIC arp_dbmaint_archive)
# 导入经在线修改统一入口记版本（arp/operate/online_modify.h），运行中的进程和主备节点据此知道配置改了。
target_link_libraries(arp_import PUBLIC arp_operate_modify)

target_compile_features(arp_import PUBLIC cxx_std_11)

# 演示程序：只在 ARP_BUILD_DEMOS 下编。
if(ARP_BUILD_DEMOS)
    add_executable(arp_import_demo demo/import_demo_main.cpp)
    target_link_libraries(arp_import_demo PRIVATE arp_import)
endif()

# 导入写库自检：经 arp_db_sqlite 在临时库上写入。驱动或 arp_db 不存在时不注册。
if(TARGET arp_db AND TARGET arp_db_sqlite AND (ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR))
    add_executable(arp_import_db_check tests/db_check.cpp)
    target_link_libraries(arp_import_db_check PRIVATE arp_import arp_db arp_core Qt5::Core)
    set_target_properties(arp_import_db_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    add_dependencies(arp_import_db_check arp_db_sqlite)
    get_filename_component(ARP_IMPORT_SQLITE_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_test(NAME import_sqlite
        COMMAND arp_import_db_check $<TARGET_FILE:arp_db_sqlite> ${ARP_IMPORT_SQLITE_SCHEMA})
    set_tests_properties(import_sqlite PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 导入向导自检：「加载示例」不留临时文件，映射与校验照常。离屏运行，不弹窗。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_import_wizard_check tests/wizard_check.cpp)
    target_link_libraries(arp_import_wizard_check PRIVATE arp_import Qt5::Core Qt5::Widgets)
    set_target_properties(arp_import_wizard_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    add_test(NAME import_wizard COMMAND arp_import_wizard_check)
    set_tests_properties(import_wizard PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 组态工具「系统维护 → 数据导入」的页，由 arp_studio 链接。arp_studio_core 在顶层排在 import 之后，按目标名链接。
if(NOT CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_library(arp_import_studio STATIC
        studio/include/arp/import/register_studio.h
        studio/src/import_page.cpp
    )
    target_include_directories(arp_import_studio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/studio/include)
    target_link_libraries(arp_import_studio PUBLIC arp_import arp_studio_core Qt5::Widgets Qt5::Core)
    set_target_properties(arp_import_studio PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
endif()
