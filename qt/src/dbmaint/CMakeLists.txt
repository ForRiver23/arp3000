cmake_minimum_required(VERSION 3.16)

# 被上级工程 add_subdirectory 引入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_dbmaint LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

function(arp_dbmaint_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    endif()
endfunction()

# 导入、导出、备份、恢复的无界面库与命令行程序（archive/README.md）。
add_subdirectory(archive)

set(ARP_DBMAINT_SOURCES
    dbmaint_schema.cpp
    dbmaint_style.cpp
    dbmaint_sql.cpp
    dbmaint_session.cpp
    dbmaint_memory_session.cpp
    dbmaint_library_session.cpp
    dbmaint_service.cpp
    dbmaint_model.cpp
    dbmaint_worker.cpp
    dbmaint_window.cpp
    archive_runner.cpp
    backup_panel.cpp
    export_panel.cpp
    import_panel.cpp
)

add_library(arp_dbmaint STATIC ${ARP_DBMAINT_SOURCES})
target_include_directories(arp_dbmaint PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(arp_dbmaint PUBLIC Qt5::Core Qt5::Widgets arp_db arp_ui arp_dbmaint_archive arp_operate_modify)
arp_dbmaint_cxx11(arp_dbmaint)

function(arp_dbmaint_reject_sql target_name)
    get_target_property(_libs ${target_name} LINK_LIBRARIES)
    string(TOLOWER "${_libs}" _lower)
    if(_lower MATCHES "qt5::sql")
        message(FATAL_ERROR "${target_name} must not link Qt5::Sql")
    endif()
endfunction()

arp_dbmaint_reject_sql(arp_dbmaint)

# 演示程序：只在 ARP_BUILD_DEMOS 下编，不承载自检。
if(ARP_BUILD_DEMOS)
    add_executable(arp_dbmaint_demo
        demo_main.cpp
        demo_data.cpp
    )
    target_link_libraries(arp_dbmaint_demo PRIVATE arp_dbmaint Qt5::Core Qt5::Widgets)
    arp_dbmaint_cxx11(arp_dbmaint_demo)
    arp_dbmaint_reject_sql(arp_dbmaint_demo)
endif()

# 自检程序：维护流程和界面的自检，与演示分开编。arp_dbmaint_flow_check --self-test 返回 0 表示通过。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_dbmaint_flow_check
        tests/flow_check_main.cpp
        self_check.cpp
        demo_data.cpp
    )
    target_link_libraries(arp_dbmaint_flow_check PRIVATE arp_dbmaint arp_core Qt5::Core Qt5::Widgets)
    arp_dbmaint_cxx11(arp_dbmaint_flow_check)
    arp_dbmaint_reject_sql(arp_dbmaint_flow_check)

    add_test(NAME dbmaint_selfcheck COMMAND arp_dbmaint_flow_check --self-test)
    set_tests_properties(dbmaint_selfcheck PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # SQLite 自检：经 arp_db_sqlite 在临时库上建表、写示例数据、跑维护流程。驱动不存在时不注册。
    if(TARGET arp_db_sqlite)
        add_dependencies(arp_dbmaint_flow_check arp_db_sqlite)
        get_filename_component(ARP_DBMAINT_SQLITE_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
        add_test(NAME dbmaint_sqlite
            COMMAND arp_dbmaint_flow_check --self-test-sqlite
                $<TARGET_FILE:arp_db_sqlite> ${ARP_DBMAINT_SQLITE_SCHEMA})
        set_tests_properties(dbmaint_sqlite PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()

# 组态工具「系统维护 → 数据库维护」的页，由 arp_studio 链接。
if(TARGET arp_studio_core)
    add_library(arp_dbmaint_studio STATIC
        studio/include/arp/dbmaint/register_studio.h
        studio/src/dbmaint_page.cpp
    )
    target_include_directories(arp_dbmaint_studio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/studio/include)
    target_link_libraries(arp_dbmaint_studio PUBLIC arp_dbmaint arp_studio_core arp_db Qt5::Widgets Qt5::Core)
    arp_dbmaint_cxx11(arp_dbmaint_studio)
    arp_dbmaint_reject_sql(arp_dbmaint_studio)
endif()
