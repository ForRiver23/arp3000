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
    int paraAsynMode;     // PARAASYNMODE，原始值，本模块不解释枚举
    int paraAsynBaud;     // PARAASYNBAUD
    int paraAsynDataBit;  // PARAASYNDATABIT
    int paraAsynStopBit;  // PARAASYNSTOPBIT
    int paraAsynCheckBit; // PARAASYNCHECKBIT

    SerialLink()
        : paraAsynMode(0)
        , paraAsynBaud(0)
        , paraAsynDataBit(0)
        , paraAsynStopBit(0)
        , paraAsynCheckBit(0)
    {
    }
};

// 网口只用地址字段名、端口和主备。地址取值由调用方从库中带入，本模块不写地址字面量。
struct NetLink {
    int paraNetPort;      // PARANETPORT
    bool useBackup;       // 调用方根据 MAINSLAVE 选择；true 用 PARANETADDRB
    QString primaryAddr;  // PARANETADDR 的取值
    QString backupAddr;   // PARANETADDRB 的取值

    NetLink()
        : paraNetPort(0)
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
        return useBackup ? backupAddr : primaryAddr;
    }

    const char* activeColumn() const
    {
        return useBackup ? backupColumn() : primaryColumn();
    }
};

// PARACANMODE：0 为 11 位标准帧，非 0 为 29 位扩展帧。PARACANSPEED 为速率原始值。
struct CanLink {
    int paraCanMode;  // PARACANMODE
    int paraCanSpeed; // PARACANSPEED

    CanLink()
        : paraCanMode(0)
        , paraCanSpeed(0)
    {
    }

    bool extended() const
    {
        return paraCanMode != 0;
    }
};

// 本会话用到的 CFGCOMMPORT 列。不保存口令、站名或写死的节点地址。
struct CommPortLink {
    qint64 portId;          // PORTID
    qint64 portLogicId;     // PORTLOGICID
    int ifOpened;           // IFOPENED
    int portUsage;          // PORTUSAGE
    qint64 nodeAliaId;      // NODEALIAID
    qint64 siteId;          // SITEID，只作数值
    int portInSectId;       // PORTINSECTID
    int slavePortInSectId;  // SLAVEPORTINSECTID
    int mainSlave;          // MAINSLAVE
    int portType;           // PORTTYPE
    qint64 portProtocolId;  // PORTPROTOCOLID
    int pollingIntv;        // POLLINGINTV，原始值，不假定单位
    int idleIntv;           // IDLEINTV，原始值，不假定单位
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

int canIdentifierBits(int paraCanMode);
quint32 canIdentifierMask(int paraCanMode);

}  // namespace protocol
}  // namespace arp

#endif
