#ifndef ARP_WF_KEY_TRANSFER_H
#define ARP_WF_KEY_TRANSFER_H

#include "arp/wf/export.h"

#include "arp/wf/ticket.h"
#include "arp/wf/wf_host_protocol.h"
#include "arp/operate/wf_types.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QtGlobal>

namespace arp {
namespace front {
class ByteTransport;
}

namespace wf {

class SignStore;
class TicketStore;
class WfConfig;

// 电脑钥匙协议帧类型（沿用 0xEB 0x90 + CRC-16/Modbus 帧壳）。
enum class KeyFrameType : quint8 {
    SendTicket = 0x11,     // 上位机 -> 电脑钥匙：下发操作票及编码锁清单
    ClearTickets = 0x12,   // 上位机 -> 电脑钥匙：清空钥匙内旧票
    RequestReturn = 0x13,  // 上位机 -> 电脑钥匙：请求回传现场执行记录
    CommandAck = 0x91,     // 电脑钥匙 -> 上位机：命令确认/拒绝
    ReturnData = 0x93      // 电脑钥匙 -> 上位机：回传执行记录
};

// 下发至电脑钥匙的一条带编码锁的操作步骤（关联 CFGWFEQUIPLOCK 与 STDWFLOCKTYPE）。
struct KeyTicketStep {
    qint64 itemIndex = 0;
    qint64 equipId = 0;
    qint64 operType = 0;
    qint64 executeType = 0;
    QString operTerm;
    qint64 lockCode = 0;
    qint64 lockTypeId = 0;
    QString lockTypeShort;
    QString rfidCode;
    qint64 repeatControlTimes = 0;
};

struct KeyTicketPayload {
    qint64 ticketId = 0;
    qint64 ticketNo = 0;
    QString ticketName;
    QString operatorName;
    QString supervisorName;
    QList<KeyTicketStep> steps;
};

// 电脑钥匙回传的一步现场解锁/执行记录。
struct KeyReturnStep {
    qint64 itemIndex = 0;
    bool succeeded = false;
    QDateTime operTime;
    QString note;
};

struct KeyReturnReport {
    qint64 ticketId = 0;
    qint64 ticketNo = 0;
    bool completed = false;
    QDateTime endTime;
    QList<KeyReturnStep> steps;
};

// 将操作票（WFTICKET + WFTICKETITEM + WFEXECUTETICKET）与设备锁表（CFGWFEQUIPLOCK / STDWFLOCKTYPE）
// 编译为电脑钥匙下发数据包。
ARP_WF_EXPORT KeyTicketPayload buildKeyTicketPayload(const Ticket &ticket,
                                                     const arp::WFEXECUTETICKET &exec,
                                                     const WfConfig &config);

class ARP_WF_EXPORT KeyTransferCodec {
public:
    static QByteArray encodeSendTicket(const KeyTicketPayload &payload);
    static bool decodeSendTicket(const QByteArray &payload, KeyTicketPayload *out);

    static QByteArray encodeClearTickets();
    static QByteArray encodeRequestReturn(qint64 ticketId);
    static bool decodeRequestReturn(const QByteArray &payload, qint64 *ticketId);

    static QByteArray encodeCommandAck(KeyFrameType forCmd, bool ok, const QString &message);
    static bool decodeCommandAck(const QByteArray &payload, KeyFrameType *forCmd, bool *ok,
                                 QString *message);

    static QByteArray encodeReturnReport(const KeyReturnReport &report);
    static bool decodeReturnReport(const QByteArray &payload, KeyReturnReport *out);
};

// 电脑钥匙传票 / 清票 / 回传客户端（基于 ByteTransport，支持串口与 TCP/自检传输）。
class ARP_WF_EXPORT KeyTransferClient : public QObject {
    Q_OBJECT
public:
    // transport 不归本类所有（或由调用方管理生命周期）。
    explicit KeyTransferClient(front::ByteTransport *transport, QObject *parent = nullptr);
    ~KeyTransferClient() override;

    void setTimeoutMs(int ms);
    bool busy() const { return m_pending != PendingOp::None; }

    bool sendTicket(const KeyTicketPayload &payload, QString *error);
    bool clearAllTickets(QString *error);
    bool requestReturn(qint64 ticketId, QString *error);

    // 将电脑钥匙回传结果回填到 WFTICKETITEM、WFEXECUTETICKET 并归档至 WFHISTORYTICKET。
    // 可选传入 signStore 与 config：当票内含挂牌/摘牌项且在现场回传已完成时同步执行安全标示牌落库。
    static bool reconcileReturn(TicketStore *store, const KeyReturnReport &report, QString *error,
                                SignStore *signStore = nullptr, const WfConfig *config = nullptr);

signals:
    void ticketSent(bool ok, const QString &message);
    void ticketsCleared(bool ok, const QString &message);
    void returnReceived(bool ok, const arp::wf::KeyReturnReport &report, const QString &message);

private:
    enum class PendingOp { None, SendTicket, ClearTickets, RequestReturn };

    void onBytes(const QByteArray &bytes);
    void onTimeout();
    void onDisconnected();

    front::ByteTransport *m_transport;
    WfFrameStream m_stream;
    QTimer m_timer;
    int m_timeoutMs;
    PendingOp m_pending;
    qint64 m_expectedTicketId;
};

}  // namespace wf
}  // namespace arp

#endif
