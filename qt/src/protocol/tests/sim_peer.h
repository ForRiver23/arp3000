#ifndef ARP_PROTOCOL_TEST_SIM_PEER_H
#define ARP_PROTOCOL_TEST_SIM_PEER_H

#include "arp/protocol/can_session.h"
#include "arp/protocol/iec103_session.h"
#include "arp/protocol/iec104_session.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"
#include "loopback_pipe.h"

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace protocol {
namespace test {

// 用现有 encode* / encodeResponse 自动应答。不改会话库源码。

class Iec103SimPeer {
public:
    Iec103SimPeer(const ProtocolName& name, const CommPortLink& port, quint8 address, const QDateTime& clock);

    SessionError reply(const QByteArray& bytes, int netSide, QVector<QByteArray>* out);

private:
    Iec103Session m_session;
    QDateTime m_clock;
};

class Iec104SimPeer {
public:
    Iec104SimPeer(const ProtocolName& name, const CommPortLink& port, quint16 commonAddress);
    ~Iec104SimPeer();

    SessionError reply(const QByteArray& bytes, int netSide, qint64 nowMs, QVector<QByteArray>* out);
    // 对端自发一条带时标的单点变位（COT 3），用于检查 SOE 通路。帧走对端自己的会话序号。
    SessionError emitSinglePointTime(quint32 pointId, bool on, const QDateTime& time, qint64 nowMs,
                                     QVector<QByteArray>* out);

private:
    Iec104SimPeer(const Iec104SimPeer&);
    Iec104SimPeer& operator=(const Iec104SimPeer&);

    void resetSession();
    void appendOutgoing(QVector<QByteArray>* out);
    SessionError emitGi(quint8 qoi, qint64 nowMs, QVector<QByteArray>* out);
    SessionError emitConfirm(const Iec104Apdu& request, qint64 nowMs, QVector<QByteArray>* out);

    ProtocolName m_name;
    CommPortLink m_port;
    quint16 m_commonAddress;
    Iec104Session* m_session;
};

class ModbusSimPeer {
public:
    explicit ModbusSimPeer(quint8 slaveAddress);

    SessionError replyRtu(const QByteArray& bytes, QByteArray* out);
    SessionError replyTcp(const QByteArray& bytes, QByteArray* out);

    void setCoil(quint16 channel, quint8 value);
    void setDiscrete(quint16 channel, quint8 value);
    void setHolding(quint16 channel, quint16 value);
    void setInput(quint16 channel, quint16 value);

private:
    SessionError buildResponse(const ModbusMessage& request, ModbusMessage* response) const;
    bool coilAt(const QVector<quint8>& map, quint16 channel, quint8* value) const;
    bool registerAt(const QVector<quint16>& map, quint16 channel, quint16* value) const;
    SessionError writeCoils(quint16 channel, const QVector<quint8>& values);
    SessionError writeRegisters(quint16 channel, const QVector<quint16>& values);

    quint8 m_slaveAddress;
    QVector<quint8> m_coils;
    QVector<quint8> m_discretes;
    QVector<quint16> m_holding;
    QVector<quint16> m_input;
};

class CanSimPeer {
public:
    CanSimPeer(const ProtocolName& name, const CommPortLink& port);

    SessionError reply(const QByteArray& bytes, qint64 nowMs, QByteArray* out);

private:
    CanSession m_session;
};

}  // namespace test
}  // namespace protocol
}  // namespace arp

#endif
