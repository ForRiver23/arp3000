if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_dbmodify 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/dbmodify。")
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

arp_target_defaults(arp_dbmodify)

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS)
    add_executable(arp_dbmodify_sync_check src/sync_check.cpp)
    target_link_libraries(arp_dbmodify_sync_check PRIVATE arp_dbmodify arp_core)
    arp_target_defaults(arp_dbmodify_sync_check)
    enable_testing()
    add_test(NAME dbmodify_sync COMMAND arp_dbmodify_sync_check)
endif()
