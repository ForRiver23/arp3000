# 公共库 arp_core：UTF-8 与宽字符互转、控制台 UTF-8 设置、GNU 风格的命令行约定、版本说明、崩溃报告。
# 只依赖 C++11 标准库和系统接口，不依赖 Qt，所以其他模块都可以链它。
# arp_core_runtime：产品程序的运行支撑（运行日志、按大小轮换的文件、日志目录规则、子进程的正常停止），依赖 Qt5::Core。
# 只从 qt/CMakeLists.txt 引入，总是从顶层配置构建。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(arp_core STATIC
    include/arp/core/text.h
    include/arp/core/cli.h
    include/arp/core/build_info.h
    include/arp/core/crash_report.h
    src/text.cpp
    src/cli.cpp
    src/build_info.cpp
    src/crash_report.cpp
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

# Windows 上 utf8Arguments 用 CommandLineToArgvW，在 shell32 里；崩溃报告的 MiniDumpWriteDump 在 dbghelp 里。
if(WIN32)
    target_link_libraries(arp_core PRIVATE shell32 dbghelp)
endif()

# 产品程序的运行支撑。产品程序经 arp_build_stamp（qt/cmake/products.cmake）链它，arp_launcher 也直接用。
find_package(Qt5 REQUIRED COMPONENTS Core)
add_library(arp_core_runtime STATIC
    include/arp/core/rotating_file.h
    include/arp/core/product_runtime.h
    include/arp/core/process_stop.h
    src/rotating_file.cpp
    src/product_runtime.cpp
    src/process_stop.cpp
)
target_link_libraries(arp_core_runtime PUBLIC arp_core Qt5::Core)
set_target_properties(arp_core_runtime PROPERTIES
    CXX_STANDARD 11
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_compile_options(arp_core_runtime PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")

# 自检：顶层 ARP_BUILD_TESTS（缺省 ON）时编入，并注册成 CTest：core_text、core_cli、core_runtime。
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

    add_executable(arp_core_runtime_check tests/runtime_check.cpp)
    target_link_libraries(arp_core_runtime_check PRIVATE arp_core_runtime arp_core Qt5::Core)
    set_target_properties(arp_core_runtime_check PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_compile_options(arp_core_runtime_check PRIVATE "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra;-Wpedantic;-Werror>")
    add_test(NAME core_runtime COMMAND arp_core_runtime_check)
endif()
