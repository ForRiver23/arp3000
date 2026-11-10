cmake_minimum_required(VERSION 3.10)

# standalone 守卫：只有本目录作为顶层工程配置时才调用 project()。
# 被 add_subdirectory 接入时，CMAKE_SOURCE_DIR 是上层源码根，不得嵌套 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(ARP_NETBUS_STANDALONE ON)
else()
    set(ARP_NETBUS_STANDALONE OFF)
endif()

if(ARP_NETBUS_STANDALONE)
    project(arp_netbus LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 本目录自己查找 Qt5，不依赖根 CMakeLists 已加入本目录或已经找到 Qt。
# Network 只给真实传输用（QTcpServer、QTcpSocket、QUdpSocket），对外接口只用 Core。
find_package(Qt5 REQUIRED COMPONENTS Core Network)

add_library(arp_netbus STATIC
    src/dual_net.cpp
    src/memory_bus.cpp
    src/net_bus.cpp
    src/node_endpoint.cpp
    src/frame_codec.cpp
    src/dedup_window.cpp
    src/plane_link.cpp
    src/net_transport.cpp
)

set_target_properties(arp_netbus PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(arp_netbus
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(arp_netbus
    PUBLIC Qt5::Core
    PRIVATE Qt5::Network
)

target_compile_definitions(arp_netbus
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

if(NOT MSVC)
    target_compile_options(arp_netbus PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR ARP_NETBUS_STANDALONE)
    enable_testing()

    add_executable(arp_netbus_dual_net_check smoke/smoke_dual_net.cpp)
    set_target_properties(arp_netbus_dual_net_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(arp_netbus_dual_net_check PRIVATE arp_netbus arp_core)
    add_test(NAME netbus_dual_net COMMAND arp_netbus_dual_net_check)

    # 真实传输自检：双平面收发、去重、断开与恢复、保活超时、跨进程收发。总时限 30 秒。
    add_executable(arp_netbus_tcp_check tests/tcp_check.cpp)
    set_target_properties(arp_netbus_tcp_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(arp_netbus_tcp_check PRIVATE arp_netbus Qt5::Core Qt5::Network)
    add_test(NAME netbus_tcp COMMAND arp_netbus_tcp_check)
endif()
