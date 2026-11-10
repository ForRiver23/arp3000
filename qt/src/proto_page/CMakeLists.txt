# 报文监视页。被上层 add_subdirectory 引入时不再声明嵌套工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.5)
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
  aligned_record.cpp
  proto_page_ui.cpp
  monitor_view_filter.cpp
  monitor_filter_bar.cpp
  monitor_table_model.cpp
  dual_net_status_bar.cpp
  proto_monitor_page.cpp
  proto_page_style.cpp
  demo_seed_data.cpp
  record_bridge.cpp
)

add_library(arp_proto_page STATIC ${_arp_proto_page_sources})

target_include_directories(arp_proto_page PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_proto_page PUBLIC Qt5::Widgets Qt5::Core)

set_target_properties(arp_proto_page PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)

target_compile_definitions(arp_proto_page PRIVATE
  QT_NO_CAST_FROM_ASCII
  QT_NO_CAST_TO_ASCII
)

if(TARGET arp_proto_debug)
  target_link_libraries(arp_proto_page PUBLIC arp_proto_debug)
  target_compile_definitions(arp_proto_page PUBLIC ARP_PROTO_PAGE_USE_PROTO_DEBUG=1)
else()
  set(_arp_proto_debug_dir "${CMAKE_CURRENT_SOURCE_DIR}/../proto_debug")
  if(EXISTS "${_arp_proto_debug_dir}/CMakeLists.txt")
    add_subdirectory("${_arp_proto_debug_dir}" arp_proto_debug_ephemeral)
    if(TARGET arp_proto_debug)
      target_link_libraries(arp_proto_page PUBLIC arp_proto_debug)
      target_compile_definitions(arp_proto_page PUBLIC ARP_PROTO_PAGE_USE_PROTO_DEBUG=1)
    endif()
  endif()
endif()

if(MSVC)
  target_compile_options(arp_proto_page PRIVATE /W4)
else()
  target_compile_options(arp_proto_page PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_arp_proto_page_demo_default ON)
else()
  set(_arp_proto_page_demo_default OFF)
endif()

option(ARP_PROTO_PAGE_DEMO "Build message monitor page demo" ${_arp_proto_page_demo_default})

if(ARP_PROTO_PAGE_DEMO)
  enable_testing()
  add_executable(arp_proto_page_demo demo_main.cpp)
  target_link_libraries(arp_proto_page_demo PRIVATE arp_proto_page)
  set_target_properties(arp_proto_page_demo PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    WIN32_EXECUTABLE YES
  )
  if(NOT MSVC)
    target_compile_options(arp_proto_page_demo PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
  endif()
  add_test(NAME arp_proto_page_smoke COMMAND arp_proto_page_demo --smoke)
endif()
