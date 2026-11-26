// 产品守护进程（arp_rtdbmng、arp_scada、arp_rtcalc、arp_hisstore）的退出请求，原先各个 main
// 各写一份。
//
// 接 SIGINT、SIGTERM；Windows 上另接控制台事件：Ctrl+C、Ctrl+Break（arp_launcher 停受管进程发的就是
// CTRL_BREAK_EVENT，见 process_stop.h）、关闭控制台、注销、关机。收到时调用 onStop。
// onStop 在信号处理里运行，只能做置 sig_atomic_t 标志这类异步信号安全的事，收尾由主循环做。
#ifndef ARP_CORE_STOP_SIGNAL_H
#define ARP_CORE_STOP_SIGNAL_H

#include "arp/core/export.h"

namespace arp {
namespace core {

// 只记最后一次装的回调。
ARP_CORE_EXPORT void installStopHandler(void (*onStop)());

}  // namespace core
}  // namespace arp

#endif  // ARP_CORE_STOP_SIGNAL_H
