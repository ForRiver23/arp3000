// 由 compiler_flags.cmake 仅在 GCC/Clang 的 C++ 编译命令里 -include。
// MSVC 不插入本检查：它的 C++11 模式不会把 __cplusplus 报成 201103L。
#if __cplusplus != 201103L
#error arp3000 requires __cplusplus == 201103L
#endif
