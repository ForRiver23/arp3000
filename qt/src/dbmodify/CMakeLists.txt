cmake_minimum_required(VERSION 3.10)

# 只有本目录作为顶层工程配置时才调用 project()。
# 被 add_subdirectory 接入时不得再嵌套一层工程。
set(ARP_DBMODIFY_STANDALONE OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(ARP_DBMODIFY_STANDALONE ON)
    project(arp_dbmodify LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_dbmodify STATIC
    src/dbmodifyserver.cpp
)

# MODIFYFLAG、MODIFYRESULT 的取值只在 standby 的 arp/standby/column_values.h 定义一次（只是头文件）。
target_include_directories(arp_dbmodify
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/../standby/include
)

target_link_libraries(arp_dbmodify
    PUBLIC
        Qt5::Core
)

set_target_properties(arp_dbmodify PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR ARP_DBMODIFY_STANDALONE)
    add_executable(arp_dbmodify_sync_check src/sync_check.cpp)
    target_link_libraries(arp_dbmodify_sync_check PRIVATE arp_dbmodify arp_core)
    set_target_properties(arp_dbmodify_sync_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    enable_testing()
    add_test(NAME dbmodify_sync COMMAND arp_dbmodify_sync_check)
endif()
