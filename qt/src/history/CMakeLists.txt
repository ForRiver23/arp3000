# 历史数据查询窗口（docs/ui/history-query.md）：采样值和事件两页，客户端的工具窗。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(arp_history LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets PrintSupport Test)

add_library(arp_history STATIC
    include/arp/history/event_page.h
    include/arp/history/event_query.h
    include/arp/history/history_limits.h
    include/arp/history/history_text.h
    include/arp/history/history_window.h
    include/arp/history/point_tree.h
    include/arp/history/range_bar.h
    include/arp/history/registrations.h
    include/arp/history/sample_data.h
    include/arp/history/sample_page.h
    include/arp/history/sql_dialect.h
    include/arp/history/table_output.h
    src/event_page.cpp
    src/event_query.cpp
    src/history_window.cpp
    src/point_tree.cpp
    src/range_bar.cpp
    src/registrations.cpp
    src/sample_data.cpp
    src/sample_page.cpp
    src/sql_dialect.cpp
    src/table_output.cpp
)
target_include_directories(arp_history PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_history PUBLIC arp_ui arp_db arp_hisstore_core
    Qt5::Widgets Qt5::PrintSupport Qt5::Gui Qt5::Core)
set_target_properties(arp_history PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_compile_options(arp_history PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")

# 自检：临时 SQLite 库装建库脚本和合成夹具，经 hisstore 的关系库后端写已知曲线，核对两页；
# 版面检查不接库（两页都写明没有接入数据库）。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_history_check tests/history_check.cpp)
    target_link_libraries(arp_history_check PRIVATE arp_history arp_ui arp_db arp_hisstore_core
        Qt5::Widgets Qt5::Test Qt5::Core)
    set_target_properties(arp_history_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
        AUTOMOC ON
    )
    target_compile_options(arp_history_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
    add_dependencies(arp_history_check arp_db_sqlite)
    add_test(NAME history COMMAND arp_history_check --check
        $<TARGET_FILE:arp_db_sqlite>
        ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/history_fixture.sql)
    set_tests_properties(history PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(COMMAND arp_ui_add_layout_tests)
        arp_ui_add_layout_tests(history arp_history_check)
    endif()
endif()
