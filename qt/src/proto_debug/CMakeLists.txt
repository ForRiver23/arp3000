# 报文监视库。被上层 add_subdirectory 引入时不再声明嵌套工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  cmake_minimum_required(VERSION 3.16)
  project(arp_proto_debug LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_proto_debug STATIC
  src/schema_columns.cpp
  src/monitor_types.cpp
  src/debug_filter.cpp
  src/debug_ring_buffer.cpp
)

target_include_directories(arp_proto_debug PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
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

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，单独配置本目录时也编入，并注册成 CTest。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()
  endif()
  add_executable(arp_proto_debug_monitor_check tests/selfcheck.cpp)
  target_link_libraries(arp_proto_debug_monitor_check PRIVATE arp_proto_debug)
  set_target_properties(arp_proto_debug_monitor_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  target_compile_definitions(arp_proto_debug_monitor_check PRIVATE
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
  )
  if(NOT MSVC)
    target_compile_options(arp_proto_debug_monitor_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")
  endif()
  add_test(NAME proto_debug_monitor COMMAND arp_proto_debug_monitor_check)
endif()
