# 系统级自检：arp_system_check（ctest system_flow）。
# 用 arp_launcher 的引擎拉起 arp_rtdbmng、arp_front、arp_hisstore、arp_scada，核对数据从仿真对端经前置进实时库，
# 再经历史存储进 HTDAYSTORE_DATA，遥信变位进 HTCOSLOG、HTSOELOG。只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。
# 仿真对端用前置的测试支持库 arp_front_test_support（L1 维护），这里只链接，不再编入源文件。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

get_filename_component(ARP_SYSTEM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ARP_SYSTEM_SCHEMA "${ARP_SYSTEM_ROOT}/../db/ghlxagc-scada/sqlite/01_schema.sql")
get_filename_component(ARP_SYSTEM_SCHEMA "${ARP_SYSTEM_SCHEMA}" ABSOLUTE)

if(ARP_BUILD_TESTS)
    add_executable(arp_system_check system_check.cpp)
    target_link_libraries(arp_system_check PRIVATE
        arp_launcher_engine
        arp_core
        arp_rtdb
        arp_db
        arp_front_test_support
        Qt5::Core
        Qt5::Network
    )
    set_target_properties(arp_system_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(arp_system_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    add_dependencies(arp_system_check arp_rtdbmng arp_front arp_hisstore arp_scada arp_db_sqlite)

    add_test(NAME system_flow
        COMMAND arp_system_check
            $<TARGET_FILE:arp_rtdbmng>
            $<TARGET_FILE:arp_front>
            $<TARGET_FILE:arp_hisstore>
            $<TARGET_FILE:arp_scada>
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_SYSTEM_SCHEMA}
            ${ARP_SYSTEM_ROOT}/src/operate/tests/synthetic_fixture.sql
            ${ARP_SYSTEM_ROOT}/src/hisstore/tests/hisstore_fixture.sql)
endif()
