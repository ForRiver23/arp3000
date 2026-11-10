#ifndef ARP_PROTOCOL_PORT_LINK_H
#define ARP_PROTOCOL_PORT_LINK_H

#include "arp/protocol/cxx11.h"

#include <QtCore/QString>
#include <QtGlobal>

namespace arp {
namespace protocol {

// CFGCOMMPORT 串口列。校验原始值：0 无校验，1 奇校验，2 偶校验，其他值原样保留。
enum SerialParity {
    SerialParityNone = 0,
    SerialParityOdd = 1,
    SerialParityEven = 2,
    SerialParityUnspecified = -1
};

struct SerialLink {
    int PARAASYNMODE;     // PARAASYNMODE，原始值，本模块不解释枚举
    int PARAASYNBAUD;     // PARAASYNBAUD
    int PARAASYNDATABIT;  // PARAASYNDATABIT
    int PARAASYNSTOPBIT;  // PARAASYNSTOPBIT
    int PARAASYNCHECKBIT; // PARAASYNCHECKBIT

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
struct NetLink {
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
struct CommPortLink {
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

SerialParity serialParity(const SerialLink& link);
bool serialLinkUsable(const SerialLink& link);
bool netLinkUsable(const NetLink& link);
bool canLinkUsable(const CanLink& link);
bool commPortOpen(const CommPortLink& port);

int canIdentifierBits(int PARACANMODE);
quint32 canIdentifierMask(int PARACANMODE);

}  // namespace protocol
}  // namespace arp

#endif
