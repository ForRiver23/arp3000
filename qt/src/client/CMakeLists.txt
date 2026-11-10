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

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

add_executable(arp_client
    src/main.cpp
    src/client_check.cpp
    src/run_window.cpp
    src/sld_view.cpp
    src/alarm_model.cpp
    src/alarm_window.cpp
    src/login_dialog.cpp
    src/palette.cpp
    src/process_status_source.cpp
    src/memory_user_directory.cpp
    src/alarm_feed.cpp
)

target_include_directories(arp_client PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_options(arp_client PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_client PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_client PRIVATE arp_canvas arp_realtime arp_launcher_engine arp_db arp_config Qt5::Widgets Qt5::Core)

# --check 在离屏平台下自己跑完并返回 0，不停在事件循环里。
if(ARP_BUILD_TESTS)
    add_test(NAME client_check COMMAND arp_client --check)
    set_tests_properties(client_check PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
