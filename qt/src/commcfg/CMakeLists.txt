cmake_minimum_required(VERSION 3.16)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_commcfg LANGUAGES CXX)
    set(ARP_COMMcfg_STANDALONE ON)
else()
    set(ARP_COMMcfg_STANDALONE OFF)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

add_library(arp_commcfg STATIC
    commcfg_fake_data.cpp
    commcfg_style.cpp
    commcfg_port_table_model.cpp
    commcfg_unit_table_model.cpp
    commcfg_protocol_delegate.cpp
    commcfg_header_view.cpp
    commcfg_node_panel.cpp
    commcfg_sys_net_panel.cpp
    commcfg_page.cpp
)

target_include_directories(arp_commcfg PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_commcfg
    PUBLIC Qt5::Core Qt5::Widgets
)

if(ARP_BUILD_DEMOS AND ARP_COMMcfg_STANDALONE)
    add_executable(arp_commcfg_demo commcfg_standalone_main.cpp)
    target_link_libraries(arp_commcfg_demo PRIVATE arp_commcfg arp_core)
endif()
