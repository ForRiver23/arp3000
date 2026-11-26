#ifndef ARP_PROTOCOL_DUAL_NET_H
#define ARP_PROTOCOL_DUAL_NET_H

#include "arp/protocol/export.h"

#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"

namespace arp {
namespace protocol {

// 不是新的规约类，也不新建协议表。A/B 仍使用已有端口列和 PROTOCOLS 标识。
// 地址只保存调用方已经放入 PARANETADDR / PARANETADDRB 的取值，本模块不写地址字面量。
enum DualRunMode {
    DualRunSingle = 0,
    DualRunSwitch = 1,   // 主备：单网失败切到另一网
    DualRunParallel = 2  // 双主：两网同时收发
};

// 卡和通道遥信都引用已有列，不新造字段。
// RTNODEINFO: BDOUBLENET, DOUBLEMAINORMAINSLAVE, CARD1STATUS, CARD2STATUS, CARD1YXID, CARD2YXID
// RTUNITINFO: DOUBLENET, AYXID, BYXID, AYXSTATUS, BYXSTAUTS, ACHANNELUSINGYXID, BCHANNELUSINGYXID, PORTA, PORTB
// BYXSTAUTS 是库里的列名。
struct DualNetBinding {
    int doubleNet;
    int bDoubleNet;
    int doubleMainOrMainSlave;
    qint64 protocolsId;
    qint64 card1YxId;
    qint64 card2YxId;
    qint64 aYxId;
    qint64 bYxId;
    qint64 aChannelUsingYxId;
    qint64 bChannelUsingYxId;
    int portA;
    int portB;

    DualNetBinding()
        : doubleNet(0)
        , bDoubleNet(0)
        , doubleMainOrMainSlave(0)
        , protocolsId(0)
        , card1YxId(0)
        , card2YxId(0)
        , aYxId(0)
        , bYxId(0)
        , aChannelUsingYxId(0)
        , bChannelUsingYxId(0)
        , portA(0)
        , portB(0)
    {
    }
};

class ARP_PROTOCOL_EXPORT DualNetPath {
public:
    DualNetPath();

    void reset(const NetLink& link, const DualNetBinding& binding);
    void updateLink(const NetLink& link);
    // 串口双侧：A、B 两侧没有网址，两侧都视为已配置，可用性由各侧传输决定。
    void setSerialSides(bool serial);

    bool enabled() const;
    DualRunMode mode() const;
    int active() const;
    bool sideUp(int side) const;
    bool sideConfigured(int side) const;
    bool hasUpSide() const;
    QVector<int> transmitSides() const;

    const char* columnFor(int side) const;
    const QString& addressFor(int side) const;
    int portFor(int side) const;
    qint64 protocolsId() const;

    void markDown(int side);
    void markUp(int side);

    int card1Status() const;
    int card2Status() const;
    int aYxStatus() const;
    int bYxStatus() const;
    const char* bYxStatusColumn() const;

    // 生成本次状态变化对应的 RTDIGITAL 回写。连续调用会把 VALUEOLD 推到上一拍。
    QVector<YxFieldWrite> takeWrites();

    static int other(int side);

private:
    void refreshMode();
    void rebalance();
    void appendWrite(QVector<YxFieldWrite>* out, qint64 yxSignalId, int value, int* previous, const char* column);

    NetLink m_link;
    DualNetBinding m_binding;
    bool m_serialSides;
    bool m_enabled;
    DualRunMode m_mode;
    int m_active;
    bool m_aDown;
    bool m_bDown;
    int m_lastCommA;
    int m_lastCommB;
    int m_lastUseA;
    int m_lastUseB;
    int m_lastCard1;
    int m_lastCard2;
};

}  // namespace protocol
}  // namespace arp

#endif
