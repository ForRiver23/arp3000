#include "dual_net.h"

namespace arp {
namespace netbus {

namespace {

const int kMissLimit = 3;

}  // namespace

DualNetPath::DualNetPath()
    : layout_(kNetLayoutDual)
    , hostSlaveProp_(0)
    , mainSlaveStatus_(0)
    , roleSet_(false)
    , ifUseFloatIp_(0)
    , card1_(1)
    , card2_(1)
    , card1Yx_(1)
    , card2Yx_(1)
    , aUsing_(1)
    , bUsing_(1)
    , aNetYx_(1)
    , bNetYx_(1)
    , bDouble_(1)
    , doubleNet_(1)
    , netMode_(kNetModeDual)
    , nodeLink_(false) {
    nodeFault_[0] = false;
    nodeFault_[1] = false;
    // 默认双网：nb_tcp、nb_udp 的 A/B 同时建连。
    applyLayout();
    recompute();
}

int DualNetPath::keepaliveMissLimit() {
    return kMissLimit;
}

int DualNetPath::slot(BusKind bus) {
    if (bus == kBusTcp) {
        return 0;
    }
    if (bus == kBusUdp) {
        return 1;
    }
    return -1;
}

int DualNetPath::planeIndex(NetPlane plane) {
    if (plane == kNetA) {
        return 0;
    }
    if (plane == kNetB) {
        return 1;
    }
    return -1;
}

DualNetPath::Link* DualNetPath::linkAt(BusKind bus, NetPlane plane) {
    const int busSlot = slot(bus);
    const int planeSlot = planeIndex(plane);
    if (busSlot < 0 || planeSlot < 0) {
        return 0;
    }
    return &link_[busSlot][planeSlot];
}

const DualNetPath::Link* DualNetPath::linkAt(BusKind bus, NetPlane plane) const {
    const int busSlot = slot(bus);
    const int planeSlot = planeIndex(plane);
    if (busSlot < 0 || planeSlot < 0) {
        return 0;
    }
    return &link_[busSlot][planeSlot];
}

bool DualNetPath::layoutEnables(NetPlane plane) const {
    if (plane == kNetA) {
        return layout_ != kNetLayoutSingleB;
    }
    if (plane == kNetB) {
        return layout_ != kNetLayoutSingleA;
    }
    return false;
}

void DualNetPath::applyLayout() {
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            const NetPlane current = (plane == 0) ? kNetA : kNetB;
            Link& candidate = link_[bus][plane];
            const bool enabled = layoutEnables(current);
            if (!enabled && candidate.enabled) {
                // 被停用的链路不带着旧故障状态回来，重新启用时从干净状态开始。
                candidate.fault = false;
                candidate.pinned = false;
                candidate.heard = false;
            }
            candidate.enabled = enabled;
            if (!enabled) {
                candidate.missed = 0;
            }
        }
    }
}

void DualNetPath::recompute() {
    const bool dual = layout_ == kNetLayoutDual;
    bDouble_ = dual ? 1 : 0;
    doubleNet_ = bDouble_;
    netMode_ = dual ? kNetModeDual : kNetModeSingle;

    for (int plane = 0; plane < 2; ++plane) {
        bool anyEnabled = false;
        bool allFaulted = true;
        for (int bus = 0; bus < 2; ++bus) {
            if (!link_[bus][plane].enabled) {
                continue;
            }
            anyEnabled = true;
            if (!link_[bus][plane].fault) {
                allFaulted = false;
            }
        }
        nodeFault_[plane] = anyEnabled && allFaulted;
    }

    card1_ = nodeFault_[0] ? 0 : 1;
    card2_ = nodeFault_[1] ? 0 : 1;
    card1Yx_ = card1_;
    card2Yx_ = card2_;
    aNetYx_ = card1_;
    bNetYx_ = card2_;

    const bool aUp = busPlaneUp(kBusTcp, kNetA) || busPlaneUp(kBusUdp, kNetA);
    const bool bUp = busPlaneUp(kBusTcp, kNetB) || busPlaneUp(kBusUdp, kNetB);
    aUsing_ = aUp ? 1 : 0;
    bUsing_ = bUp ? 1 : 0;
    nodeLink_ = aUp || bUp;
}

