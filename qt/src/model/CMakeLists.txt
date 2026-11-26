cmake_minimum_required(VERSION 3.16)

# 本目录可单独配置。根工程以后用 add_subdirectory 引入时，不再重复建工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_model LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_model SHARED
    src/model_factory.cpp
)

arp_target_defaults(arp_model)
arp_shared_export(arp_model ARP_MODEL)

target_include_directories(arp_model PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(arp_model PUBLIC Qt5::Core)
