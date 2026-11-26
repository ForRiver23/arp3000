// 程序的版本说明：命令行 -v、--version 和界面「关于」用同一份。
//
// 编译时间：产品程序链接 arp_build_stamp（qt/cmake/build_stamp.cmake，每次构建重新生成），
// 它在程序启动前（静态初始化）调 setBuildTime 登记。没有登记的程序（自检、演示）不显示编译时间。

#ifndef ARP_CORE_BUILD_INFO_H
#define ARP_CORE_BUILD_INFO_H

#include "arp/core/export.h"

#include <string>

namespace arp {
namespace core {

// 登记编译时间（本机时间，形如 2026-11-17 10:20:30）。只给 arp_build_stamp 调。
ARP_CORE_EXPORT void setBuildTime(const char *text);

// 登记过的编译时间；没登记时是空串。
ARP_CORE_EXPORT std::string buildTime();

// 版本说明，UTF-8，换行结尾：
//   <program> <版本> (<提交号>)        取不到提交号时没有括号部分
//   编译时间：<时间>                    登记过才有这一行
ARP_CORE_EXPORT std::string versionText(const std::string &program);

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_BUILD_INFO_H
