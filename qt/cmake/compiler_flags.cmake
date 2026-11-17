# 作用于当前目录以及之后 add_subdirectory 进来的目标。
# 必须在 project() 之后 include，这时才知道编译器。
# MSVC 加 /utf-8 和 Release 的调试信息。-Wall/-Wextra 和 __cplusplus == 201103L 只给 GCC/Clang。

if(MSVC)
    add_compile_options(/utf-8)
    # Release 也生成 PDB，供分析崩溃转储（minidump）。/Z7 把调试信息放进 .obj，并行编译不争同一个
    # PDB；链接时 /DEBUG 汇总成每个程序一份 PDB。/DEBUG 缺省会关掉 /OPT:REF、/OPT:ICF，这里重新打开，
    # 生成的代码与不带调试信息时相同。
    add_compile_options("$<$<CONFIG:Release>:/Z7>")
    add_link_options("$<$<CONFIG:Release>:/DEBUG;/OPT:REF;/OPT:ICF>")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-Wall -Wextra)
    set(_arp3000_cxx11_check "${CMAKE_CURRENT_LIST_DIR}/cxx11_check.h")
    add_compile_options(
        "$<$<COMPILE_LANGUAGE:CXX>:-include>"
        "$<$<COMPILE_LANGUAGE:CXX>:${_arp3000_cxx11_check}>"
    )
    unset(_arp3000_cxx11_check)
endif()
