#include "arp/core/process_stop.h"

#include <QProcess>
#include <QString>

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace arp {
namespace core {

bool gracefulStopAvailable() {
#if defined(Q_OS_WIN)
    DWORD processes[2] = {0, 0};
    return GetConsoleProcessList(processes, 2) > 0;
#else
    return true;
#endif
}

void prepareGracefulStop(QProcess *process) {
#if defined(Q_OS_WIN)
    // Qt 缺省给子进程一个隐藏的新控制台，CTRL_BREAK 从本进程的控制台发不过去。
    // 有控制台时去掉这几个标志，子进程继承本进程的控制台；没有控制台时保留 CREATE_NO_WINDOW，不弹窗口。
    // 都放进新的进程组：停止时只给它发 CTRL_BREAK，不影响本进程和别的子进程。
    process->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        if (gracefulStopAvailable()) {
            args->flags &= ~static_cast<unsigned long>(CREATE_NO_WINDOW | CREATE_NEW_CONSOLE |
                                                       DETACHED_PROCESS);
        }
        args->flags |= CREATE_NEW_PROCESS_GROUP;
    });
#else
    (void)process;
#endif
}

bool requestGracefulStop(QProcess *process) {
#if defined(Q_OS_WIN)
    if (process == nullptr) {
        return false;
    }
    // 新进程组的组号就是子进程的进程号。
    const DWORD group = static_cast<DWORD>(process->processId());
    if (group == 0) {
        return false;
    }
    // 优先触发 installStopHandler 注册的跨会话/无控制台命名事件 Local\arp3000.stop.<pid>，
    // 使 Windows 服务（Session 0 无控制台）下的所有受管进程也能收到优雅停止通知。
    const QString eventName =
        QStringLiteral("Local\\arp3000.stop.%1").arg(static_cast<qulonglong>(group));
    HANDLE stopEvent =
        OpenEventW(EVENT_MODIFY_STATE, FALSE, reinterpret_cast<LPCWSTR>(eventName.utf16()));
    if (stopEvent != nullptr) {
        const BOOL signaled = SetEvent(stopEvent);
        CloseHandle(stopEvent);
        if (signaled != FALSE) {
            return true;
        }
    }
    return gracefulStopAvailable() && GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, group) != FALSE;
#else
    if (process == nullptr) {
        return false;
    }
    process->terminate();
    return true;
#endif
}

}  // namespace core
}  // namespace arp
