# 报文监视页。被上层 add_subdirectory 引入时不再声明嵌套工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.16)
  project(arp_proto_page LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

set(_arp_proto_page_sources
  include/arp/proto_page/aligned_record.h
  include/arp/proto_page/demo_seed_data.h
  include/arp/proto_page/monitor_filter_bar.h
  include/arp/proto_page/monitor_port_tree.h
  include/arp/proto_page/monitor_record_detail.h
  include/arp/proto_page/monitor_record_file.h
  include/arp/proto_page/monitor_table_model.h
  include/arp/proto_page/monitor_view_filter.h
  include/arp/proto_page/port_directory.h
  include/arp/proto_page/proto_monitor_page.h
  include/arp/proto_page/proto_page.h
  include/arp/proto_page/proto_page_ui.h
  include/arp/proto_page/record_bridge.h
  include/arp/proto_page/record_field_parser.h
  src/aligned_record.cpp
  src/demo_seed_data.cpp
  src/monitor_filter_bar.cpp
  src/monitor_port_tree.cpp
  src/monitor_record_detail.cpp
  src/monitor_record_file.cpp
  src/monitor_table_model.cpp
  src/monitor_view_filter.cpp
  src/port_directory.cpp
  src/proto_monitor_page.cpp
  src/proto_page_ui.cpp
  src/record_bridge.cpp
  src/record_field_parser.cpp
)

add_library(arp_proto_page STATIC ${_arp_proto_page_sources})

target_include_directories(arp_proto_page PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(arp_proto_page PUBLIC arp_ui Qt5::Widgets Qt5::Core)

set_target_properties(arp_proto_page PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)

target_compile_definitions(arp_proto_page PRIVATE
  QT_NO_CAST_FROM_ASCII
  QT_NO_CAST_TO_ASCII
)

# 记录类型和监视通道都来自 arp_proto_debug。单独配置本目录时把旁边的 proto_debug 一起编进来。
if(NOT TARGET arp_proto_debug)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../proto_debug" arp_proto_debug_ephemeral)
endif()
target_link_libraries(arp_proto_page PUBLIC arp_proto_debug)

if(MSVC)
  target_compile_options(arp_proto_page PRIVATE /W4)
else()
  target_compile_options(arp_proto_page PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
endif()

if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_executable(arp_proto_page_check tests/proto_page_check.cpp)
  target_link_libraries(arp_proto_page_check PRIVATE arp_proto_page arp_ui Qt5::Widgets)
  set_target_properties(arp_proto_page_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  target_compile_options(arp_proto_page_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  add_test(NAME proto_page_check COMMAND arp_proto_page_check --check)
  # 自检量文字宽度：Windows 上 offscreen 没有字库，用 windows 平台（窗口不上屏）。
  if(WIN32)
    set_tests_properties(proto_page_check PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
  else()
    set_tests_properties(proto_page_check PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
  if(COMMAND arp_ui_add_layout_tests)
    arp_ui_add_layout_tests(proto_page arp_proto_page_check)
  endif()
endif()

# 演示程序只在 ARP_BUILD_DEMOS 下编。
if(ARP_BUILD_DEMOS)
  enable_testing()
  add_executable(arp_proto_page_demo demo/demo_main.cpp)
  target_link_libraries(arp_proto_page_demo PRIVATE arp_proto_page arp_core)
  set_target_properties(arp_proto_page_demo PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    WIN32_EXECUTABLE YES
  )
  if(NOT MSVC)
    target_compile_options(arp_proto_page_demo PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
  endif()
  add_test(NAME proto_page_smoke COMMAND arp_proto_page_demo --smoke)
endif()
