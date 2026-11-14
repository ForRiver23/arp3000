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

add_library(arp_protocol
    src/session.cpp
    src/port_link.cpp
    src/dual_net.cpp
    src/cp56time.cpp
    src/iec103_session.cpp
    src/iec104_asdu.cpp
    src/iec104_session.cpp
    src/iec104_slave_session.cpp
    src/modbus_codec.cpp
    src/modbus_rtu_session.cpp
    src/modbus_tcp_session.cpp
    src/can_session.cpp
)

target_include_directories(arp_protocol
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_protocol PUBLIC Qt5::Core)

set_target_properties(arp_protocol PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_definitions(arp_protocol
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(arp_protocol PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
endif()

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，单独配置本目录时也编入，并在这里注册成 CTest。
# sim_peer 是进程内仿真对端，sim_smoke 与 front 的回环自检共用它。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    add_library(arp_protocol_sim_peer STATIC tests/sim_peer.cpp)
    target_include_directories(arp_protocol_sim_peer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tests)
    target_link_libraries(arp_protocol_sim_peer PUBLIC arp_protocol)
    set_target_properties(arp_protocol_sim_peer PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_protocol_sim_peer PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()

    add_executable(arp_protocol_roundtrip_check tests/roundtrip.cpp)
    target_link_libraries(arp_protocol_roundtrip_check PRIVATE arp_protocol)
    set_target_properties(arp_protocol_roundtrip_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_protocol_roundtrip_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()
    add_test(NAME protocol_roundtrip COMMAND arp_protocol_roundtrip_check)

    add_executable(arp_protocol_sim_check tests/sim_smoke.cpp)
    target_link_libraries(arp_protocol_sim_check PRIVATE arp_protocol arp_protocol_sim_peer)
    set_target_properties(arp_protocol_sim_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_protocol_sim_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()
    add_test(NAME protocol_sim COMMAND arp_protocol_sim_check)

    # IEC 104 一致性：期望字节按规约手算，不经本模块编码器生成。
    add_executable(arp_protocol_iec104_vectors_check tests/iec104_vectors_check.cpp)
    target_link_libraries(arp_protocol_iec104_vectors_check PRIVATE arp_protocol arp_core)
    set_target_properties(arp_protocol_iec104_vectors_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_protocol_iec104_vectors_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()
    add_test(NAME protocol_iec104_vectors COMMAND arp_protocol_iec104_vectors_check)

    # 103、Modbus RTU/TCP、CAN 的收帧：缓冲上限、突发、重新同步、MBAP 协议标识。期望字节手算。
    add_executable(arp_protocol_framing_check tests/framing_check.cpp)
    target_link_libraries(arp_protocol_framing_check PRIVATE arp_protocol arp_core)
    set_target_properties(arp_protocol_framing_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_protocol_framing_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()
    add_test(NAME protocol_framing COMMAND arp_protocol_framing_check)

    # 串口与 CAN 规约的链路行为与取值：103 的被测值位定义与 FCB，Modbus RTU 重发后的迟到应答与写回显，CAN 的远程帧与假帧头。期望字节手算。
    add_executable(arp_protocol_link_check tests/link_check.cpp)
    target_link_libraries(arp_protocol_link_check PRIVATE arp_protocol arp_core)
    set_target_properties(arp_protocol_link_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_protocol_link_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()
    add_test(NAME protocol_link COMMAND arp_protocol_link_check)
endif()
