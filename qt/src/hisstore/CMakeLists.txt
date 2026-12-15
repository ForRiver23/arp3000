if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_hisstore 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/hisstore。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

# 历史存储查询层：存储段、曲线编码、统计、后端接口与查询，不链接 arp_rtdb 和 arp_scada_run，
# 供报表、历史查询、曲线查询、画布与客户端直接链接。
add_library(arp_hisstore_query SHARED
    src/curve_codec.cpp
    src/clock.cpp
    src/day_record.cpp
    src/store_units.cpp
    src/history_aggregate.cpp
    src/energy_delta.cpp
    src/bucket_aggregate.cpp
    src/registration_list.cpp
    src/query_worker.cpp
    src/history_backend.cpp
    src/relational_backend.cpp
    src/segment_row.cpp
    src/segment_row.h
    src/clickhouse_http.cpp
    src/clickhouse_http.h
    src/clickhouse_backend.cpp
    src/history_store_config.cpp
    src/memory_backend.cpp
    src/history_query.cpp
    include/arp/hisstore/curve_codec.h
    include/arp/hisstore/clock.h
    include/arp/hisstore/day_record.h
    include/arp/hisstore/store_units.h
    include/arp/hisstore/history_point.h
    include/arp/hisstore/history_aggregate.h
    include/arp/hisstore/energy_delta.h
    include/arp/hisstore/bucket_aggregate.h
    include/arp/hisstore/registration_list.h
    include/arp/hisstore/query_worker.h
    include/arp/hisstore/history_backend.h
    include/arp/hisstore/relational_backend.h
    include/arp/hisstore/clickhouse_backend.h
    include/arp/hisstore/history_store_config.h
    include/arp/hisstore/memory_backend.h
    include/arp/hisstore/history_query.h)

