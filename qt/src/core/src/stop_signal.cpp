#include "arp/core/stop_signal.h"

#include <atomic>
#include <csignal>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <mutex>
#else
#include <signal.h>
#endif

namespace arp {
namespace core {

namespace {

typedef void (*StopCallback)();
std::atomic<StopCallback> g_onStop(nullptr);

void invokeStop() {
    const StopCallback callback = g_onStop.load(std::memory_order_acquire);
    if (callback != nullptr) {
        callback();
    }
}

void onSignal(int) {
    invokeStop();
}

#ifdef _WIN32
HANDLE g_stopEvent = nullptr;
HANDLE g_stopWait = nullptr;
std::mutex g_stopEventMutex;

void buildStopEventName(DWORD pid, wchar_t *buffer, std::size_t capacity) {
    static const wchar_t kPrefix[] = L"Local\\arp3000.stop.";
    const std::size_t prefixLen = sizeof(kPrefix) / sizeof(kPrefix[0]) - 1;
    if (capacity <= prefixLen + 1) {
        if (capacity > 0) {
            buffer[0] = L'\0';
        }
        return;
    }
    for (std::size_t i = 0; i < prefixLen; ++i) {
        buffer[i] = kPrefix[i];
    }
    wchar_t digits[24];
    std::size_t count = 0;
    DWORD rest = pid;
    do {
        digits[count++] = static_cast<wchar_t>(L'0' + (rest % 10u));
        rest /= 10u;
    } while (rest != 0u && count < sizeof(digits) / sizeof(digits[0]));
    std::size_t pos = prefixLen;
    while (count > 0 && pos + 1 < capacity) {
        buffer[pos++] = digits[--count];
    }
    buffer[pos] = L'\0';
}

BOOL WINAPI onConsoleEvent(DWORD) {
    invokeStop();
    return TRUE;
}

VOID CALLBACK onStopEventSignaled(PVOID, BOOLEAN timedOut) {
    if (!timedOut) {
        invokeStop();
    }
}

void ensureStopEventListener() {
    std::lock_guard<std::mutex> lock(g_stopEventMutex);
    if (g_stopEvent == nullptr) {
        wchar_t name[64];
        buildStopEventName(GetCurrentProcessId(), name, sizeof(name) / sizeof(name[0]));
        g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, name);
        if (g_stopEvent != nullptr) {
            RegisterWaitForSingleObject(&g_stopWait, g_stopEvent, onStopEventSignaled, nullptr,
                                        INFINITE, WT_EXECUTEONLYONCE);
        }
        return;
    }
    // 进程内重复安装回调且此前事件已被触发过时，复位并重新挂接一次等待。
    if (WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0) {
        if (g_stopWait != nullptr) {
            UnregisterWaitEx(g_stopWait, nullptr);
            g_stopWait = nullptr;
        }
        ResetEvent(g_stopEvent);
        RegisterWaitForSingleObject(&g_stopWait, g_stopEvent, onStopEventSignaled, nullptr,
                                    INFINITE, WT_EXECUTEONLYONCE);
    }
}
#endif

}  // namespace

void installStopHandler(void (*onStop)()) {
    g_onStop.store(onStop, std::memory_order_release);
#ifdef _WIN32
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    ensureStopEventListener();
#else
    struct sigaction action;
    std::memset(&action, 0, sizeof(action));
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
#endif
}

}  // namespace core
}  // namespace arp
