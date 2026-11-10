# 报文监视库。被上层 add_subdirectory 引入时不再声明嵌套工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.5)
  project(arp_proto_debug LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_proto_debug STATIC
  schema_columns.cpp
  monitor_types.cpp
  debug_filter.cpp
  debug_ring_buffer.cpp
)

target_include_directories(arp_proto_debug PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(arp_proto_debug PUBLIC Qt5::Core)

set_target_properties(arp_proto_debug PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)

target_compile_definitions(arp_proto_debug PRIVATE
  QT_NO_CAST_FROM_ASCII
  QT_NO_CAST_TO_ASCII
)

if(MSVC)
  target_compile_options(arp_proto_debug PRIVATE /W4)
else()
  target_compile_options(arp_proto_debug PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(_arp_proto_debug_selfcheck_default ON)
else()
  set(_arp_proto_debug_selfcheck_default OFF)
endif()

option(ARP_PROTO_DEBUG_SELFCHECK "编译报文监视自检程序" ${_arp_proto_debug_selfcheck_default})

if(ARP_PROTO_DEBUG_SELFCHECK)
  enable_testing()
  add_executable(arp_proto_debug_selfcheck selfcheck.cpp)
  target_link_libraries(arp_proto_debug_selfcheck PRIVATE arp_proto_debug)
  set_target_properties(arp_proto_debug_selfcheck PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  target_compile_definitions(arp_proto_debug_selfcheck PRIVATE
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
  )
  if(NOT MSVC)
    target_compile_options(arp_proto_debug_selfcheck PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")
  endif()
  add_test(NAME arp_proto_debug_selfcheck COMMAND arp_proto_debug_selfcheck)
endif()
