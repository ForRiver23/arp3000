cmake_minimum_required(VERSION 3.5)

# 被上级工程 add_subdirectory 引入时不再调用 project()。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_dbmaint LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC OFF)
set(CMAKE_AUTORCC OFF)

find_package(Qt5 REQUIRED COMPONENTS Core Widgets)

function(arp_dbmaint_cxx11 target_name)
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target_name} PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
    endif()
endfunction()

set(ARP_DBMAINT_SOURCES
    dbmaint_schema.cpp
    dbmaint_style.cpp
    dbmaint_sql.cpp
    dbmaint_session.cpp
    dbmaint_memory_session.cpp
    dbmaint_library_session.cpp
    dbmaint_hooks.cpp
    dbmaint_service.cpp
    dbmaint_model.cpp
    dbmaint_worker.cpp
    dbmaint_window.cpp
)

add_library(arp_dbmaint STATIC ${ARP_DBMAINT_SOURCES})
target_include_directories(arp_dbmaint PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(arp_dbmaint PUBLIC Qt5::Core Qt5::Widgets)
arp_dbmaint_cxx11(arp_dbmaint)

add_executable(arp_dbmaint_demo
    demo_main.cpp
    demo_data.cpp
    self_check.cpp
)
target_link_libraries(arp_dbmaint_demo PRIVATE arp_dbmaint Qt5::Core Qt5::Widgets)
arp_dbmaint_cxx11(arp_dbmaint_demo)

function(arp_dbmaint_reject_sql target_name)
    get_target_property(_libs ${target_name} LINK_LIBRARIES)
    string(TOLOWER "${_libs}" _lower)
    if(_lower MATCHES "qt5::sql")
        message(FATAL_ERROR "${target_name} must not link Qt5::Sql")
    endif()
endfunction()

arp_dbmaint_reject_sql(arp_dbmaint)
arp_dbmaint_reject_sql(arp_dbmaint_demo)

# 自检：arp_dbmaint_demo --self-test 自己退出，返回 0 表示通过。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_test(NAME arp_dbmaint_self_test COMMAND arp_dbmaint_demo --self-test)
    set_tests_properties(arp_dbmaint_self_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
