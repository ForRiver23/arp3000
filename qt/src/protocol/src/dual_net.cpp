#include "arp/protocol/dual_net.h"

namespace arp {
namespace protocol {

namespace {

const QString kEmptyAddress;

bool portOk(int port)
{
    return port > 0 && port <= 65535;
}

}  // namespace

DualNetPath::DualNetPath()
    : link_()
    , binding_()
    , enabled_(false)
    , mode_(DualRunSingle)
    , active_(NetSideA)
    , aDown_(false)
    , bDown_(false)
    , lastCommA_(0)
    , lastCommB_(0)
    , lastUseA_(0)
    , lastUseB_(0)
    , lastCard1_(0)
    , lastCard2_(0)
{
}

void DualNetPath::reset(const NetLink& link, const DualNetBinding& binding)
{
    binding_ = binding;
    aDown_ = false;
    bDown_ = false;
    lastCommA_ = 0;
    lastCommB_ = 0;
    lastUseA_ = 0;
    lastUseB_ = 0;
    lastCard1_ = 0;
    lastCard2_ = 0;
    active_ = link.useBackup ? NetSideB : NetSideA;
    updateLink(link);
}

void DualNetPath::updateLink(const NetLink& link)
{
    link_ = link;
    refreshMode();
    if (mode_ == DualRunSingle) {
        active_ = link_.useBackup ? NetSideB : NetSideA;
        return;
    }
    if (!sideConfigured(active_)) {
        active_ = sideConfigured(NetSideA) ? NetSideA : NetSideB;
    }
    rebalance();
}

void DualNetPath::refreshMode()
{
    const bool asked = binding_.doubleNet != 0 || binding_.bDoubleNet != 0;
    enabled_ = asked && sideConfigured(NetSideA) && sideConfigured(NetSideB);
    if (!enabled_) {
        mode_ = DualRunSingle;
        return;
    }
    if (binding_.doubleMainOrMainSlave != 0) {
        mode_ = DualRunParallel;
        return;
    }
    mode_ = DualRunSwitch;
}

bool DualNetPath::enabled() const
{
    return enabled_;
}

DualRunMode DualNetPath::mode() const
{
    return mode_;
}

int DualNetPath::active() const
{
    return active_;
}

bool DualNetPath::sideConfigured(int side) const
{
    return !addressFor(side).isEmpty() && portOk(portFor(side));
}

bool DualNetPath::sideUp(int side) const
{
    if (!sideConfigured(side)) {
        return false;
    }
    if (side == NetSideA) {
        return !aDown_;
    }
    if (side == NetSideB) {
        return !bDown_;
    }
    return false;
}

bool DualNetPath::hasUpSide() const
{
    return sideUp(NetSideA) || sideUp(NetSideB);
}

QVector<int> DualNetPath::transmitSides() const
{
    QVector<int> sides;
    if (!enabled_) {
        return sides;
    }
    if (mode_ == DualRunParallel) {
        if (sideUp(NetSideA)) {
            sides.append(NetSideA);
        }
        if (sideUp(NetSideB)) {
            sides.append(NetSideB);
        }
        return sides;
    }
    if (sideUp(active_)) {
        sides.append(active_);
    }
    return sides;
}

const char* DualNetPath::columnFor(int side) const
{
    if (side == NetSideB) {
        return NetLink::backupColumn();
    }
    return NetLink::primaryColumn();
}

const QString& DualNetPath::addressFor(int side) const
{
    if (side == NetSideB) {
        return link_.PARANETADDRB;
    }
    if (side == NetSideA) {
        return link_.PARANETADDR;
    }
    return kEmptyAddress;
}

int DualNetPath::portFor(int side) const
{
    if (side == NetSideA && binding_.portA > 0) {
        return binding_.portA;
    }
    if (side == NetSideB && binding_.portB > 0) {
        return binding_.portB;
    }
    return link_.PARANETPORT;
}

qint64 DualNetPath::protocolsId() const
{
    return binding_.protocolsId;
}

int DualNetPath::other(int side)
{
    if (side == NetSideA) {
        return NetSideB;
    }
    if (side == NetSideB) {
        return NetSideA;
    }
    return NetSideNone;
}

void DualNetPath::rebalance()
{
    if (mode_ != DualRunSwitch) {
        return;
    }
    if (sideUp(active_)) {
        return;
    }
    const int standby = other(active_);
    if (sideUp(standby)) {
        active_ = standby;
    }
}

void DualNetPath::markDown(int side)
{
    if (side == NetSideA) {
        aDown_ = true;
    } else if (side == NetSideB) {
        bDown_ = true;
    }
    rebalance();
}

void DualNetPath::markUp(int side)
{
    if (side == NetSideA) {
        aDown_ = false;
    } else if (side == NetSideB) {
        bDown_ = false;
    }
    rebalance();
}

int DualNetPath::card1Status() const
{
    return sideUp(NetSideA) ? 1 : 0;
}

int DualNetPath::card2Status() const
{
    return sideUp(NetSideB) ? 1 : 0;
}

int DualNetPath::aYxStatus() const
{
    return card1Status();
}

int DualNetPath::bYxStatus() const
{
    return card2Status();
}

const char* DualNetPath::bYxStatusColumn() const
{
    return "BYXSTAUTS";
}

void DualNetPath::appendWrite(QVector<YxFieldWrite>* out, qint64 yxSignalId, int value, int* previous, const char* column)
{
    if (out == 0 || previous == 0 || yxSignalId == 0) {
        return;
    }
    YxFieldWrite row;
    row.yxSignalId = yxSignalId;
    row.valueOld = *previous;
    row.realValue = value;
    row.dValue = value;
    row.status = 0;
    row.sourceColumn = column;
    out->append(row);
    *previous = value;
}

QVector<YxFieldWrite> DualNetPath::takeWrites()
{
    QVector<YxFieldWrite> rows;
    const int commA = sideUp(NetSideA) ? 1 : 0;
    const int commB = sideUp(NetSideB) ? 1 : 0;
    int useA = 0;
    int useB = 0;
    const QVector<int> sides = transmitSides();
    for (int i = 0; i < sides.size(); ++i) {
        if (sides.at(i) == NetSideA) {
            useA = 1;
        }
        if (sides.at(i) == NetSideB) {
            useB = 1;
        }
    }
    appendWrite(&rows, binding_.aYxId, commA, &lastCommA_, "AYXID");
    appendWrite(&rows, binding_.bYxId, commB, &lastCommB_, "BYXID");
    appendWrite(&rows, binding_.aChannelUsingYxId, useA, &lastUseA_, "ACHANNELUSINGYXID");
    appendWrite(&rows, binding_.bChannelUsingYxId, useB, &lastUseB_, "BCHANNELUSINGYXID");
    appendWrite(&rows, binding_.card1YxId, commA, &lastCard1_, "CARD1YXID");
    appendWrite(&rows, binding_.card2YxId, commB, &lastCard2_, "CARD2YXID");
    return rows;
}

}  // namespace protocol
}  // namespace arp
