# 组态工具：库 arp_studio_core（外框的页面接口、数据库组态的数据层与页面）和产品程序 arp_studio。
# 只能从 qt/ 顶层配置；各模块库的 registerStudio 由 arp_studio 的 main 显式调用（src/studio_modules.cpp）。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  message(FATAL_ERROR "arp_studio 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/studio。")
endif()

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)
find_program(ARP_STUDIO_LRELEASE lrelease)

set(ARP_I18N_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../i18n")
set(ARP_I18N_QM_DIR "${CMAKE_BINARY_DIR}/generated/i18n")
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
add_custom_target(arp_studio_translations DEPENDS ${ARP_STUDIO_QM_FILES})

add_library(arp_studio_core SHARED
  include/arp/studio/export.h
  include/arp/studio/config_page.h
  include/arp/studio/message_log.h
  include/arp/studio/modbus_rule_editor.h
  include/arp/studio/navigator_tree.h
  include/arp/studio/param_form.h
  include/arp/studio/record_buffer.h
  include/arp/studio/record_grid.h
  include/arp/studio/record_page.h
  include/arp/studio/seq_in_node.h
  include/arp/studio/studio_app.h
  include/arp/studio/studio_context.h
  include/arp/studio/studio_snapshot.h
  include/arp/studio/studio_store.h
  include/arp/studio/studio_validator.h
  include/arp/studio/studio_window.h
  src/column_labels.cpp
  src/config_page.cpp
  src/bay_actions.cpp
  src/bay_actions.h
  src/bay_dialogs.cpp
  src/bay_dialogs.h
  src/cell_batch.cpp
  src/cell_batch.h
  src/database_pages.cpp
  src/database_section.cpp
  src/fep_deploy_dialog.cpp
  src/fep_deploy_dialog.h
  src/field_rules.cpp
  src/maintenance_section.cpp
  src/message_log.cpp
  src/modbus_rule_editor.cpp
  src/navigator_section.cpp
  src/navigator_tree.cpp
  src/overview_model.cpp
  src/overview_model.h
  src/overview_page.cpp
  src/overview_page.h
  src/param_form.cpp
  src/param_spec.cpp
  src/record_buffer.cpp
  src/record_dialog.cpp
  src/record_grid.cpp
  src/record_model.cpp
  src/record_page.cpp
  src/register_studio.cpp
  src/schema.cpp
  src/seq_in_node.cpp
  src/sequence_section.cpp
  src/store_user_directory.cpp
  src/studio_app.cpp
  src/studio_context.cpp
  src/studio_i18n.cpp
  src/studio_registry.cpp
  src/studio_snapshot.cpp
  src/studio_store.cpp
  src/studio_validator.cpp
  src/studio_window.cpp
  src/synthetic_fixture.cpp
  src/unit_model.cpp
  src/unit_page.cpp
  src/unit_page.h
)
target_include_directories(arp_studio_core
  PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(arp_studio_core PUBLIC arp_ui arp_db arp_core arp_protocol arp_operate_users arp_operate_modify Qt5::Widgets Qt5::Core)
arp_target_defaults(arp_studio_core)
arp_shared_export(arp_studio_core ARP_STUDIO_CORE)
set_target_properties(arp_studio_core PROPERTIES
  AUTOMOC ON)

# 产品程序。图形组态、报表组态、通讯组态各自的库提供 registerStudio，这里直接链接。系统维护（用户与权限、
# 数据导入、数据库维护、连接配置）拆成了 arp_maint（qt/src/maint），组态工具不带。
add_executable(arp_studio
  src/db_self_check.cpp
  src/main.cpp
  src/sample_alignment_check.cpp
  src/sample_alignment_check.h
  src/studio_check.cpp
  src/studio_check_canvas_dialogs.cpp
  src/studio_check_canvas_interact.cpp
  src/studio_check_comm.cpp
  src/studio_check_database.cpp
  src/studio_check_engineering.cpp
  src/studio_check_harness.h
  src/studio_check_templates.cpp
  src/studio_modules.cpp
  src/studio_snap.cpp
)
target_include_directories(arp_studio PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(arp_studio PRIVATE arp_studio_core arp_canvas_studio arp_report_studio arp_commcfg_studio
  arp_agvc_studio arp_operate_users arp_ui arp_db arp_core Qt5::Widgets Qt5::Core)
arp_target_defaults(arp_studio)
set_target_properties(arp_studio PROPERTIES
  AUTOMOC ON)
add_dependencies(arp_studio arp_studio_translations)
if(TARGET arp_db_sqlite)
  add_dependencies(arp_studio arp_db_sqlite)
endif()
arp_ui_app_icon(arp_studio studio)
if(ARP_STUDIO_QM_FILES)
  add_custom_command(TARGET arp_studio POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:arp_studio>/i18n"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ARP_STUDIO_QM_FILES} "$<TARGET_FILE_DIR:arp_studio>/i18n")
endif()

# 自检：arp_studio --check 自己退出，返回 0 表示通过。Windows 的 offscreen 平台没有字库，量字要用 windows 平台。
if(ARP_BUILD_TESTS)
  add_test(NAME studio_frame COMMAND arp_studio --check)
  if(WIN32)
    set_tests_properties(studio_frame PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
  else()
    set_tests_properties(studio_frame PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  endif()
  # 1920x1080、2560x1440 各缩放下的版面检查（studio_layout_*）。
  arp_ui_add_layout_tests(studio arp_studio)

  # 数据层自检：经 arp_db_sqlite 在临时库上跑 StudioStore 与点表写回。驱动不存在时不注册。
  if(TARGET arp_db_sqlite)
    add_dependencies(arp_studio arp_db_sqlite)
    get_filename_component(ARP_STUDIO_SQLITE_SCHEMA
      "${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql" ABSOLUTE)
    add_test(NAME studio_sqlite
      COMMAND arp_studio --check-db $<TARGET_FILE:arp_db_sqlite> ${ARP_STUDIO_SQLITE_SCHEMA})
    set_tests_properties(studio_sqlite PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    if(TARGET arp_front_io AND TARGET arp_seqctrl_io)
      add_executable(arp_studio_iec61850_e2e_check
        tests/iec61850_e2e_check.cpp
      )
      target_include_directories(arp_studio_iec61850_e2e_check
        PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
      target_link_libraries(arp_studio_iec61850_e2e_check
        PRIVATE arp_studio_core arp_front_io arp_seqctrl_io arp_protocol arp_rtdb arp_config
                arp_db arp_core Qt5::Widgets Qt5::Core)
      target_compile_definitions(arp_studio_iec61850_e2e_check PRIVATE
        ARP_E2E_DB_DRIVER="$<TARGET_FILE:arp_db_sqlite>"
        ARP_E2E_DB_SCHEMA="${ARP_STUDIO_SQLITE_SCHEMA}"
      )
      arp_target_defaults(arp_studio_iec61850_e2e_check)
      add_dependencies(arp_studio_iec61850_e2e_check arp_db_sqlite)
      add_test(NAME studio_iec61850_e2e COMMAND arp_studio_iec61850_e2e_check)
      set_tests_properties(studio_iec61850_e2e PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
  endif()
endif()
