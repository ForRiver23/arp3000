cmake_minimum_required(VERSION 3.10)

# 本目录可单独配置。根工程以后用 add_subdirectory 引入时，不再重复建工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_realtime LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

add_library(arp_realtime STATIC
    column_spec.h
    column_spec.cpp
    memory_store.h
    memory_store.cpp
    realtime_table_model.h
    realtime_table_model.cpp
    binding_model.h
    binding_model.cpp
    point_check_model.h
    point_check_model.cpp
    realtime_page.h
    realtime_page.cpp
    realtime_self_check.h
    realtime_self_check.cpp
    src/live_data_source.cpp
    src/memory_manual_port.cpp
    src/live_refresh.h
    src/live_refresh.cpp
    src/point_catalog.h
    src/point_catalog.cpp
)

target_include_directories(arp_realtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_include_directories(arp_realtime PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_compile_options(arp_realtime PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_realtime PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_realtime PUBLIC Qt5::Widgets Qt5::Core arp_ui)
# 点表目录经 arp_config 从配置库装入，越限记录经 arp_db 读。
target_link_libraries(arp_realtime PRIVATE arp_rtdb arp_config arp_db)

add_executable(arp_realtime_demo
    demo/main.cpp
)
target_compile_options(arp_realtime_demo PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_realtime_demo PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_realtime_demo PRIVATE arp_realtime)

# --check 自己退出，不进入事件循环。
# 自检要量文字宽高。MSVC 上的离屏平台没有字库，量出的尺寸不可信，所以 Windows 上改用本机平台。
if(ARP_BUILD_TESTS)
    if(WIN32)
        set(ARP_REALTIME_CHECK_PLATFORM windows)
    else()
        set(ARP_REALTIME_CHECK_PLATFORM offscreen)
    endif()
    add_test(NAME realtime_check COMMAND arp_realtime_demo --check)
    set_tests_properties(realtime_check PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=${ARP_REALTIME_CHECK_PLATFORM}")
endif()

# 数据源自检：内存实现 + 实时库实现。实时库一侧由子进程 arp_rtdbmng 建段，本进程附着后写入、读回。
add_executable(arp_realtime_live_check tests/live_data_source_check.cpp)
target_compile_options(arp_realtime_live_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_realtime_live_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(arp_realtime_live_check PRIVATE arp_realtime arp_rtdb Qt5::Core)
add_dependencies(arp_realtime_live_check arp_rtdbmng)

if(ARP_BUILD_TESTS)
    add_test(NAME realtime_live COMMAND arp_realtime_live_check $<TARGET_FILE:arp_rtdbmng>)
    set_tests_properties(realtime_live PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# 窗口接真实数据路径：临时 SQLite 配置库（合成夹具）加 arp_rtdbmng 宿主，核对窗口里的值和品质。
if(ARP_BUILD_TESTS AND TARGET arp_db_sqlite)
    get_filename_component(ARP_REALTIME_SCHEMA
        "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_executable(arp_realtime_window_live_check tests/window_live_check.cpp)
    target_compile_options(arp_realtime_window_live_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    set_target_properties(arp_realtime_window_live_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(arp_realtime_window_live_check PRIVATE arp_realtime arp_rtdb arp_db Qt5::Widgets Qt5::Core)
    add_dependencies(arp_realtime_window_live_check arp_rtdbmng arp_db_sqlite)
    add_test(NAME realtime_window_live
        COMMAND arp_realtime_window_live_check
            $<TARGET_FILE:arp_db_sqlite>
            ${ARP_REALTIME_SCHEMA}
            ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql
            $<TARGET_FILE:arp_rtdbmng>)
    set_tests_properties(realtime_window_live PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
