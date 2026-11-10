cmake_minimum_required(VERSION 3.5)

# 在 project() 之前锁定 C++11，之后创建的目标都继承该标准。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cxx11.cmake")

project(arp3000 LANGUAGES CXX)

find_package(Qt5 REQUIRED COMPONENTS Core)

# 编译器选项放在目标之前，子目录才能继承。MSVC 与 GCC/Clang 在该文件里分开。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler_flags.cmake")

# 各模块的自检程序随顶层一起编，并在各自目录里用 add_test 注册。ctest 在构建目录下运行。
option(ARP_BUILD_TESTS "编入各模块的自检程序并注册成 CTest" ON)
if(ARP_BUILD_TESTS)
    enable_testing()
endif()

add_executable(arp3000 src/main.cpp)
target_link_libraries(arp3000 Qt5::Core)

# 模块可以晚于顶层落地。只有该目录自己的 CMakeLists.txt 已存在时才纳入构建。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/model/CMakeLists.txt)
    add_subdirectory(src/model)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/acquire/CMakeLists.txt)
    add_subdirectory(src/acquire)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/operate/CMakeLists.txt)
    add_subdirectory(src/operate)
endif()

# standby 放在 studio 前面，studio 才能在配置时看到 arp_standby。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/standby/CMakeLists.txt)
    add_subdirectory(src/standby)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/proto_debug/CMakeLists.txt)
    add_subdirectory(src/proto_debug)
endif()

# 以下目录由后续 PR 落地。仍按“有 CMakeLists.txt 才纳入”接入。
# proto_page 依赖已经存在的 arp_proto_debug，所以排在 proto_debug 之后。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/proto_page/CMakeLists.txt)
    add_subdirectory(src/proto_page)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/symbols/CMakeLists.txt)
    add_subdirectory(src/symbols)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbsync/CMakeLists.txt)
    add_subdirectory(src/dbsync)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbmodify/CMakeLists.txt)
    add_subdirectory(src/dbmodify)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/rtdb/CMakeLists.txt)
    add_subdirectory(src/rtdb)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/netbus/CMakeLists.txt)
    add_subdirectory(src/netbus)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/protocol/CMakeLists.txt)
    add_subdirectory(src/protocol)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/scada/CMakeLists.txt)
    add_subdirectory(src/scada)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/import/CMakeLists.txt)
    add_subdirectory(src/import)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/canvas/CMakeLists.txt)
    add_subdirectory(src/canvas)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/commcfg/CMakeLists.txt)
    add_subdirectory(src/commcfg)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbcfg/CMakeLists.txt)
    add_subdirectory(src/dbcfg)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/report/CMakeLists.txt)
    add_subdirectory(src/report)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/draw/CMakeLists.txt)
    add_subdirectory(src/draw)
endif()

# studio 放在各页面模块之后，才能链上已经生成的目标，避免再添加一次同名库。
# dbmaint 还没有 studio 要挂的 DbMaintPage，所以排在 studio 后面，只编库和演示。
# realtime 的页会带六个页签。壳的自检还不允许，所以也排在 studio 后面，只编库和演示。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/studio/CMakeLists.txt)
    add_subdirectory(src/studio)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/dbmaint/CMakeLists.txt)
    add_subdirectory(src/dbmaint)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/realtime/CMakeLists.txt)
    add_subdirectory(src/realtime)
endif()

# 主程序放在画面、绘图和实时页之后，才能链上 arp_canvas / arp_draw / arp_realtime。
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/client/CMakeLists.txt)
    add_subdirectory(src/client)
endif()
