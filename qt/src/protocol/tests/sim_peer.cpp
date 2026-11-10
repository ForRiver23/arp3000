#include "sim_peer.h"


namespace arp {
namespace protocol {
namespace test {

namespace {

bool isUControl(const QByteArray& frame, quint8 control)
{
    return frame.size() >= 6
        && static_cast<quint8>(frame.at(0)) == 0x68
        && static_cast<quint8>(frame.at(1)) == 0x04
        && static_cast<quint8>(frame.at(2)) == control
        && static_cast<quint8>(frame.at(3)) == 0
        && static_cast<quint8>(frame.at(4)) == 0
        && static_cast<quint8>(frame.at(5)) == 0;
}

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

Iec104SimPeer::Iec104SimPeer(const ProtocolName& name, const CommPortLink& port, quint16 commonAddress)
    : m_name(name)
    , m_port(port)
    , m_commonAddress(commonAddress)
    , m_session(0)
{
    resetSession();
}

Iec104SimPeer::~Iec104SimPeer()
{
    delete m_session;
    m_session = 0;
}

void Iec104SimPeer::resetSession()
{
    delete m_session;
    m_session = new Iec104Session(m_name);
    m_session->setCommPort(m_port);
    m_session->setCommonAddress(m_commonAddress);
}

void Iec104SimPeer::appendOutgoing(QVector<QByteArray>* out)
{
    const QVector<QByteArray> queued = m_session->pullOutgoing();
    for (int i = 0; i < queued.size(); ++i) {
        out->append(queued.at(i));
    }
}

SessionError Iec104SimPeer::emitGi(quint8 qoi, qint64 nowMs, QVector<QByteArray>* out)
{
    QByteArray confirm;
    SessionError error = m_session->encodeGeneralInterrogation(qoi, 7, nowMs, &confirm);
    if (error != SessionOk) {
        return error;
    }
    out->append(confirm);
    QByteArray digital;
    error = m_session->encodeSinglePoint(1001, makeSiq(true, false), 20, nowMs, &digital);
    if (error != SessionOk) {
        return error;
    }
    out->append(digital);
    QByteArray analog;
    error = m_session->encodeNormalized(1003, 1000, makeQds(false, false), 20, nowMs, &analog);
    if (error != SessionOk) {
        return error;
    }
    out->append(analog);
    QByteArray end;
    error = m_session->encodeGeneralInterrogation(qoi, 10, nowMs, &end);
    if (error != SessionOk) {
        return error;
    }
    out->append(end);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SimPeer::emitConfirm(const Iec104Apdu& request, qint64 nowMs, QVector<QByteArray>* out)
{
    QByteArray frame;
    SessionError error = SessionRejected;
    if (request.typeId == C_SC_NA_1) {
        error = m_session->encodeSingleCommand(request.pointId, request.infoByte, 7, nowMs, &frame);
    } else if (request.typeId == C_DC_NA_1) {
        error = m_session->encodeDoubleCommand(request.pointId, request.infoByte, 7, nowMs, &frame);
    } else if (request.typeId == C_CS_NA_1) {
        error = m_session->encodeTimeSync(request.absoluteTime, 7, nowMs, &frame);
    } else {
        return SessionOk;
    }
    if (error != SessionOk) {
        return error;
    }
    out->append(frame);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SimPeer::reply(const QByteArray& bytes, int netSide, qint64 nowMs, QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    if (isUControl(bytes, Iec104StartDtAct)) {
        resetSession();
        QByteArray confirm;
        const SessionError error = m_session->encodeStartDtCon(nowMs, &confirm);
        if (error != SessionOk) {
            return error;
        }
        out->append(confirm);
        return SessionOk;
    }
    const SessionError fed = m_session->feed(bytes, nowMs, netSide);
    if (fed != SessionOk && fed != SessionNeedMore) {
        appendOutgoing(out);
        return fed;
    }
    Iec104Apdu apdu;
    while (m_session->takeApdu(&apdu)) {
        if (apdu.error != SessionOk) {
            continue;
        }
        if (apdu.format == Iec104FormatU && apdu.uControl == Iec104StopDtAct) {
            QByteArray confirm;
            const SessionError error = m_session->encodeStopDtCon(nowMs, &confirm);
            if (error != SessionOk) {
                return error;
            }
            out->append(confirm);
            continue;
        }
        if (apdu.format != Iec104FormatI) {
            continue;
        }
        if (apdu.typeId == C_IC_NA_1) {
            const SessionError error = emitGi(apdu.infoByte, nowMs, out);
            if (error != SessionOk) {
                return error;
            }
            continue;
        }
        const SessionError error = emitConfirm(apdu, nowMs, out);
        if (error != SessionOk) {
            return error;
        }
    }
    appendOutgoing(out);
    return fed;
}

SessionError Iec104SimPeer::emitSinglePointTime(quint32 pointId, bool on, const QDateTime& time, qint64 nowMs,
                                                QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    QByteArray frame;
    const SessionError error =
        m_session->encodeSinglePointTime(pointId, makeSiq(on, false), time, 3, nowMs, &frame);
    if (error != SessionOk) {
        return error;
    }
    out->append(frame);
    appendOutgoing(out);
    return SessionOk;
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
