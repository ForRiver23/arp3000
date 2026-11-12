cmake_minimum_required(VERSION 3.5)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

project(arp_minute_perf LANGUAGES CXX)

add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../protocol" "${CMAKE_CURRENT_BINARY_DIR}/protocol")

find_package(Qt5 REQUIRED COMPONENTS Core Sql)

add_executable(arp_minute_perf_check minute_perf_check.cpp)
target_link_libraries(arp_minute_perf_check PRIVATE arp_protocol Qt5::Core Qt5::Sql)
set_target_properties(arp_minute_perf_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(arp_minute_perf_check PRIVATE -Wall -Wextra -Werror)
endif()
