cmake_minimum_required(VERSION 3.10)

# 图符库 arp_symbols：图元种类与目录、矢量绘制、画布显示策略。只能从 qt/ 顶层配置。
# 自检 arp_symbols_gallery_check 还要链 arp_canvas，它在本文件之后定义，CMake 在生成时解析。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_symbols 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/symbols。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets)

# 仅头文件目标：供只需要符号元数据表结构（arp/symbols/symbol_tables.h）的后台模块（如 arp_config）使用，
# 不必把 arp_ui、Qt5::Gui、Qt5::Widgets 拉进无界面后台库。
add_library(arp_symbols_headers INTERFACE)
target_include_directories(arp_symbols_headers INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_symbols_headers INTERFACE arp_model Qt5::Core)

add_library(arp_symbols SHARED
    include/arp/symbols/export.h
    src/symbol_kind_info.cpp
    src/symbol_renderer.cpp
    src/symbol_shape_context.cpp
    src/symbol_shapes_primary.cpp
    src/symbol_shapes_station.cpp
    src/symbol_shapes_monitor.cpp
    src/symbol_shapes_other.cpp
    src/symbol_shapes_marks.cpp
    src/symbol_shapes_network.cpp
    src/symbol_shapes_gauge.cpp
    src/seven_segment.cpp
    src/symbol_text.cpp
    src/symbol_catalog.cpp
    src/symbol_canvas_display.cpp
)

target_include_directories(arp_symbols PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_symbols PUBLIC arp_ui arp_model Qt5::Core Qt5::Gui Qt5::Widgets)
target_compile_options(arp_symbols PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_symbols PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
arp_shared_export(arp_symbols ARP_SYMBOLS)

# 自检：遍历全部种类与状态，断言图形非空、端子在包围盒内、合红分绿；带 --snap <目录> 时输出对照图。
if(ARP_BUILD_TESTS)
    add_executable(arp_symbols_gallery_check tests/symbols_gallery_check.cpp)
    target_link_libraries(arp_symbols_gallery_check PRIVATE arp_symbols arp_canvas arp_realtime)
    set_target_properties(arp_symbols_gallery_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME symbols_gallery COMMAND arp_symbols_gallery_check)
    # 双网、动态元件要比较画没画出名称和读数：Windows 的 offscreen 平台没有字库，用 windows 平台。
    if(WIN32)
        set_tests_properties(symbols_gallery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    else()
        set_tests_properties(symbols_gallery PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
