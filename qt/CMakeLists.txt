cmake_minimum_required(VERSION 3.5)

# 在 project() 之前锁定 C++11，之后创建的目标都继承该标准。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/cxx11.cmake")

project(arp3000 LANGUAGES CXX)

find_package(Qt5 REQUIRED COMPONENTS Core)

# 编译器选项放在目标之前，子目录才能继承。MSVC 与 GCC/Clang 在该文件里分开。
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/compiler_flags.cmake")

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

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/studio/CMakeLists.txt)
    add_subdirectory(src/studio)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/standby/CMakeLists.txt)
    add_subdirectory(src/standby)
endif()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/proto_debug/CMakeLists.txt)
    add_subdirectory(src/proto_debug)
endif()
