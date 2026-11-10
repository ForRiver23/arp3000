# 全树锁定 ISO C++11。顶层 CMakeLists.txt 在 project() 之前 include 本文件，
# 之后创建的目标（含 add_subdirectory 进来的模块）都继承这三项。
# 普通 set 会盖住命令行上的 -D，避免被抬到 C++14/17 或 gnu++11。
# MSVC 的 /utf-8，以及 GCC/Clang 的警告和 __cplusplus 检查，在 compiler_flags.cmake。

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# MSVC 没有 C++11 档位，最低是 C++14（CMake 不加 /std，缺省就是 C++14）。源码仍按 C++11 写，
# C++11 锁定以 GCC/Clang 为准；各模块的版本守卫在 MSVC 上只拒绝 C++17 及以上。
