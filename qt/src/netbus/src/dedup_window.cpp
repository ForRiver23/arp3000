#include "dedup_window.h"

namespace arp {
namespace netbus {

namespace {

// 同一报文的 A、B 两份相隔只有毫秒级，窗口取 4096 已经远超需要。
const int kWindowSize = 4096;

}  // namespace

DedupWindow::DedupWindow() {
}

bool DedupWindow::accept(quint64 sequence) {
    if (m_seen.contains(sequence)) {
        return false;
    }
    m_seen.insert(sequence);
    m_order.enqueue(sequence);
    if (m_order.size() > kWindowSize) {
        m_seen.remove(m_order.dequeue());
    }
    return true;
}

}  // namespace netbus
}  // namespace arp
