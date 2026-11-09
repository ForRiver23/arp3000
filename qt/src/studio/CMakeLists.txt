cmake_minimum_required(VERSION 3.5)

# 被上级工程 add_subdirectory 引入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(arp_studio LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

include(CheckCXXSourceCompiles)

function(arp_studio_probe_header file_name symbol out_has out_call out_dir)
  set(_has 0)
  set(_call 0)
  set(_dir "")
  set(_found "")
  set(_roots
    "${CMAKE_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/.."
    "${CMAKE_CURRENT_SOURCE_DIR}/../.."
    "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
  foreach(_root IN LISTS _roots)
    if(NOT EXISTS "${_root}")
      continue()
    endif()
    file(GLOB_RECURSE _headers "${_root}/*.h" "${_root}/*.hpp")
    foreach(_h IN LISTS _headers)
      string(FIND "${_h}" "/qt/src/studio/" _in_studio)
      if(NOT _in_studio EQUAL -1)
        continue()
      endif()
      string(FIND "${_h}" "${CMAKE_BINARY_DIR}" _in_build)
      if(NOT _in_build EQUAL -1)
        continue()
      endif()
      get_filename_component(_base "${_h}" NAME)
      if(_base STREQUAL "${file_name}")
        set(_found "${_h}")
        break()
      endif()
    endforeach()
    if(_found)
      break()
    endif()
  endforeach()
  if(_found)
    get_filename_component(_dir "${_found}" DIRECTORY)
    set(_src "#include \"${file_name}\"\nint main(){return 0;}\n")
    set(CMAKE_REQUIRED_INCLUDES "${_dir}")
    if(TARGET Qt5::Core)
      get_target_property(_qt_core_inc Qt5::Core INTERFACE_INCLUDE_DIRECTORIES)
      list(APPEND CMAKE_REQUIRED_INCLUDES ${_qt_core_inc})
    endif()
    if(TARGET Qt5::Widgets)
      get_target_property(_qt_widgets_inc Qt5::Widgets INTERFACE_INCLUDE_DIRECTORIES)
      list(APPEND CMAKE_REQUIRED_INCLUDES ${_qt_widgets_inc})
    endif()
    set(CMAKE_REQUIRED_FLAGS "-std=c++11")
    set(CMAKE_REQUIRED_LIBRARIES Qt5::Widgets Qt5::Core)
    set(_var "ARP_STUDIO_PROBE_${symbol}")
    check_cxx_source_compiles("${_src}" ${_var})
    if(${_var})
      set(_has 1)
      file(STRINGS "${_found}" _hits REGEX "${symbol}[ \t]*\\(")
      if(_hits)
        set(_call 1)
      endif()
    else()
      message(STATUS "arp_studio: ${file_name} 存在但当前无法以 C++11 包含，继续使用内存数据")
    endif()
  endif()
  set(${out_has} ${_has} PARENT_SCOPE)
  set(${out_call} ${_call} PARENT_SCOPE)
  set(${out_dir} "${_dir}" PARENT_SCOPE)
endfunction()

arp_studio_probe_header("arp_model.h" "arp_studio_import_model" ARP_STUDIO_HAS_MODEL ARP_STUDIO_CALL_MODEL ARP_STUDIO_MODEL_DIR)
arp_studio_probe_header("arp_acquire.h" "arp_studio_import_acquire" ARP_STUDIO_HAS_ACQUIRE ARP_STUDIO_CALL_ACQUIRE ARP_STUDIO_ACQUIRE_DIR)
arp_studio_probe_header("arp_standby.h" "arp_studio_import_standby" ARP_STUDIO_HAS_STANDBY ARP_STUDIO_CALL_STANDBY ARP_STUDIO_STANDBY_DIR)
arp_studio_probe_header("arp_db.h" "arp_studio_import_db" ARP_STUDIO_HAS_DB ARP_STUDIO_CALL_DB ARP_STUDIO_DB_DIR)

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/studio_modules.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/studio_modules.h"
  @ONLY)

set(ARP_STUDIO_SOURCES
  schema.cpp
  studio_style.cpp
  field_rules.cpp
  store.cpp
  sample_data.cpp
  module_link.cpp
  record_model.cpp
  record_dialog.cpp
  table_page.cpp
  node_page.cpp
  message_model.cpp
  message_page.cpp
  database_page.cpp
  access_policy.cpp
  access_page.cpp
  session_dialog.cpp
  studio_window.cpp)

add_library(arp_studio STATIC ${ARP_STUDIO_SOURCES})
target_include_directories(arp_studio PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(arp_studio PUBLIC Qt5::Widgets Qt5::Core)
set_target_properties(arp_studio PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON)

if(ARP_STUDIO_HAS_MODEL)
  target_include_directories(arp_studio PRIVATE "${ARP_STUDIO_MODEL_DIR}")
endif()
if(ARP_STUDIO_HAS_ACQUIRE)
  target_include_directories(arp_studio PRIVATE "${ARP_STUDIO_ACQUIRE_DIR}")
endif()
if(ARP_STUDIO_HAS_STANDBY)
  target_include_directories(arp_studio PRIVATE "${ARP_STUDIO_STANDBY_DIR}")
endif()
if(ARP_STUDIO_HAS_DB)
  target_include_directories(arp_studio PRIVATE "${ARP_STUDIO_DB_DIR}")
endif()

if(TARGET arp_model)
  target_link_libraries(arp_studio PUBLIC arp_model)
endif()
if(TARGET arp_acquire)
  target_link_libraries(arp_studio PUBLIC arp_acquire)
endif()
if(TARGET arp_standby)
  target_link_libraries(arp_studio PUBLIC arp_standby)
endif()
if(TARGET arp_db)
  target_link_libraries(arp_studio PUBLIC arp_db)
endif()

add_executable(arp_studio_main main.cpp self_check.cpp)
target_link_libraries(arp_studio_main PRIVATE arp_studio)
set_target_properties(arp_studio_main PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(arp_studio PRIVATE -Wall -Wextra)
  target_compile_options(arp_studio_main PRIVATE -Wall -Wextra)
endif()
