cmake_minimum_required(VERSION 3.5)

# 本目录可单独配置。根工程以后用 add_subdirectory 引入时，不再重复建工程。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(arp_realtime LANGUAGES CXX)
endif()

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

find_package(Qt5 REQUIRED COMPONENTS Widgets Core)

add_library(arp_realtime STATIC
    column_spec.h
    column_spec.cpp
    memory_store.h
    memory_store.cpp
    realtime_table_model.h
    realtime_table_model.cpp
    binding_model.h
    binding_model.cpp
    command_trace_model.h
    command_trace_model.cpp
    realtime_style.h
    realtime_style.cpp
    realtime_page.h
    realtime_page.cpp
    realtime_self_check.h
    realtime_self_check.cpp
)

target_include_directories(arp_realtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_options(arp_realtime PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_realtime PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_realtime PUBLIC Qt5::Widgets Qt5::Core arp_ui)

add_executable(arp_realtime_demo
    demo/main.cpp
)
target_compile_options(arp_realtime_demo PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic>")
set_target_properties(arp_realtime_demo PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    AUTOMOC ON
)
target_link_libraries(arp_realtime_demo PRIVATE arp_realtime)

# --check 自己退出，不进入事件循环。
# 自检要量文字宽高。MSVC 上的离屏平台没有字库，量出的尺寸不可信，所以 Windows 上改用本机平台。
if(ARP_BUILD_TESTS)
    if(WIN32)
        set(ARP_REALTIME_CHECK_PLATFORM windows)
    else()
        set(ARP_REALTIME_CHECK_PLATFORM offscreen)
    endif()
    add_test(NAME realtime_check COMMAND arp_realtime_demo --check)
    set_tests_properties(realtime_check PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=${ARP_REALTIME_CHECK_PLATFORM}")
endif()
