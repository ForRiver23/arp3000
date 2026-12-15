# 独立顺控与 IEC 61850 保护定值区切换服务插件模块（对应 NS3000-S seqctrlserver）：
#   - arp_seqctrl_core：顺控核心数据结构、arp_calc 条件判据求值器、模拟预演与执行状态机；
#   - arp_seqctrl_io：数据库加载/校验/落盘（SeqStore）与运行时协调器（SeqRuntime）；
#   - arp_mod_seqctrl：按需启用的后台服务插件（bin/modules/arp_mod_seqctrl）。

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_seqctrl 只能从 qt/ 顶层配置构建。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Network)

add_library(arp_seqctrl_core STATIC
    include/arp/seqctrl/seq_types.h
    include/arp/seqctrl/condition_evaluator.h
    include/arp/seqctrl/seq_engine.h
    src/condition_evaluator.cpp
    src/seq_engine.cpp
)

target_include_directories(arp_seqctrl_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_seqctrl_core
    PUBLIC
        arp_calc
        arp_wf
        arp_rtdb
        arp_scada_run
        arp_core
        Qt5::Core
)

arp_target_defaults(arp_seqctrl_core EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_seqctrl_core
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

add_library(arp_seqctrl_io STATIC
    include/arp/seqctrl/seq_store.h
    include/arp/seqctrl/seq_runtime.h
    src/seq_store.cpp
    src/seq_runtime.cpp
)

target_include_directories(arp_seqctrl_io
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_seqctrl_io
    PUBLIC
        arp_seqctrl_core
        arp_db
        arp_operate_modify
        arp_wf
        arp_rtdb
        arp_scada_run
        arp_core
        arp_core_runtime
        Qt5::Core
        Qt5::Network
)

arp_target_defaults(arp_seqctrl_io EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_seqctrl_io
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

arp_add_service_plugin(arp_mod_seqctrl src/seq_main.cpp)
target_link_libraries(arp_mod_seqctrl
    PRIVATE
        arp_seqctrl_io
        arp_core
        arp_core_runtime
        Qt5::Core
        Qt5::Network
)
arp_target_defaults(arp_mod_seqctrl EXTRA_WARNINGS -Werror)
target_compile_definitions(arp_mod_seqctrl
    PRIVATE
        QT_NO_CAST_FROM_ASCII
        QT_NO_CAST_TO_ASCII
)

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    # 1. 纯内存核心状态机自检（Lua 条件求值、设备态识别、五防预演、SBO/双确认/延时/人工确认、
    #    保护定值区切换、ERROREXPID 异常中止自动撤选、超时故障）。
    add_executable(arp_seqctrl_engine_check tests/engine_check.cpp)
    target_link_libraries(arp_seqctrl_engine_check
        PRIVATE
            arp_seqctrl_core
            arp_core
            Qt5::Core
    )
    arp_target_defaults(arp_seqctrl_engine_check EXTRA_WARNINGS -Werror)
    target_compile_definitions(arp_seqctrl_engine_check
        PRIVATE
            QT_NO_CAST_FROM_ASCII
            QT_NO_CAST_TO_ASCII
    )
    add_test(NAME seqctrl_engine COMMAND arp_seqctrl_engine_check)
    set_tests_properties(seqctrl_engine PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 30)

    if(TARGET arp_db_sqlite)
        get_filename_component(ARP_SEQCTRL_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)

        # 2. 数据库持久化与静态校验自检（全量 140 表加载、SERVERNAME61850->IEDNAME 替换、
        #    HTRLYSETTINGLOG 单列推进 RELAYSETTINGID、HTVQCLOG 单列推进 VQCID）。
        add_executable(arp_seqctrl_store_check tests/store_check.cpp)
        target_link_libraries(arp_seqctrl_store_check
            PRIVATE
                arp_seqctrl_io
                arp_db
                arp_core
                arp_core_runtime
                Qt5::Core
        )
        add_dependencies(arp_seqctrl_store_check arp_db_sqlite)
        arp_target_defaults(arp_seqctrl_store_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_seqctrl_store_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME seqctrl_store
            COMMAND arp_seqctrl_store_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_SEQCTRL_SCHEMA})
        set_tests_properties(seqctrl_store PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 60)

        # 3. 多进程端到端集成自检（arp_mod_rtdbmng + arp_mod_scada + arp_mod_seqctrl + 真实 IEC 61850
        #    Iec61850ClientSession SGCB 切换返校 + 一体化五防 + 虚装置共存 + 异常中止 + 双机备机闭锁）。
        add_executable(arp_seqctrl_e2e_check tests/e2e_check.cpp)
        target_link_libraries(arp_seqctrl_e2e_check
            PRIVATE
                arp_seqctrl_io
                arp_protocol
                arp_db
                arp_rtdb
                arp_core
                arp_core_runtime
                Qt5::Core
                Qt5::Network
        )
        add_dependencies(arp_seqctrl_e2e_check
            arp_service
            arp_mod_rtdbmng
            arp_mod_scada
            arp_mod_seqctrl
            arp_db_sqlite)
        arp_target_defaults(arp_seqctrl_e2e_check EXTRA_WARNINGS -Werror)
        target_compile_definitions(arp_seqctrl_e2e_check
            PRIVATE
                QT_NO_CAST_FROM_ASCII
                QT_NO_CAST_TO_ASCII
        )
        add_test(NAME seqctrl_e2e
            COMMAND arp_seqctrl_e2e_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_SEQCTRL_SCHEMA}
                $<TARGET_FILE:arp_mod_rtdbmng>
                $<TARGET_FILE:arp_mod_scada>
                $<TARGET_FILE:arp_mod_seqctrl>)
        set_tests_properties(seqctrl_e2e PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 90)
    endif()
endif()
