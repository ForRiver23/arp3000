# 前置通讯 I/O：字节传输（TCP 客户端、串口）、会话驱动，以及回环自检。
# 只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。
# 库目标叫 arp_front_io：arp_front 留给前置进程（M2 的 arp_front）。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network SerialPort)

add_library(arp_front_io STATIC
    include/arp/front/byte_transport.h
    include/arp/front/tcp_client_transport.h
    include/arp/front/serial_transport.h
    include/arp/front/session_driver.h
    include/arp/front/iec104_front_driver.h
    include/arp/front/modbus_tcp_front_driver.h
    include/arp/front/modbus_rtu_front_driver.h
    src/byte_transport.cpp
    src/tcp_client_transport.cpp
    src/serial_transport.cpp
    src/session_driver.cpp
    src/iec104_front_driver.cpp
    src/modbus_tcp_front_driver.cpp
    src/modbus_rtu_front_driver.cpp
)

target_include_directories(arp_front_io
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_front_io
    PUBLIC
        arp_protocol
        Qt5::Core
        Qt5::Network
        Qt5::SerialPort
)

set_target_properties(arp_front_io PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_definitions(arp_front_io
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

if(NOT MSVC)
    target_compile_options(arp_front_io PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
endif()

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，并在这里注册成 CTest，名字 front_loopback。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_front_loopback_check
        tests/loopback_check_main.cpp
        tests/loopback_check.h
        tests/loopback_check.cpp
        tests/peer_server.h
        tests/peer_server.cpp
        tests/check_config.h
        tests/check_config.cpp
    )
    target_link_libraries(arp_front_loopback_check
        PRIVATE
            arp_front_io
            arp_protocol_sim_peer
    )
    set_target_properties(arp_front_loopback_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_definitions(arp_front_loopback_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    if(NOT MSVC)
        target_compile_options(arp_front_loopback_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Werror>")
    endif()
    add_test(NAME front_loopback COMMAND arp_front_loopback_check)
endif()
