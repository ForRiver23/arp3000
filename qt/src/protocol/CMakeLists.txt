cmake_minimum_required(VERSION 3.16)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 单独配置本目录时建立工程。被 add_subdirectory 引入时不再调用 project()，避免嵌套。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_protocol LANGUAGES CXX)
endif()

if(NOT CMAKE_CXX_STANDARD EQUAL 11)
    message(FATAL_ERROR "arp_protocol requires CMAKE_CXX_STANDARD 11")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_protocol SHARED
    src/session.cpp
    src/port_link.cpp
    src/dual_net.cpp
    src/cp56time.cpp
    src/iec103_session.cpp
    src/iec104_asdu.cpp
    src/iec104_session.cpp
    src/iec104_slave_session.cpp
    src/modbus_codec.cpp
    src/modbus_model.cpp
    src/modbus_rtu_session.cpp
    src/modbus_tcp_session.cpp
    src/can_session.cpp
    src/ber_codec.cpp
    src/osi_tpkt.cpp
    src/mms_pdu.cpp
    src/iec61850_session.cpp
)

target_include_directories(arp_protocol
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_protocol PUBLIC Qt5::Core)

arp_target_defaults(arp_protocol EXTRA_WARNINGS -Werror)
arp_shared_export(arp_protocol ARP_PROTOCOL)

target_compile_definitions(arp_protocol
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，单独配置本目录时也编入，并在这里注册成 CTest。
# sim_peer 是进程内仿真对端，sim_smoke 与 front 的回环自检共用它。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    add_library(arp_protocol_sim_peer STATIC tests/sim_peer.cpp)
    target_include_directories(arp_protocol_sim_peer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(arp_protocol_sim_peer PUBLIC arp_protocol)
    arp_target_defaults(arp_protocol_sim_peer EXTRA_WARNINGS -Werror)

    add_executable(arp_protocol_roundtrip_check tests/roundtrip.cpp)
    target_link_libraries(arp_protocol_roundtrip_check PRIVATE arp_protocol)
    arp_target_defaults(arp_protocol_roundtrip_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_roundtrip COMMAND arp_protocol_roundtrip_check)

    add_executable(arp_protocol_sim_check tests/sim_smoke.cpp)
    target_link_libraries(arp_protocol_sim_check PRIVATE arp_protocol arp_protocol_sim_peer)
    arp_target_defaults(arp_protocol_sim_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_sim COMMAND arp_protocol_sim_check)

    # IEC 104 一致性：期望字节按规约手算，不经本模块编码器生成。
    add_executable(arp_protocol_iec104_vectors_check tests/iec104_vectors_check.cpp)
    target_link_libraries(arp_protocol_iec104_vectors_check PRIVATE arp_protocol arp_core)
    arp_target_defaults(arp_protocol_iec104_vectors_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_iec104_vectors COMMAND arp_protocol_iec104_vectors_check)

    # 103、Modbus RTU/TCP、CAN 的收帧：缓冲上限、突发、重新同步、MBAP 协议标识。期望字节手算。
    add_executable(arp_protocol_framing_check tests/framing_check.cpp)
    target_link_libraries(arp_protocol_framing_check PRIVATE arp_protocol arp_core)
    arp_target_defaults(arp_protocol_framing_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_framing COMMAND arp_protocol_framing_check)

    # 串口与 CAN 规约的链路行为与取值：103 的被测值位定义与 FCB，Modbus RTU 重发后的迟到应答与写回显，CAN 的远程帧与假帧头。期望字节手算。
    add_executable(arp_protocol_link_check tests/link_check.cpp)
    target_link_libraries(arp_protocol_link_check PRIVATE arp_protocol arp_core)
    arp_target_defaults(arp_protocol_link_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_link COMMAND arp_protocol_link_check)

    # IEC 61850 BER/OSI/MMS 编解码与状态机向量自检。
    add_executable(arp_protocol_iec61850_vectors_check tests/iec61850_vectors_check.cpp)
    target_link_libraries(arp_protocol_iec61850_vectors_check PRIVATE arp_protocol arp_core)
    arp_target_defaults(arp_protocol_iec61850_vectors_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_iec61850_vectors COMMAND arp_protocol_iec61850_vectors_check)

    # Modbus 保留参数模型（YC/YX/YM/YK/YKB/YT/YTB/校时、4种字节序、11种类型、帧分解）自检。
    add_executable(arp_protocol_modbus_model_check tests/modbus_model_check.cpp)
    target_link_libraries(arp_protocol_modbus_model_check PRIVATE arp_protocol arp_core)
    arp_target_defaults(arp_protocol_modbus_model_check EXTRA_WARNINGS -Werror)
    add_test(NAME protocol_modbus_model COMMAND arp_protocol_modbus_model_check)
endif()
