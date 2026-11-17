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
  src/manual_overrides.cpp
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
  target_link_libraries(arp_scada_run_check PRIVATE arp_scada_run arp_core)
  set_target_properties(arp_scada_run_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC OFF
  )
  target_compile_options(arp_scada_run_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  add_test(NAME scada_run COMMAND arp_scada_run_check)
endif()

# 产品程序 arp_scada：附着实时库，消费四遥队列，判断、入库、处理遥控。
add_executable(arp_scada
  src/scada_main.cpp
  src/scada_process.cpp
  src/scada_config_source.cpp
  src/scada_event_store.cpp
  src/wf_rule_hint.cpp
  src/wf_rule_hint.h
)
target_include_directories(arp_scada PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
# arp_wf：五防不通过时按规则号再求一次规则，取提示文字写进 HTOPERATIONLOG（wf_rule_hint.h）。
# arp_operate_modify：在线改了配置时判断要不要重装（arp/operate/config_watch.h）。
target_link_libraries(arp_scada PRIVATE arp_scada_run arp_config arp_db arp_rtdb arp_wf
  arp_operate_modify Qt5::Core)
set_target_properties(arp_scada PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)

# 产品程序 arp_rtcalc：实时计算（对应 NS3000 的 cal_analysis）。arp_calc 引擎接实时库，
# 按周期求 RTCALCULATION 的计算量，结果写回 CALCID 指向它的点。
add_executable(arp_rtcalc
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
target_include_directories(arp_rtcalc PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(arp_rtcalc PRIVATE arp_scada_run arp_calc arp_db arp_rtdb arp_operate_modify
  Qt5::Core)
set_target_properties(arp_rtcalc PROPERTIES
  CXX_STANDARD 11
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF
)
target_compile_options(arp_rtcalc PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")

# 端到端自检：临时 SQLite 库 + 宿主 + arp_scada 子进程。驱动、宿主和脚本路径由 CTest 传入。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  enable_testing()
  add_executable(arp_scada_process_check tests/process_check.cpp)
  target_include_directories(arp_scada_process_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(arp_scada_process_check PRIVATE arp_db arp_rtdb Qt5::Core)
  set_target_properties(arp_scada_process_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  add_dependencies(arp_scada_process_check arp_scada arp_rtdbmng arp_db_sqlite)
  add_test(NAME scada_process COMMAND arp_scada_process_check
    --host $<TARGET_FILE:arp_rtdbmng>
    --scada $<TARGET_FILE:arp_scada>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
    --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
  set_tests_properties(scada_process PROPERTIES TIMEOUT 120)

  # 性能基准：运行库装载与判断，以及前置、宿主、arp_scada 三个进程的端到端时延。
  # ctest 跑短模式（2000 点、2 秒）并核对正确性；完整规模用 --points 100000 手动跑。
  add_executable(arp_scada_perf_check tests/perf_check.cpp)
  target_link_libraries(arp_scada_perf_check PRIVATE arp_scada_run arp_rtdb arp_db arp_core arp_core_runtime Qt5::Core)
  set_target_properties(arp_scada_perf_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  target_compile_options(arp_scada_perf_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  add_dependencies(arp_scada_perf_check arp_scada arp_rtdbmng arp_db_sqlite)
  add_test(NAME scada_perf COMMAND arp_scada_perf_check
    --host $<TARGET_FILE:arp_rtdbmng>
    --scada $<TARGET_FILE:arp_scada>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)
  set_tests_properties(scada_perf PROPERTIES TIMEOUT 300)

  # 实时计算端到端：宿主、arp_scada、arp_rtcalc 三个子进程，临时 SQLite 库里加计算量与计算点。
  add_executable(arp_scada_calc_check tests/calc_check.cpp)
  target_link_libraries(arp_scada_calc_check PRIVATE arp_scada_run arp_db arp_rtdb arp_core_runtime Qt5::Core)
  set_target_properties(arp_scada_calc_check PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
  )
  target_compile_options(arp_scada_calc_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra>")
  add_dependencies(arp_scada_calc_check arp_rtcalc arp_scada arp_rtdbmng arp_db_sqlite)
  add_test(NAME scada_calc COMMAND arp_scada_calc_check
    --host $<TARGET_FILE:arp_rtdbmng>
    --scada $<TARGET_FILE:arp_scada>
    --rtcalc $<TARGET_FILE:arp_rtcalc>
    --driver $<TARGET_FILE:arp_db_sqlite>
    --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql
    --fixture ${CMAKE_CURRENT_SOURCE_DIR}/../operate/tests/synthetic_fixture.sql)
  set_tests_properties(scada_calc PROPERTIES TIMEOUT 150)
endif()
