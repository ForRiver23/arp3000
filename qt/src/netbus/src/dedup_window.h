#ifndef ARP_NETBUS_DEDUP_WINDOW_H
#define ARP_NETBUS_DEDUP_WINDOW_H

#include <QQueue>
#include <QSet>
#include <QtGlobal>

namespace arp {
namespace netbus {

// 同一报文经 A、B 两平面到达时只交付一次。窗口记最近若干个发送序号，超出后淘汰最旧的。
// 序号以发送端启动时刻为基数，重启后不与旧序号重叠，所以窗口不会误丢新报文。
class DedupWindow {
public:
    DedupWindow();

    // 首次出现返回 true；窗口内已经见过返回 false。
    bool accept(quint64 sequence);

private:
    QSet<quint64> m_seen;
    QQueue<quint64> m_order;
};

}  // namespace netbus
}  // namespace arp

#endif
