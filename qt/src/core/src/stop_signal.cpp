#include "arp/core/stop_signal.h"

#include <csignal>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace arp {
namespace core {

namespace {

void (*volatile g_onStop)() = nullptr;

void onSignal(int) {
    if (g_onStop != nullptr) {
        g_onStop();
    }
}

#ifdef _WIN32
BOOL WINAPI onConsoleEvent(DWORD) {
    if (g_onStop != nullptr) {
        g_onStop();
    }
    return TRUE;
}
#endif

}  // namespace

void installStopHandler(void (*onStop)()) {
    g_onStop = onStop;
#ifdef _WIN32
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
#endif
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
}

}  // namespace core
}  // namespace arp
