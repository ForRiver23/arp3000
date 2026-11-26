// 崩溃报告：程序因访问违例、除零、非法指令、abort（含 qFatal、未捕获的异常）而终止时，
// 留一份可以分析的记录，然后仍按崩溃终止，父进程（arp_launcher）看到的是崩溃退出。
//
// Windows：在报告目录写 minidump，<程序>-<年月日>-<时分秒>-<进程号>.dmp。
//   用同一次构建的 PDB（安装组件 symbols）在 WinDbg 或 Visual Studio 里打开。
//   进程以异常码退出，不弹系统错误框。
// Linux：在报告目录写文本，<程序>-<年月日>-<时分秒>-<进程号>.txt。
//   内容是信号、出错地址、版本、调用栈。写完后恢复缺省处理并重新发出同一信号。
//
// 两个平台都往 stderr 写一行说明（Linux 连同调用栈），launcher 把子进程的 stderr 记进日志。
// 报告目录为空串时只写 stderr。只依赖标准库和系统接口，信号处理里只做异步信号安全的操作。

#ifndef ARP_CORE_CRASH_REPORT_H
#define ARP_CORE_CRASH_REPORT_H

#include "arp/core/export.h"

#include <string>

namespace arp {
namespace core {

// 装上崩溃处理。program 是报告文件名的前缀（只用字母、数字、下划线、短横线，其他字符换成 _），
// reportDir 是 UTF-8 路径，必须已经存在；空串表示不写文件。版本说明（versionText）在安装时取，
// 所以应在登记编译时间之后调用。可以重复调用，后一次的参数生效。失败时写 error 并返回 false。
ARP_CORE_EXPORT bool installCrashReport(const std::string &program, const std::string &reportDir,
                                        std::string *error);

// 报告文件的扩展名：Windows 是 ".dmp"，其他平台是 ".txt"。
ARP_CORE_EXPORT std::string crashReportSuffix();

// 本进程可执行文件的完整路径，UTF-8。取不到时返回空串。
ARP_CORE_EXPORT std::string executablePath();

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_CRASH_REPORT_H
