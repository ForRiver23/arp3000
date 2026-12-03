# 前置通讯：字节传输（TCP 客户端、串口）、会话驱动、端口通道、写实时库，以及产品程序 arp_front 和自检。
# 只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。
# 库目标叫 arp_front_io：arp_front 留给前置进程，即本目录的 product 目标。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network SerialPort)

# 字节传输单独成库：只要一条串口或 TCP 链路的模块（五防装置链路 arp_wf）链它即可，
# 不必带上整个前置（实时库、配置、报文监视）。arp_front_io 公开链接它，原有用法不变。
add_library(arp_front_transport SHARED
    include/arp/front/export.h
    include/arp/front/byte_transport.h
    include/arp/front/tcp_client_transport.h
    include/arp/front/tcp_server_transport.h
    include/arp/front/serial_transport.h
    include/arp/front/memory_byte_transport.h
    src/byte_transport.cpp
    src/tcp_client_transport.cpp
    src/tcp_server_transport.cpp
    src/serial_transport.cpp
    src/memory_byte_transport.cpp
)

target_include_directories(arp_front_transport
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_front_transport
    PUBLIC
        arp_protocol
        Qt5::Core
        Qt5::Network
        Qt5::SerialPort
)

arp_target_defaults(arp_front_transport EXTRA_WARNINGS -Werror)
arp_shared_export(arp_front_transport ARP_FRONT_TRANSPORT)

