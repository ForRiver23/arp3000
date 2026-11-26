# 单独配置本目录时才声明工程。被上级 add_subdirectory 接入时不再调用 project()，避免嵌套工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(arp_operate LANGUAGES CXX)
endif()

# 操作模块：控制、人机、统一数据库接口和四个驱动。
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC OFF)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Sql)

function(arp_use_cxx11 target_name)
    arp_target_defaults(${target_name} EXTRA_WARNINGS -Wpedantic)
endfunction()

# Sql 只进四个驱动。下面三个库只链接 Core。
add_library(arp_operate_control STATIC control/type_anchor.cpp)
target_include_directories(arp_operate_control PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/control)
target_link_libraries(arp_operate_control PUBLIC Qt5::Core)
arp_use_cxx11(arp_operate_control)

add_library(arp_operate_hmi STATIC hmi/type_anchor.cpp)
target_include_directories(arp_operate_hmi PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/hmi)
target_link_libraries(arp_operate_hmi PUBLIC Qt5::Core)
arp_use_cxx11(arp_operate_hmi)

add_library(arp_db_headers INTERFACE)
target_include_directories(arp_db_headers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/db/include)

add_library(arp_db SHARED db/src/database.cpp db/src/transaction.cpp db/src/sql_dialect.cpp)
target_include_directories(arp_db PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/db/include)
target_link_libraries(arp_db PUBLIC arp_db_headers Qt5::Core)
arp_use_cxx11(arp_db)
arp_shared_export(arp_db ARP_DB)

