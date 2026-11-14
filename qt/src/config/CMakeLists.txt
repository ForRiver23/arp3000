cmake_minimum_required(VERSION 3.16)

# 本目录可单独配置。被上级 add_subdirectory 引入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_config LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

# 配置装载库：经 arp_db 读配置表，装成 arp_model 与 arp_acquire 的结构。
add_library(arp_config STATIC
    src/config_loader.cpp
    src/config_lookup.cpp
    src/comm_mount.cpp
    src/table_specs.cpp
    src/config_values.cpp
    src/table_specs.h
    include/arp/config/config_row.h
    include/arp/config/config_snapshot.h
    include/arp/config/config_loader.h
    include/arp/config/config_lookup.h
    include/arp/config/comm_mount.h
    include/arp/config/config_values.h)

target_include_directories(arp_config PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(arp_config PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(arp_config PUBLIC arp_db arp_model arp_acquire arp_operate_hmi arp_symbols Qt5::Core)
set_target_properties(arp_config PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF)
target_compile_options(arp_config PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")

# 自检：顶层 ARP_BUILD_TESTS 打开时注册；单独配置本目录时也注册。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    get_filename_component(ARP_CONFIG_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)

    add_executable(arp_config_load_check tests/config_load_check.cpp)
    target_link_libraries(arp_config_load_check PRIVATE arp_config arp_db arp_model arp_acquire Qt5::Core)
    add_dependencies(arp_config_load_check arp_db_sqlite)
    set_target_properties(arp_config_load_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    add_test(
        NAME config_load
        COMMAND arp_config_load_check
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_CONFIG_SCHEMA}
            ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
endif()
