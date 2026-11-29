#ifndef ARP_NETBUS_NET_BUS_H
#define ARP_NETBUS_NET_BUS_H

#include <QByteArray>
#include <QString>
#include <QStringList>

namespace arp {
namespace netbus {

// 进程间收发。管理总线始终是进程内队列。TCP、UDP 两路在 startTransport 之后走真实套接字：
// 每个平面各一组，TCP 用 QTcpServer / QTcpSocket，UDP 用 QUdpSocket。未启动传输时两路仍用
// 进程内队列模拟，行为与之前一致。
//
// 启动关系：先 netbusmng、nb_tcp、nb_udp，再由实时库拉起业务。
// 构造 NetBus 时登记这三个进程，并对 nb_tcp、nb_udp 做 A/B 双通道建连。
// 业务进程由实时库拉起后调用 registerProcess，再 send / receive。
//
// 双网是默认，不是可选项。A/B 地址同时生效，两平面并行收发。
// A 或 B 单网故障时切到另一平面，已入队的报文继续可收，链路不断。
// 单网退化通过 setLayout 配置。保活超时、套接字断开与 failNet 走同一条故障入口：
// 搬走排队报文、更新卡与占用状态。人工 failNet 之后不会自动恢复，要调用 recoverNet；
// 保活超时与套接字断开导致的故障，在套接字重新连通且收到对端帧之后自动恢复。
// 每个数据平面按 CFGCOMMPORT.BOUNDNET 绑定，地址只保留字段名，不写节点 IP。
//
// 不做完整主备选举。HOSTSLAVEPROP、MAINSLAVESTATUS 只保存主备模块写入的值，
// 切网不改角色。切网会回写已有状态：RTNODEINFO 的 CARD1STATUS、CARD2STATUS
// 及 CARD1YXID、CARD2YXID 对应遥信，RTUNITINFO 的 ACHANNELUSINGYXID、
// BCHANNELUSINGYXID 对应占用值，SYSINFOTABLE 的 NETMODE、ANETYXID、BNETYXID。
// 不新造表，不新造列，不新建规约类。
//
// 真实传输：同一平面的 TCP 与 UDP 共用一个端口号（两者端口空间互不相干）。
// 同一报文经 A、B 两平面各发一份，接收端按发送序号去重，只交付一次。

// 心跳周期的缺省值与允许范围，单位毫秒。超时为 keepaliveMissLimit() 个周期。
const int kDefaultHeartbeatMs = 500;
const int kHeartbeatMsMin = 20;
const int kHeartbeatMsMax = 60000;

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

// 一个平面的真实地址。字段名对应导出里已有的列，取值由配置装载给出。
// 地址列是 VARCHAR2，这里也用字符串，由传输层解析。
struct PlaneAddress {
    bool configured;
    QString localAddress;  // 对应 CFGCOMMPORT.PARANETADDR（A）、PARANETADDRB（B）
    int localPort;         // 对应 CFGCOMMPORT.PARANETPORT
    QString peerAddress;   // 对应 RTNODEINFO.NODEIP1（A）、NODEIP2（B）
    int peerPort;          // 对应对端节点端口表的 PARANETPORT

    PlaneAddress()
        : configured(false)
        , localPort(0)
        , peerPort(0) {
    }
};

// 真实传输参数。planes 按 NetPlane 下标排列。平面是否打开还要看 setLayout 的单双网配置。
// authSecret 为可选的节点间报文认证密钥（HMAC-SHA256）；为空时自动读取环境变量 ARP_NETBUS_SECRET。
// 密钥非空时，所有 TCP/UDP 数据帧与心跳帧均使用版本 2 帧并附加 32 字节认证码，拒绝未认证或被篡改帧。
struct TransportParams {
    PlaneAddress planes[2];
    int heartbeatMs;
    QByteArray authSecret;

    TransportParams()
        : heartbeatMs(kDefaultHeartbeatMs) {
    }
};

// 某个（总线, 平面）的收发计数，供通讯监视与自检使用。
struct LinkCounters {
    unsigned long long sent;        // 写出的数据帧数
    unsigned long long received;    // 收到的数据帧数（去重之前）
    unsigned long long duplicates;  // 收到后被去重丢弃的数据帧数

    LinkCounters()
        : sent(0)
        , received(0)
        , duplicates(0) {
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

    // 收到对端帧时调用：保活计数清零；故障链路满足条件时自动恢复。返回链路当前是否可用。
    bool keepalive(BusKind bus, NetPlane plane);
    // 未启动真实传输时由调用方按保活周期调用，返回本次新超时的平面数。
    // 启动真实传输后保活由内部定时器推进，本函数返回 0。
    int tickKeepalive(BusKind bus);
    // 人工切网：两路总线的该平面都故障，不会被自动恢复。
    bool failNet(NetPlane plane);
    // 人工恢复：清除人工切网与故障标记。
    bool recoverNet(NetPlane plane);

    bool planeUp(BusKind bus, NetPlane plane) const;
    bool linkUp(BusKind bus) const;
    DualNetStatus status() const;
    bool roleAgreesWithDualNet() const;

    // 真实传输。需在创建 NetBus 的线程内调用：套接字与定时器归该线程，靠它的事件循环派发。
    // 只对 TCP、UDP 两路生效。单双网布局要求打开的平面必须配置了可用地址，缺一个就整体拒绝启动。
    // 收发两端都要 registerProcess 登记进程名；接收端只投递给本机已登记的进程。
    bool startTransport(const TransportParams& params);
    void stopTransport();
    bool transportRunning() const;
    // 物理拔插某个平面的全部套接字，用于检修和拔网线演示。拔出后不自动重连，插回后自动重连。
    bool disconnectPlane(NetPlane plane);
    bool connectPlane(NetPlane plane);
    // 套接字层面是否已连通，诊断用。与逻辑平面状态 planeUp 分开：保活超时时套接字可能仍连着。
    // UDP 没有连接，这里表示套接字已绑定。
    bool transportConnected(BusKind bus, NetPlane plane) const;
    LinkCounters linkCounters(BusKind bus, NetPlane plane) const;

    bool send(const QString& fromProcess,
              const QString& toProcess,
              BusKind bus,
              const NodeEndpoint& endpoint,
              const QByteArray& payload);
    // 高优先级发送（用于主备心跳等信令）：绕过普通大流量出站阈值，预留独立余量防止被断面同步阻塞。
    bool sendPriority(const QString& fromProcess,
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
