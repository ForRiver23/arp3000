cmake_minimum_required(VERSION 3.5)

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
find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_netbus STATIC
    src/dual_net.cpp
    src/memory_bus.cpp
    src/net_bus.cpp
    src/node_endpoint.cpp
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

target_link_libraries(arp_netbus PUBLIC Qt5::Core)

add_executable(smoke_dual_net smoke/smoke_dual_net.cpp)
set_target_properties(smoke_dual_net PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(smoke_dual_net PRIVATE arp_netbus)

if(ARP_NETBUS_STANDALONE)
    enable_testing()
    add_test(NAME smoke_dual_net COMMAND smoke_dual_net)
endif()
