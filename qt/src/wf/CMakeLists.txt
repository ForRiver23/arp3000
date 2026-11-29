# 五防：一体化规则校验、独立五防装置（含模拟五防机）、操作票的开票、预演、执行与归档。
# 设计、暂定取值与给其他分道的接口见 README.md。只从 qt/CMakeLists.txt 引入（排在 arp_calc 之后），
# 总是从顶层配置构建。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network SerialPort)

function(arp_wf_use_cxx11 target_name)
    arp_target_defaults(${target_name} EXTRA_WARNINGS -Wpedantic)
    target_compile_definitions(${target_name} PRIVATE QT_NO_CAST_FROM_ASCII QT_NO_CAST_TO_ASCII)
endfunction()

add_library(arp_wf SHARED
    include/arp/wf/export.h
    include/arp/wf/checker.h
    include/arp/wf/control_sink.h
    include/arp/wf/device_checker.h
    include/arp/wf/device_driver.h
    include/arp/wf/device_link.h
    include/arp/wf/gate.h
    include/arp/wf/integrated_checker.h
    include/arp/wf/operation.h
    include/arp/wf/rtdb_state_view.h
    include/arp/wf/rule_evaluator.h
    include/arp/wf/rule_translator.h
    include/arp/wf/sign_store.h
    include/arp/wf/simulated_device_driver.h
    include/arp/wf/simulated_host.h
    include/arp/wf/state_view.h
    include/arp/wf/ticket.h
    include/arp/wf/ticket_builder.h
    include/arp/wf/ticket_formatter.h
    include/arp/wf/ticket_runner.h
    include/arp/wf/ticket_store.h
    include/arp/wf/wf_config.h
    include/arp/wf/wf_config_loader.h
    include/arp/wf/wf_convention.h
    src/checker.cpp
    src/control_sink.cpp
    src/device_checker.cpp
    src/device_driver.cpp
    src/device_link.cpp
    src/gate.cpp
    src/integrated_checker.cpp
    src/rtdb_state_view.cpp
    src/rule_evaluator.cpp
    src/sign_store.cpp
    src/simulated_device_driver.cpp
    src/simulated_frame.cpp
    src/simulated_frame.h
    src/simulated_host.cpp
    src/sql_support.cpp
    src/sql_support.h
    src/state_view.cpp
    src/ticket.cpp
    src/ticket_builder.cpp
    src/ticket_formatter.cpp
    src/ticket_runner.cpp
    src/ticket_store.cpp
    src/wf_config.cpp
    src/wf_config_loader.cpp
    src/wf_convention.cpp
)
target_include_directories(arp_wf
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# 行结构：wf_types.h（arp_operate_control）、SYSINFOTABLE（arp_operate_hmi，经 arp_config）、
# CFGEQUIP、RTDIGITAL、RTCONTROL（arp_model，经 arp_config）。品质位与 OPERTYPE 取值对齐 arp_scada_run。
target_link_libraries(arp_wf
    PUBLIC
        arp_operate_control
        arp_config
        arp_db
        arp_rtdb
        arp_scada_run
        arp_front_transport
        Qt5::Core
    PRIVATE
        arp_calc
        arp_operate_modify)
arp_wf_use_cxx11(arp_wf)
arp_shared_export(arp_wf ARP_WF)

# 自检：顶层 ARP_BUILD_TESTS 打开时注册。夹具是合成数据，在临时目录建 SQLite 库。
if((ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR) AND TARGET arp_db_sqlite)
    get_filename_component(ARP_WF_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    set(ARP_WF_FIXTURE "${CMAKE_CURRENT_SOURCE_DIR}/tests/wf_fixture.sql")

    add_library(arp_wf_test_support STATIC tests/check_support.cpp tests/check_support.h)
    target_include_directories(arp_wf_test_support PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(arp_wf_test_support PUBLIC arp_wf arp_db arp_core Qt5::Core)
    arp_wf_use_cxx11(arp_wf_test_support)

    # 一体化五防：合成 Lua 规则下允许、禁止、状态不明、规则写错；五防入口的免校验与方式选择。
    add_executable(arp_wf_integrated_check tests/integrated_check.cpp)
    target_link_libraries(arp_wf_integrated_check PRIVATE arp_wf_test_support arp_wf arp_rtdb)
    arp_wf_use_cxx11(arp_wf_integrated_check)
    add_dependencies(arp_wf_integrated_check arp_db_sqlite)
    add_test(NAME wf_integrated
        COMMAND arp_wf_integrated_check $<TARGET_FILE:arp_db_sqlite> ${ARP_WF_SCHEMA} ${ARP_WF_FIXTURE})

    # 独立五防装置：模拟五防机经 TCP（端口由系统分配）允许、禁止、超时、断线，经内存传输（代替串口）允许。
    add_executable(arp_wf_device_check tests/device_check.cpp)
    target_link_libraries(arp_wf_device_check PRIVATE arp_wf_test_support arp_wf Qt5::Network)
    arp_wf_use_cxx11(arp_wf_device_check)
    add_dependencies(arp_wf_device_check arp_db_sqlite)
    add_test(NAME wf_device
        COMMAND arp_wf_device_check $<TARGET_FILE:arp_db_sqlite> ${ARP_WF_SCHEMA} ${ARP_WF_FIXTURE})

    # 操作票：开票、编号、预演失败不能执行、执行中失败停下并中止、完成与中止都归档。
    add_executable(arp_wf_ticket_check tests/ticket_check.cpp)
    target_link_libraries(arp_wf_ticket_check PRIVATE arp_wf_test_support arp_wf)
    arp_wf_use_cxx11(arp_wf_ticket_check)
    add_dependencies(arp_wf_ticket_check arp_db_sqlite)
    add_test(NAME wf_ticket
        COMMAND arp_wf_ticket_check $<TARGET_FILE:arp_db_sqlite> ${ARP_WF_SCHEMA} ${ARP_WF_FIXTURE})

    # 挂牌硬闭锁与间隔五防闭锁：挂/摘牌原子提交与改库版本广播、同设备多牌叠加、BANTYPE/BANOBJECT 矩阵、
    # 不可旁路硬闭锁（含 ISWFEXIST=0/WFLOCK=0/NEEDWFCHECK=0/WFINVALIDYK=1）、操作票预演拦截与 BAYWFLOCKYXID。
    add_executable(arp_wf_sign_check tests/sign_check.cpp)
    target_link_libraries(arp_wf_sign_check PRIVATE arp_wf_test_support arp_wf arp_rtdb arp_operate_modify)
    arp_wf_use_cxx11(arp_wf_sign_check)
    add_dependencies(arp_wf_sign_check arp_db_sqlite)
    add_test(NAME wf_sign
        COMMAND arp_wf_sign_check $<TARGET_FILE:arp_db_sqlite> ${ARP_WF_SCHEMA} ${ARP_WF_FIXTURE})
endif()
