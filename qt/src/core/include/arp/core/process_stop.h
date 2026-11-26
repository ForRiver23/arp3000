// 子进程的正常停止：arp_launcher 停受管进程、自检停产品程序都用这一份。
//
// 其他平台：terminate，即 SIGTERM。
// Windows：控制台程序收不到 terminate（Qt 发的是 WM_CLOSE）。启动前用 prepareGracefulStop 把子进程放进
// 新的进程组，本进程有控制台时让它共享这个控制台；停止时给它的进程组发 CTRL_BREAK_EVENT，子进程收尾退出
// （产品程序用 SetConsoleCtrlHandler 或 SIGBREAK 接它）。本进程没有控制台时（作为服务运行，或 CI 里）
// 发不出去，requestGracefulStop 返回 false，由调用方强制结束。

#ifndef ARP_CORE_PROCESS_STOP_H
#define ARP_CORE_PROCESS_STOP_H

#include "arp/core/export.h"

class QProcess;

namespace arp {
namespace core {

// 在 start 之前调用。其他平台什么也不做。
ARP_CORE_RUNTIME_EXPORT void prepareGracefulStop(QProcess *process);

// 请子进程正常退出，不等待。发出去了返回 true（其他平台总是 true）。
ARP_CORE_RUNTIME_EXPORT bool requestGracefulStop(QProcess *process);

// 本进程能不能让子进程正常退出：其他平台总是 true，Windows 上看本进程有没有控制台。
ARP_CORE_RUNTIME_EXPORT bool gracefulStopAvailable();

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_PROCESS_STOP_H
