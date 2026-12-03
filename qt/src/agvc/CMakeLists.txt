# 场站 AGVC（AGC / AVC / 一次调频）自动闭环控制独立服务插件模块：
#   - arp_agvc_core：纯内存控制算法引擎、加密二进制策略包（ARPCTL2\0）编解码、静态校验与仿真模型；
#   - arp_agvc_io：数据库持久化（AgvcStore）与实时库运行时协调器（AgvcRuntime）；
#   - arp_mod_agvc：按需启用的后台服务插件（bin/modules/arp_mod_agvc）。

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_agvc 只能从 qt/ 顶层配置构建。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

add_library(arp_agvc_core STATIC
    include/arp/agvc/agvc_types.h
    include/arp/agvc/agvc_package.h
    include/arp/agvc/agvc_engine.h
    include/arp/agvc/plant_simulator.h
    src/agvc_package.cpp
    src/agvc_engine.cpp
    src/plant_simulator.cpp
)

target_include_directories(arp_agvc_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_agvc_core
    PUBLIC
        arp_core_runtime
        arp_rtdb
        arp_scada_run
        Qt5::Core
)

arp_target_defaults(arp_agvc_core EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_agvc_core
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

add_library(arp_agvc_io STATIC
    include/arp/agvc/agvc_store.h
    include/arp/agvc/agvc_runtime.h
    src/agvc_store.cpp
    src/agvc_runtime.cpp
)

target_include_directories(arp_agvc_io
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_agvc_io
    PUBLIC
        arp_agvc_core
        arp_db
        arp_operate_modify
        arp_rtdb
        arp_scada_run
        arp_core_runtime
        Qt5::Core
)

arp_target_defaults(arp_agvc_io EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_agvc_io
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

arp_add_service_plugin(arp_mod_agvc src/agvc_main.cpp)
target_link_libraries(arp_mod_agvc
    PRIVATE
        arp_agvc_io
        arp_core
        arp_core_runtime
        Qt5::Core
)
arp_target_defaults(arp_mod_agvc EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_mod_agvc
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # 1. 纯内存算法引擎自检（AGC 分配、AVC 两层协调、P/Q 圆仲裁、PFR 双模、四级安全闭锁、虚装置裁决）。
    add_executable(arp_agvc_engine_check tests/engine_check.cpp)
    target_link_libraries(arp_agvc_engine_check
        PRIVATE
            arp_agvc_core
            arp_core
            Qt5::Core
    )
    arp_target_defaults(arp_agvc_engine_check EXTRA_WARNINGS -Werror)
    target_compile_definitions(arp_agvc_engine_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    add_test(NAME agvc_engine COMMAND arp_agvc_engine_check)
    set_tests_properties(agvc_engine PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    if(TARGET arp_db_sqlite)
        get_filename_component(ARP_AGVC_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)

        # 2. 加密二进制策略包编解码/防篡改/静态校验 + SQLite 发布/冷启动快照/HTVQCLOG 单列序号自检。
        add_executable(arp_agvc_package_check tests/package_check.cpp)
        target_link_libraries(arp_agvc_package_check
            PRIVATE
                arp_agvc_io
                arp_db
                arp_core
                arp_core_runtime
                Qt5::Core
        )
        add_dependencies(arp_agvc_package_check arp_db_sqlite)
        arp_target_defaults(arp_agvc_package_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_agvc_package_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME agvc_package
            COMMAND arp_agvc_package_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_AGVC_SCHEMA})
        set_tests_properties(agvc_package PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 60)

        # 3. 完整闭环仿真自检（PlantSimulator + 实时库 + SQLite + 挂牌门铃 + 调试零发令 +
        #    虚装置 ACTCON+/ACTCON- + 热重载无扰 + 主备跟踪/升主 CRC 联锁 + arp_mod_agvc 进程拉起）。
        add_executable(arp_agvc_loop_check tests/loop_check.cpp)
        target_link_libraries(arp_agvc_loop_check
            PRIVATE
                arp_agvc_io
                arp_db
                arp_rtdb
                arp_core
                arp_core_runtime
                Qt5::Core
        )
        add_dependencies(arp_agvc_loop_check
            arp_service
            arp_mod_rtdbmng
            arp_mod_agvc
            arp_db_sqlite)
        arp_target_defaults(arp_agvc_loop_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_agvc_loop_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME agvc_loop
            COMMAND arp_agvc_loop_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_AGVC_SCHEMA}
                $<TARGET_FILE:arp_mod_rtdbmng>
                $<TARGET_FILE:arp_mod_agvc>)
        set_tests_properties(agvc_loop PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 90)
    endif()
endif()

# 组态工具的「AGVC 控制组态」分区（arp_agvc_studio），由 arp_studio 链接。
if(TARGET arp_studio_core)
    add_library(arp_agvc_studio SHARED
        studio/include/arp/agvc/studio_export.h
        studio/include/arp/agvc/register_studio.h
        studio/src/agvc_section.cpp
    )
    target_include_directories(arp_agvc_studio
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/studio/include>
    )
    target_link_libraries(arp_agvc_studio
        PUBLIC
            arp_studio_core
            arp_agvc_io
            arp_ui
            Qt5::Widgets
            Qt5::Core
    )
    arp_target_defaults(arp_agvc_studio EXTRA_WARNINGS -Werror)
    arp_shared_export(arp_agvc_studio ARP_AGVC_STUDIO)
    target_compile_definitions(arp_agvc_studio
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )

    if(ARP_BUILD_TESTS AND TARGET arp_db_sqlite)
        get_filename_component(ARP_AGVC_STUDIO_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
        add_executable(arp_agvc_studio_check tests/studio_check.cpp)
        target_link_libraries(arp_agvc_studio_check
            PRIVATE
                arp_agvc_studio
                arp_agvc_io
                arp_studio_core
                arp_db
                arp_rtdb
                arp_core
                Qt5::Widgets
                Qt5::Core
        )
        add_dependencies(arp_agvc_studio_check arp_db_sqlite)
        arp_target_defaults(arp_agvc_studio_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_agvc_studio_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME agvc_studio
            COMMAND arp_agvc_studio_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_AGVC_STUDIO_SCHEMA})
        if(WIN32)
            set_tests_properties(agvc_studio PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=windows"
                TIMEOUT 60)
        else()
            set_tests_properties(agvc_studio PROPERTIES
                ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
                TIMEOUT 60)
        endif()
    endif()
endif()
