#include "arp/core/process_stop.h"

#include <QProcess>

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
    // 新进程组的组号就是子进程的进程号。
    const DWORD group = static_cast<DWORD>(process->processId());
    return group != 0 && GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, group) != FALSE;
#else
    process->terminate();
    return true;
#endif
}

}  // namespace core
}  // namespace arp
