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
BOOL WINAPI onConsoleEvent(DWORD) {
    invokeStop();
    return TRUE;
}
#endif

}  // namespace

void installStopHandler(void (*onStop)()) {
    g_onStop.store(onStop, std::memory_order_release);
#ifdef _WIN32
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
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
