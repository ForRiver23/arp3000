cmake_minimum_required(VERSION 3.16)

project(arp_db LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

find_package(Qt5 5.12 REQUIRED COMPONENTS Core Sql)

function(arp_db_use_cxx11 target_name)
    target_compile_options(${target_name} PRIVATE -std=c++11 -Wall -Wextra -Wpedantic)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
endfunction()

add_compile_options(-std=c++11)

# 主库只链接 Qt5::Core。三个 MODULE 各自链接 Qt5::Sql，不加入 arp_db。
add_library(arp_db SHARED
    src/arp_db.cpp
)
target_include_directories(arp_db
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_compile_definitions(arp_db PRIVATE ARP_DB_BUILDING)
target_link_libraries(arp_db PUBLIC Qt5::Core)
arp_db_use_cxx11(arp_db)
set_target_properties(arp_db PROPERTIES
    OUTPUT_NAME arp_db
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    POSITION_INDEPENDENT_CODE ON
)

function(arp_db_assert_core_only target_name)
    get_target_property(_libs ${target_name} LINK_LIBRARIES)
    get_target_property(_iface ${target_name} INTERFACE_LINK_LIBRARIES)
    set(_all "${_libs};${_iface}")
    string(TOLOWER "${_all}" _lower)
    if(_lower MATCHES "qt5::sql|qt5sql|qmysql|qoci|qodbc|arp_db_mysql|arp_db_oracle|arp_db_dameng")
        message(FATAL_ERROR "${target_name} must not link Qt5::Sql or a database driver: ${_all}")
    endif()
    if(NOT _all MATCHES "Qt5::Core")
        message(FATAL_ERROR "${target_name} must link Qt5::Core, got: ${_all}")
    endif()
endfunction()

arp_db_assert_core_only(arp_db)

function(arp_db_add_driver target_name source_file)
    add_library(${target_name} MODULE ${source_file})
    target_include_directories(${target_name}
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(${target_name} PRIVATE Qt5::Core Qt5::Sql)
    target_compile_definitions(${target_name} PRIVATE ARP_DB_DRIVER_BUILD)
    arp_db_use_cxx11(${target_name})
    set_target_properties(${target_name} PROPERTIES
        OUTPUT_NAME ${target_name}
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON
        POSITION_INDEPENDENT_CODE ON
    )

    get_target_property(_libs ${target_name} LINK_LIBRARIES)
    if(NOT _libs MATCHES "Qt5::Sql")
        message(FATAL_ERROR "${target_name} must link Qt5::Sql, got: ${_libs}")
    endif()
    if(NOT _libs MATCHES "Qt5::Core")
        message(FATAL_ERROR "${target_name} must link Qt5::Core, got: ${_libs}")
    endif()
    if(_libs MATCHES "(^|;)arp_db($|;)")
        message(FATAL_ERROR "${target_name} must not link arp_db")
    endif()
endfunction()

arp_db_add_driver(arp_db_mysql drivers/mysql/mysql_driver.cpp)
arp_db_add_driver(arp_db_oracle drivers/oracle/oracle_driver.cpp)
arp_db_add_driver(arp_db_dameng drivers/dameng/dameng_driver.cpp)

add_executable(arp_db_load_example examples/load_example.cpp)
target_link_libraries(arp_db_load_example PRIVATE arp_db)
arp_db_use_cxx11(arp_db_load_example)
set_target_properties(arp_db_load_example PROPERTIES
    BUILD_RPATH "${CMAKE_BINARY_DIR}"
)

get_target_property(_example_libs arp_db_load_example LINK_LIBRARIES)
string(TOLOWER "${_example_libs}" _example_lower)
if(_example_lower MATCHES "qt5::sql|qt5sql|arp_db_mysql|arp_db_oracle|arp_db_dameng")
    message(FATAL_ERROR "arp_db_load_example must only link arp_db, got: ${_example_libs}")
endif()
