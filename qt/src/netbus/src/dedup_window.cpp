#include "dedup_window.h"

namespace arp {
namespace netbus {

namespace {

// A、B 两平面在大流量断面同步突发时可能出现数千帧滞后差，窗口放大到 32768 防误放重帧。
const int kWindowSize = 32768;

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
