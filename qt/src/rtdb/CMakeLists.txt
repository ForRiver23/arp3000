cmake_minimum_required(VERSION 3.5)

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

add_library(arp_rtdb
    src/rtdb_mng.cpp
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

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_rtdb_selftest src/selftest.cpp)
    target_link_libraries(arp_rtdb_selftest PRIVATE arp_rtdb)
    set_target_properties(arp_rtdb_selftest PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(arp_rtdb_selftest PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-pedantic;-Werror>")
    endif()
endif()
