# 系统级自检：arp_system_check（ctest system_flow）。
# 用 arp_launcher 的引擎拉起 arp_rtdbmng、arp_front、arp_hisstore、arp_scada，核对数据从仿真对端经前置进实时库，
# 再经历史存储进 HTDAYSTORE_DATA，遥信变位进 HTCOSLOG、HTSOELOG。只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。
# 仿真对端用前置的测试支持库 arp_front_test_support（L1 维护），这里只链接，不再编入源文件。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Network Widgets)

get_filename_component(ARP_SYSTEM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ARP_SYSTEM_SCHEMA "${ARP_SYSTEM_ROOT}/../db/ghlxagc-scada/sqlite/01_schema.sql")
get_filename_component(ARP_SYSTEM_SCHEMA "${ARP_SYSTEM_SCHEMA}" ABSOLUTE)
set(ARP_MYSQL_SCHEMA "${ARP_SYSTEM_ROOT}/../db/ghlxagc-scada/mysql/01_schema.sql")
get_filename_component(ARP_MYSQL_SCHEMA "${ARP_MYSQL_SCHEMA}" ABSOLUTE)

if(ARP_BUILD_TESTS)
    add_executable(arp_system_check system_check.cpp)
    target_link_libraries(arp_system_check PRIVATE
        arp_launcher_engine
        arp_core
        arp_core_runtime
        arp_rtdb
        arp_db
        arp_front_test_support
        Qt5::Core
        Qt5::Network
    )
    arp_target_defaults(arp_system_check EXTRA_WARNINGS -Wpedantic)
    add_dependencies(arp_system_check arp_service arp_mod_rtdbmng arp_mod_front arp_mod_hisstore arp_mod_scada arp_db_sqlite)

    add_test(NAME system_flow
        COMMAND arp_system_check
            $<TARGET_FILE:arp_mod_rtdbmng>
            $<TARGET_FILE:arp_mod_front>
            $<TARGET_FILE:arp_mod_hisstore>
            $<TARGET_FILE:arp_mod_scada>
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_SYSTEM_SCHEMA}
            ${ARP_SYSTEM_ROOT}/src/operate/tests/synthetic_fixture.sql
            ${ARP_SYSTEM_ROOT}/src/hisstore/tests/hisstore_fixture.sql)

    # 核心业务五条主流程的真库自检（ctest mysql_flow）：SQLite 总是跑；CI 设了 ARP_MYSQL_HOST 时
    # 再在隔离临时 MySQL 8.0 库上跑同一套五条流程（组态保存、画面保存、导入、SCADA 事件入库、报表）。
    if(TARGET arp_db_sqlite AND TARGET arp_db_mysql)
        add_executable(arp_mysql_flow_check
            mysql_flow_check.cpp
            ${ARP_SYSTEM_ROOT}/src/scada/src/scada_event_store.cpp
        )
        target_include_directories(arp_mysql_flow_check PRIVATE
            ${ARP_SYSTEM_ROOT}/src/scada/src
            ${ARP_SYSTEM_ROOT}/src/studio/src
        )
        target_link_libraries(arp_mysql_flow_check PRIVATE
            arp_studio_core
            arp_canvas_studio
            arp_canvas
            arp_dbmaint_archive
            arp_scada_run
            arp_hisstore_query
            arp_report
            arp_config
            arp_operate_modify
            arp_db
            arp_core
            Qt5::Core
            Qt5::Widgets
        )
        arp_target_defaults(arp_mysql_flow_check EXTRA_WARNINGS -Wpedantic)
        add_dependencies(arp_mysql_flow_check arp_db_sqlite arp_db_mysql)

        add_test(NAME mysql_flow
            COMMAND arp_mysql_flow_check
                $<TARGET_FILE:arp_db_sqlite>
                $<TARGET_FILE:arp_db_mysql>
                ${ARP_SYSTEM_SCHEMA}
                ${ARP_MYSQL_SCHEMA})
        set_tests_properties(mysql_flow PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 180)
    endif()
endif()
