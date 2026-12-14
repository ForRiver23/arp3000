# 实时数据与对点页 arp_realtime：六张运行监视表 + 调试期「对点」页签 + 实时库/内存数据源。
# 只能从 qt/ 顶层配置。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_realtime 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/realtime。")
endif()

set(CMAKE_AUTOMOC ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

add_library(arp_realtime SHARED
    include/arp/realtime/export.h
    include/arp/realtime/column_spec.h
    include/arp/realtime/debug_control_port.h
    include/arp/realtime/live_data_source.h
    include/arp/realtime/manual_port.h
    include/arp/realtime/memory_manual_port.h
    include/arp/realtime/memory_store.h
    include/arp/realtime/point_catalog_data.h
    include/arp/realtime/point_check_model.h
    include/arp/realtime/realtime.h
    include/arp/realtime/realtime_page.h
    include/arp/realtime/realtime_self_check.h
    include/arp/realtime/realtime_table_model.h
    src/binding_model.h
    src/binding_model.cpp
    src/column_spec.cpp
    src/memory_debug_control_port.cpp
    src/memory_store.cpp
    src/realtime_table_model.cpp
    src/point_check_model.cpp
    src/realtime_page.cpp
    src/realtime_self_check.cpp
    src/live_data_source.cpp
    src/memory_manual_port.cpp
    src/live_refresh.h
    src/live_refresh.cpp
    src/point_catalog.h
    src/point_catalog.cpp
)

target_include_directories(arp_realtime
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

arp_target_defaults(arp_realtime EXTRA_WARNINGS -Wpedantic)
arp_shared_export(arp_realtime ARP_REALTIME)
set_target_properties(arp_realtime PROPERTIES AUTOMOC ON)
target_link_libraries(arp_realtime PUBLIC Qt5::Widgets Qt5::Core arp_ui)
# 点表目录经 arp_config 从配置库装入，越限记录经 arp_db 读。
target_link_libraries(arp_realtime PRIVATE arp_rtdb arp_config arp_db)

# 演示程序只在 ARP_BUILD_DEMOS 下编，不再与自检耦合。
if(ARP_BUILD_DEMOS)
    add_executable(arp_realtime_demo demo/main.cpp)
    arp_target_defaults(arp_realtime_demo EXTRA_WARNINGS -Wpedantic)
    set_target_properties(arp_realtime_demo PROPERTIES AUTOMOC ON)
    target_link_libraries(arp_realtime_demo PRIVATE arp_realtime)
endif()

if(ARP_BUILD_TESTS)
    # 界面与表格自检：自己退出，不进入事件循环。
    # 自检要量文字宽高。MSVC 上的离屏平台没有字库，量出的尺寸不可信，所以 Windows 上改用本机平台。
    add_executable(arp_realtime_check tests/self_check_main.cpp)
    arp_target_defaults(arp_realtime_check EXTRA_WARNINGS -Wpedantic)
    target_link_libraries(arp_realtime_check PRIVATE arp_realtime)
    if(WIN32)
        set(ARP_REALTIME_CHECK_PLATFORM windows)
    else()
        set(ARP_REALTIME_CHECK_PLATFORM offscreen)
    endif()
    add_test(NAME realtime_check COMMAND arp_realtime_check)
    set_tests_properties(realtime_check PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=${ARP_REALTIME_CHECK_PLATFORM}")

    # 数据源自检：内存实现 + 实时库实现。实时库一侧由子进程 rtdbmng 插件建段，本进程附着后写入、读回。
    add_executable(arp_realtime_live_check tests/live_data_source_check.cpp)
    arp_target_defaults(arp_realtime_live_check EXTRA_WARNINGS -Wpedantic)
    target_link_libraries(arp_realtime_live_check PRIVATE arp_realtime arp_rtdb arp_core_runtime Qt5::Core)
    add_dependencies(arp_realtime_live_check arp_service arp_mod_rtdbmng)
    add_test(NAME realtime_live COMMAND arp_realtime_live_check $<TARGET_FILE:arp_mod_rtdbmng>)
    set_tests_properties(realtime_live PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 窗口接真实数据路径：临时 SQLite 配置库（合成夹具）加 rtdbmng 插件宿主，核对窗口里的值和品质。
    if(TARGET arp_db_sqlite)
        get_filename_component(ARP_REALTIME_SCHEMA
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
        add_executable(arp_realtime_window_live_check tests/window_live_check.cpp)
        arp_target_defaults(arp_realtime_window_live_check EXTRA_WARNINGS -Wpedantic)
        target_link_libraries(arp_realtime_window_live_check PRIVATE arp_realtime arp_rtdb arp_db arp_core_runtime Qt5::Widgets Qt5::Core)
        add_dependencies(arp_realtime_window_live_check arp_service arp_mod_rtdbmng arp_db_sqlite)
        add_test(NAME realtime_window_live
            COMMAND arp_realtime_window_live_check
                $<TARGET_FILE:arp_db_sqlite>
                ${ARP_REALTIME_SCHEMA}
                ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql
                $<TARGET_FILE:arp_mod_rtdbmng>)
        set_tests_properties(realtime_window_live PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