target_include_directories(arp_hisstore_query PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# Qt5::Network：ClickHouse 后端的 HTTP（clickhouse_http.cpp，阻塞式 QTcpSocket）。
target_link_libraries(arp_hisstore_query PUBLIC arp_scada_quality arp_db arp_acquire Qt5::Core Qt5::Network)
# QueryWorker 是带信号的 QObject，查询库要过 moc（目录缺省关掉，只对这个目标打开）。
arp_target_defaults(arp_hisstore_query EXTRA_WARNINGS -Wpedantic)
arp_shared_export(arp_hisstore_query ARP_HISSTORE_QUERY)
set_target_properties(arp_hisstore_query PROPERTIES
    AUTOMOC ON)

# 历史存储核心库：在查询层之上增加实时库采样器（recorder、second_recorder、flush_pacer）。
# 库名不能是 arp_hisstore，那是产品程序的目标名。
add_library(arp_hisstore_core STATIC
    src/recorder.cpp
    src/second_recorder.cpp
    src/flush_pacer.cpp
    include/arp/hisstore/recorder.h
    include/arp/hisstore/second_recorder.h
    include/arp/hisstore/flush_pacer.h)

target_include_directories(arp_hisstore_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_hisstore_core PUBLIC arp_hisstore_query arp_rtdb Qt5::Core)
arp_target_defaults(arp_hisstore_core EXTRA_WARNINGS -Wpedantic)

# 后台服务插件：历史存储模块（由统一宿主 arp_service 加载）。
arp_add_service_plugin(arp_mod_hisstore src/hisstore_main.cpp)
target_link_libraries(arp_mod_hisstore PRIVATE arp_hisstore_core arp_config arp_operate_modify arp_db arp_rtdb arp_core Qt5::Core)
arp_target_defaults(arp_mod_hisstore)

# 自检：顶层 ARP_BUILD_TESTS 打开时注册；单独配置本目录时也注册。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    get_filename_component(ARP_HISSTORE_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)

    add_executable(arp_hisstore_check tests/hisstore_check.cpp)
    target_link_libraries(arp_hisstore_check PRIVATE arp_hisstore_core arp_operate_modify arp_rtdb arp_scada_run arp_db arp_core_runtime Qt5::Core)
    arp_target_defaults(arp_hisstore_check)
    add_dependencies(arp_hisstore_check arp_service arp_mod_rtdbmng arp_mod_hisstore arp_db_sqlite)
    add_test(
        NAME hisstore
        COMMAND arp_hisstore_check
            $<TARGET_FILE:arp_mod_rtdbmng>
            $<TARGET_FILE:arp_mod_hisstore>
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_HISSTORE_SCHEMA}
            ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/hisstore_fixture.sql)
    get_filename_component(ARP_HISSTORE_CLICKHOUSE_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/clickhouse/01_schema.sql" ABSOLUTE)
    # ClickHouse 后端本机对替身（tests/fake_clickhouse.cpp）核对；设了 ARP_CLICKHOUSE_URL 时另连真实服务端。
    add_executable(arp_hisstore_query_check tests/query_check.cpp tests/fake_clickhouse.cpp
        tests/fake_clickhouse.h)
    target_link_libraries(arp_hisstore_query_check PRIVATE arp_hisstore_query arp_db Qt5::Core Qt5::Network)
    arp_target_defaults(arp_hisstore_query_check)
    add_dependencies(arp_hisstore_query_check arp_db_sqlite)
    add_test(
        NAME hisstore_query
        COMMAND arp_hisstore_query_check
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_HISSTORE_SCHEMA}
            ${ARP_HISSTORE_CLICKHOUSE_SCHEMA})
    # 分桶按本机时间对齐：Linux 上用半小时夏令时的时区（POSIX 写法）跑，切换日的整点边界也要对。
    # Windows 的本机时间不看 TZ，按机器的时区跑。
    if(NOT WIN32)
        set_tests_properties(hisstore_query PROPERTIES
            ENVIRONMENT "TZ=LHST-10:30LHDT-11,M10.1.0,M4.1.0")
    endif()

    # 性能基准：分钟级与秒级采样、写库的耗时，写完后按位核对查询结果。
    # ctest 跑短模式（2000 点、模拟 10 分钟）；完整规模用 --points 100000 手动跑。
    add_executable(arp_hisstore_perf_check tests/perf_check.cpp)
    target_link_libraries(arp_hisstore_perf_check PRIVATE arp_hisstore_core arp_rtdb arp_db arp_core Qt5::Core)
    arp_target_defaults(arp_hisstore_perf_check EXTRA_WARNINGS -Wpedantic)
    add_dependencies(arp_hisstore_perf_check arp_db_sqlite)
    add_test(
        NAME hisstore_perf
        COMMAND arp_hisstore_perf_check
            --driver $<TARGET_FILE:arp_db_sqlite>
            --schema ${ARP_HISSTORE_SCHEMA})
    set_tests_properties(hisstore_perf PROPERTIES TIMEOUT 300)

    # 查询放到工作线程：各线程自己的连接、界面不卡、只留最新的查询。
    add_executable(arp_hisstore_worker_check tests/worker_check.cpp)
    target_link_libraries(arp_hisstore_worker_check PRIVATE arp_hisstore_query arp_db arp_core
        Qt5::Core)
    arp_target_defaults(arp_hisstore_worker_check EXTRA_WARNINGS -Wpedantic)
    add_dependencies(arp_hisstore_worker_check arp_db_sqlite)
    add_test(
        NAME hisstore_worker
        COMMAND arp_hisstore_worker_check
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_HISSTORE_SCHEMA})
    set_tests_properties(hisstore_worker PROPERTIES TIMEOUT 300)

    # 查询的性能实测：多登记一次读等快路径的耗时，并核对与逐个查询的结果一致。
    # ctest 跑短模式；完整规模用 --days 366 --second-days 31 手动跑。
    add_executable(arp_hisstore_query_perf_check tests/query_perf_check.cpp)
    target_link_libraries(arp_hisstore_query_perf_check PRIVATE arp_hisstore_query arp_db arp_core
        Qt5::Core)
    arp_target_defaults(arp_hisstore_query_perf_check EXTRA_WARNINGS -Wpedantic)
    add_dependencies(arp_hisstore_query_perf_check arp_db_sqlite)
    add_test(
        NAME hisstore_query_perf
        COMMAND arp_hisstore_query_perf_check
            --driver $<TARGET_FILE:arp_db_sqlite>
            --schema ${ARP_HISSTORE_SCHEMA})
    set_tests_properties(hisstore_query_perf PROPERTIES TIMEOUT 300)
endif()
