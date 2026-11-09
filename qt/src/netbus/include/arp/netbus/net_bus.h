#ifndef ARP_NETBUS_NET_BUS_H
#define ARP_NETBUS_NET_BUS_H

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace arp {
namespace netbus {

// 进程间收发。管理、TCP、UDP 三路都用内存队列模拟，不打开套接字。
//
// 启动关系：先 netbusmng、nb_tcp、nb_udp，再由实时库拉起业务。
// 构造 NetBus 时登记这三个进程，并对 nb_tcp、nb_udp 做 A/B 双通道建连。
// 业务进程由实时库拉起后调用 registerProcess，再 send / receive。
//
// 双网是默认，不是可选项。A/B 地址同时生效，两平面并行收发。
// A 或 B 单网故障时切到另一平面，已入队的报文继续可收，链路不断。
// 单网退化通过 setLayout 配置。保活超时与 failNet 走同一条故障切换。
// 每个数据平面按 CFGCOMMPORT.BOUNDNET 绑定，地址只保留字段名，不写节点 IP。
//
// 不做完整主备选举。HOSTSLAVEPROP、MAINSLAVESTATUS 只保存主备模块写入的值，
// 切网不改角色。切网会回写已有状态：RTNODEINFO 的 CARD1STATUS、CARD2STATUS
// 及 CARD1YXID、CARD2YXID 对应遥信，RTUNITINFO 的 ACHANNELUSINGYXID、
// BCHANNELUSINGYXID 对应占用值，SYSINFOTABLE 的 NETMODE、ANETYXID、BNETYXID。
// 不新造表，不新造列，不新建规约类。

enum BusKind {
    kBusManagement = 0,
    kBusTcp = 1,
    kBusUdp = 2
};

enum NetPlane {
    kNetA = 0,
    kNetB = 1
};

enum NetLayout {
    kNetLayoutDual = 0,
    kNetLayoutSingleA = 1,
    kNetLayoutSingleB = 2
};

// 已有列 SYSINFOTABLE.NETMODE 的内存取值，不新增列。
enum NetModeValue {
    kNetModeSingle = 0,
    kNetModeDual = 1
};

inline const char* busOwnerProcess(BusKind bus) {
    if (bus == kBusManagement) {
        return "netbusmng";
    }
    if (bus == kBusTcp) {
        return "nb_tcp";
    }
    if (bus == kBusUdp) {
        return "nb_udp";
    }
    return "";
}

inline const char* nodeAddressField(NetPlane plane) {
    if (plane == kNetA) {
        return "NODEIP1";
    }
    if (plane == kNetB) {
        return "NODEIP2";
    }
    return "";
}

inline const char* portAddressField(NetPlane plane) {
    if (plane == kNetA) {
        return "PARANETADDR";
    }
    if (plane == kNetB) {
        return "PARANETADDRB";
    }
    return "";
}

inline const char* unitAddressField(NetPlane plane) {
    if (plane == kNetA) {
        return "IPA";
    }
    if (plane == kNetB) {
        return "IPB";
    }
    return "";
}

inline const char* unitPortField(NetPlane plane) {
    if (plane == kNetA) {
        return "PORTA";
    }
    if (plane == kNetB) {
        return "PORTB";
    }
    return "";
}

inline const char* unitInsectField(NetPlane plane) {
    if (plane == kNetA) {
        return "MAINPORTINSECTID";
    }
    if (plane == kNetB) {
        return "SLAVEPORTINSECTID";
    }
    return "";
}

inline const char* commInsectField(NetPlane plane) {
    if (plane == kNetA) {
        return "PORTINSECTID";
    }
    if (plane == kNetB) {
        return "SLAVEPORTINSECTID";
    }
    return "";
}

inline const char* boundNetFieldName() {
    return "BOUNDNET";
}

inline const char* maskFieldName() {
    return "PARANETMASK";
}

inline const char* gateFieldName() {
    return "PARANETGATE";
}

inline const char* netPortFieldName() {
    return "PARANETPORT";
}

inline const char* floatIpFieldName() {
    return "IFUSEFLOATIP";
}

// 地址与状态只保存已有字段名，值就是字段名本身。
class NodeEndpoint {
public:
    NodeEndpoint();

    static NodeEndpoint fieldNamePlaceholder();
    static bool isKnownField(const QString& fieldName);
    static bool isAddressField(const QString& fieldName);

    bool addField(const QString& fieldName);
    bool contains(const QString& fieldName) const;
    QString token(const QString& fieldName) const;
    QStringList fieldNames() const;

private:
    QStringList fields_;
};

struct Message {
    QString fromProcess;
    QString toProcess;
    BusKind bus;
    NetPlane plane;
    bool dataPlane;
    unsigned long long sequence;
    QString addressField;
    QString portAddressField;
    QString unitAddressField;
    QString unitPortFieldName;
    QString unitInsectFieldName;
    QString commInsectFieldName;
    QString bindField;
    NodeEndpoint endpoint;
    QByteArray payload;

    Message()
        : bus(kBusManagement)
        , plane(kNetA)
        , dataPlane(false)
        , sequence(0) {
    }
};

// 节点双网与主备角色的内存快照。列名都来自已有表。
struct DualNetStatus {
    bool roleSet;
    int hostSlaveProp;
    int mainSlaveStatus;

    int bDoubleNet;
    int doubleNet;
    int netMode;
    int ifUseFloatIp;

    int card1Status;
    int card2Status;
    int card1YxValue;
    int card2YxValue;
    int aNetYxValue;
    int bNetYxValue;
    int aChannelUsing;
    int bChannelUsing;

    bool tcpPlaneAUp;
    bool tcpPlaneBUp;
    bool udpPlaneAUp;
    bool udpPlaneBUp;
    bool linkUp;
    NetLayout layout;

    const char* bindField;
    const char* maskField;
    const char* gateField;
    const char* portField;
    const char* floatIpField;
    const char* addressAField;
    const char* addressBField;
    const char* portAddressAField;
    const char* portAddressBField;

    DualNetStatus()
        : roleSet(false)
        , hostSlaveProp(0)
        , mainSlaveStatus(0)
        , bDoubleNet(1)
        , doubleNet(1)
        , netMode(kNetModeDual)
        , ifUseFloatIp(0)
        , card1Status(1)
        , card2Status(1)
        , card1YxValue(1)
        , card2YxValue(1)
        , aNetYxValue(1)
        , bNetYxValue(1)
        , aChannelUsing(1)
        , bChannelUsing(1)
        , tcpPlaneAUp(true)
        , tcpPlaneBUp(true)
        , udpPlaneAUp(true)
        , udpPlaneBUp(true)
        , linkUp(true)
        , layout(kNetLayoutDual)
        , bindField(boundNetFieldName())
        , maskField(maskFieldName())
        , gateField(gateFieldName())
        , portField(netPortFieldName())
        , floatIpField(floatIpFieldName())
        , addressAField(nodeAddressField(kNetA))
        , addressBField(nodeAddressField(kNetB))
        , portAddressAField(portAddressField(kNetA))
        , portAddressBField(portAddressField(kNetB)) {
    }
};

class NetBus {
public:
    NetBus();
    ~NetBus();

    NetBus(const NetBus&) = delete;
    NetBus& operator=(const NetBus&) = delete;

    static int keepaliveMissLimit();

    bool registerProcess(const QString& processName, BusKind bus);
    bool unregisterProcess(const QString& processName, BusKind bus);
    bool isRegistered(const QString& processName, BusKind bus) const;

    // 主备模块写入角色。切网、保活和单网退化都不改这两个值。
    void setStandbyRole(int hostSlaveProp, int mainSlaveStatus);

    NetLayout layout() const;
    bool setLayout(NetLayout layout);
    bool setUseFloatIp(int value);

    bool keepalive(BusKind bus, NetPlane plane);
    int tickKeepalive(BusKind bus);
    bool failNet(NetPlane plane);
    bool recoverNet(NetPlane plane);

    bool planeUp(BusKind bus, NetPlane plane) const;
    bool linkUp(BusKind bus) const;
    DualNetStatus status() const;
    bool roleAgreesWithDualNet() const;

    bool send(const QString& fromProcess,
              const QString& toProcess,
              BusKind bus,
              const NodeEndpoint& endpoint,
              const QByteArray& payload);

    bool receive(const QString& processName, BusKind bus, Message* message);
    bool receive(const QString& processName, Message* message);

    int pending(BusKind bus, NetPlane plane, const QString& processName) const;

private:
    class Impl;
    Impl* impl_;
};

}  // namespace netbus
}  // namespace arp

#endif
