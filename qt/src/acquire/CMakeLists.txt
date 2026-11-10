cmake_minimum_required(VERSION 3.16)

# 本目录可单独配置。根工程以后用 add_subdirectory 引入时，不再重复建工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_acquire LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_acquire STATIC
    arp_acquire.cpp
    acquire_tables.h
    front_tables.h
    iec61850_tables.h
    dispatch_tables.h
    history_tables.h
)

set_target_properties(arp_acquire PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(arp_acquire PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_acquire PUBLIC Qt5::Core)
