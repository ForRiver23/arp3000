# 编译时间：每次构建时由目标 arp_build_stamp_gen 以脚本方式运行（cmake -DOUT=<文件> -P build_stamp.cmake），
# 把当前本机时间写进 OUT 指向的源文件。产品程序链接由它编出的 arp_build_stamp，启动前把编译时间登记给
# arp_core（arp/core/build_info.h），-v、--version 和界面「关于」都显示它。
#
# 同一个静态初始化里接着调 startProductRuntime（arp/core/product_runtime.h）装上崩溃报告和运行日志，
# 各产品程序的 main 不用改。放在登记编译时间之后，崩溃报告里的版本说明才带编译时间。

if(NOT OUT)
    message(FATAL_ERROR "build_stamp.cmake 需要 -DOUT=<生成的源文件>")
endif()

string(TIMESTAMP _arp_now "%Y-%m-%d %H:%M:%S")
file(WRITE "${OUT}"
"// 由 qt/cmake/build_stamp.cmake 在每次构建时生成，不要手改。\n"
"#include \"arp/core/build_info.h\"\n"
"#include \"arp/core/product_runtime.h\"\n"
"\n"
"namespace {\n"
"\n"
"struct BuildStamp {\n"
"    BuildStamp() {\n"
"        arp::core::setBuildTime(\"${_arp_now}\");\n"
"        arp::core::startProductRuntime();\n"
"    }\n"
"};\n"
"\n"
"const BuildStamp kBuildStamp;\n"
"\n"
"}  // namespace\n")
