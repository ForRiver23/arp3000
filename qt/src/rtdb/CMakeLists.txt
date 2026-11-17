cmake_minimum_required(VERSION 3.10)

# 仅当本目录是顶层工程时才调用 project()。
# 被 add_subdirectory 接入时，CMAKE_SOURCE_DIR 与本目录不同，不再嵌套 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_rtdb LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 本目录自行查找 Qt5。库 arp_rtdb 只链接 Qt5::Core。
find_package(Qt5 REQUIRED COMPONENTS Core)

# 进程内实现与跨进程实现共用一个库。
add_library(arp_rtdb
    src/rtdb_mng.cpp
    src/capacity_plan.cpp
    src/capacity_warning.cpp
)

target_include_directories(arp_rtdb
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
)

target_link_libraries(arp_rtdb PUBLIC Qt5::Core)

set_target_properties(arp_rtdb PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(arp_rtdb PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
endif()

# 实时库宿主进程。产品目标，总是编出来。给了 --db-config 时按配置库点数定容量、定时查改库版本，
# 所以链 arp_db 和 arp_operate_modify（版本查询，arp/operate/config_watch.h）。
add_executable(arp_rtdbmng src/rtdbmng_main.cpp)
target_link_libraries(arp_rtdbmng PRIVATE arp_rtdb arp_db arp_operate_modify Qt5::Core)
set_target_properties(arp_rtdbmng PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(arp_rtdbmng PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
endif()

# 自检：顶层 ARP_BUILD_TESTS 打开时编入并注册成 CTest，单独配置时也编。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    enable_testing()

    # 进程内后端自检（原 arp_rtdb_selftest）。
    add_executable(arp_rtdb_inproc_check src/selftest.cpp)
    target_link_libraries(arp_rtdb_inproc_check PRIVATE arp_rtdb)
    set_target_properties(arp_rtdb_inproc_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    # 跨进程自检：父进程启动自身的 --child 子进程去附着。
    add_executable(arp_rtdb_ipc_check tests/ipc_check.cpp)
    # 版本不符的检查要改段头，所以要看到 src/ 下的内部布局头。
    target_include_directories(arp_rtdb_ipc_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(arp_rtdb_ipc_check PRIVATE arp_rtdb Qt5::Core)
    set_target_properties(arp_rtdb_ipc_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    # 持锁超时与接管的故障注入。直接按段内布局模拟持锁者崩溃，所以要能看到 src/ 下的内部头。
    add_executable(arp_rtdb_lock_check tests/lock_check.cpp)
    target_include_directories(arp_rtdb_lock_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(arp_rtdb_lock_check PRIVATE arp_rtdb Qt5::Core)
    set_target_properties(arp_rtdb_lock_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    # 宿主终止路径：正常终止与强制结束后段都释放，同名可再建。宿主路径由 CTest 传入。
    add_executable(arp_rtdb_term_check tests/term_check.cpp)
    target_link_libraries(arp_rtdb_term_check PRIVATE arp_rtdb Qt5::Core)
    set_target_properties(arp_rtdb_term_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_rtdb_inproc_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
        target_compile_options(arp_rtdb_ipc_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
        target_compile_options(arp_rtdb_lock_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
        target_compile_options(arp_rtdb_term_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
    endif()

    # 只读游标自检：两个读者各自读到，落后时报告丢失，出队不受影响。
    add_executable(arp_rtdb_cursor_check tests/cursor_check.cpp)
    target_link_libraries(arp_rtdb_cursor_check PRIVATE arp_rtdb Qt5::Core)
    set_target_properties(arp_rtdb_cursor_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    add_test(NAME rtdb_cursor COMMAND arp_rtdb_cursor_check)
    set_tests_properties(rtdb_cursor PROPERTIES TIMEOUT 60)
    add_test(NAME rtdb_inproc COMMAND arp_rtdb_inproc_check)
    # 父进程内部总超时 30 秒，CTest 给 60 秒余量。
    add_test(NAME rtdb_ipc COMMAND arp_rtdb_ipc_check)
    set_tests_properties(rtdb_ipc PROPERTIES TIMEOUT 60)
    add_test(NAME rtdb_lock COMMAND arp_rtdb_lock_check)
    set_tests_properties(rtdb_lock PROPERTIES TIMEOUT 90)
    add_test(NAME rtdb_term COMMAND arp_rtdb_term_check --host $<TARGET_FILE:arp_rtdbmng>)
    set_tests_properties(rtdb_term PROPERTIES TIMEOUT 90)
    # 宿主进程冒烟：建段、常驻 300 毫秒后释放，返回 0。
    add_test(NAME rtdb_daemon
        COMMAND arp_rtdbmng --instance-auto --run-for-ms 300)

    # 容量：计算规则、容量告警的限频，以及宿主按 SQLite 配置库的点数定容量、命令行覆盖、连不上库退回缺省。
    add_executable(arp_rtdb_capacity_check tests/capacity_check.cpp)
    target_link_libraries(arp_rtdb_capacity_check PRIVATE arp_rtdb arp_db Qt5::Core)
    set_target_properties(arp_rtdb_capacity_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(arp_rtdb_capacity_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
    add_dependencies(arp_rtdb_capacity_check arp_rtdbmng arp_db_sqlite)
    add_test(NAME rtdb_capacity COMMAND arp_rtdb_capacity_check
        --host $<TARGET_FILE:arp_rtdbmng>
        --driver $<TARGET_FILE:arp_db_sqlite>
        --schema ${CMAKE_CURRENT_SOURCE_DIR}/../../../db/ghlxagc-scada/sqlite/01_schema.sql)
    set_tests_properties(rtdb_capacity PROPERTIES TIMEOUT 120)

    # 性能基准：进程内单线程，以及前置、scada、历史存储三个进程同时读写共享段。
    # ctest 跑短模式（5000 点、2 秒），只核对正确性；完整规模用 --points 100000 手动跑。
    add_executable(arp_rtdb_perf_check tests/perf_check.cpp)
    target_link_libraries(arp_rtdb_perf_check PRIVATE arp_rtdb arp_core Qt5::Core)
    set_target_properties(arp_rtdb_perf_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(arp_rtdb_perf_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
    add_test(NAME rtdb_perf COMMAND arp_rtdb_perf_check)
    set_tests_properties(rtdb_perf PROPERTIES TIMEOUT 120)
endif()
