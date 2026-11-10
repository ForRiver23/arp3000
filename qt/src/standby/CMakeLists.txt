# arp_standby：主备角色和双网状态。
# 本目录单独配置，不修改仓库根 CMakeLists，也不链接总线或数据库。
# 只链接 Qt5::Core。语言标准固定为 C++11，关闭编译器扩展。

cmake_minimum_required(VERSION 3.10)

project(arp_standby LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_standby STATIC
    standby_machine.cpp
)

target_include_directories(arp_standby
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_standby
    PUBLIC
        Qt5::Core
)

set_target_properties(arp_standby PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(arp_standby PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_standby_selftest_check
        standby_selftest.cpp
    )

    target_link_libraries(arp_standby_selftest_check
        PRIVATE
            arp_standby
            arp_core
    )

    set_target_properties(arp_standby_selftest_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(arp_standby_selftest_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic>")
    endif()

    enable_testing()
    add_test(NAME standby_selftest COMMAND arp_standby_selftest_check)
endif()
