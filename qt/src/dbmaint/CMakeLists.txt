# 数据库维护与备份恢复：archive（无界面共享库与命令行 arp_dbarchive）、arp_dbmaint（维护界面内部库）
# 与 arp_dbmaint_studio（arp_maint 的「数据库维护」分区）。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_dbmaint 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/dbmaint。")
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

function(arp_dbmaint_cxx11 target_name)
    arp_target_defaults(${target_name} EXTRA_WARNINGS -Wpedantic)
endfunction()

# 导入、导出、备份、恢复的无界面库与命令行程序（archive/README.md）。
add_subdirectory(archive)

set(ARP_DBMAINT_SOURCES
    src/dbmaint_schema.cpp
    src/dbmaint_style.cpp
    src/dbmaint_sql.cpp
    src/dbmaint_session.cpp
    src/dbmaint_memory_session.cpp
    src/dbmaint_library_session.cpp
    src/dbmaint_service.cpp
    src/dbmaint_model.cpp
    src/dbmaint_worker.cpp
    src/dbmaint_window.cpp
    src/archive_runner.cpp
    src/backup_panel.cpp
    src/export_panel.cpp
    src/import_panel.cpp
)

add_library(arp_dbmaint STATIC ${ARP_DBMAINT_SOURCES})
target_include_directories(arp_dbmaint PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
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
        demo/demo_main.cpp
        src/demo_data.cpp
    )
    target_link_libraries(arp_dbmaint_demo PRIVATE arp_dbmaint Qt5::Core Qt5::Widgets)
    arp_dbmaint_cxx11(arp_dbmaint_demo)
    arp_dbmaint_reject_sql(arp_dbmaint_demo)
endif()

# 自检程序：维护流程和界面的自检，与演示分开编。arp_dbmaint_flow_check --self-test 返回 0 表示通过。
if(ARP_BUILD_TESTS)
    add_executable(arp_dbmaint_flow_check
        tests/flow_check_main.cpp
        tests/self_check.cpp
        src/demo_data.cpp
    )
    target_include_directories(arp_dbmaint_flow_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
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

# 组态工具「系统维护 → 数据库维护」的页，由 arp_maint 链接。
if(TARGET arp_studio_core)
    add_library(arp_dbmaint_studio SHARED
        studio/include/arp/dbmaint/studio_export.h
        studio/include/arp/dbmaint/register_studio.h
        studio/src/dbmaint_page.cpp
    )
    target_include_directories(arp_dbmaint_studio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/studio/include)
    target_link_libraries(arp_dbmaint_studio
        PRIVATE arp_dbmaint
        PUBLIC arp_studio_core arp_db Qt5::Widgets Qt5::Core)
    arp_dbmaint_cxx11(arp_dbmaint_studio)
    arp_shared_export(arp_dbmaint_studio ARP_DBMAINT_STUDIO)
    arp_dbmaint_reject_sql(arp_dbmaint_studio)
endif()
