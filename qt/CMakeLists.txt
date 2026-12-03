cmake_minimum_required(VERSION 3.16)

# 在 project() 之前锁定 C++11，之后创建的目标都继承该标准。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cxx11.cmake")

project(arp3000 VERSION 0.1.0 LANGUAGES CXX)

# 所有静态辅助库统一编 -fPIC，保证在 Linux 上可被 SHARED 共享库与 MODULE 插件安全链接。
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# 生成 compile_commands.json，供 qt/tools/gcc-check.py 读取各文件的包含目录与宏。
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 版本只有一个来源：上面的 VERSION。提交号配置时从 git 取（短哈希，工作区有改动带 -dirty）；
# 取不到（没有 git、不是仓库）就只用版本号。生成的 arp/core/version.h 在构建目录的 generated/ 下。
# 改了提交后要重新配置（cmake 再跑一次）才会刷新提交号。
execute_process(
    COMMAND git -C "${CMAKE_CURRENT_SOURCE_DIR}" describe --always --dirty --abbrev=7
    OUTPUT_VARIABLE ARP_BUILD_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE ARP_GIT_RESULT
    ERROR_QUIET)
if(NOT ARP_GIT_RESULT EQUAL 0)
    set(ARP_BUILD_COMMIT "")
endif()
set(ARP_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/include/arp/core/version.h.in"
    "${ARP_GENERATED_DIR}/arp/core/version.h"
    @ONLY)

find_package(Qt5 REQUIRED COMPONENTS Core)

# 编译器选项放在目标之前，子目录才能继承。MSVC 与 GCC/Clang 在该文件里分开。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler_flags.cmake")
# 各目标的 C++11 属性和 GCC 警告选项：arp_target_defaults(<目标> [EXTRA_WARNINGS ...])。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/target_defaults.cmake")
# 共享基础库导出与后台服务插件辅助：arp_shared_export / arp_add_service_plugin。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/service_plugin.cmake")

# 统一构建目录输出布局（借鉴 NS3000-S）：
#   bin/           产品可执行程序与共享动态库（Windows）/ 数据库驱动、i18n/
#   bin/modules/   后台服务插件（arp_mod_*）
#   bin/tests/     自检可执行程序（*_check）与测试专用插件（由 cmake/products.cmake 收口）
#   bin/demos/     演示与示例程序（ARP_BUILD_DEMOS=ON 时生成，由 cmake/products.cmake 收口）
#   lib/           静态库与导入库；Linux 共享库也放 lib/，通过 RPATH $ORIGIN/../lib 自动定位
#   symbols/       MSVC 的 PDB 调试符号，不与 exe/dll 混放
#   generated/     生成头文件、版本戳、Windows 图标 .rc 与中间译文 .qm
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
if(WIN32)
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
else()
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
    set(CMAKE_BUILD_WITH_INSTALL_RPATH OFF)
    set(CMAKE_INSTALL_RPATH "$ORIGIN/../lib:$ORIGIN")
endif()
if(MSVC)
    set(CMAKE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/symbols")
    set(CMAKE_COMPILE_PDB_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/symbols/obj")
endif()

# 各模块的自检程序随顶层一起编，并在各自目录里用 add_test 注册。ctest 在构建目录下运行。
option(ARP_BUILD_TESTS "编入各模块的自检程序并注册成 CTest" ON)
if(ARP_BUILD_TESTS)
    enable_testing()
endif()

# 演示程序（各模块的 *_demo、*_editor 等）是否编入。模块目录读取这个变量决定是否创建演示目标。
# 缺省 OFF：日常构建不编演示。CI 的 linux-demos 作业打开它编一次并跑 ctest（含 proto_page_smoke）。
# 产品安装不含演示，与这个开关无关。
option(ARP_BUILD_DEMOS "编入各模块的演示程序" OFF)

# 产品清单、安装布局、windeployqt。安装段在整个 qt/ 配置结束时计算，放在这里不影响下面纳入的模块。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/products.cmake")
arp_products_schedule()

# ============================================================================
# 一、第三方与平台基础库（核心、插件宿主、数据模型、公共界面、数据库驱动、实时库、计算引擎、图符、配置）
# ============================================================================

# 第三方源码（Lua 等），供 arp_calc 使用。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/third_party/CMakeLists.txt)
    add_subdirectory(third_party)
endif()

# 公共库 arp_core 不依赖 Qt，排在所有业务模块之前，各模块都可以链它。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/core/CMakeLists.txt)
    add_subdirectory(src/core)
endif()

# 后台服务插件统一宿主 arp_service：排在 core 之后、各后台插件模块之前，供自检和产品共用。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/service/CMakeLists.txt)
    add_subdirectory(src/service)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/model/CMakeLists.txt)
    add_subdirectory(src/model)
endif()

# arp_ui 是共享界面库并提供 arp_ui_app_icon / arp_ui_add_layout_tests，排在 operate 及全部界面模块之前。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/ui/CMakeLists.txt)
    add_subdirectory(src/ui)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/acquire/CMakeLists.txt)
    add_subdirectory(src/acquire)
