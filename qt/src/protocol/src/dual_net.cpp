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
    : m_link()
    , m_binding()
    , m_serialSides(false)
    , m_enabled(false)
    , m_mode(DualRunSingle)
    , m_active(NetSideA)
    , m_aDown(false)
    , m_bDown(false)
    , m_lastCommA(0)
    , m_lastCommB(0)
    , m_lastUseA(0)
    , m_lastUseB(0)
    , m_lastCard1(0)
    , m_lastCard2(0)
{
}

void DualNetPath::reset(const NetLink& link, const DualNetBinding& binding)
{
    m_binding = binding;
    m_aDown = false;
    m_bDown = false;
    m_lastCommA = 0;
    m_lastCommB = 0;
    m_lastUseA = 0;
    m_lastUseB = 0;
    m_lastCard1 = 0;
    m_lastCard2 = 0;
    m_active = link.useBackup ? NetSideB : NetSideA;
    updateLink(link);
}

void DualNetPath::updateLink(const NetLink& link)
{
    m_link = link;
    refreshMode();
    if (m_mode == DualRunSingle) {
        m_active = m_link.useBackup ? NetSideB : NetSideA;
        return;
    }
    if (!sideConfigured(m_active)) {
        m_active = sideConfigured(NetSideA) ? NetSideA : NetSideB;
    }
    rebalance();
}

void DualNetPath::refreshMode()
{
    const bool asked = m_binding.doubleNet != 0 || m_binding.bDoubleNet != 0;
    m_enabled = asked && sideConfigured(NetSideA) && sideConfigured(NetSideB);
    if (!m_enabled) {
        m_mode = DualRunSingle;
        return;
    }
    if (m_binding.doubleMainOrMainSlave != 0) {
        m_mode = DualRunParallel;
        return;
    }
    m_mode = DualRunSwitch;
}

bool DualNetPath::enabled() const
{
    return m_enabled;
}

DualRunMode DualNetPath::mode() const
{
    return m_mode;
}

int DualNetPath::active() const
{
    return m_active;
}

bool DualNetPath::sideConfigured(int side) const
{
    if (m_serialSides) {
        return side == NetSideA || side == NetSideB;
    }
    return !addressFor(side).isEmpty() && portOk(portFor(side));
}

void DualNetPath::setSerialSides(bool serial)
{
    m_serialSides = serial;
    refreshMode();
}

bool DualNetPath::sideUp(int side) const
{
    if (!sideConfigured(side)) {
        return false;
    }
    if (side == NetSideA) {
        return !m_aDown;
    }
    if (side == NetSideB) {
        return !m_bDown;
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
    if (!m_enabled) {
        return sides;
    }
    if (m_mode == DualRunParallel) {
        if (sideUp(NetSideA)) {
            sides.append(NetSideA);
        }
        if (sideUp(NetSideB)) {
            sides.append(NetSideB);
        }
        return sides;
    }
    if (sideUp(m_active)) {
        sides.append(m_active);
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
        return m_link.PARANETADDRB;
    }
    if (side == NetSideA) {
        return m_link.PARANETADDR;
    }
    return kEmptyAddress;
}

int DualNetPath::portFor(int side) const
{
    if (side == NetSideA && m_binding.portA > 0) {
        return m_binding.portA;
    }
    if (side == NetSideB && m_binding.portB > 0) {
        return m_binding.portB;
    }
    return m_link.PARANETPORT;
}

qint64 DualNetPath::protocolsId() const
{
    return m_binding.protocolsId;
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
    if (m_mode != DualRunSwitch) {
        return;
    }
    if (sideUp(m_active)) {
        return;
    }
    const int standby = other(m_active);
    if (sideUp(standby)) {
        m_active = standby;
    }
}

void DualNetPath::markDown(int side)
{
    if (side == NetSideA) {
        m_aDown = true;
    } else if (side == NetSideB) {
        m_bDown = true;
    }
    rebalance();
}

void DualNetPath::markUp(int side)
{
    if (side == NetSideA) {
        m_aDown = false;
    } else if (side == NetSideB) {
        m_bDown = false;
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
    appendWrite(&rows, m_binding.aYxId, commA, &m_lastCommA, "AYXID");
    appendWrite(&rows, m_binding.bYxId, commB, &m_lastCommB, "BYXID");
    appendWrite(&rows, m_binding.aChannelUsingYxId, useA, &m_lastUseA, "ACHANNELUSINGYXID");
    appendWrite(&rows, m_binding.bChannelUsingYxId, useB, &m_lastUseB, "BCHANNELUSINGYXID");
    appendWrite(&rows, m_binding.card1YxId, commA, &m_lastCard1, "CARD1YXID");
    appendWrite(&rows, m_binding.card2YxId, commB, &m_lastCard2, "CARD2YXID");
    return rows;
}

}  // namespace protocol
}  // namespace arp
