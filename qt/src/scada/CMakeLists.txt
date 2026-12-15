if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    message(FATAL_ERROR "arp_scada_run 只能从 qt/ 顶层配置：cmake -S qt -B <构建目录>，不要单独配置 src/scada。")
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

# 仅头文件目标：供只需要品质位定义（arp/scada/quality.h）的模块使用，不必链接整个运行库。
add_library(arp_scada_quality INTERFACE)
target_include_directories(arp_scada_quality INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)
target_link_libraries(arp_scada_quality INTERFACE Qt5::Core)

add_library(arp_scada_run SHARED
  src/runtime.cpp
  src/manual_overrides.cpp
  include/arp/scada/export.h
  include/arp/scada/manual_overrides.h
  include/arp/scada/runtime.h
  include/arp/scada/records.h
  include/arp/scada/quality.h
)

target_include_directories(arp_scada_run
  PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_scada_run PUBLIC Qt5::Core)

arp_target_defaults(arp_scada_run)
arp_shared_export(arp_scada_run ARP_SCADA_RUN)
set_target_properties(arp_scada_run PROPERTIES
  AUTOMOC ON
)

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_executable(arp_scada_run_check tests/run_tests.cpp)
  target_link_libraries(arp_scada_run_check PRIVATE arp_scada_run arp_core)
  arp_target_defaults(arp_scada_run_check)
  set_target_properties(arp_scada_run_check PROPERTIES
    AUTOMOC OFF
  )
  add_test(NAME scada_run COMMAND arp_scada_run_check)
endif()

