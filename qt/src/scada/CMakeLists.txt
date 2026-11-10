cmake_minimum_required(VERSION 3.16)

# 只有作为顶层工程配置时才调用 project()。被 add_subdirectory 接入时不得嵌套。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(arp_scada_run LANGUAGES CXX)
  message(STATUS "arp_scada_run configured standalone")
else()
  message(STATUS "arp_scada_run configured as subdirectory")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

add_library(arp_scada_run
  src/runtime.cpp
  include/arp/scada/runtime.h
  include/arp/scada/records.h
  include/arp/scada/quality.h
)

target_include_directories(arp_scada_run
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_scada_run PUBLIC Qt5::Core)

set_target_properties(arp_scada_run PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  AUTOMOC ON
  POSITION_INDEPENDENT_CODE ON
)

target_compile_options(arp_scada_run PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_executable(arp_scada_run_check tests/run_tests.cpp)
  target_link_libraries(arp_scada_run_check PRIVATE arp_scada_run)
  set_target_properties(arp_scada_run_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC OFF
  )
  target_compile_options(arp_scada_run_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  add_test(NAME scada_run COMMAND arp_scada_run_check)
endif()