endif()

# 统一数据库接口、四个驱动与用户/在线修改库；后续大量自检通过 TARGET arp_db_sqlite 判断，排在基础层。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/operate/CMakeLists.txt)
    add_subdirectory(src/operate)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/rtdb/CMakeLists.txt)
    add_subdirectory(src/rtdb)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/netbus/CMakeLists.txt)
    add_subdirectory(src/netbus)
endif()

# 计算引擎 arp_calc（报表公式、计算量、五防规则、顺控判据共用，内核是 third_party 的 Lua）。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/calc/CMakeLists.txt)
    add_subdirectory(src/calc)
endif()

# 图符库 arp_symbols 与纯头文件目标 arp_symbols_headers（供 arp_config 使用）。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/symbols/CMakeLists.txt)
    add_subdirectory(src/symbols)
endif()

# 配置装载库依赖 arp_db、arp_model、arp_acquire、arp_symbols_headers，放在它们之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/config/CMakeLists.txt)
    add_subdirectory(src/config)
endif()

# ============================================================================
# 二、规约、主备同步、历史存储、五防与后台服务插件
# ============================================================================

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/protocol/CMakeLists.txt)
    add_subdirectory(src/protocol)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/proto_debug/CMakeLists.txt)
    add_subdirectory(src/proto_debug)
endif()

# proto_page 依赖已经存在的 arp_proto_debug，排在 proto_debug 之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/proto_page/CMakeLists.txt)
    add_subdirectory(src/proto_page)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbsync/CMakeLists.txt)
    add_subdirectory(src/dbsync)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbmodify/CMakeLists.txt)
    add_subdirectory(src/dbmodify)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/standby/CMakeLists.txt)
    add_subdirectory(src/standby)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/scada/CMakeLists.txt)
    add_subdirectory(src/scada)
endif()

# 历史存储进程依赖 arp_config、arp_rtdb、arp_scada_run、arp_db、arp_acquire，放在它们之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/hisstore/CMakeLists.txt)
    add_subdirectory(src/hisstore)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/front/CMakeLists.txt)
    add_subdirectory(src/front)
endif()

# 五防 arp_wf：一体化规则校验用 arp_calc，独立五防装置链路用 arp_front_transport，排在它们之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/wf/CMakeLists.txt)
    add_subdirectory(src/wf)
endif()

# 告警声音进程 arp_soundplay：arp_client 经本地套接字发命令，声卡在运行时接。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/soundplay/CMakeLists.txt)
    add_subdirectory(src/soundplay)
endif()

# 进程拉起与守护 arp_launcher：依赖 arp_core 的命令行约定。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/launcher/CMakeLists.txt)
    add_subdirectory(src/launcher)
endif()

# 独立顺控与 IEC 61850 保护定值区切换服务插件 arp_seqctrl（按需启用，缺省关闭）。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/seqctrl/CMakeLists.txt)
    add_subdirectory(src/seqctrl)
endif()

