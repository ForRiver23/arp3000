cmake_minimum_required(VERSION 3.10)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_canvas LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_AUTOMOC ON)
    find_package(Qt5 REQUIRED COMPONENTS Core Widgets)
endif()

# 顶层已经 find_package(Qt5 Core) 时 Qt5_FOUND 为真，但还没有 Qt5::Widgets。
if(NOT TARGET Qt5::Widgets)
    find_package(Qt5 REQUIRED COMPONENTS Core Widgets)
endif()

if(NOT CMAKE_CXX_STANDARD)
    set(CMAKE_CXX_STANDARD 11)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

if(NOT CMAKE_AUTOMOC)
    set(CMAKE_AUTOMOC ON)
endif()

set(ARP_CANVAS_HEADERS
    include/arp/canvas/picture_records.h
    include/arp/canvas/signal_point_records.h
    include/arp/canvas/point_binding.h
    include/arp/canvas/canvas_scene_data.h
    include/arp/canvas/canvas_document.h
    include/arp/canvas/mock_canvas_data.h
    include/arp/canvas/layer_list_model.h
    include/arp/canvas/point_bind_panel.h
    include/arp/canvas/wiring_scene.h
    include/arp/canvas/name_label_item.h
    include/arp/canvas/element_info.h
    include/arp/canvas/sign_badge_item.h
    include/arp/canvas/wiring_canvas_view.h
    include/arp/canvas/wiring_canvas_widget.h
    include/arp/canvas/canvas_window.h
    include/arp/canvas/canvas_db_session.h
    include/arp/canvas/canvas_save_service.h
    include/arp/canvas/canvas_i18n.h
    include/arp/canvas/cfg_equip_records.h
    include/arp/canvas/chart_schema_records.h
    include/arp/canvas/chart_data_service.h
    include/arp/canvas/chart_history_loader.h
    include/arp/canvas/chart_style.h
    include/arp/canvas/chart_painter.h
    include/arp/canvas/table_style.h
    include/arp/canvas/table_painter.h
    include/arp/canvas/control_action.h
    include/arp/canvas/shape_item.h
    include/arp/canvas/element_geometry.h
    include/arp/canvas/measure_color.h
    include/arp/canvas/unit_text.h
    include/arp/canvas/line_attach.h
    include/arp/canvas/chart_bind_panel.h
    include/arp/canvas/equip_point_catalog.h
    include/arp/canvas/same_model_copy_service.h
    include/arp/canvas/same_model_copy_panel.h
    include/arp/canvas/symbol_policy_records.h
    include/arp/canvas/element_decision.h
    include/arp/canvas/decision_policy_codec.h
    include/arp/canvas/decision_signal_panel.h
    include/arp/canvas/decision_appearance.h
    include/arp/canvas/symbol_canvas_display_link.h
    include/arp/canvas/sld_decision.h
    include/arp/canvas/sld_binding.h
    include/arp/canvas/sld_refresher.h
    include/arp/canvas/scene_edit.h
    include/arp/canvas/scene_edit_command.h
    include/arp/canvas/scene_editor.h
    include/arp/canvas/scene_association.h
    include/arp/canvas/analog_text.h
    include/arp/canvas/voltage_inference.h
    include/arp/canvas/picture_store.h
)

set(ARP_CANVAS_SOURCES
    src/canvas_scene_data.cpp
    src/canvas_document.cpp
    src/signal_point_records.cpp
    src/mock_canvas_data.cpp
    src/sample_layout.cpp
    src/layer_list_model.cpp
    src/point_bind_panel.cpp
    src/wiring_scene.cpp
    src/name_label_item.cpp
    src/element_info.cpp
    src/sign_badge_item.cpp
    src/wiring_route.cpp
    src/wiring_canvas_view.cpp
    src/wiring_canvas_widget.cpp
    src/canvas_window.cpp
    src/canvas_db_session.cpp
    src/canvas_save_service.cpp
    src/equip_point_catalog.cpp
    src/chart_data_service.cpp
    src/chart_history_loader.cpp
    src/chart_style.cpp
    src/chart_painter.cpp
    src/table_style.cpp
    src/table_painter.cpp
    src/control_action.cpp
    src/shape_item.cpp
    src/element_geometry.cpp
    src/measure_color.cpp
    src/unit_text.cpp
    src/line_attach.cpp
    src/chart_bind_panel.cpp
    src/same_model_copy_service.cpp
    src/same_model_copy_panel.cpp
    src/decision_policy_codec.cpp
    src/decision_signal_panel.cpp
    src/decision_appearance.cpp
    src/sld_decision.cpp
    src/sld_binding.cpp
    src/sld_refresher.cpp
    src/runtime_catalog_loader.cpp
    src/picture_store.cpp
    src/scene_edit.cpp
    src/scene_edit_command.cpp
    src/scene_editor.cpp
    src/scene_association.cpp
    src/analog_text.cpp
    src/voltage_inference.cpp
)

