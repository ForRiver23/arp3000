# arp_dbmaint_archive：导入、导出、备份、恢复（无界面，只链 arp_db、arp_core 和 QtCore）。
# 表目录 src/table_catalog.inc 由 db/ghlxagc-scada/tools/build_catalog.py 生成。
add_library(arp_dbmaint_archive SHARED
    include/arp/dbmaint/archive_export.h
    include/arp/dbmaint/archive_reader.h
    include/arp/dbmaint/archive_types.h
    include/arp/dbmaint/archive_writer.h
    include/arp/dbmaint/backup_service.h
    include/arp/dbmaint/package_service.h
    include/arp/dbmaint/table_catalog.h
    include/arp/dbmaint/table_titles.h
    src/archive_format.cpp
    src/archive_format.h
    src/archive_reader.cpp
    src/archive_writer.cpp
    src/backup_service.cpp
    src/csv_table.cpp
    src/package_service.cpp
    src/sql_dialect.cpp
    src/sql_dialect.h
    src/table_catalog.cpp
    src/table_catalog.inc
    src/table_io.cpp
    src/table_io.h
    src/table_merger.cpp
    src/table_merger.h
    src/table_titles.cpp
)
target_include_directories(arp_dbmaint_archive
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
    # 主备与改库同步的列取值只在 standby 的 arp/standby/column_values.h 定义一次（只是头文件）。
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../standby/include)
target_link_libraries(arp_dbmaint_archive PUBLIC arp_db Qt5::Core PRIVATE arp_core arp_operate_modify)
set_target_properties(arp_dbmaint_archive PROPERTIES AUTOMOC OFF)
arp_dbmaint_cxx11(arp_dbmaint_archive)
arp_shared_export(arp_dbmaint_archive ARP_DBMAINT_ARCHIVE)

if((ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) AND TARGET arp_db_sqlite)
    add_executable(arp_dbmaint_archive_check tests/archive_check.cpp)
    target_link_libraries(arp_dbmaint_archive_check PRIVATE arp_dbmaint_archive arp_db arp_core Qt5::Core)
    set_target_properties(arp_dbmaint_archive_check PROPERTIES AUTOMOC OFF)
    arp_dbmaint_cxx11(arp_dbmaint_archive_check)
    add_dependencies(arp_dbmaint_archive_check arp_db_sqlite)
    get_filename_component(ARP_DBMAINT_ARCHIVE_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_test(NAME dbmaint_archive
        COMMAND arp_dbmaint_archive_check $<TARGET_FILE:arp_db_sqlite> ${ARP_DBMAINT_ARCHIVE_SCHEMA})
endif()

# 命令行程序：备份、恢复、列出、校验、转 CSV，可放进任务计划做定时备份。
add_executable(arp_dbarchive src/dbarchive_main.cpp)
target_link_libraries(arp_dbarchive PRIVATE arp_dbmaint_archive arp_db arp_core Qt5::Core)
set_target_properties(arp_dbarchive PROPERTIES AUTOMOC OFF)
arp_dbmaint_cxx11(arp_dbarchive)

if((ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) AND TARGET arp_db_sqlite)
    add_executable(arp_dbmaint_dbarchive_check tests/dbarchive_check.cpp)
    target_link_libraries(arp_dbmaint_dbarchive_check PRIVATE arp_dbmaint_archive arp_db arp_core Qt5::Core)
    set_target_properties(arp_dbmaint_dbarchive_check PROPERTIES AUTOMOC OFF)
    arp_dbmaint_cxx11(arp_dbmaint_dbarchive_check)
    add_dependencies(arp_dbmaint_dbarchive_check arp_db_sqlite arp_dbarchive)
    add_test(NAME dbmaint_dbarchive
        COMMAND arp_dbmaint_dbarchive_check $<TARGET_FILE:arp_dbarchive> $<TARGET_FILE:arp_db_sqlite>
            ${ARP_DBMAINT_ARCHIVE_SCHEMA})
endif()