function(arp_add_sql_driver target_name source_name)
    add_library(${target_name} MODULE
        db/src/sql_driver_impl.cpp
        db/src/${source_name}.cpp)
    target_link_libraries(${target_name} PRIVATE arp_db_headers)
    target_compile_definitions(${target_name} PRIVATE ARP_DB_DRIVER_BUILD)
    target_link_libraries(${target_name} PRIVATE Qt5::Core Qt5::Sql)
    set_target_properties(${target_name} PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    if(UNIX AND NOT APPLE)
        set_property(TARGET ${target_name} APPEND_STRING PROPERTY
            LINK_FLAGS " -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/db/export.map")
    endif()
    arp_use_cxx11(${target_name})
endfunction()

arp_add_sql_driver(arp_db_mysql db_mysql)
arp_add_sql_driver(arp_db_oracle db_oracle)
arp_add_sql_driver(arp_db_dameng db_dameng)
arp_add_sql_driver(arp_db_sqlite db_sqlite)

# 版本探针只给配置检查用，不是数据库驱动，也不链 Sql。
add_library(arp_db_version_probe MODULE db/version_probe.cpp)
target_compile_definitions(arp_db_version_probe PRIVATE ARP_DB_DRIVER_BUILD)
target_link_libraries(arp_db_version_probe PRIVATE arp_db_headers Qt5::Core)
set_target_properties(arp_db_version_probe PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
if(UNIX AND NOT APPLE)
    set_property(TARGET arp_db_version_probe APPEND_STRING PROPERTY
        LINK_FLAGS " -Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/db/export.map")
endif()
arp_use_cxx11(arp_db_version_probe)

if(ARP_BUILD_DEMOS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_db_load_example db/load_example.cpp)
    target_link_libraries(arp_db_load_example PRIVATE arp_db Qt5::Core)
    arp_use_cxx11(arp_db_load_example)
endif()

# 数据库用户目录：用户来自 CFGSYSUSER，口令比对与角色映射见 users/README.md。
if(TARGET arp_ui)
    add_library(arp_operate_users SHARED
        users/include/arp/operate/users_export.h
        users/include/arp/operate/db_user_directory.h
        users/src/db_user_directory.cpp)
    target_include_directories(arp_operate_users PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/users/include)
    target_link_libraries(arp_operate_users PUBLIC arp_db arp_ui Qt5::Core)
    arp_use_cxx11(arp_operate_users)
    arp_shared_export(arp_operate_users ARP_OPERATE_USERS)

    if((ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) AND TARGET arp_db_sqlite)
        add_executable(arp_operate_users_check users/tests/db_user_directory_check.cpp)
        target_link_libraries(arp_operate_users_check PRIVATE arp_operate_users arp_db Qt5::Core)
        arp_use_cxx11(arp_operate_users_check)
        add_dependencies(arp_operate_users_check arp_db_sqlite)
        get_filename_component(ARP_OPERATE_USERS_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
        add_test(NAME operate_users
            COMMAND arp_operate_users_check $<TARGET_FILE:arp_db_sqlite> ${ARP_OPERATE_USERS_SCHEMA})
    endif()
endif()

# 在线修改的统一提交入口：组态工具改配置时同一个事务里写版本记录（docs/data/online-modify.md）。
# DBMODIFYVERSION 的取值与主备节点共用 arp/standby/column_values.h（只用这个头文件）。
add_library(arp_operate_modify SHARED
    modify/src/online_modify.cpp
    modify/src/config_watch.cpp
    modify/src/table_types.inc
    modify/include/arp/operate/export.h
    modify/include/arp/operate/online_modify.h
    modify/include/arp/operate/config_watch.h)
target_include_directories(arp_operate_modify
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/modify/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/modify/src ${CMAKE_CURRENT_SOURCE_DIR}/../standby/include)
target_link_libraries(arp_operate_modify PUBLIC arp_db Qt5::Core)
arp_use_cxx11(arp_operate_modify)
arp_shared_export(arp_operate_modify ARP_OPERATE_MODIFY)

# 自检要用主备节点的内存日志（arp_dbmodify）核对写出的日志装得进。
if((ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) AND TARGET arp_db_sqlite
   AND EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/../dbmodify/CMakeLists.txt)
    add_executable(arp_operate_modify_check modify/tests/online_modify_check.cpp)
    target_link_libraries(arp_operate_modify_check PRIVATE arp_operate_modify arp_dbmodify arp_db Qt5::Core)
    arp_use_cxx11(arp_operate_modify_check)
    add_dependencies(arp_operate_modify_check arp_db_sqlite)
    get_filename_component(ARP_OPERATE_MODIFY_DB "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada" ABSOLUTE)
    add_test(NAME operate_modify
        COMMAND arp_operate_modify_check $<TARGET_FILE:arp_db_sqlite>
            ${ARP_OPERATE_MODIFY_DB}/sqlite/01_schema.sql
            ${ARP_OPERATE_MODIFY_DB}/source/oracle_structure.sql)
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时注册；单独配置本目录时也注册。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    add_executable(arp_db_config_check db/config_check.cpp)
    target_link_libraries(arp_db_config_check PRIVATE arp_db arp_core Qt5::Core)
    add_dependencies(arp_db_config_check arp_db_version_probe)
    arp_use_cxx11(arp_db_config_check)
    add_test(
        NAME db_config
        COMMAND arp_db_config_check
            ${CMAKE_CURRENT_SOURCE_DIR}/db/database.ini.example
            $<TARGET_FILE:arp_db_version_probe>)

    # SQLite 端到端自检：在临时目录建库，经 QLibrary 加载 arp_db_sqlite 走 C ABI。
    get_filename_component(ARP_DB_SQLITE_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_executable(arp_db_sqlite_check tests/sqlite_check.cpp)
    target_link_libraries(arp_db_sqlite_check PRIVATE arp_db Qt5::Core)
    add_dependencies(arp_db_sqlite_check arp_db_sqlite)
    arp_use_cxx11(arp_db_sqlite_check)
    add_test(
        NAME db_sqlite
        COMMAND arp_db_sqlite_check
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_DB_SQLITE_SCHEMA}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/synthetic_fixture.sql)

    # 各库写法不同的地方（arp/db/sql_dialect.h）：四种库的写法逐条核对，SQLite 上真跑一遍；
    # 设了 ARP_MYSQL_HOST 时（CI 的 MySQL 容器）再在 MySQL 上跑。
    add_executable(arp_db_dialect_check tests/dialect_check.cpp)
    target_link_libraries(arp_db_dialect_check PRIVATE arp_db Qt5::Core)
    add_dependencies(arp_db_dialect_check arp_db_sqlite arp_db_mysql)
    arp_use_cxx11(arp_db_dialect_check)
    add_test(
        NAME db_dialect
        COMMAND arp_db_dialect_check
            $<TARGET_FILE:arp_db_sqlite>
            $<TARGET_FILE:arp_db_mysql>)

    # 只认到 ABI 版本 2 的旧驱动，给事务自检核对「旧驱动没有事务接口」时的行为。只在自检里编。
    add_library(arp_db_legacy_v2_driver MODULE
        db/src/sql_driver_impl.cpp
        tests/legacy_v2_driver.cpp)
    target_link_libraries(arp_db_legacy_v2_driver PRIVATE arp_db_headers Qt5::Core Qt5::Sql)
    target_include_directories(arp_db_legacy_v2_driver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/db/src)
    target_compile_definitions(arp_db_legacy_v2_driver PRIVATE ARP_DB_DRIVER_BUILD)
    set_target_properties(arp_db_legacy_v2_driver PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
    arp_use_cxx11(arp_db_legacy_v2_driver)

    # 事务与受影响行数（ABI 版本 3）：SQLite 上提交、回滚、行数，旧驱动缺函数时的行为。
    add_executable(arp_db_transaction_check tests/transaction_check.cpp)
    target_link_libraries(arp_db_transaction_check PRIVATE arp_db arp_core Qt5::Core)
    add_dependencies(arp_db_transaction_check arp_db_sqlite arp_db_legacy_v2_driver)
    arp_use_cxx11(arp_db_transaction_check)
    add_test(
        NAME db_transaction
        COMMAND arp_db_transaction_check
            $<TARGET_FILE:arp_db_sqlite>
            $<TARGET_FILE:arp_db_legacy_v2_driver>
            ${ARP_DB_SQLITE_SCHEMA})
endif()