target_compile_definitions(arp_front_transport
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

add_library(arp_front_io SHARED
    include/arp/front/export.h
    include/arp/front/session_driver.h
    include/arp/front/iec104_front_driver.h
    include/arp/front/modbus_tcp_front_driver.h
    include/arp/front/modbus_rtu_front_driver.h
    include/arp/front/port_config.h
    include/arp/front/port_config_source.h
    include/arp/front/memory_port_config_source.h
    include/arp/front/ini_port_config_source.h
    include/arp/front/rtdb_sink.h
    include/arp/front/front_log.h
    include/arp/front/port_channel.h
    include/arp/front/iec104_port_channel.h
    include/arp/front/iec103_front_driver.h
    include/arp/front/iec103_port_channel.h
    include/arp/front/iec104_forward_channel.h
    include/arp/front/modbus_tcp_port_channel.h
    include/arp/front/modbus_rtu_port_channel.h
    include/arp/front/can_front_driver.h
    include/arp/front/can_port_channel.h
    include/arp/front/iec61850_front_driver.h
    include/arp/front/iec61850_port_channel.h
    include/arp/front/front_runtime.h
    include/arp/front/port_config_diff.h
    include/arp/front/bundle_port_source.h
    include/arp/front/config_port_source.h
    include/arp/front/control_audit_log.h
    include/arp/front/control_dispatcher.h
    include/arp/front/control_scheduler.h
    include/arp/front/fep_bundle.h
    include/arp/front/frame_note.h
    include/arp/front/front_monitor.h
    include/arp/front/port_status_tracker.h
    include/arp/front/dispatch_convention.h
    include/arp/front/dispatch_forward_config.h
    src/comm_port_link.h
    src/session_driver.cpp
    src/iec104_front_driver.cpp
    src/modbus_tcp_front_driver.cpp
    src/modbus_rtu_front_driver.cpp
    src/memory_port_config_source.cpp
    src/ini_port_config_source.cpp
    src/rtdb_sink.cpp
    src/front_log.cpp
    src/port_channel.cpp
    src/iec104_port_channel.cpp
    src/iec103_front_driver.cpp
    src/iec103_port_channel.cpp
    src/iec104_forward_channel.cpp
    src/modbus_tcp_port_channel.cpp
    src/modbus_rtu_port_channel.cpp
    src/can_front_driver.cpp
    src/can_port_channel.cpp
    src/iec61850_front_driver.cpp
    src/iec61850_port_channel.cpp
    src/front_runtime.cpp
    src/port_config_diff.cpp
    src/bundle_port_source.cpp
    src/control_audit_log.cpp
    src/control_dispatcher.cpp
    src/control_scheduler.cpp
    src/config_port_source.cpp
    src/fep_bundle.cpp
    src/frame_note.cpp
    src/front_monitor.cpp
    src/port_status_tracker.cpp
    src/dispatch_convention.cpp
    src/dispatch_forward_config.cpp
    src/dispatch_wf.h
    src/dispatch_wf.cpp
)

target_include_directories(arp_front_io
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

# 调度遥控要经五防：arp_wf 只依赖 arp_front_transport（不依赖本库），不成环。
# arp_operate_modify：运行中重装配置按配置版本判断改了哪些表（arp/operate/config_watch.h）。
target_link_libraries(arp_front_io
    PUBLIC
        arp_front_transport
        arp_core_runtime
        arp_wf
        arp_operate_modify
        arp_protocol
        arp_rtdb
        arp_config
        arp_scada_run
        arp_proto_debug
        Qt5::Core
        Qt5::Network
        Qt5::SerialPort
)

arp_target_defaults(arp_front_io EXTRA_WARNINGS -Werror)
arp_shared_export(arp_front_io ARP_FRONT_IO)

target_compile_definitions(arp_front_io
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 后台服务插件：前置模块（由统一宿主 arp_service 加载）。
arp_add_service_plugin(arp_mod_front src/front_main.cpp)
target_link_libraries(arp_mod_front PRIVATE arp_front_io arp_core Qt5::Core)
arp_target_defaults(arp_mod_front EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_mod_front
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，并在这里注册成 CTest。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_loopback_check
        tests/loopback_check_main.cpp
        tests/loopback_check.h
        tests/loopback_check.cpp
    )
    target_link_libraries(arp_front_loopback_check
        PRIVATE
            arp_front_io
            arp_protocol_sim_peer
    )
    arp_target_defaults(arp_front_loopback_check EXTRA_WARNINGS -Werror)
    target_compile_definitions(arp_front_loopback_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    add_test(NAME front_loopback COMMAND arp_front_loopback_check)
endif()

# 报文监视切帧与归类自检：只核对字节进、帧和解析出，不起进程。ctest 名 front_monitor。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_monitor_check tests/monitor_check.cpp)
    target_link_libraries(arp_front_monitor_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_core
    )
    target_compile_definitions(arp_front_monitor_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_monitor_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_monitor COMMAND arp_front_monitor_check)
endif()

# 端到端自检：起实时库宿主和前置进程，检查断面、SOE、双网切换，以及报文监视通道收到两个端口的收发报文。
# ctest 名 front_process，总超时 60 秒。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_process_check
        tests/front_process_check_main.cpp
        tests/front_process_check.h
        tests/front_process_check.cpp
    )
    target_link_libraries(arp_front_process_check
        PRIVATE
            arp_front_io
            arp_protocol_sim_peer
            arp_rtdb
            arp_core_runtime
    )
    # 两个被测插件的路径由构建系统给，不写进源码。
    target_compile_definitions(arp_front_process_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_RTDBMNG_PATH="$<TARGET_FILE:arp_mod_rtdbmng>"
            ARP_FRONT_PATH="$<TARGET_FILE:arp_mod_front>"
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
            ARP_FRONT_DB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/front_synthetic_fixture.sql"
    )
    add_dependencies(arp_front_process_check arp_service arp_mod_rtdbmng arp_mod_front arp_db_sqlite)
    arp_target_defaults(arp_front_process_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_process COMMAND arp_front_process_check)
    set_tests_properties(front_process PROPERTIES TIMEOUT 90)
endif()

# 遥控下行自检：进程内实时库加 IEC 104 仿真对端，核对选择、执行、超时、撤销。ctest 名 front_control。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_control_check
        tests/control_check.cpp
    )
    target_link_libraries(arp_front_control_check
        PRIVATE
            arp_front_io
            arp_protocol_sim_peer
            arp_rtdb
    )
    target_compile_definitions(arp_front_control_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_control_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_control COMMAND arp_front_control_check)
endif()

# 实时库容量不够时的日志：子进程经 RtdbSink 写满一个只有 2 个遥测点的进程内实时库，父进程核对日志。
# ctest 名 front_capacity。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_capacity_check tests/capacity_check.cpp)
    target_link_libraries(arp_front_capacity_check PRIVATE arp_front_io arp_rtdb)
    target_compile_definitions(arp_front_capacity_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_capacity_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_capacity COMMAND arp_front_capacity_check)
endif()

# 端口配置来源自检：临时 SQLite 库加前置合成夹具，核对端口、装置、点、遥控和遥控超时。ctest 名 front_config。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_config_check tests/config_check.cpp)
    target_link_libraries(arp_front_config_check PRIVATE arp_front_io arp_config arp_db)
    add_dependencies(arp_front_config_check arp_db_sqlite)
    target_compile_definitions(arp_front_config_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
            ARP_FRONT_DB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/front_synthetic_fixture.sql"
    )
    arp_target_defaults(arp_front_config_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_config COMMAND arp_front_config_check)
endif()

# 串口自检：Modbus RTU 经内存传输对仿真 RTU 对端，核对读值、超时重发、通道重建和恢复。ctest 名 front_serial。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_serial_check tests/serial_check.cpp)
    target_link_libraries(arp_front_serial_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_protocol_sim_peer
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_serial_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_serial_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_serial COMMAND arp_front_serial_check)
    set_tests_properties(front_serial PROPERTIES TIMEOUT 60)
endif()

# CAN 通道自检：经内存传输对仿真 CAN 节点，核对遥信/遥测/遥脉轮询、遥控下发、静默超时重建和恢复。ctest 名 front_can。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_can_check tests/can_check.cpp)
    target_link_libraries(arp_front_can_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_can_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_can_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_can COMMAND arp_front_can_check)
    set_tests_properties(front_can PROPERTIES TIMEOUT 60)
endif()

# 103 串口自检：IEC 60870-5-103 经内存传输对仿真 103 对端，核对复位、总召唤后的遥信遥测、静默超时重发、通道重建和恢复。ctest 名 front_iec103。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_iec103_check tests/iec103_check.cpp)
    target_link_libraries(arp_front_iec103_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_protocol_sim_peer
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_iec103_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_iec103_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_iec103 COMMAND arp_front_iec103_check)
    set_tests_properties(front_iec103 PROPERTIES TIMEOUT 60)
endif()

# 103 链路自检：通道对严格的 103 子站（FCB、非平衡方式的一级/二级数据、ACD），核对总召唤、被测值、SOE 时标。ctest 名 front_iec103_link。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_iec103_link_check tests/iec103_link_check.cpp)
    target_link_libraries(arp_front_iec103_link_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_iec103_link_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_iec103_link_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_iec103_link COMMAND arp_front_iec103_link_check)
    set_tests_properties(front_iec103_link PROPERTIES TIMEOUT 60)
endif()

# 通讯中断与异常应答的品质、Modbus RTU 写命令的发送时机：内存传输对仿真 RTU 对端、回环 TCP 对 104 仿真子站。ctest 名 front_link_quality。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_link_quality_check tests/link_quality_check.cpp)
    target_link_libraries(arp_front_link_quality_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_protocol_sim_peer
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_link_quality_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_link_quality_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_link_quality COMMAND arp_front_link_quality_check)
    set_tests_properties(front_link_quality PROPERTIES TIMEOUT 60)
endif()

# 调度转发自检：进程内实时库，IEC 104 子站（PARANETPORT 由系统选）对一个 104 主站，核对总召唤、变化上送、遥控选择和执行写入命令队列、未配置点否定确认。ctest 名 front_forward。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_forward_check tests/forward_check.cpp)
    target_link_libraries(arp_front_forward_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_forward_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_forward_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_forward COMMAND arp_front_forward_check)
    set_tests_properties(front_forward PROPERTIES TIMEOUT 60)
endif()

# IEC 104 主站对子站端到端联调：生产主站端口通道对生产调度转发子站，本机回环 TCP，端口 0 由系统选。ctest 名 front_iec104_e2e。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_iec104_e2e_check tests/iec104_e2e_check.cpp)
    target_link_libraries(arp_front_iec104_e2e_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_iec104_e2e_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_iec104_e2e_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_iec104_e2e COMMAND arp_front_iec104_e2e_check)
    set_tests_properties(front_iec104_e2e PROPERTIES TIMEOUT 60)
endif()

# IEC 104 隔离方式与周期召唤：本机回环的转发中继模拟链路（正向隔离时丢弃反方向报文），端口 0。ctest 名 front_iec104_isolation。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_iec104_isolation_check tests/iec104_isolation_check.cpp)
    target_link_libraries(arp_front_iec104_isolation_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_iec104_isolation_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_iec104_isolation_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_iec104_isolation COMMAND arp_front_iec104_isolation_check)
    set_tests_properties(front_iec104_isolation PROPERTIES TIMEOUT 60)
endif()

# 调度转发的装配与端到端：临时 SQLite 库装调度合成夹具，起实时库宿主，本进程起 FrontRuntime，两个测试主站核对
# 上送形式与码值、置数标识开关、组召唤否定、越限与品质变化、电能召唤、遥控。监听端口 0。ctest 名 front_dispatch。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_dispatch_check tests/dispatch_check.cpp)
    target_link_libraries(arp_front_dispatch_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_config
            arp_db
            arp_rtdb
            arp_core
            arp_core_runtime
    )
    add_dependencies(arp_front_dispatch_check arp_service arp_mod_rtdbmng arp_mod_scada arp_db_sqlite)
    target_compile_definitions(arp_front_dispatch_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_RTDBMNG_PATH="$<TARGET_FILE:arp_mod_rtdbmng>"
            ARP_FRONT_SCADA_PATH="$<TARGET_FILE:arp_mod_scada>"
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
            ARP_FRONT_DB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/front_dispatch_fixture.sql"
    )
    arp_target_defaults(arp_front_dispatch_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_dispatch COMMAND arp_front_dispatch_check)
    set_tests_properties(front_dispatch PROPERTIES TIMEOUT 90)

    # 运行中按端口重装配置：起 arp_rtdbmng，临时 SQLite 库，按配置版本改端口后核对哪些端口重建。
    add_executable(arp_front_reload_check tests/reload_check.cpp)
    target_link_libraries(arp_front_reload_check
        PRIVATE
            arp_front_io
            arp_front_test_support
            arp_db
            arp_rtdb
            arp_core
            arp_core_runtime
    )
    add_dependencies(arp_front_reload_check arp_service arp_mod_rtdbmng arp_db_sqlite)
    target_compile_definitions(arp_front_reload_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_RTDBMNG_PATH="$<TARGET_FILE:arp_mod_rtdbmng>"
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
            ARP_FRONT_DB_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/front_synthetic_fixture.sql"
    )
    arp_target_defaults(arp_front_reload_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_reload COMMAND arp_front_reload_check)
    set_tests_properties(front_reload PROPERTIES TIMEOUT 90)

    # IEC 61850 端到端自检：无端口 61850 装置发现与 IEDNameReplace、A/B 双网独立 8 步 RCB 使能、
    # 防 GI SOE 风暴 + Dbpos 4 态 + 13 位品质 + 双网 SOE 去重、EntryID 原子落盘续传、
    # SBOw/Direct/LastApplError 控制、双网容灾与全断置 IV、报文监视逐字段解析。ctest 名 front_iec61850。
    add_executable(arp_front_iec61850_check tests/iec61850_check.cpp)
    target_link_libraries(arp_front_iec61850_check
        PRIVATE
            arp_front_io
            arp_config
            arp_db
            arp_rtdb
            arp_core
    )
    add_dependencies(arp_front_iec61850_check arp_db_sqlite)
    target_compile_definitions(arp_front_iec61850_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
    )
    arp_target_defaults(arp_front_iec61850_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_iec61850 COMMAND arp_front_iec61850_check)
    set_tests_properties(front_iec61850 PROPERTIES TIMEOUT 60)

    # Modbus 保留参数全类型（11种YC/YM、5种YX、4种字节序、帧分解、YK/YKB/YT/YTB RMW 与校时）端到端自检。
    add_executable(arp_front_modbus_model_check tests/modbus_model_e2e_check.cpp)
    target_link_libraries(arp_front_modbus_model_check
        PRIVATE
            arp_front_io
            arp_config
            arp_db
            arp_rtdb
            arp_core
    )
    add_dependencies(arp_front_modbus_model_check arp_db_sqlite)
    target_compile_definitions(arp_front_modbus_model_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
    )
    arp_target_defaults(arp_front_modbus_model_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_modbus_model COMMAND arp_front_modbus_model_check)
    set_tests_properties(front_modbus_model PROPERTIES TIMEOUT 60)

    # 端口级控制调度器（Lane M/A 优先级、合并禁区、公平轮转、人工让权、RMW 锁、轮询公平、离线退避与邮箱回执）自检。
    add_executable(arp_front_scheduler_check tests/scheduler_check.cpp)
    target_link_libraries(arp_front_scheduler_check
        PRIVATE
            arp_front_io
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_scheduler_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_scheduler_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_scheduler COMMAND arp_front_scheduler_check)
    set_tests_properties(front_scheduler PROPERTIES TIMEOUT 60)

    # ARPSET 遥设全链路与调度 C_SE_NA_1/C_SE_NB_1 工程量换算修复自检。
    add_executable(arp_front_setpoint_check tests/setpoint_check.cpp)
    target_link_libraries(arp_front_setpoint_check
        PRIVATE
            arp_front_io
            arp_config
            arp_db
            arp_rtdb
            arp_core
    )
    add_dependencies(arp_front_setpoint_check arp_db_sqlite)
    target_compile_definitions(arp_front_setpoint_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
            ARP_FRONT_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
            ARP_FRONT_DB_SCHEMA="${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql"
    )
    arp_target_defaults(arp_front_setpoint_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_setpoint COMMAND arp_front_setpoint_check)
    set_tests_properties(front_setpoint PROPERTIES TIMEOUT 60)

    # 控制全链路溯源（来源+对端 IP/端口/OA+原始报文不可变落盘审计与回执带回）自检。ctest 名 front_audit_trace。
    add_executable(arp_front_audit_trace_check tests/audit_trace_check.cpp)
    target_link_libraries(arp_front_audit_trace_check
        PRIVATE
            arp_front_io
            arp_rtdb
            arp_core
    )
    target_compile_definitions(arp_front_audit_trace_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    arp_target_defaults(arp_front_audit_trace_check EXTRA_WARNINGS -Werror)
    add_test(NAME front_audit_trace COMMAND arp_front_audit_trace_check)
    set_tests_properties(front_audit_trace PROPERTIES TIMEOUT 60)
endif()

# 命令行（Cli）与控制台 UTF-8（setupConsoleUtf8）由 arp_core 提供。
foreach(front_check arp_front_loopback_check arp_front_process_check arp_front_control_check arp_front_config_check)
    if(TARGET ${front_check})
        target_link_libraries(${front_check} PRIVATE arp_core)
    endif()
endforeach()

# 测试支持库：仿真对端服务和自检公共函数。只在 ARP_BUILD_TESTS 下编；各自检链接它。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_library(arp_front_test_support STATIC
        tests/include/arp/front/testing/peer_server.h
        tests/include/arp/front/testing/check_config.h
        tests/src/peer_server.cpp
        tests/src/check_config.cpp
    )
    target_include_directories(arp_front_test_support
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/include
    )
    target_link_libraries(arp_front_test_support
        PUBLIC
            Qt5::Core
            Qt5::Network
            arp_protocol_sim_peer
            arp_core
    )
    target_compile_definitions(arp_front_test_support PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
    arp_target_defaults(arp_front_test_support EXTRA_WARNINGS -Werror)
    foreach(front_check arp_front_loopback_check arp_front_process_check arp_front_control_check)
        if(TARGET ${front_check})
            target_link_libraries(${front_check} PRIVATE arp_front_test_support)
        endif()
    endforeach()
endif()
