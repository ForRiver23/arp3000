# 作用于当前目录以及之后 add_subdirectory 进来的目标。
# 必须在 project() 之后 include，这时才知道编译器。
# MSVC 只加 /utf-8。-Wall/-Wextra 和 __cplusplus == 201103L 只给 GCC/Clang。

if(MSVC)
    add_compile_options(/utf-8)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    add_compile_options(-Wall -Wextra)
    set(_arp3000_cxx11_check "${CMAKE_CURRENT_LIST_DIR}/cxx11_check.h")
    add_compile_options(
        "$<$<COMPILE_LANGUAGE:CXX>:-include>"
        "$<$<COMPILE_LANGUAGE:CXX>:${_arp3000_cxx11_check}>"
    )
    unset(_arp3000_cxx11_check)
endif()
