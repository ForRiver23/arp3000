# 单独配置本目录时才声明工程。被上级 add_subdirectory 接入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(arp_report LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets PrintSupport)

function(arp_report_use_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
endfunction()

# 报表编辑与运行库。外观用 arp_ui 的共享调色板，零 QSS。
add_library(arp_report STATIC
    src/paged_render.cpp
    src/paged_render.h
    src/report_archive.cpp
    src/report_auto_printer.cpp
    src/report_cell.cpp
    src/db_values.cpp
    src/db_values.h
    src/report_document.cpp
    src/report_exporter.cpp
    src/report_formula_engine.cpp
    src/report_formula_sheet.cpp
    src/report_grid_model.cpp
    src/prefetch_backend.cpp
    src/prefetch_backend.h
    src/report_history_reader.cpp
    src/report_period.cpp
    src/report_printer.cpp
    src/report_page.cpp
    src/report_public.cpp
    src/report_repository.cpp
    src/report_run_engine.cpp
    src/report_signal_mapper.cpp
    src/signal_picker_dialog.cpp
    src/signal_picker_dialog.h
    include/arp/report/report_archive.h
    include/arp/report/report_auto_printer.h
    include/arp/report/report_cell.h
    include/arp/report/report_constants.h
    include/arp/report/report_document.h
    include/arp/report/report_exporter.h
    include/arp/report/report_formula_engine.h
    include/arp/report/report_formula_sheet.h
    include/arp/report/report_grid_model.h
    include/arp/report/report_history_reader.h
    include/arp/report/report_period.h
    include/arp/report/report_printer.h
    include/arp/report/report_page.h
    include/arp/report/report_public.h
    include/arp/report/report_repository.h
    include/arp/report/report_run_engine.h
    include/arp/report/report_schema.h
    include/arp/report/report_signal_mapper.h)
target_include_directories(arp_report PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
# report_schema.h 用 operate/hmi 的 report_types.h，所以 arp_operate_hmi 是公开依赖。
# 读历史用 hisstore 的查询层与关系库后端（只读），report_history_reader.h 用到它的聚合结构。
# 公式由 arp_calc（Lua 沙箱）执行，report_formula_engine.h 用到它的 Value。
target_link_libraries(arp_report PUBLIC arp_ui arp_db arp_operate_hmi arp_hisstore_core arp_calc
    Qt5::Core Qt5::Widgets Qt5::PrintSupport)
arp_report_use_cxx11(arp_report)

# 演示程序只在 ARP_BUILD_DEMOS 下编。
if(ARP_BUILD_DEMOS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_report_demo demo/report_demo_main.cpp)
    target_link_libraries(arp_report_demo PRIVATE arp_report arp_core arp_db Qt5::Core Qt5::Widgets)
    arp_report_use_cxx11(arp_report_demo)
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时注册；单独配置本目录时也注册。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()

    add_executable(arp_report_formula_check tests/formula_check.cpp)
    target_link_libraries(arp_report_formula_check PRIVATE arp_report arp_core Qt5::Core)
    arp_report_use_cxx11(arp_report_formula_check)
    add_test(NAME report_formula COMMAND arp_report_formula_check)

    # 存取自检：在临时目录建 SQLite 库，经 arp_db_sqlite 走 C ABI。
    get_filename_component(ARP_REPORT_SQLITE_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_executable(arp_report_store_check tests/store_check.cpp)
    target_link_libraries(arp_report_store_check PRIVATE arp_report arp_core arp_db Qt5::Core)
    arp_report_use_cxx11(arp_report_store_check)
    add_dependencies(arp_report_store_check arp_db_sqlite)
    add_test(NAME report_store
        COMMAND arp_report_store_check $<TARGET_FILE:arp_db_sqlite> ${ARP_REPORT_SQLITE_SCHEMA})

    # 运行自检：用 hisstore 的关系库后端写入已知曲线，再运行日报、月报、年报核对取数。
    add_executable(arp_report_run_check tests/run_check.cpp)
    target_link_libraries(arp_report_run_check PRIVATE arp_report arp_hisstore_core arp_core arp_db Qt5::Core)
    arp_report_use_cxx11(arp_report_run_check)
    add_dependencies(arp_report_run_check arp_db_sqlite)
    add_test(NAME report_run
        COMMAND arp_report_run_check $<TARGET_FILE:arp_db_sqlite> ${ARP_REPORT_SQLITE_SCHEMA})

    # 报表页自检：--check 走一遍新建、铺信号、保存、打开、运行、另存为、删除后自己退出。
    find_package(Qt5 REQUIRED COMPONENTS Test)
    add_executable(arp_report_page_check tests/page_check.cpp)
    target_include_directories(arp_report_page_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(arp_report_page_check PRIVATE arp_report arp_hisstore_core arp_ui arp_core arp_db
        Qt5::Widgets Qt5::Test)
    arp_report_use_cxx11(arp_report_page_check)
    add_dependencies(arp_report_page_check arp_db_sqlite)
    add_test(NAME report_page
        COMMAND arp_report_page_check --check $<TARGET_FILE:arp_db_sqlite> ${ARP_REPORT_SQLITE_SCHEMA})
    set_tests_properties(report_page PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # 导出与存档自检：PDF 要排字，Windows 上 offscreen 没有字库，用 windows 平台。
    add_executable(arp_report_export_check tests/export_check.cpp)
    target_link_libraries(arp_report_export_check PRIVATE arp_report arp_core arp_db Qt5::Gui)
    arp_report_use_cxx11(arp_report_export_check)
    add_dependencies(arp_report_export_check arp_db_sqlite)
    add_test(NAME report_export
        COMMAND arp_report_export_check $<TARGET_FILE:arp_db_sqlite> ${ARP_REPORT_SQLITE_SCHEMA})
    if(WIN32)
        set_tests_properties(report_export PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    else()
        set_tests_properties(report_export PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()

    # 打印与定时自动打印自检：打印都输出到 PDF，不用真实打印机。
    add_executable(arp_report_print_check tests/print_check.cpp)
    target_link_libraries(arp_report_print_check PRIVATE arp_report arp_hisstore_core arp_core arp_db
        Qt5::Widgets Qt5::PrintSupport)
    arp_report_use_cxx11(arp_report_print_check)
    add_dependencies(arp_report_print_check arp_db_sqlite)
    add_test(NAME report_print
        COMMAND arp_report_print_check $<TARGET_FILE:arp_db_sqlite> ${ARP_REPORT_SQLITE_SCHEMA})
    if(WIN32)
        set_tests_properties(report_print PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
    else()
        set_tests_properties(report_print PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