# ============================================================================
# 三、界面业务库与组态分区（studio_core 排在各 *_studio 适配库之前）
# ============================================================================

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/realtime/CMakeLists.txt)
    add_subdirectory(src/realtime)
endif()

# 分离式前置机框架 arp_fep（含中心汇聚/前置桥接插件、下发工具及依赖 arp_realtime 的无库监视界面）。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/fep/CMakeLists.txt)
    add_subdirectory(src/fep)
endif()

# 历史数据查询 arp_history：读 hisstore 的历史数据和事件表，排在 hisstore 之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/history/CMakeLists.txt)
    add_subdirectory(src/history)
endif()

# 曲线查询 arp_trend：链 arp_history、hisstore、arp_realtime，排在它们之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/trend/CMakeLists.txt)
    add_subdirectory(src/trend)
endif()

# studio 提供外框库 arp_studio_core，排在各组态分区之前使 TARGET arp_studio_core 可见；
# 可执行文件 arp_studio 链各 *_studio 适配库由 CMake 在生成时解析。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/studio/CMakeLists.txt)
    add_subdirectory(src/studio)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/canvas/CMakeLists.txt)
    add_subdirectory(src/canvas)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/commcfg/CMakeLists.txt)
    add_subdirectory(src/commcfg)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/report/CMakeLists.txt)
    add_subdirectory(src/report)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbcfg/CMakeLists.txt)
    add_subdirectory(src/dbcfg)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbmaint/CMakeLists.txt)
    add_subdirectory(src/dbmaint)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/import/CMakeLists.txt)
    add_subdirectory(src/import)
endif()

# 场站 AGVC 自动闭环控制独立服务插件与组态分区（按需启用，缺省关闭）。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/agvc/CMakeLists.txt)
    add_subdirectory(src/agvc)
endif()

# ============================================================================
# 四、顶层界面产品程序
# ============================================================================

# 系统维护 arp_maint：组态工具外框上只装「系统维护」分区，链 arp_studio_core 与 arp_dbmaint_studio。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/maint/CMakeLists.txt)
    add_subdirectory(src/maint)
endif()

# 运行主程序 arp_client：链画布、实时数据、五防、报表、历史、曲线、报文监视与告警声音，排在全部业务库之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/client/CMakeLists.txt)
    add_subdirectory(src/client)
endif()

# ============================================================================
# 五、顶层自检与系统级自检（排在所有模块之后）
# ============================================================================

if(ARP_BUILD_TESTS)
    # 顶层自检程序：输出产品名和 C++11，并支持 --help、--version。ctest 名仍是 arp3000_cxx11。
    add_executable(arp_cxx11_check src/main.cpp)
    target_link_libraries(arp_cxx11_check PRIVATE arp_core Qt5::Core)
    arp_target_defaults(arp_cxx11_check)
    add_test(NAME arp3000_cxx11 COMMAND arp_cxx11_check)
    set_tests_properties(arp3000_cxx11 PROPERTIES PASS_REGULAR_EXPRESSION "C\\+\\+11")

    # 系统级自检 arp_system_check 与全流程真库自检 arp_mysql_flow_check。
    add_subdirectory(tests)
endif()

# ============================================================================
# 六、打包（CPack）
# ============================================================================

# 打包：CPack 生成 Windows ZIP、Linux TGZ。内容就是安装布局（cmake/products.cmake 的 install 规则），
# 顶层目录名是 arp3000-<版本>-<平台>。在构建目录里执行 cpack -C Release 生成。
if(WIN32)
    set(ARP_PLATFORM_TAG "win64")
    set(CPACK_GENERATOR "ZIP")
else()
    set(ARP_PLATFORM_TAG "linux-x86_64")
    set(CPACK_GENERATOR "TGZ")
endif()
set(CPACK_PACKAGE_NAME "arp3000")
set(CPACK_PACKAGE_VENDOR "arp3000")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "arp3000 厂站 SCADA（Qt 5 重写）")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_FILE_NAME "arp3000-${PROJECT_VERSION}-${ARP_PLATFORM_TAG}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_STRIP_FILES OFF)
include(CPack)