add_library(arp_canvas SHARED
    include/arp/canvas/export.h
    ${ARP_CANVAS_HEADERS}
    ${ARP_CANVAS_SOURCES}
)

target_include_directories(arp_canvas
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 图元形状、端子与颜色来自 arp_symbols 和 arp_ui，画布只负责摆放、连线和选择。
target_link_libraries(arp_canvas
    PUBLIC Qt5::Core Qt5::Widgets arp_symbols
    PRIVATE arp_hisstore_query arp_realtime arp_config
)

target_compile_options(arp_canvas PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
arp_shared_export(arp_canvas ARP_CANVAS)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_canvas_demo demo/main.cpp)
    target_link_libraries(arp_canvas_demo PRIVATE arp_canvas)
endif()

# 运行画面自检：决策真值表、REMARK 往返、刷新器（含子进程 arp_rtdbmng 写值）、2000 点耗时、
# 3000 图元场景的建图、整屏变状态和闪烁耗时。
add_executable(arp_canvas_runtime_check tests/runtime_check.cpp)
target_compile_options(arp_canvas_runtime_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_canvas_runtime_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_canvas_runtime_check PRIVATE arp_canvas arp_hisstore_query arp_realtime arp_rtdb arp_core_runtime Qt5::Widgets Qt5::Core)
add_dependencies(arp_canvas_runtime_check arp_service arp_mod_rtdbmng)
if(ARP_BUILD_TESTS)
    add_test(NAME canvas_runtime COMMAND arp_canvas_runtime_check $<TARGET_FILE:arp_mod_rtdbmng>)
    # 3000 图元建图的耗时上限按真实平台定。Windows 的 offscreen 没有字库，每个文字图元都要退回去找字体，
    # CI 上建图要 1 秒多（Linux 上几十毫秒），所以 Windows 用 windows 平台（CLAUDE.md「自检注册」）。
    if(WIN32)
        set_tests_properties(canvas_runtime PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    else()
        set_tests_properties(canvas_runtime PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()

# 画布编辑命令层自检：每个命令执行、撤销、重做后逐项回到期望状态；关联检查逐项发现问题。
add_executable(arp_canvas_editor_check tests/editor_check.cpp)
target_compile_options(arp_canvas_editor_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_canvas_editor_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_canvas_editor_check PRIVATE arp_canvas Qt5::Core)
if(ARP_BUILD_TESTS)
    add_test(NAME canvas_editor COMMAND arp_canvas_editor_check)
    set_tests_properties(canvas_editor PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 样例站自检：临时 SQLite 库（建库脚本加合成夹具）→ 运行目录 → 样例站绑定 → 子进程 arp_rtdbmng 写值 → 刷新器。
add_executable(arp_canvas_station_check tests/station_check.cpp)
target_compile_options(arp_canvas_station_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_canvas_station_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_canvas_station_check PRIVATE arp_canvas arp_realtime arp_rtdb arp_config arp_db arp_core_runtime Qt5::Core)
add_dependencies(arp_canvas_station_check arp_service arp_mod_rtdbmng arp_db_sqlite)
if(ARP_BUILD_TESTS)
    add_test(NAME canvas_station COMMAND arp_canvas_station_check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/station_fixture.sql
        $<TARGET_FILE:arp_mod_rtdbmng>)
    set_tests_properties(canvas_station PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 组态工具的图形组态分区：导航四个页签和画面编辑页。由 arp_studio 链接，运行程序 arp_client 不带它。
# arp_studio_core 在顶层排在 canvas 之后，这里按目标名链接，生成时才解析。
add_library(arp_canvas_studio SHARED
    studio/include/arp/canvas/studio_export.h
    studio/include/arp/canvas/register_studio.h
    studio/src/editor_scene.h
    studio/src/editor_scene.cpp
    studio/src/editor_view.h
    studio/src/editor_view.cpp
    studio/src/panel_dialog.h
    studio/src/panel_dialog.cpp
    studio/src/element_profile.h
    studio/src/element_profile.cpp
    studio/src/element_dialog.h
    studio/src/element_dialog.cpp
    studio/src/equip_picker.h
    studio/src/equip_picker.cpp
    studio/src/chart_config_panel.h
    studio/src/chart_config_panel.cpp
    studio/src/table_config_panel.h
    studio/src/table_config_panel.cpp
    studio/src/color_swatch.h
    studio/src/color_swatch.cpp
    studio/src/format_bar.cpp
    studio/src/label_dialog.h
    studio/src/label_dialog.cpp
    studio/src/signal_picker.h
    studio/src/signal_picker.cpp
    studio/src/symbol_palette.h
    studio/src/symbol_palette.cpp
    studio/src/template_palette.h
    studio/src/template_palette.cpp
    studio/src/graphics_section.h
    studio/src/graphics_section.cpp
    studio/include/arp/canvas/picture_page.h
    studio/src/picture_page.cpp
    studio/src/picture_panels.h
    studio/src/picture_panels.cpp
    studio/include/arp/canvas/picture_repository.h
    studio/src/picture_repository.cpp
    studio/include/arp/canvas/template_repository.h
    studio/src/template_repository.cpp
    studio/src/store_point_catalog.h
    studio/src/store_point_catalog.cpp
)
target_include_directories(arp_canvas_studio
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/studio/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/studio/src
)
target_link_libraries(arp_canvas_studio PUBLIC arp_canvas arp_studio_core arp_realtime arp_symbols arp_ui arp_db arp_operate_modify
    Qt5::Widgets Qt5::Core)
target_compile_options(arp_canvas_studio PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_canvas_studio PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
arp_shared_export(arp_canvas_studio ARP_CANVAS_STUDIO)

# 图元库预览带颜色：黑底、一次设备按所选电压等级着色、别的图元不着色、母线厚度、拖出的数据带电压等级。
add_executable(arp_canvas_palette_check tests/palette_check.cpp)
target_include_directories(arp_canvas_palette_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/studio/src)
target_compile_options(arp_canvas_palette_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_canvas_palette_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_canvas_palette_check PRIVATE arp_canvas_studio arp_canvas arp_core Qt5::Widgets Qt5::Core)
if(ARP_BUILD_TESTS)
    add_test(NAME canvas_palette COMMAND arp_canvas_palette_check)
    set_tests_properties(canvas_palette PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 图元电压等级自动识别：名称解析、按接线传播（遇变压器为止）、按位置、手工优先、冲突、撤销；组态工具里
# 从临时 SQLite 库取设备电压、属性窗的「自动（按接线）」、关联检查、库里改了电压后重新识别。
add_executable(arp_canvas_voltage_check tests/voltage_check.cpp)
target_include_directories(arp_canvas_voltage_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/studio/src)
target_compile_options(arp_canvas_voltage_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_canvas_voltage_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_canvas_voltage_check PRIVATE arp_canvas_studio arp_canvas arp_db arp_core
    Qt5::Widgets Qt5::Core)
add_dependencies(arp_canvas_voltage_check arp_db_sqlite)
if(ARP_BUILD_TESTS)
    add_test(NAME canvas_voltage COMMAND arp_canvas_voltage_check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)
    set_tests_properties(canvas_voltage PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 编辑画布残影自检：拖动图元和基本图形、框选、控制点拉伸、母线拉长、连线、方向键、滚动之后，
# 比较局部重画与整幅重画的像素。小数缩放下重画区的边落在设备像素中间，各缩放比都跑一遍。
add_executable(arp_canvas_repaint_check tests/repaint_check.cpp)
target_include_directories(arp_canvas_repaint_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/studio/src)
target_compile_options(arp_canvas_repaint_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
set_target_properties(arp_canvas_repaint_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_canvas_repaint_check PRIVATE arp_canvas_studio arp_canvas arp_core Qt5::Widgets Qt5::Core)
if(ARP_BUILD_TESTS)
    foreach(scale 100 125 150 175)
        math(EXPR whole "${scale} / 100")
        math(EXPR part "${scale} % 100")
        add_test(NAME canvas_repaint_${scale} COMMAND arp_canvas_repaint_check)
        set_tests_properties(canvas_repaint_${scale} PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=${whole}.${part}")
    endforeach()
endif()
