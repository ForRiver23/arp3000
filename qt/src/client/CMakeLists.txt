cmake_minimum_required(VERSION 3.10)

# 运行主程序 arp_client。只能作为 qt/ 顶层的子目录配置：它链的 arp_canvas、arp_realtime 都在树内，
# 所以这里不调用 project()，也不引入树外目录。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_client 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/client。")
endif()

if(NOT TARGET arp_canvas OR NOT TARGET arp_realtime)
    message(FATAL_ERROR "arp_client 需要先加载 arp_canvas 和 arp_realtime，请检查 qt/CMakeLists.txt 的加载顺序。")
endif()

set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core PrintSupport Network)

# 五防的客户端一侧：遥控确认对话框、操作票窗口、遥控通道（docs/ui/wf-client.md）。arp_wf 在顶层排在
# client 之后，这里按目标名链接，生成时才解析。
add_library(arp_client_wf STATIC
    src/control_channel.cpp
    src/control_channel.h
    src/control_dialog.cpp
    src/control_dialog.h
    src/duty_people.cpp
    src/duty_people.h
    src/place_sign_dialog.cpp
    src/place_sign_dialog.h
    src/remove_sign_dialog.cpp
    src/remove_sign_dialog.h
    src/sign_names.cpp
    src/sign_names.h
    src/ticket_print_dialog.cpp
    src/ticket_print_dialog.h
    src/ticket_window.cpp
    src/ticket_window.h
    src/wf_service.cpp
    src/wf_service.h
)
target_include_directories(arp_client_wf PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(arp_client_wf PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_client_wf PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
# 票面打印（ticket_print_dialog）用 Qt5::PrintSupport，取工作站本机 IP（control_channel）用 Qt5::Network。
target_link_libraries(arp_client_wf PUBLIC arp_wf arp_ui arp_rtdb Qt5::Widgets Qt5::PrintSupport Qt5::Network Qt5::Core)

add_executable(arp_client
    src/main.cpp
    src/client_check.cpp
    src/task_bar.cpp
    src/sld_view.cpp
    src/sld_signs.cpp
    src/element_card.cpp
    src/alarm_model.cpp
    src/alarm_window.cpp
    src/process_guard.cpp
    src/memory_user_directory.cpp
    src/alarm_feed.cpp
    src/alarm_sound.cpp
    src/alarm_settings_dialog.cpp
    src/manual_port.cpp
    src/port_names.cpp
    src/history_link.cpp
    src/picture_check.cpp
)

target_include_directories(arp_client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(arp_client PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_client PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_client PRIVATE arp_client_wf arp_canvas arp_realtime arp_launcher_engine arp_db arp_config arp_ui arp_operate_users arp_report arp_proto_page arp_history arp_trend arp_hisstore_query arp_soundplay_core arp_rtdb
    arp_operate_modify Qt5::Widgets Qt5::PrintSupport Qt5::Core)
arp_ui_app_icon(arp_client client)

# --check 在离屏平台下自己跑完并返回 0，不停在事件循环里。
if(ARP_BUILD_TESTS)
    add_test(NAME client_check COMMAND arp_client --check)
    set_tests_properties(client_check PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # 运行画面从配置库读：临时 SQLite 库里的合成画面（docs/ui/sld-runtime.md 第 8 节）。
    add_dependencies(arp_client arp_db_sqlite)
    add_test(NAME client_pictures COMMAND arp_client --pictures-check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)
    set_tests_properties(client_pictures PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # 1920x1080、2560x1440 各缩放下的版面检查（client_layout_*）。
    arp_ui_add_layout_tests(client arp_client)
endif()

# 告警流自检：临时 SQLite 库建好 schema 与告警合成夹具，DbAlarmFeed 对 SQLite 读一次并核对增量。
add_executable(arp_client_alarm_check tests/alarm_feed_check.cpp src/alarm_feed.cpp src/alarm_model.cpp)
target_include_directories(arp_client_alarm_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(arp_client_alarm_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_client_alarm_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_client_alarm_check PRIVATE arp_db arp_realtime Qt5::Widgets Qt5::Core)
add_dependencies(arp_client_alarm_check arp_db_sqlite)
if(ARP_BUILD_TESTS)
    add_test(NAME client_alarm COMMAND arp_client_alarm_check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/alarm_fixture.sql)
    set_tests_properties(client_alarm PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 告警分级自检：分类 → 级别、闪烁、响声次数、自动弹出的表；用记录的声音去处核对事故响到确认、
# 预告 3 遍、事故响着时来预告不打断、告知不响、静音；设置 ini 往返（临时目录）与设置窗；告警打印到 PDF。
if(ARP_BUILD_TESTS)
    add_executable(arp_client_sound_check tests/alarm_sound_check.cpp src/alarm_sound.cpp
        src/alarm_model.cpp src/alarm_window.cpp src/alarm_settings_dialog.cpp)
    target_include_directories(arp_client_sound_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_options(arp_client_sound_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    set_target_properties(arp_client_sound_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(arp_client_sound_check PRIVATE arp_ui arp_soundplay_core
        Qt5::Widgets Qt5::PrintSupport Qt5::Core)
    add_test(NAME client_sound COMMAND arp_client_sound_check)
    set_tests_properties(client_sound PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 报文监视的端口：临时 SQLite 库放合成的节点、板卡、端口和 61850 装置，核对从配置库读出的名称和挂法。
if(ARP_BUILD_TESTS)
    add_executable(arp_client_ports_check tests/port_names_check.cpp src/port_names.cpp)
    target_include_directories(arp_client_ports_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_options(arp_client_ports_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    set_target_properties(arp_client_ports_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(arp_client_ports_check PRIVATE arp_db arp_config arp_proto_page Qt5::Widgets Qt5::Core)
    add_dependencies(arp_client_ports_check arp_db_sqlite)
    add_test(NAME client_ports COMMAND arp_client_ports_check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)
    set_tests_properties(client_ports PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 五防客户端一侧的自检：临时 SQLite 库装合成五防配置，遥控确认对话框（一体化允许与禁止、人员核对、
# 没有五防、模拟五防机超时、读不回结果）和操作票（预演不通过不能执行、预演通过后执行、归档）；
# 起 arp_rtdbmng（实例名唯一）核对结论经实时库回到对话框和操作票。
if(ARP_BUILD_TESTS)
    # 主接线图的挂牌角标、信息卡和模拟预演联动一起核对：把运行画面的 SldView 也编进来。
    add_executable(arp_client_wf_check tests/wf_check.cpp src/sld_view.cpp src/sld_signs.cpp
        src/element_card.cpp)
    target_include_directories(arp_client_wf_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_options(arp_client_wf_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    set_target_properties(arp_client_wf_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(arp_client_wf_check PRIVATE arp_client_wf arp_wf arp_canvas arp_realtime arp_ui
        arp_db arp_core arp_core_runtime Qt5::Widgets Qt5::PrintSupport Qt5::Core)
    add_dependencies(arp_client_wf_check arp_service arp_db_sqlite arp_mod_rtdbmng)
    add_test(NAME client_wf COMMAND arp_client_wf_check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/wf_fixture.sql
        $<TARGET_FILE:arp_mod_rtdbmng>)
    set_tests_properties(client_wf PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
