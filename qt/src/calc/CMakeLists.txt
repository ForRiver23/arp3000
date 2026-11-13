# 单独配置本目录时才声明工程。被上级 add_subdirectory 接入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.16)
    project(arp_calc LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core)

function(arp_calc_use_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
endfunction()

# 计算引擎：Lua 5.4 沙箱、公共函数库、Excel 公式翻译、计算量接口。只依赖 Qt Core 和 arp_lua。
add_library(arp_calc STATIC
    src/calculation_program.cpp
    src/engine.cpp
    src/excel_translator.cpp
    src/library_source.cpp
    src/library_source.h
    src/value.cpp
    include/arp/calc/calculation_program.h
    include/arp/calc/engine.h
    include/arp/calc/excel_translator.h
    include/arp/calc/point_source.h
    include/arp/calc/value.h)
target_include_directories(arp_calc PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(arp_calc PUBLIC Qt5::Core PRIVATE arp_lua)
arp_calc_use_cxx11(arp_calc)

# 自检：顶层 ARP_BUILD_TESTS 打开时注册；单独配置本目录时也注册。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
        enable_testing()
    endif()
    add_executable(arp_calc_engine_check tests/engine_check.cpp)
    target_link_libraries(arp_calc_engine_check PRIVATE arp_calc arp_core Qt5::Core)
    arp_calc_use_cxx11(arp_calc_engine_check)
    add_test(NAME calc_engine COMMAND arp_calc_engine_check)
endif()