NetLayout DualNetPath::layout() const {
    return layout_;
}

bool DualNetPath::setLayout(NetLayout layout) {
    if (layout != kNetLayoutDual && layout != kNetLayoutSingleA && layout != kNetLayoutSingleB) {
        return false;
    }
    layout_ = layout;
    applyLayout();
    recompute();
    return true;
}

void DualNetPath::setRole(int hostSlaveProp, int mainSlaveStatus) {
    hostSlaveProp_ = hostSlaveProp;
    mainSlaveStatus_ = mainSlaveStatus;
    roleSet_ = true;
}

bool DualNetPath::setUseFloatIp(int value) {
    if (value != 0 && value != 1) {
        return false;
    }
    ifUseFloatIp_ = value;
    return true;
}

bool DualNetPath::noteHeard(BusKind bus, NetPlane plane) {
    Link* candidate = linkAt(bus, plane);
    if (candidate == 0 || !candidate->enabled) {
        return false;
    }
    candidate->heard = true;
    candidate->missed = 0;
    return tryRecover(candidate);
}

bool DualNetPath::missTick(BusKind bus, NetPlane plane) {
    Link* candidate = linkAt(bus, plane);
    if (candidate == 0 || !candidate->enabled || candidate->fault) {
        return false;
    }
    candidate->missed += 1;
    return candidate->missed >= kMissLimit;
}

bool DualNetPath::setOutbound(BusKind bus, NetPlane plane, bool up) {
    Link* candidate = linkAt(bus, plane);
    if (candidate == 0) {
        return false;
    }
    candidate->outUp = up;
    return up && tryRecover(candidate);
}

bool DualNetPath::outboundUp(BusKind bus, NetPlane plane) const {
    const Link* candidate = linkAt(bus, plane);
    return candidate != 0 && candidate->outUp;
}

void DualNetPath::clearOutbound() {
    for (int bus = 0; bus < 2; ++bus) {
        for (int plane = 0; plane < 2; ++plane) {
            link_[bus][plane].outUp = true;
        }
    }
}

bool DualNetPath::faultLink(BusKind bus, NetPlane plane, bool pinned) {
    Link* candidate = linkAt(bus, plane);
    if (candidate == 0 || !candidate->enabled) {
        return false;
    }
    if (candidate->fault) {
        // 已经因传输原因故障时，人工切网要把它钉住，否则下一次连通会被自动恢复。
        if (pinned) {
            candidate->pinned = true;
        }
        return false;
    }
    candidate->fault = true;
    candidate->pinned = pinned;
    candidate->heard = false;
    candidate->missed = 0;
    recompute();
    return true;
}

bool DualNetPath::recoverPlane(NetPlane plane) {
    bool changed = false;
    const BusKind buses[2] = {kBusTcp, kBusUdp};
    for (int i = 0; i < 2; ++i) {
        Link* candidate = linkAt(buses[i], plane);
        if (candidate == 0 || !candidate->enabled) {
            continue;
        }
        if (candidate->fault || candidate->pinned) {
            candidate->fault = false;
            candidate->pinned = false;
            candidate->missed = 0;
            changed = true;
        }
    }
    if (changed) {
        recompute();
    }
    return changed;
}

bool DualNetPath::busPlaneUp(BusKind bus, NetPlane plane) const {
    const Link* candidate = linkAt(bus, plane);
    return candidate != 0 && candidate->enabled && !candidate->fault;
}

bool DualNetPath::isPinned(BusKind bus, NetPlane plane) const {
    const Link* candidate = linkAt(bus, plane);
    return candidate != 0 && candidate->pinned;
}

bool DualNetPath::linkUp(BusKind bus) const {
    if (bus == kBusManagement) {
        return true;
    }
    return busPlaneUp(bus, kNetA) || busPlaneUp(bus, kNetB);
}

