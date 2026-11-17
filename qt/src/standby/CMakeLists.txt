# arp_standby_core：主备角色和双网状态的判定（库）。产品程序 arp_standby 在下面。
# 本目录单独配置，不修改仓库根 CMakeLists，也不链接总线或数据库。
# 只链接 Qt5::Core。语言标准固定为 C++11，关闭编译器扩展。

cmake_minimum_required(VERSION 3.10)

project(arp_standby LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

add_library(arp_standby_core STATIC
    standby_machine.cpp
)

# include/arp/standby/column_values.h：主备与改库同步共用的列取值，dbsync、dbmodify 也包含它。
target_include_directories(arp_standby_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(arp_standby_core
    PUBLIC
        Qt5::Core
)

set_target_properties(arp_standby_core PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(arp_standby_core PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_standby_selftest_check
        standby_selftest.cpp
    )

    target_link_libraries(arp_standby_selftest_check
        PRIVATE
            arp_standby_core
            arp_core
    )

    set_target_properties(arp_standby_selftest_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(arp_standby_selftest_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")
    endif()

    enable_testing()
    add_test(NAME standby_selftest COMMAND arp_standby_selftest_check)
endif()

# 主备节点：StandbyMachine 接 netbus 真实传输与实时库断面同步。
add_library(arp_standby_pair STATIC
    src/event_sync.cpp
    src/event_sync.h
    src/image_sync.cpp
    src/image_sync.h
    src/modify_log_store.cpp
    src/modify_log_store.h
    src/modify_sync.cpp
    src/modify_sync.h
    src/node_config.cpp
    src/node_config.h
    src/node_info_writer.cpp
    src/node_info_writer.h
    src/standby_pair_node.cpp
    src/standby_pair_node.h
    src/state_relay.cpp
    src/state_relay.h
)
target_include_directories(arp_standby_pair PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
# 改库同步：dbmodify 的在线改库日志经节点的 netbus 追平，dbsync 的版本通道核对与角色判定。
target_link_libraries(arp_standby_pair PUBLIC arp_standby_core arp_netbus arp_rtdb arp_db arp_dbmodify
    arp_dbsync Qt5::Core Qt5::Network)
set_target_properties(arp_standby_pair PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

# 产品程序 arp_standby：附着 arp_rtdbmng 的段，节点参数从配置库读（src/node_config.h），由 arp_launcher 拉起。
add_executable(arp_standby src/standby_main.cpp)
target_link_libraries(arp_standby PRIVATE arp_standby_pair arp_core Qt5::Network)
set_target_properties(arp_standby PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(arp_standby PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # 产品程序端到端：两台「机器」在本机（回环的不同地址），地址、主备偏好、点号都从各自的临时库读。
    add_executable(arp_standby_product_check tests/product_check.cpp)
    target_link_libraries(arp_standby_product_check PRIVATE arp_db arp_rtdb arp_core arp_core_runtime Qt5::Core)
    set_target_properties(arp_standby_product_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_dependencies(arp_standby_product_check arp_standby arp_rtdbmng arp_db_sqlite)
    add_test(NAME standby_product COMMAND arp_standby_product_check
        --standby $<TARGET_FILE:arp_standby>
        --host $<TARGET_FILE:arp_rtdbmng>
        --driver $<TARGET_FILE:arp_db_sqlite>
        --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
        --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
    set_tests_properties(standby_product PROPERTIES TIMEOUT 120)

    add_executable(arp_standby_pair_check tests/pair_check.cpp)
    # arp_operate_modify：自检扮演组态工具，经统一提交入口往节点的库里写版本。
    target_link_libraries(arp_standby_pair_check PRIVATE arp_standby_pair arp_operate_modify arp_core
        Qt5::Network)
    set_target_properties(arp_standby_pair_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_dependencies(arp_standby_pair_check arp_db_sqlite)
    add_test(NAME standby_pair COMMAND arp_standby_pair_check
        --driver $<TARGET_FILE:arp_db_sqlite>
        --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)

    # 双机实时断面同步：增量 + 分片校核。ctest 跑短模式（5000 点、6 秒）；
    # 完整规模用 --points 100000（10 万点、每秒 10 万条变化）手动跑。
    add_executable(arp_standby_sync_check tests/sync_check.cpp)
    target_link_libraries(arp_standby_sync_check PRIVATE arp_standby_pair arp_core Qt5::Network)
    set_target_properties(arp_standby_sync_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME standby_sync COMMAND arp_standby_sync_check)
    set_tests_properties(standby_sync PROPERTIES TIMEOUT 180)

    # 双机事件与状态同步端到端：每台起 arp_rtdbmng、节点（--attach）、arp_scada，各用一个临时 SQLite 库。
    add_executable(arp_standby_events_check tests/events_check.cpp)
    target_link_libraries(arp_standby_events_check PRIVATE arp_standby_pair arp_core Qt5::Network)
    set_target_properties(arp_standby_events_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_dependencies(arp_standby_events_check arp_db_sqlite arp_rtdbmng arp_scada)
    add_test(NAME standby_events COMMAND arp_standby_events_check
        --host $<TARGET_FILE:arp_rtdbmng>
        --scada $<TARGET_FILE:arp_scada>
        --driver $<TARGET_FILE:arp_db_sqlite>
        --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
        --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
    set_tests_properties(standby_events PROPERTIES TIMEOUT 200)
    set_tests_properties(standby_pair PROPERTIES TIMEOUT 120)
endif()
