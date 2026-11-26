#ifndef ARP_PROTOCOL_PORT_LINK_H
#define ARP_PROTOCOL_PORT_LINK_H

#include "arp/protocol/export.h"

#include "arp/protocol/cxx11.h"

#include <QtCore/QString>
#include <QtGlobal>

namespace arp {
namespace protocol {

// CFGCOMMPORT.PORTTYPE / PORTMODEL.PORTTYPE 权威取值：
// 0 物理网口模板（仅用于板卡型号模板计数，不实例化为运行端口）、1 CAN、
// 2 通用串口（3 RS-232、4 RS-422、5 RS-485 均归入串口）、6 虚拟网络口（ETH）。
enum CommPortType {
    CommPortTypePhysicalNet = 0,
    CommPortTypeCan = 1,
    CommPortTypeSerial = 2,
    CommPortTypeSerial232 = 3,
    CommPortTypeSerial422 = 4,
    CommPortTypeSerial485 = 5,
    CommPortTypeNetwork = 6
};

inline bool isSerialPortType(int portType)
{
    return portType >= CommPortTypeSerial && portType <= CommPortTypeSerial485;
}

inline bool isNetworkPortType(int portType)
{
    return portType == CommPortTypeNetwork;
}

inline bool isCanPortType(int portType)
{
    return portType == CommPortTypeCan;
}

// CFGCOMMPORT.PORTUSAGE 权威取值：0 监控（对上），1 采集（对下）。
enum CommPortUsage {
    CommPortUsageMonitoring = 0,
    CommPortUsageAcquisition = 1
};

// CFGCOMMPORT.PARAASYNSTOPBIT 编码枚举：0=1 位，1=1.5 位，2=2 位。
enum SerialStopBits {
    SerialStopBitsOne = 0,
    SerialStopBitsOneAndHalf = 1,
    SerialStopBitsTwo = 2
};

// CFGCOMMPORT 串口列。校验原始值：0 无校验，1 奇校验，2 偶校验，其他值原样保留。
enum SerialParity {
    SerialParityNone = 0,
    SerialParityOdd = 1,
    SerialParityEven = 2,
    SerialParityUnspecified = -1
};

struct SerialLink {
    int PARAASYNMODE;     // PARAASYNMODE：0 异步，1 同步
    int PARAASYNBAUD;     // PARAASYNBAUD（bps）
    int PARAASYNDATABIT;  // PARAASYNDATABIT（5..8）
    int PARAASYNSTOPBIT;  // PARAASYNSTOPBIT（SerialStopBits：0=1位，1=1.5位，2=2位）
    int PARAASYNCHECKBIT; // PARAASYNCHECKBIT（SerialParity：0 无、1 奇、2 偶）

    SerialLink()
        : PARAASYNMODE(0)
        , PARAASYNBAUD(0)
        , PARAASYNDATABIT(0)
        , PARAASYNSTOPBIT(0)
        , PARAASYNCHECKBIT(0)
    {
    }
};

// 网口只用地址字段名、端口和主备。地址取值由调用方从库中带入，本模块不写地址字面量。
struct ARP_PROTOCOL_EXPORT NetLink {
    int PARANETPORT;      // PARANETPORT
    bool useBackup;       // 调用方根据 MAINSLAVE 选择；true 用 PARANETADDRB
    QString PARANETADDR;  // PARANETADDR 的取值
    QString PARANETADDRB;   // PARANETADDRB 的取值

    NetLink()
        : PARANETPORT(0)
        , useBackup(false)
    {
    }

    static const char* primaryColumn()
    {
        return "PARANETADDR";
    }
    static const char* backupColumn()
    {
        return "PARANETADDRB";
    }
    static const char* portColumn()
    {
        return "PARANETPORT";
    }
    static const char* mainSlaveColumn()
    {
        return "MAINSLAVE";
    }

    const QString& activeAddress() const
    {
        return useBackup ? PARANETADDRB : PARANETADDR;
    }

    const char* activeColumn() const
    {
        return useBackup ? backupColumn() : primaryColumn();
    }
};

// PARACANMODE：0 为 11 位标准帧，非 0 为 29 位扩展帧。PARACANSPEED 为速率原始值。
struct CanLink {
    int PARACANMODE;  // PARACANMODE
    int PARACANSPEED; // PARACANSPEED

    CanLink()
        : PARACANMODE(0)
        , PARACANSPEED(0)
    {
    }

    bool extended() const
    {
        return PARACANMODE != 0;
    }
};

// 本会话用到的 CFGCOMMPORT 列。不保存口令、站名或写死的节点地址。
struct ARP_PROTOCOL_EXPORT CommPortLink {
    qint64 PORTID;          // PORTID
    qint64 PORTLOGICID;     // PORTLOGICID
    int IFOPENED;           // IFOPENED
    int PORTUSAGE;          // PORTUSAGE
    qint64 NODEALIAID;      // NODEALIAID
    qint64 SITEID;          // SITEID，只作数值
    int PORTINSECTID;       // PORTINSECTID
    int SLAVEPORTINSECTID;  // SLAVEPORTINSECTID
    int MAINSLAVE;          // MAINSLAVE
    int PORTTYPE;           // PORTTYPE
    qint64 PORTPROTOCOLID;  // PORTPROTOCOLID
    int POLLINGINTV;        // POLLINGINTV，原始值，不假定单位
    int IDLEINTV;           // IDLEINTV，原始值，不假定单位
    SerialLink serial;
    NetLink net;
    CanLink can;

    CommPortLink();
};

ARP_PROTOCOL_EXPORT SerialParity serialParity(const SerialLink& link);
ARP_PROTOCOL_EXPORT bool serialLinkUsable(const SerialLink& link);
ARP_PROTOCOL_EXPORT bool netLinkUsable(const NetLink& link);
ARP_PROTOCOL_EXPORT bool canLinkUsable(const CanLink& link);
ARP_PROTOCOL_EXPORT bool commPortOpen(const CommPortLink& port);

ARP_PROTOCOL_EXPORT int canIdentifierBits(int PARACANMODE);
ARP_PROTOCOL_EXPORT quint32 canIdentifierMask(int PARACANMODE);

}  // namespace protocol
}  // namespace arp

#endif
