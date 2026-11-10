# arp_dbsync：配置侧主备库同步。可单独配置，也可被上级 add_subdirectory。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.5)
    if(DEFINED CMAKE_CXX_STANDARD AND NOT CMAKE_CXX_STANDARD EQUAL 11)
        message(FATAL_ERROR "arp_dbsync forbids C++14/17; CMAKE_CXX_STANDARD must be 11")
    endif()
    project(arp_dbsync LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_dbsync
    src/channel_validate.cpp
    src/memory_channel.cpp
    src/sync_engine.cpp
)

target_include_directories(arp_dbsync
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_dbsync PUBLIC Qt5::Core)

set_target_properties(arp_dbsync PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

add_executable(arp_dbsync_memory_once src/memory_once.cpp)
target_link_libraries(arp_dbsync_memory_once PRIVATE arp_dbsync)
set_target_properties(arp_dbsync_memory_once PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(arp_dbsync PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")
    target_compile_options(arp_dbsync_memory_once PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")
endif()

enable_testing()
add_test(NAME arp_dbsync_memory_once COMMAND arp_dbsync_memory_once)