# 后台服务插件 arp_mod_scada（由统一宿主 arp_service 加载）：附着实时库，消费四遥队列，判断、入库、处理遥控。
arp_add_service_plugin(arp_mod_scada
  src/scada_main.cpp
  src/scada_process.cpp
  src/scada_config_source.cpp
  src/scada_event_store.cpp
  src/control_condition_checker.cpp
  src/control_condition_checker.h
  src/wf_rule_hint.cpp
  src/wf_rule_hint.h
)
target_include_directories(arp_mod_scada PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# arp_wf：五防不通过时按规则号再求一次规则，取提示文字写进 HTOPERATIONLOG（wf_rule_hint.h）。
# arp_calc：RTCONTROL.CONDITIONEXPID 闭锁条件实时求值（control_condition_checker.h）。
# arp_operate_modify：在线改了配置时判断要不要重装（arp/operate/config_watch.h）。
target_link_libraries(arp_mod_scada PRIVATE arp_scada_run arp_calc arp_config arp_db arp_rtdb arp_wf
  arp_operate_modify arp_core Qt5::Core)
arp_target_defaults(arp_mod_scada)

# 后台服务插件 arp_mod_rtcalc（由统一宿主 arp_service 加载，对应 NS3000 的 cal_analysis）：
# arp_calc 引擎接实时库，按周期求 RTCALCULATION 的计算量，结果写回 CALCID 指向它的点。
arp_add_service_plugin(arp_mod_rtcalc
  src/rtcalc_main.cpp
  src/calc_process.cpp
  src/calc_process.h
  src/calc_runner.cpp
  src/calc_runner.h
  src/calc_config_source.cpp
  src/calc_config_source.h
  src/expression_syntax.cpp
  src/expression_syntax.h
)
target_include_directories(arp_mod_rtcalc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(arp_mod_rtcalc PRIVATE arp_scada_run arp_calc arp_config arp_db arp_rtdb
  arp_operate_modify arp_core Qt5::Core)
arp_target_defaults(arp_mod_rtcalc)

# 端到端自检：临时 SQLite 库 + 宿主 + scada 子进程。驱动、插件和脚本路径由 CTest 传入。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_executable(arp_scada_process_check tests/process_check.cpp)
  target_include_directories(arp_scada_process_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(arp_scada_process_check PRIVATE arp_db arp_rtdb arp_core_runtime Qt5::Core)
  arp_target_defaults(arp_scada_process_check)
  add_dependencies(arp_scada_process_check arp_service arp_mod_scada arp_mod_rtdbmng arp_db_sqlite)
  add_test(NAME scada_process COMMAND arp_scada_process_check
    --host $<TARGET_FILE:arp_mod_rtdbmng>
    --scada $<TARGET_FILE:arp_mod_scada>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
    --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
  set_tests_properties(scada_process PROPERTIES TIMEOUT 120)

  # 变位确认语句（SCADA-08）：FLAGACK 为 NULL 的遗留未确认行也被确认。
  add_executable(arp_scada_event_store_check
    tests/event_store_check.cpp
    src/scada_event_store.cpp
  )
  target_include_directories(arp_scada_event_store_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(arp_scada_event_store_check PRIVATE arp_scada_run arp_db Qt5::Core)
  arp_target_defaults(arp_scada_event_store_check)
  add_dependencies(arp_scada_event_store_check arp_db_sqlite)
  add_test(NAME scada_event_store COMMAND arp_scada_event_store_check
    --driver $<TARGET_FILE:arp_db_sqlite>)

  # 性能基准：运行库装载与判断，以及前置、宿主、scada 三个进程的端到端时延。
  # ctest 跑短模式（2000 点、2 秒）并核对正确性；完整规模用 --points 100000 手动跑。
  add_executable(arp_scada_perf_check tests/perf_check.cpp)
  target_link_libraries(arp_scada_perf_check PRIVATE arp_scada_run arp_rtdb arp_db arp_core arp_core_runtime Qt5::Core)
  arp_target_defaults(arp_scada_perf_check)
  add_dependencies(arp_scada_perf_check arp_service arp_mod_scada arp_mod_rtdbmng arp_db_sqlite)
  add_test(NAME scada_perf COMMAND arp_scada_perf_check
    --host $<TARGET_FILE:arp_mod_rtdbmng>
    --scada $<TARGET_FILE:arp_mod_scada>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)
  set_tests_properties(scada_perf PROPERTIES TIMEOUT 300)

  # 实时计算端到端：宿主、scada、rtcalc 三个子进程，临时 SQLite 库里加计算量与计算点。
  add_executable(arp_scada_calc_check tests/calc_check.cpp)
  target_link_libraries(arp_scada_calc_check PRIVATE arp_scada_run arp_db arp_rtdb arp_core_runtime Qt5::Core)
  arp_target_defaults(arp_scada_calc_check)
  add_dependencies(arp_scada_calc_check arp_service arp_mod_rtcalc arp_mod_scada arp_mod_rtdbmng arp_db_sqlite)
  add_test(NAME scada_calc COMMAND arp_scada_calc_check
    --host $<TARGET_FILE:arp_mod_rtdbmng>
    --scada $<TARGET_FILE:arp_mod_scada>
    --rtcalc $<TARGET_FILE:arp_mod_rtcalc>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
    --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
  set_tests_properties(scada_calc PROPERTIES TIMEOUT 150)

  # B1.4 自检：ARPSET 遥设、同号隔离、虚装置路由（kQueueVirtualDown）、调度 60s 去重、自动来源、挂牌门铃与 SCADA-02 全列装载。
  add_executable(arp_scada_setpoint_check
    tests/setpoint_check.cpp
    src/scada_config_source.cpp
  )
  target_include_directories(arp_scada_setpoint_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(arp_scada_setpoint_check PRIVATE arp_scada_run arp_config arp_wf arp_db
    arp_operate_modify arp_rtdb arp_core_runtime Qt5::Core)
  arp_target_defaults(arp_scada_setpoint_check)
  add_dependencies(arp_scada_setpoint_check arp_service arp_mod_scada arp_mod_rtdbmng arp_db_sqlite)
  add_test(NAME scada_setpoint COMMAND arp_scada_setpoint_check
    --host $<TARGET_FILE:arp_mod_rtdbmng>
    --scada $<TARGET_FILE:arp_mod_scada>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
    --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
  set_tests_properties(scada_setpoint PROPERTIES TIMEOUT 120)
endif()
