# 公共库 arp_core：UTF-8 与宽字符互转、控制台 UTF-8 设置、GNU 风格的命令行约定。
# 只依赖 C++11 标准库，不依赖 Qt，所以其他模块都可以链它。
# 只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(arp_core STATIC
    include/arp/core/text.h
    include/arp/core/cli.h
    include/arp/core/build_info.h
    src/text.cpp
    src/cli.cpp
    src/build_info.cpp
)

target_include_directories(arp_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        # 生成的 arp/core/version.h（顶层 CMake 配置时生成）。
        $<BUILD_INTERFACE:${ARP_GENERATED_DIR}>
)

set_target_properties(arp_core PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_options(arp_core PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")

# Windows 上 utf8Arguments 用 CommandLineToArgvW，在 shell32 里。
if(WIN32)
    target_link_libraries(arp_core PRIVATE shell32)
endif()

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，并注册成 CTest：core_text、core_cli。
if(ARP_BUILD_TESTS OR CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_executable(arp_core_text_check tests/text_check.cpp)
    target_link_libraries(arp_core_text_check PRIVATE arp_core)
    set_target_properties(arp_core_text_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(arp_core_text_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")
    add_test(NAME core_text COMMAND arp_core_text_check)

    add_executable(arp_core_cli_check tests/cli_check.cpp)
    target_link_libraries(arp_core_cli_check PRIVATE arp_core)
    set_target_properties(arp_core_cli_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(arp_core_cli_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")
    add_test(NAME core_cli COMMAND arp_core_cli_check)
endif()
