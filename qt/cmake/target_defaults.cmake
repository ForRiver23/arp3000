# 目标的公共编译设置。顶层 CMakeLists.txt 在 compiler_flags.cmake 之后 include，之后各模块都能调用。
#
#   arp_target_defaults(<目标>... [EXTRA_WARNINGS <选项>...])
#
# 对每个目标：
# - C++11：CXX_STANDARD 11、CXX_STANDARD_REQUIRED ON、CXX_EXTENSIONS OFF。与 cxx11.cmake 的全树设置相同，
#   写在目标上，目标自己就带着锁定，不靠目录变量。
# - GCC/Clang 上加 -Wall -Wextra 和 EXTRA_WARNINGS 给的选项（例如 -Wpedantic、-pedantic、-Werror），
#   MSVC 上不加。-Wall -Wextra 与 compiler_flags.cmake 的全树选项相同，CMake 合并编译选项时去掉重复，
#   命令行不变。
#
# 以前每个目标各写一遍 set_target_properties(... CXX_STANDARD 11 ...) 和
# target_compile_options(... "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:-Wall;-Wextra...>")，现在都改成调用这里。
# AUTOMOC、OUTPUT_NAME 这类与目标用途有关的属性仍在模块里各自写。

function(arp_target_defaults)
    cmake_parse_arguments(ARP_DEFAULTS "" "" "EXTRA_WARNINGS" ${ARGN})
    if(NOT ARP_DEFAULTS_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "arp_target_defaults：没有给目标")
    endif()
    set(_arp_warnings -Wall -Wextra ${ARP_DEFAULTS_EXTRA_WARNINGS})
    foreach(_arp_target IN LISTS ARP_DEFAULTS_UNPARSED_ARGUMENTS)
        if(NOT TARGET ${_arp_target})
            message(FATAL_ERROR "arp_target_defaults：${_arp_target} 不是目标")
        endif()
        set_target_properties(${_arp_target} PROPERTIES
            CXX_STANDARD 11
            CXX_STANDARD_REQUIRED ON
            CXX_EXTENSIONS OFF)
        target_compile_options(${_arp_target} PRIVATE
            "$<$<NOT:$<CXX_COMPILER_ID:MSVC>>:${_arp_warnings}>")
    endforeach()
endfunction()
