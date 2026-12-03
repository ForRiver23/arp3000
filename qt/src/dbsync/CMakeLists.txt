# arp_dbsync：配置侧主备库同步。只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_dbsync 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/dbsync。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_dbsync STATIC
    src/channel_validate.cpp
    src/memory_channel.cpp
    src/sync_engine.cpp
)

# 主备列取值只在 standby 的 arp/standby/column_values.h 定义一次（只是头文件，不链接 standby）。
target_include_directories(arp_dbsync
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../standby/include>
)

target_link_libraries(arp_dbsync PUBLIC Qt5::Core)

arp_target_defaults(arp_dbsync EXTRA_WARNINGS -pedantic)

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_dbsync_memory_check src/memory_once.cpp)
    target_link_libraries(arp_dbsync_memory_check PRIVATE arp_dbsync arp_core)
    arp_target_defaults(arp_dbsync_memory_check EXTRA_WARNINGS -pedantic)

    enable_testing()
    add_test(NAME dbsync_memory COMMAND arp_dbsync_memory_check)
endif()
