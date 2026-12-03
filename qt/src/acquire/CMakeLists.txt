# 采集与历史配置表结构体 arp_acquire：按 oracle_structure.sql 定义通讯、61850、转发、历史表。
# 只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_acquire 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/acquire。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_acquire STATIC
    src/acquire_tables.cpp
    include/arp/acquire/acquire_tables.h
    include/arp/acquire/front_tables.h
    include/arp/acquire/iec61850_tables.h
    include/arp/acquire/dispatch_tables.h
    include/arp/acquire/history_tables.h
)

arp_target_defaults(arp_acquire)

target_include_directories(arp_acquire PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(arp_acquire PUBLIC Qt5::Core)
