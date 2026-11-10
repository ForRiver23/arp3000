# 系统级自检：arp_system_check（ctest system_flow）。
# 用 arp_launcher 的引擎拉起 arp_rtdbmng、arp_front、arp_hisstore，核对数据从仿真对端经前置进实时库，
# 再经历史存储进 HTDAYSTORE_DATA。只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

get_filename_component(ARP_SYSTEM_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(ARP_SYSTEM_SCHEMA "${ARP_SYSTEM_ROOT}/../db/ghlxagc-scada/sqlite/01_schema.sql")
get_filename_component(ARP_SYSTEM_SCHEMA "${ARP_SYSTEM_SCHEMA}" ABSOLUTE)

if(ARP_BUILD_TESTS)
    # 仿真对端的实现在前置进程的自检目录里（PeerServer），这里直接编进来，不复制。
    add_executable(arp_system_check
        system_check.cpp
        ${ARP_SYSTEM_ROOT}/src/front/tests/src/peer_server.cpp
        ${ARP_SYSTEM_ROOT}/src/front/tests/include/arp/front/testing/peer_server.h
        ${ARP_SYSTEM_ROOT}/src/front/tests/src/check_config.cpp
        ${ARP_SYSTEM_ROOT}/src/front/tests/include/arp/front/testing/check_config.h
    )
    target_include_directories(arp_system_check PRIVATE
        ${ARP_SYSTEM_ROOT}/src/front/tests/include
        ${ARP_SYSTEM_ROOT}/src/front/tests/include/arp/front/testing
        ${ARP_SYSTEM_ROOT}/src/front/tests
        ${ARP_SYSTEM_ROOT}/src/protocol/tests
    )
    target_link_libraries(arp_system_check PRIVATE
        arp_launcher_engine
        arp_core
        arp_rtdb
        arp_db
        arp_protocol_sim_peer
        arp_protocol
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
