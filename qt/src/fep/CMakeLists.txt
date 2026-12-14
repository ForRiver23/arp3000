# 分离式前置机架构（F1）：
#   - arp_fep_core：双网线协议、本机管理通道、中心汇聚服务（HubService）与前置无库桥接服务（LinkService）；
#   - arp_mod_fep_hub：中心服务器侧多前置双网汇聚服务插件；
#   - arp_mod_fep_link：前置机侧无数据库双网桥接服务插件；
#   - arp_fep_deploy：离线打包/校验/显式人工下发与一键回滚命令行工具；
#   - arp_fep_view：前置机本地无数据库轻量监视界面（实时数据 + 报文监视 + 前置状态与控制审计）。

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_fep 只能从 qt/ 顶层配置构建。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network Widgets)

add_library(arp_fep_core STATIC
    include/arp/fep/wire_protocol.h
    include/arp/fep/hub_control.h
    include/arp/fep/hub_service.h
    include/arp/fep/link_status.h
    include/arp/fep/link_service.h
    src/wire_protocol.cpp
    src/hub_control.cpp
    src/hub_service.cpp
    src/link_status.cpp
    src/link_service.cpp
)

target_include_directories(arp_fep_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_fep_core
    PUBLIC
        arp_front_io
        arp_rtdb
        arp_core
        Qt5::Core
        Qt5::Network
)

arp_target_defaults(arp_fep_core EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_fep_core
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 中心服务器侧多前置双网汇聚服务插件（bin/modules/arp_mod_fep_hub）。
arp_add_service_plugin(arp_mod_fep_hub src/hub_main.cpp)
target_link_libraries(arp_mod_fep_hub PRIVATE arp_fep_core arp_core Qt5::Core Qt5::Network)
arp_target_defaults(arp_mod_fep_hub EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_mod_fep_hub
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 前置机侧无库双网桥接服务插件（bin/modules/arp_mod_fep_link）。
arp_add_service_plugin(arp_mod_fep_link src/link_main.cpp)
target_link_libraries(arp_mod_fep_link PRIVATE arp_fep_core arp_core Qt5::Core Qt5::Network)
arp_target_defaults(arp_mod_fep_link EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_mod_fep_link
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 中心侧配置包离线导出/校验/显式下发/回滚工具（bin/arp_fep_deploy）。
add_executable(arp_fep_deploy src/deploy_main.cpp)
target_link_libraries(arp_fep_deploy PRIVATE arp_fep_core arp_front_io arp_core Qt5::Core Qt5::Network)
arp_target_defaults(arp_fep_deploy EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_fep_deploy
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

# 前置机本地无数据库轻量监视界面（bin/arp_fep_view）。
add_executable(arp_fep_view
    src/view_window.h
    src/view_window.cpp
    src/view_main.cpp
)
target_include_directories(arp_fep_view PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(arp_fep_view
    PRIVATE
        arp_fep_core
        arp_front_io
        arp_realtime
        arp_proto_page
        arp_proto_debug
        arp_rtdb
        arp_ui
        arp_core
        Qt5::Widgets
        Qt5::Network
        Qt5::Core
)
arp_target_defaults(arp_fep_view EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_fep_view
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # 1. 前置轻量无库界面功能自检与版面自检。
    if(WIN32)
        set(ARP_FEP_VIEW_CHECK_PLATFORM windows)
    else()
        set(ARP_FEP_VIEW_CHECK_PLATFORM offscreen)
    endif()
    add_test(NAME fep_view COMMAND arp_fep_view --check)
    set_tests_properties(fep_view PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=${ARP_FEP_VIEW_CHECK_PLATFORM}")
    add_test(NAME fep_view_layout COMMAND arp_fep_view --layout-check 1920x1080)
    set_tests_properties(fep_view_layout PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=${ARP_FEP_VIEW_CHECK_PLATFORM}")

    # 2. 前置压缩配置包导出/节点隔离/篡改拒绝/原子回滚 + 无库实时库建段自检。
    if(TARGET arp_db_sqlite)
        get_filename_component(ARP_FEP_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)

        add_executable(arp_fep_bundle_check tests/bundle_check.cpp)
        target_link_libraries(arp_fep_bundle_check
            PRIVATE
                arp_fep_core
                arp_front_io
                arp_db
                arp_rtdb
                arp_core
                arp_core_runtime
                Qt5::Core
        )
        add_dependencies(arp_fep_bundle_check arp_service arp_mod_rtdbmng arp_db_sqlite)
        arp_target_defaults(arp_fep_bundle_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_fep_bundle_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME fep_bundle
            COMMAND arp_fep_bundle_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_FEP_SCHEMA}
                $<TARGET_FILE:arp_mod_rtdbmng>)
        set_tests_properties(fep_bundle PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 60)

        # 3. 完整分离前置多进程端到端自检（双网 A/B + 遥测/遥信 + Lane M/A + 调度转发溯源 +
        #    显式人工下发/一键回滚 + 改库不自动下发 + 单网断链无缝容灾）。
        add_executable(arp_fep_bridge_check tests/bridge_check.cpp)
        target_link_libraries(arp_fep_bridge_check
            PRIVATE
                arp_fep_core
                arp_front_io
                arp_db
                arp_rtdb
                arp_scada_run
                arp_core
                arp_core_runtime
                Qt5::Core
                Qt5::Network
        )
        add_dependencies(arp_fep_bridge_check
            arp_service
            arp_mod_rtdbmng
            arp_mod_front
            arp_mod_fep_hub
            arp_mod_fep_link
            arp_db_sqlite)
        arp_target_defaults(arp_fep_bridge_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_fep_bridge_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME fep_bridge
            COMMAND arp_fep_bridge_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_FEP_SCHEMA}
                $<TARGET_FILE:arp_mod_rtdbmng>
                $<TARGET_FILE:arp_mod_front>
                $<TARGET_FILE:arp_mod_fep_hub>
                $<TARGET_FILE:arp_mod_fep_link>)
        set_tests_properties(fep_bridge PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 90)
    endif()
endif()
