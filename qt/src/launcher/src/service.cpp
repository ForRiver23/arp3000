#include "arp/launcher/service.h"

#include <atomic>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <mutex>
#endif

namespace arp {
namespace launcher {

QString defaultServiceName() { return QStringLiteral("arp3000"); }

QString serviceImagePath(const QString &exePath, const QString &configPath) {
    QString exe = exePath;
    QString cfg = configPath;
    exe.remove(QLatin1Char('"'));
    cfg.remove(QLatin1Char('"'));
    return QStringLiteral("\"%1\" --config \"%2\" --service").arg(exe, cfg);
}

QString renderServiceUnit(const QString &templateText, const QString &prefix,
                          const QString &serviceName) {
    QString out = templateText;
    out.replace(QStringLiteral("@PREFIX@"), prefix);
    out.replace(QStringLiteral("@SERVICE_NAME@"), serviceName);
    return out;
}

#if defined(_WIN32)

namespace {

std::atomic<bool> g_stopRequested(false);
std::atomic<bool> g_finished(false);
std::mutex g_statusMutex;
SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
SERVICE_STATUS g_status = {};
DWORD g_checkPoint = 0;
std::wstring g_serviceName;

QString lastErrorText(const char *what) {
    return QStringLiteral("%1 失败，错误码 %2").arg(QString::fromLatin1(what)).arg(GetLastError());
}

void reportStatus(DWORD state, DWORD exitCode, DWORD waitHintMs) {
    std::lock_guard<std::mutex> lock(g_statusMutex);
    if (g_statusHandle == nullptr) {
        return;
    }
    if (g_status.dwCurrentState == SERVICE_STOPPED && state != SERVICE_START_PENDING) {
        return;
    }
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    g_status.dwCurrentState = state;
    g_status.dwControlsAccepted =
        state == SERVICE_RUNNING ? (SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN) : 0;
    g_status.dwWin32ExitCode = exitCode;
    g_status.dwServiceSpecificExitCode = 0;
    g_status.dwWaitHint = waitHintMs;
    g_status.dwCheckPoint =
        (state == SERVICE_START_PENDING || state == SERVICE_STOP_PENDING) ? ++g_checkPoint : 0;
    SetServiceStatus(g_statusHandle, &g_status);
}

// SCM 的控制请求。停止只设标志；真正的停止在主线程的事件循环里做（launcher 的逆序停止）。
void WINAPI controlHandler(DWORD control) {
    if (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) {
        g_stopRequested.store(true);
        reportStatus(SERVICE_STOP_PENDING, NO_ERROR, 30000);
    }
}

// 服务入口：报告 RUNNING，然后等主线程停止 launcher（serviceMarkFinished），期间续报 STOP_PENDING，再报告 STOPPED。
void WINAPI serviceMain(DWORD argc, LPWSTR *argv) {
    (void)argc;
    (void)argv;
    {
        std::lock_guard<std::mutex> lock(g_statusMutex);
        g_status = SERVICE_STATUS();
        g_checkPoint = 0;
        g_statusHandle = RegisterServiceCtrlHandlerW(g_serviceName.c_str(), controlHandler);
        if (g_statusHandle == nullptr) {
            return;
        }
    }
    reportStatus(SERVICE_START_PENDING, NO_ERROR, 10000);
    reportStatus(SERVICE_RUNNING, NO_ERROR, 0);
    int pendingTicks = 0;
    while (!g_finished.load()) {
        Sleep(200);
        if (g_stopRequested.load() && !g_finished.load()) {
            // 停机等待期间每约 1 秒续报一次 SERVICE_STOP_PENDING 并递增 dwCheckPoint，防 SCM 1053 超时。
            if (++pendingTicks >= 5) {
                pendingTicks = 0;
                reportStatus(SERVICE_STOP_PENDING, NO_ERROR, 30000);
            }
        }
    }
    reportStatus(SERVICE_STOPPED, NO_ERROR, 0);
}

}  // namespace

bool installWindowsService(const QString &serviceName, const QString &imagePath,
                           const QString &displayName, QString *error) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CREATE_SERVICE);
    if (scm == nullptr) {
        *error = lastErrorText("打开服务控制管理器");
        return false;
    }
    const std::wstring name = serviceName.toStdWString();
    const std::wstring image = imagePath.toStdWString();
    const std::wstring display = displayName.toStdWString();
    SC_HANDLE service =
        CreateServiceW(scm, name.c_str(), display.c_str(), SERVICE_ALL_ACCESS,
                       SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START, SERVICE_ERROR_NORMAL,
                       image.c_str(), nullptr, nullptr, nullptr, nullptr, nullptr);
    if (service == nullptr) {
        *error = lastErrorText("注册服务");
        CloseServiceHandle(scm);
        return false;
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return true;
}

bool uninstallWindowsService(const QString &serviceName, QString *error) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (scm == nullptr) {
        *error = lastErrorText("打开服务控制管理器");
        return false;
    }
    const std::wstring name = serviceName.toStdWString();
    SC_HANDLE service = OpenServiceW(scm, name.c_str(), SERVICE_ALL_ACCESS | DELETE);
    if (service == nullptr) {
        *error = lastErrorText("打开服务");
        CloseServiceHandle(scm);
        return false;
    }
    const BOOL deleted = DeleteService(service);
    if (deleted == FALSE) {
        *error = lastErrorText("删除服务");
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return deleted != FALSE;
}

bool runServiceDispatcher(const QString &serviceName, QString *error) {
    g_serviceName = serviceName.toStdWString();
    SERVICE_TABLE_ENTRYW table[] = {
        {const_cast<LPWSTR>(g_serviceName.c_str()), serviceMain},
        {nullptr, nullptr},
    };
    if (StartServiceCtrlDispatcherW(table) == FALSE) {
        *error = lastErrorText("启动服务控制分派（不是由服务控制管理器启动的吗？）");
        return false;
    }
    return true;
}

bool serviceStopRequested() { return g_stopRequested.load(); }

void serviceMarkFinished() { g_finished = true; }

#else  // 非 Windows

bool installWindowsService(const QString &, const QString &, const QString &, QString *error) {
    *error = QStringLiteral(
        "Windows 服务只在 Windows 上注册。Linux 上用 systemd 单元，"
        "见 --print-service-unit");
    return false;
}

bool uninstallWindowsService(const QString &, QString *error) {
    *error = QStringLiteral("Windows 服务只在 Windows 上注销");
    return false;
}

bool runServiceDispatcher(const QString &, QString *error) {
    *error = QStringLiteral("--service 只在 Windows 上使用");
    return false;
}

bool serviceStopRequested() { return false; }

void serviceMarkFinished() {}

#endif

}  // namespace launcher
}  // namespace arp
