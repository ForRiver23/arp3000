#include "sim_peer.h"


namespace arp {
namespace protocol {
namespace test {

namespace {

const int kMapSize = 64;

}  // namespace

Iec103SimPeer::Iec103SimPeer(const ProtocolName& name, const CommPortLink& port, quint8 address, const QDateTime& clock)
    : m_session(name)
    , m_clock(clock)
{
    m_session.setCommPort(port);
    m_session.setLinkAddress(address);
    m_session.setCommonAddress(address);
}

SessionError Iec103SimPeer::reply(const QByteArray& bytes, int netSide, QVector<QByteArray>* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    const SessionError fed = m_session.feed(bytes, netSide);
    if (fed != SessionOk && fed != SessionNeedMore) {
        return fed;
    }
    Iec103Frame frame;
    while (m_session.takeFrame(&frame)) {
        if (frame.error != SessionOk) {
            continue;
        }
        if (frame.kind != Iec103FrameSingle && !frame.prm) {
            continue;
        }
        if (frame.functionCode == Iec103FcRequestLinkStatus) {
            QByteArray status;
            const SessionError error = m_session.encodeSecondaryFixed(11, false, false, &status);
            if (error != SessionOk) {
                return error;
            }
            out->append(status);
            continue;
        }
        if (frame.kind == Iec103FrameFixed || frame.kind == Iec103FrameVariable) {
            QByteArray ack;
            ack.append(static_cast<char>(0xE5));
            out->append(ack);
        }
        if (frame.typeId == Iec103GeneralInterrogation) {
            QByteArray digital;
            QByteArray analog;
            QByteArray end;
            SessionError error = m_session.encodeDigitalStatus(160, 1, 2, m_clock, 4, 20, &digital);
            if (error != SessionOk) {
                return error;
            }
            error = m_session.encodeAnalog(160, 8, 1234, false, 20, &analog);
            if (error != SessionOk) {
                return error;
            }
            error = m_session.encodeInterrogationEnd(static_cast<quint8>(frame.scn), 10, &end);
            if (error != SessionOk) {
                return error;
            }
            out->append(digital);
            out->append(analog);
            out->append(end);
        }
    }
    return fed;
}

namespace {

// 仿真对端的总召唤数据：一个单点（1001，合）和一个归一化值（1003，1000）。
QVector<Iec104SlavePoint> simInterrogationPoints()
{
    QVector<Iec104SlavePoint> points;
    Iec104SlavePoint digital;
    digital.pointId = 1001;
    digital.kind = Iec104PointSingle;
    digital.on = true;
    points.append(digital);
    Iec104SlavePoint analog;
    analog.pointId = 1003;
    analog.kind = Iec104PointNormalized;
    analog.normalized = 1000;
    points.append(analog);
    return points;
}

}  // namespace

// 对端的协议行为由生产子站会话 Iec104SlaveSession 提供，这里只补测试数据：总召唤回固定两个点，命令按成功确认。
Iec104SimPeer::Iec104SimPeer(const ProtocolName& name, const CommPortLink& port, quint16 commonAddress)
    : m_slave(new Iec104SlaveSession(name, port, commonAddress))
{}

Iec104SimPeer::~Iec104SimPeer()
{
    delete m_slave;
    m_slave = 0;
}

SessionError Iec104SimPeer::reply(const QByteArray& bytes, int netSide, qint64 nowMs, QVector<QByteArray>* out)
{
    if (out == 0 || m_slave == 0) {
        return SessionRejected;
    }
    const SessionError fed = m_slave->feed(bytes, nowMs, netSide, out);
    if (fed != SessionOk && fed != SessionNeedMore) {
        return fed;
    }
    Iec104SlaveEvent event;
    while (m_slave->takeEvent(&event)) {
        QVector<QByteArray> frames;
        SessionError error = SessionOk;
        if (event.kind == Iec104EventGi) {
            error = m_slave->answerGeneralInterrogation(event.qoi, simInterrogationPoints(), nowMs, &frames);
        } else if (event.kind == Iec104EventCounterInterrogation) {
            error = m_slave->answerCounterInterrogation(
                event.command.infoByte, QVector<Iec104SlavePoint>(), nowMs, &frames);
        } else if (event.kind == Iec104EventCommand || event.kind == Iec104EventTimeSync) {
            error = m_slave->confirmCommand(event.command, true, nowMs, &frames);
        }
        if (error != SessionOk) {
            return error;
        }
        for (int i = 0; i < frames.size(); ++i) {
            out->append(frames.at(i));
        }
    }
    return fed;
}

SessionError Iec104SimPeer::emitSinglePointTime(quint32 pointId, bool on, const QDateTime& time, qint64 nowMs,
                                                QVector<QByteArray>* out)
{
    if (out == 0 || m_slave == 0) {
        return SessionRejected;
    }
    return m_slave->sendSinglePointTime(pointId, on, time, nowMs, out);
}

ModbusSimPeer::ModbusSimPeer(quint8 slaveAddress)
    : m_slaveAddress(slaveAddress)
    , m_coils(kMapSize, 0)
    , m_discretes(kMapSize, 0)
    , m_holding(kMapSize, 0)
    , m_input(kMapSize, 0)
{
    m_coils[19] = 1;
    m_discretes[19] = 1;
    for (int i = 0; i < 16; ++i) {
        m_holding[i] = static_cast<quint16>(100 + i);
    }
    m_input[4] = 0x1234;
}

void ModbusSimPeer::setCoil(quint16 channel, quint8 value)
{
    if (channel < static_cast<quint16>(m_coils.size())) {
        m_coils[channel] = value ? 1 : 0;
    }
}

void ModbusSimPeer::setDiscrete(quint16 channel, quint8 value)
{
    if (channel < static_cast<quint16>(m_discretes.size())) {
        m_discretes[channel] = value ? 1 : 0;
    }
}

void ModbusSimPeer::setHolding(quint16 channel, quint16 value)
{
    if (channel < static_cast<quint16>(m_holding.size())) {
        m_holding[channel] = value;
    }
}

void ModbusSimPeer::setInput(quint16 channel, quint16 value)
{
    if (channel < static_cast<quint16>(m_input.size())) {
        m_input[channel] = value;
    }
}

bool ModbusSimPeer::coilAt(const QVector<quint8>& map, quint16 channel, quint8* value) const
{
    if (value == 0 || channel >= static_cast<quint16>(map.size())) {
        return false;
    }
    *value = map.at(channel);
    return true;
}

bool ModbusSimPeer::registerAt(const QVector<quint16>& map, quint16 channel, quint16* value) const
{
    if (value == 0 || channel >= static_cast<quint16>(map.size())) {
        return false;
    }
    *value = map.at(channel);
    return true;
}

SessionError ModbusSimPeer::writeCoils(quint16 channel, const QVector<quint8>& values)
{
    if (channel + values.size() > static_cast<quint16>(m_coils.size())) {
        return SessionRejected;
    }
    for (int i = 0; i < values.size(); ++i) {
        m_coils[channel + i] = values.at(i) ? 1 : 0;
    }
    return SessionOk;
}

SessionError ModbusSimPeer::writeRegisters(quint16 channel, const QVector<quint16>& values)
{
    if (channel + values.size() > static_cast<quint16>(m_holding.size())) {
        return SessionRejected;
    }
    for (int i = 0; i < values.size(); ++i) {
        m_holding[channel + i] = values.at(i);
    }
    return SessionOk;
}

SessionError ModbusSimPeer::buildResponse(const ModbusMessage& request, ModbusMessage* response) const
{
    if (response == 0) {
        return SessionRejected;
    }
    *response = ModbusMessage();
    response->isResponse = true;
    response->slaveAddress = request.slaveAddress;
    response->function = request.function;
    response->channel = request.channel;
    response->quantity = request.quantity;
    response->transactionId = request.transactionId;
    response->protocolId = request.protocolId;
    if (request.function == ModbusReadCoils || request.function == ModbusReadDiscreteInputs) {
        const QVector<quint8>& map = request.function == ModbusReadCoils ? m_coils : m_discretes;
        for (int i = 0; i < request.quantity; ++i) {
            quint8 value = 0;
            if (!coilAt(map, static_cast<quint16>(request.channel + i), &value)) {
                response->exception = true;
                response->exceptionCode = 2;
                return SessionOk;
            }
            response->coils.append(value);
        }
        return SessionOk;
    }
    if (request.function == ModbusReadHoldingRegisters || request.function == ModbusReadInputRegisters) {
        const QVector<quint16>& map = request.function == ModbusReadHoldingRegisters ? m_holding : m_input;
        for (int i = 0; i < request.quantity; ++i) {
            quint16 value = 0;
            if (!registerAt(map, static_cast<quint16>(request.channel + i), &value)) {
                response->exception = true;
                response->exceptionCode = 2;
                return SessionOk;
            }
            response->registers.append(value);
        }
        return SessionOk;
    }
    if (request.function == ModbusWriteSingleCoil || request.function == ModbusWriteMultipleCoils) {
        return SessionOk;
    }
    if (request.function == ModbusWriteSingleRegister || request.function == ModbusWriteMultipleRegisters) {
        return SessionOk;
    }
    response->exception = true;
    response->exceptionCode = 1;
    return SessionOk;
}

SessionError ModbusSimPeer::replyRtu(const QByteArray& bytes, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    ModbusMessage request;
    const SessionError decoded = ModbusRtuSession::decodeFrame(bytes, false, -1, &request);
    if (decoded != SessionOk) {
        return decoded;
    }
    if (request.slaveAddress != 0 && request.slaveAddress != m_slaveAddress) {
        return SessionUnexpected;
    }
    const bool broadcast = request.slaveAddress == 0;
    if (request.function == ModbusWriteSingleCoil || request.function == ModbusWriteMultipleCoils) {
        const SessionError written = writeCoils(request.channel, request.coils);
        if (written != SessionOk) {
            if (broadcast) {
                return SessionOk;
            }
            ModbusMessage exception;
            exception.isResponse = true;
            exception.slaveAddress = request.slaveAddress;
            exception.function = request.function;
            exception.exception = true;
            exception.exceptionCode = 2;
            return ModbusRtuSession::encodeResponse(exception, out);
        }
    } else if (request.function == ModbusWriteSingleRegister || request.function == ModbusWriteMultipleRegisters) {
        const SessionError written = writeRegisters(request.channel, request.registers);
        if (written != SessionOk) {
            if (broadcast) {
                return SessionOk;
            }
            ModbusMessage exception;
            exception.isResponse = true;
            exception.slaveAddress = request.slaveAddress;
            exception.function = request.function;
            exception.exception = true;
            exception.exceptionCode = 2;
            return ModbusRtuSession::encodeResponse(exception, out);
        }
    }
    if (broadcast) {
        return SessionOk;
    }
    ModbusMessage response;
    const SessionError built = buildResponse(request, &response);
    if (built != SessionOk) {
        return built;
    }
    if (request.function == ModbusWriteSingleCoil) {
        response.coils = request.coils;
        response.quantity = 1;
    } else if (request.function == ModbusWriteSingleRegister) {
        response.registers = request.registers;
        response.quantity = 1;
    }
    return ModbusRtuSession::encodeResponse(response, out);
}

SessionError ModbusSimPeer::replyTcp(const QByteArray& bytes, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    ModbusMessage request;
    const SessionError decoded = ModbusTcpSession::decodeFrame(bytes, false, -1, &request);
    if (decoded != SessionOk) {
        return decoded;
    }
    if (request.slaveAddress != 0 && request.slaveAddress != m_slaveAddress) {
        return SessionUnexpected;
    }
    const bool broadcast = request.slaveAddress == 0;
    if (request.function == ModbusWriteSingleCoil || request.function == ModbusWriteMultipleCoils) {
        const SessionError written = writeCoils(request.channel, request.coils);
        if (written != SessionOk) {
            if (broadcast) {
                return SessionOk;
            }
            ModbusMessage exception;
            exception.isResponse = true;
            exception.slaveAddress = request.slaveAddress;
            exception.function = request.function;
            exception.exception = true;
            exception.exceptionCode = 2;
            return ModbusTcpSession::encodeResponse(exception, request.transactionId, out);
        }
    } else if (request.function == ModbusWriteSingleRegister || request.function == ModbusWriteMultipleRegisters) {
        const SessionError written = writeRegisters(request.channel, request.registers);
        if (written != SessionOk) {
            if (broadcast) {
                return SessionOk;
            }
            ModbusMessage exception;
            exception.isResponse = true;
            exception.slaveAddress = request.slaveAddress;
            exception.function = request.function;
            exception.exception = true;
            exception.exceptionCode = 2;
            return ModbusTcpSession::encodeResponse(exception, request.transactionId, out);
        }
    }
    if (broadcast) {
        return SessionOk;
    }
    ModbusMessage response;
    const SessionError built = buildResponse(request, &response);
    if (built != SessionOk) {
        return built;
    }
    if (request.function == ModbusWriteSingleCoil) {
        response.coils = request.coils;
        response.quantity = 1;
    } else if (request.function == ModbusWriteSingleRegister) {
        response.registers = request.registers;
        response.quantity = 1;
    }
    return ModbusTcpSession::encodeResponse(response, request.transactionId, out);
}

CanSimPeer::CanSimPeer(const ProtocolName& name, const CommPortLink& port)
    : m_session(name)
{
    m_session.setCommPort(port);
}

SessionError CanSimPeer::reply(const QByteArray& bytes, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    out->clear();
    const SessionError fed = m_session.feed(bytes);
    if (fed != SessionOk && fed != SessionNeedMore) {
        return fed;
    }
    CanFrame request;
    if (!m_session.takeFrame(&request) || request.error != SessionOk) {
        return fed;
    }
    CanFrame answer;
    answer.identifier = request.identifier;
    answer.extended = request.extended;
    answer.remote = false;
    answer.channel = request.channel;
    if (request.remote) {
        answer.dlc = request.dlc <= 8 ? request.dlc : 8;
        for (int i = 0; i < answer.dlc; ++i) {
            answer.data[i] = static_cast<quint8>(0xA0 + i);
        }
    } else {
        answer.dlc = request.dlc;
        for (int i = 0; i < request.dlc && i < 8; ++i) {
            answer.data[i] = request.data[i];
        }
        if (answer.dlc > 0) {
            answer.data[answer.dlc - 1] = static_cast<quint8>(answer.data[answer.dlc - 1] + 1);
        }
    }
    return m_session.encode(answer, nowMs, false, out);
}

}  // namespace test
}  // namespace protocol
}  // namespace arp
