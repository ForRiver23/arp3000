#ifndef ARP_CLIENT_CLIENT_CHECK_H
#define ARP_CLIENT_CLIENT_CHECK_H

class QSize;

namespace arp {
namespace client {

/* 离屏自检入口（arp_client --check）：逐项核对界面，全部通过返回 0。 */
int runClientCheck();

/* --layout-check：按 screen 物理像素摆好任务栏和主接线图（窗口不上屏），打开告警窗、实时数据、报表、
 * 报文监视和登录窗，逐窗做版面检查（arp_ui::LayoutAudit）。缩放由 QT_SCALE_FACTOR 决定。通过返回 0。 */
int runClientLayoutCheck(const QSize &screen);

} // namespace client
} // namespace arp

#endif
