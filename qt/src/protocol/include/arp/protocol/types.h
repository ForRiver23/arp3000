#ifndef ARP_PROTOCOL_TYPES_H
#define ARP_PROTOCOL_TYPES_H

#include "arp/protocol/cxx11.h"

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace protocol {

enum LinkState {
    LinkStateDown = 0,
    LinkStateOpening = 1,
    LinkStateUp = 2,
    LinkStateStopped = 3,
    LinkStateTimeout = 4
};

enum SessionError {
    SessionOk = 0,
    SessionNeedMore = 1,
    SessionBadChecksum = 2,
    SessionBadLength = 3,
    SessionBadFrame = 4,
    SessionUnexpected = 5,
    SessionTimeout = 6,
    SessionRetryExceeded = 7,
    SessionBusy = 8,
    SessionRejected = 9,
    SessionTransactionMismatch = 10,
    SessionNotConfigured = 11
};

// 点角色只对应已有四遥表，不新建点表。
enum PointRole {
    RoleNone = 0,
    RoleDigital = 1,     // RTDIGITAL
    RoleAnalog = 2,      // RTANALOG
    RoleProtection = 3,  // 保护事件，FUN/INF 仍取 RTDIGITAL
    RoleCommand = 4,     // RTCONTROL
    RoleSetpoint = 5,    // ARPSET
    RolePower = 6        // RTPOWER
};

// IEC 60870-5-104 的 t1/t2/t3，以及其他规约的应答超时与重发。
// ackTimeoutMs = t1，ackDelayMs = t2，idleTimeoutMs = t3。
// retryLimit 是首次发送之后允许的重发次数；IEC 104 按规约 t1 超时即关闭连接，不用 retryLimit。
struct TimeoutConfig {
    int ackTimeoutMs;
    int retryLimit;
    int ackDelayMs;
    int idleTimeoutMs;

    TimeoutConfig()
        : ackTimeoutMs(15000)
        , retryLimit(3)
        , ackDelayMs(10000)
        , idleTimeoutMs(20000)
    {
    }
};

inline TimeoutConfig defaultTimeoutConfig()
{
    return TimeoutConfig();
}

// 名称来自 PROTOCOLS / STDPROTOCOL，由调用方填入。本模块不建协议表。
struct ProtocolName {
    qint64 protocolsId;     // PROTOCOLS.ID
    qint64 protocolId;      // PROTOCOLS.PROTOCOLID，亦对应 STDPROTOCOL.PROTOCOLID
    QString protocolName;   // PROTOCOLS.PROTOCOLNAME / STDPROTOCOL.PROTOCOLNAME
    QString realProtocolId; // PROTOCOLS.REALPROTOCOLID
    QString tagInfo;        // STDPROTOCOL.TAGINFO

    ProtocolName()
        : protocolsId(0)
        , protocolId(0)
    {
    }
};

// A 网对应 CFGCOMMPORT.PARANETADDR，B 网对应 PARANETADDRB。0 表示未指定网。
enum NetSide {
    NetSideNone = 0,
    NetSideA = 1,
    NetSideB = 2
};

// 回写 RTDIGITAL 的已有列。sourceColumn 是引出该遥信的已有字段名。
struct YxFieldWrite {
    qint64 yxSignalId; // RTDIGITAL.YXSIGNALID
    int valueOld;      // RTDIGITAL.VALUEOLD
    int realValue;     // RTDIGITAL.REALVALUE，1 通或正在使用，0 断或未使用
    int dValue;        // RTDIGITAL.DVALUE
    int status;        // RTDIGITAL.STATUS，0 表示品质有效
    const char* sourceColumn;

    YxFieldWrite()
        : yxSignalId(0)
        , valueOld(0)
        , realValue(0)
        , dValue(0)
        , status(0)
        , sourceColumn("")
    {
    }
};

struct SessionTick {
    SessionError error;
    LinkState linkState;
    QVector<QByteArray> sendFrames;
    QVector<int> netSides; // 与 sendFrames 对齐；单网时为空
    QVector<YxFieldWrite> yxWrites;
    // 会话要求上层断开并重连的网侧（如 IEC 104 切网后出故障的一侧）。单网关闭连接用
    // LinkStateTimeout 表示。
    QVector<int> closeSides;

    SessionTick()
        : error(SessionOk)
        , linkState(LinkStateDown)
    {
    }
};

inline bool fitsOctet(int value)
{
    return value >= 0 && value <= 255;
}

inline bool deadlineReached(qint64 nowMs, qint64 sentAtMs, int timeoutMs)
{
    if (nowMs < sentAtMs) {
        return false;
    }
    return (nowMs - sentAtMs) >= static_cast<qint64>(timeoutMs);
}

}  // namespace protocol
}  // namespace arp

#endif
