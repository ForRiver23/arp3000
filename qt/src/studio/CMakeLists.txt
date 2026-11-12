cmake_minimum_required(VERSION 3.16)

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

# 外观来自共享界面库 arp_ui（零 QSS）。从 qt/ 顶层配置时它已在树里；单独配置本目录时从旁边引入。
if(NOT TARGET arp_ui)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../ui" "${CMAKE_BINARY_DIR}/ext_arp_ui")
endif()

find_program(ARP_STUDIO_LRELEASE lrelease)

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
arp_studio_probe_header("operate_db.h" "arp_operate_db_login" ARP_STUDIO_HAS_OPERATE_DB ARP_STUDIO_CALL_OPERATE_DB ARP_STUDIO_OPERATE_DB_DIR)

configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/studio_modules.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/studio_modules.h"
  @ONLY)

set(ARP_STUDIO_HAS_PROTO_PAGE 0)
set(ARP_STUDIO_HAS_COMMCFG 0)
set(ARP_STUDIO_HAS_DBCFG 0)
set(ARP_STUDIO_HAS_DBMAINT 0)
set(ARP_STUDIO_HAS_REALTIME 0)
if(NOT ARP_PROTO_PAGE_DIR)
  set(ARP_PROTO_PAGE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../proto_page")
endif()
if(NOT ARP_COMMCFG_DIR)
  set(ARP_COMMCFG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../commcfg")
endif()
if(NOT ARP_DBCFG_DIR)
  set(ARP_DBCFG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../dbcfg")
endif()
if(NOT ARP_DBMAINT_DIR)
  set(ARP_DBMAINT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../dbmaint")
endif()
if(NOT ARP_REALTIME_DIR)
  set(ARP_REALTIME_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../realtime")
endif()
if(EXISTS "${ARP_PROTO_PAGE_DIR}/CMakeLists.txt" AND NOT TARGET arp_proto_page)
  add_subdirectory("${ARP_PROTO_PAGE_DIR}" "${CMAKE_BINARY_DIR}/ext_arp_proto_page")
endif()
if(EXISTS "${ARP_COMMCFG_DIR}/CMakeLists.txt" AND NOT TARGET arp_commcfg)
  add_subdirectory("${ARP_COMMCFG_DIR}" "${CMAKE_BINARY_DIR}/ext_arp_commcfg")
endif()
if(EXISTS "${ARP_DBCFG_DIR}/CMakeLists.txt" AND NOT TARGET arp_dbcfg)
  add_subdirectory("${ARP_DBCFG_DIR}" "${CMAKE_BINARY_DIR}/ext_arp_dbcfg")
endif()
# 只有出现 studio 要嵌入的页面头时才由壳引入。当前库是独立窗口，没有 dbmaint_page.h。
if(EXISTS "${ARP_DBMAINT_DIR}/dbmaint_page.h" AND NOT TARGET arp_dbmaint)
  add_subdirectory("${ARP_DBMAINT_DIR}" "${CMAKE_BINARY_DIR}/ext_arp_dbmaint")
endif()
# 实时页会带出六个页签。壳的自检仍拒绝页签和按钮，所以这里不提前引入。
# 顶层把 arp_realtime 排在 studio 之后，只编库和演示，壳继续用占位页。
if(TARGET arp_proto_page)
  set(ARP_STUDIO_HAS_PROTO_PAGE 1)
endif()
if(TARGET arp_commcfg)
  set(ARP_STUDIO_HAS_COMMCFG 1)
endif()
if(TARGET arp_dbcfg)
  set(ARP_STUDIO_HAS_DBCFG 1)
endif()
if(TARGET arp_dbmaint)
  set(ARP_STUDIO_HAS_DBMAINT 1)
endif()
if(TARGET arp_realtime)
  set(ARP_STUDIO_HAS_REALTIME 1)
endif()
configure_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/studio_external.h.in"
  "${CMAKE_CURRENT_BINARY_DIR}/studio_external.h"
  @ONLY)

set(ARP_I18N_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../i18n")
set(ARP_I18N_QM_DIR "${CMAKE_CURRENT_BINARY_DIR}/i18n")
file(MAKE_DIRECTORY "${ARP_I18N_QM_DIR}")
set(ARP_STUDIO_LRELEASE_OK FALSE)
if(ARP_STUDIO_LRELEASE)
  execute_process(
    COMMAND "${ARP_STUDIO_LRELEASE}" -version
    RESULT_VARIABLE _arp_lrelease_rc
    OUTPUT_QUIET ERROR_QUIET)
  if(_arp_lrelease_rc EQUAL 0)
    set(ARP_STUDIO_LRELEASE_OK TRUE)
  endif()
endif()

set(ARP_STUDIO_QM_FILES)
if(ARP_STUDIO_LRELEASE_OK)
  foreach(_lang zh_CN en_US)
    set(_ts "${ARP_I18N_DIR}/arp3000_${_lang}.ts")
    set(_qm "${ARP_I18N_QM_DIR}/arp3000_${_lang}.qm")
    add_custom_command(
      OUTPUT "${_qm}"
      COMMAND "${ARP_STUDIO_LRELEASE}" "${_ts}" -qm "${_qm}"
      DEPENDS "${_ts}"
      COMMENT "lrelease arp3000_${_lang}.ts"
      VERBATIM)
    list(APPEND ARP_STUDIO_QM_FILES "${_qm}")
  endforeach()
else()
  foreach(_lang zh_CN en_US)
    set(_qm "${ARP_I18N_DIR}/arp3000_${_lang}.qm")
    if(EXISTS "${_qm}")
      list(APPEND ARP_STUDIO_QM_FILES "${_qm}")
    endif()
  endforeach()
endif()

set(ARP_STUDIO_SOURCES
  schema.cpp
  column_labels.cpp
  studio_style.cpp
  field_rules.cpp
  store.cpp
  sample_data.cpp
  module_link.cpp
  record_model.cpp
  record_dialog.cpp
  table_page.cpp
  node_page.cpp
  studio_i18n.cpp
  studio_mount.cpp
  access_policy.cpp
  access_page.cpp
  session_dialog.cpp
  session_auth.cpp
  output_model.cpp
  studio_window.cpp)

add_library(arp_studio_core STATIC ${ARP_STUDIO_SOURCES})
target_include_directories(arp_studio_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(arp_studio_core PUBLIC Qt5::Widgets Qt5::Core arp_ui)
set_target_properties(arp_studio_core PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
  POSITION_INDEPENDENT_CODE ON)

if(ARP_STUDIO_HAS_MODEL)
  target_include_directories(arp_studio_core PRIVATE "${ARP_STUDIO_MODEL_DIR}")
endif()
if(ARP_STUDIO_HAS_ACQUIRE)
  target_include_directories(arp_studio_core PRIVATE "${ARP_STUDIO_ACQUIRE_DIR}")
endif()
if(ARP_STUDIO_HAS_STANDBY)
  target_include_directories(arp_studio_core PRIVATE "${ARP_STUDIO_STANDBY_DIR}")
endif()
if(ARP_STUDIO_HAS_DB)
  target_include_directories(arp_studio_core PRIVATE "${ARP_STUDIO_DB_DIR}")
endif()
if(ARP_STUDIO_HAS_OPERATE_DB)
  target_include_directories(arp_studio_core PRIVATE "${ARP_STUDIO_OPERATE_DB_DIR}")
endif()

if(TARGET arp_model)
  target_link_libraries(arp_studio_core PUBLIC arp_model)
endif()
if(TARGET arp_acquire)
  target_link_libraries(arp_studio_core PUBLIC arp_acquire)
endif()
if(TARGET arp_standby)
  target_link_libraries(arp_studio_core PUBLIC arp_standby)
endif()
if(TARGET arp_db)
  target_link_libraries(arp_studio_core PUBLIC arp_db)
endif()
if(TARGET arp_proto_page)
  target_link_libraries(arp_studio_core PUBLIC arp_proto_page)
endif()
if(TARGET arp_commcfg)
  target_link_libraries(arp_studio_core PUBLIC arp_commcfg)
endif()
if(TARGET arp_dbcfg)
  target_link_libraries(arp_studio_core PUBLIC arp_dbcfg)
endif()
if(TARGET arp_dbmaint)
  target_link_libraries(arp_studio_core PUBLIC arp_dbmaint)
endif()
if(TARGET arp_realtime)
  target_link_libraries(arp_studio_core PUBLIC arp_realtime)
endif()

add_custom_target(arp_studio_translations DEPENDS ${ARP_STUDIO_QM_FILES})

add_executable(arp_studio main.cpp self_check.cpp db_self_check.cpp)
add_executable(arp_login_demo login_demo.cpp)
add_dependencies(arp_studio arp_studio_translations)
if(TARGET arp_db)
  target_link_libraries(arp_studio PRIVATE arp_db)
endif()
add_custom_command(TARGET arp_studio POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:arp_studio>/i18n"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ARP_STUDIO_QM_FILES} "$<TARGET_FILE_DIR:arp_studio>/i18n")
target_link_libraries(arp_studio PRIVATE arp_studio_core)
set_target_properties(arp_studio PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF)

add_dependencies(arp_login_demo arp_studio_translations)
add_custom_command(TARGET arp_login_demo POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:arp_login_demo>/i18n"
  COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ARP_STUDIO_QM_FILES} "$<TARGET_FILE_DIR:arp_login_demo>/i18n")
target_link_libraries(arp_login_demo PRIVATE arp_studio_core)
set_target_properties(arp_login_demo PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(arp_studio_core PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  target_compile_options(arp_studio PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  target_compile_options(arp_login_demo PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
endif()

# 自检：arp_studio --check 自己退出，返回 0 表示通过。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  add_test(NAME studio_shell COMMAND arp_studio --check)
  set_tests_properties(studio_shell PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

  # 接库自检：经 arp_db_sqlite 在临时库上跑 StudioStore。驱动不存在时不注册。
  if(TARGET arp_db_sqlite)
    add_dependencies(arp_studio arp_db_sqlite)
    get_filename_component(ARP_STUDIO_SQLITE_SCHEMA
      "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_test(NAME studio_sqlite
      COMMAND arp_studio --check-db $<TARGET_FILE:arp_db_sqlite> ${ARP_STUDIO_SQLITE_SCHEMA})
    set_tests_properties(studio_sqlite PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
endif()
