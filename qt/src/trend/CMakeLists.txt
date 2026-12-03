# 曲线查询窗口（docs/ui/curve-query.md）：选点树与历史查询共用（arp_history），读 hisstore 的历史数据，
# 实时滚动取 arp_realtime 的断面。客户端的工具窗。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_trend 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/trend。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets PrintSupport Test)

add_library(arp_trend STATIC
    include/arp/trend/curve_geometry.h
    include/arp/trend/trend_curve.h
    include/arp/trend/trend_plot.h
    include/arp/trend/trend_window.h
    src/curve_geometry.cpp
    src/trend_curve.cpp
    src/trend_plot.cpp
    src/trend_window.cpp
)
target_include_directories(arp_trend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_trend PUBLIC arp_history arp_ui arp_db arp_hisstore_query arp_realtime
    Qt5::Widgets Qt5::PrintSupport Qt5::Gui Qt5::Core)
arp_target_defaults(arp_trend EXTRA_WARNINGS -Wpedantic)
set_target_properties(arp_trend PROPERTIES
    AUTOMOC ON
)

# 自检：hisstore 的内存后端写已知曲线（无效区间、秒级与分钟级、遥脉回零、昨日），内存断面给实时滚动。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_trend_check tests/trend_check.cpp)
    target_link_libraries(arp_trend_check PRIVATE arp_trend arp_history arp_ui arp_hisstore_query
        arp_realtime Qt5::Widgets Qt5::Test Qt5::Core)
    arp_target_defaults(arp_trend_check)
    set_target_properties(arp_trend_check PROPERTIES
        AUTOMOC ON
    )
    add_test(NAME trend COMMAND arp_trend_check --check)
    set_tests_properties(trend PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    # 性能：8 条分钟曲线 31 天，画的点数按像素列收窄，重画和鼠标移动不卡（docs/ui/curve-query.md 第 10 节）。
    add_test(NAME trend_perf COMMAND arp_trend_check --perf-check)
    set_tests_properties(trend_perf PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(COMMAND arp_ui_add_layout_tests)
        arp_ui_add_layout_tests(trend arp_trend_check)
    endif()
endif()