void DualNetPath::sendMask(BusKind bus, bool* useA, bool* useB, bool highPriority) const {
    if (useA == 0 || useB == 0) {
        return;
    }
    *useA = busPlaneUp(bus, kNetA) && outboundUp(bus, kNetA);
    *useB = busPlaneUp(bus, kNetB) && outboundUp(bus, kNetB);
    if (highPriority && !(*useA) && !(*useB)) {
        // 全部平面因收不到对端保活而故障（例如单向防火墙阻断）时，高优先级心跳仍经
        // 未被人工钉住且出站连通的平面继续发给对端，避免单向阻断演变为双向静默双主。
        const Link* a = linkAt(bus, kNetA);
        const Link* b = linkAt(bus, kNetB);
        *useA = (a != 0 && a->enabled && !a->pinned && a->outUp);
        *useB = (b != 0 && b->enabled && !b->pinned && b->outUp);
    }
}

bool DualNetPath::tryRecover(Link* candidate) {
    // 人工切网不自动恢复。传输原因的故障要等套接字连通且收过对端的帧。
    if (!candidate->enabled || !candidate->fault || candidate->pinned) {
        return false;
    }
    if (!candidate->outUp || !candidate->heard) {
        return false;
    }
    candidate->fault = false;
    candidate->missed = 0;
    recompute();
    return true;
}

DualNetStatus DualNetPath::status() const {
    DualNetStatus out;
    out.roleSet = roleSet_;
    out.hostSlaveProp = hostSlaveProp_;
    out.mainSlaveStatus = mainSlaveStatus_;
    out.bDoubleNet = bDouble_;
    out.doubleNet = doubleNet_;
    out.netMode = netMode_;
    out.ifUseFloatIp = ifUseFloatIp_;
    out.card1Status = card1_;
    out.card2Status = card2_;
    out.card1YxValue = card1Yx_;
    out.card2YxValue = card2Yx_;
    out.aNetYxValue = aNetYx_;
    out.bNetYxValue = bNetYx_;
    out.aChannelUsing = aUsing_;
    out.bChannelUsing = bUsing_;
    out.tcpPlaneAUp = busPlaneUp(kBusTcp, kNetA);
    out.tcpPlaneBUp = busPlaneUp(kBusTcp, kNetB);
    out.udpPlaneAUp = busPlaneUp(kBusUdp, kNetA);
    out.udpPlaneBUp = busPlaneUp(kBusUdp, kNetB);
    out.linkUp = nodeLink_;
    out.layout = layout_;
    out.bindField = boundNetFieldName();
    out.maskField = maskFieldName();
    out.gateField = gateFieldName();
    out.portField = netPortFieldName();
    out.floatIpField = floatIpFieldName();
    out.addressAField = nodeAddressField(kNetA);
    out.addressBField = nodeAddressField(kNetB);
    out.portAddressAField = portAddressField(kNetA);
    out.portAddressBField = portAddressField(kNetB);
    return out;
}

bool DualNetPath::agrees() const {
    const DualNetStatus now = status();
    if (now.layout == kNetLayoutDual) {
        if (now.bDoubleNet != 1 || now.doubleNet != 1 || now.netMode != kNetModeDual) {
            return false;
        }
    } else {
        if (now.bDoubleNet != 0 || now.doubleNet != 0 || now.netMode != kNetModeSingle) {
            return false;
        }
    }
    const bool aUp = now.tcpPlaneAUp || now.udpPlaneAUp;
    const bool bUp = now.tcpPlaneBUp || now.udpPlaneBUp;
    if ((now.aChannelUsing == 1) != aUp) {
        return false;
    }
    if ((now.bChannelUsing == 1) != bUp) {
        return false;
    }
    if (now.card1Status != now.card1YxValue || now.card1Status != now.aNetYxValue) {
        return false;
    }
    if (now.card2Status != now.card2YxValue || now.card2Status != now.bNetYxValue) {
        return false;
    }
    if (now.linkUp != (aUp || bUp)) {
        return false;
    }
    if (now.layout != kNetLayoutSingleB) {
        if (aUp && now.card1Status != 1) {
            return false;
        }
        if (!aUp && now.card1Status != 0) {
            return false;
        }
    } else if (now.card1Status != 1) {
        return false;
    }
    if (now.layout != kNetLayoutSingleA) {
        if (bUp && now.card2Status != 1) {
            return false;
        }
        if (!bUp && now.card2Status != 0) {
            return false;
        }
    } else if (now.card2Status != 1) {
        return false;
    }
    if (now.bindField == 0 || now.addressAField == 0 || now.addressBField == 0) {
        return false;
    }
    return true;
}

}  // namespace netbus
}  // namespace arp
