#include "modbus_codec.h"

#include "byte_util.h"

namespace arp {
namespace protocol {

namespace {

bool functionSupported(int function)
{
    switch (function) {
    case ModbusReadCoils:
    case ModbusReadDiscreteInputs:
    case ModbusReadHoldingRegisters:
    case ModbusReadInputRegisters:
    case ModbusWriteSingleCoil:
    case ModbusWriteSingleRegister:
    case ModbusWriteMultipleCoils:
    case ModbusWriteMultipleRegisters:
        return true;
    default:
        return false;
    }
}

SessionError checkQuantity(int function, quint16 quantity)
{
    switch (function) {
    case ModbusReadCoils:
    case ModbusReadDiscreteInputs:
        return (quantity >= 1 && quantity <= 2000) ? SessionOk : SessionRejected;
    case ModbusReadHoldingRegisters:
    case ModbusReadInputRegisters:
        return (quantity >= 1 && quantity <= 125) ? SessionOk : SessionRejected;
    case ModbusWriteSingleCoil:
    case ModbusWriteSingleRegister:
        return SessionOk;
    case ModbusWriteMultipleCoils:
        return (quantity >= 1 && quantity <= 1968) ? SessionOk : SessionRejected;
    case ModbusWriteMultipleRegisters:
        return (quantity >= 1 && quantity <= 123) ? SessionOk : SessionRejected;
    default:
        return SessionRejected;
    }
}

bool spanOk(quint16 channel, quint16 quantity)
{
    if (quantity == 0) {
        return false;
    }
    const quint32 last = static_cast<quint32>(channel) + static_cast<quint32>(quantity) - 1u;
    return last <= 65535u;
}

bool channelOk(int channel)
{
    return channel >= 0 && channel <= 65535;
}

quint16 crc16(const QByteArray& bytes)
{
    quint16 crc = 0xFFFF;
    for (int i = 0; i < bytes.size(); ++i) {
        crc = static_cast<quint16>(crc ^ at8(bytes, i));
        for (int bit = 0; bit < 8; ++bit) {
            if ((crc & 0x0001) != 0) {
                crc = static_cast<quint16>((crc >> 1) ^ 0xA001);
            } else {
                crc = static_cast<quint16>(crc >> 1);
            }
        }
    }
    return crc;
}

SessionError packCoils(const QVector<quint8>& coils, QByteArray* packed)
{
    if (coils.isEmpty() || packed == 0) {
        return SessionRejected;
    }
    const int byteCount = (coils.size() + 7) / 8;
    packed->clear();
    for (int i = 0; i < byteCount; ++i) {
        appendByte(packed, 0);
    }
    for (int i = 0; i < coils.size(); ++i) {
        if (coils.at(i) > 1) {
            return SessionRejected;
        }
        if (coils.at(i) != 0) {
            const int index = i / 8;
            const quint8 value = static_cast<quint8>(at8(*packed, index) | (1u << (i % 8)));
            (*packed)[index] = static_cast<char>(value);
        }
    }
    return SessionOk;
}

QVector<quint8> unpackCoils(const QByteArray& packed, int quantity)
{
    QVector<quint8> coils;
    for (int i = 0; i < quantity; ++i) {
        const int index = i / 8;
        quint8 bit = 0;
        if (index < packed.size()) {
            bit = static_cast<quint8>((at8(packed, index) >> (i % 8)) & 0x01);
        }
        coils.append(bit);
    }
    return coils;
}

void copyPoint(const ModbusPoint& point, ModbusRequest* request)
{
    request->role = point.role;
    request->signalId = point.signalId;
    request->channelType = point.channelType;
    request->channel = static_cast<quint16>(point.channel);
}

SessionError encodeRequestAdu(const ModbusRequest& request, QByteArray* adu,
                              bool allowExtendedUnitId)
{
    if (adu == 0 || (!allowExtendedUnitId && request.slaveAddress > 247)
        || !functionSupported(request.function)) {
        return SessionRejected;
    }
    if (!channelOk(request.channel)) {
        return SessionRejected;
    }
    QByteArray pdu;
    appendByte(&pdu, static_cast<quint8>(request.function));
    appendU16be(&pdu, request.channel);
    switch (request.function) {
    case ModbusReadCoils:
    case ModbusReadDiscreteInputs:
    case ModbusReadHoldingRegisters:
    case ModbusReadInputRegisters:
        if (!allowExtendedUnitId && request.slaveAddress == 0) {
            // Modbus RTU 广播地址 0 仅支持写命令，严禁读请求（从站不回复任何字节，否则必陷超时黑洞）。
            return SessionRejected;
        }
        if (checkQuantity(request.function, request.quantity) != SessionOk || !spanOk(request.channel, request.quantity)) {
            return SessionRejected;
        }
        appendU16be(&pdu, request.quantity);
        break;
    case ModbusWriteSingleCoil:
        if (request.coils.size() != 1 || request.coils.at(0) > 1) {
            return SessionRejected;
        }
        appendU16be(&pdu, request.coils.at(0) != 0 ? static_cast<quint16>(0xFF00) : static_cast<quint16>(0));
        break;
    case ModbusWriteSingleRegister:
        if (request.registers.size() != 1) {
            return SessionRejected;
        }
        appendU16be(&pdu, request.registers.at(0));
        break;
    case ModbusWriteMultipleCoils: {
        if (request.coils.size() != static_cast<int>(request.quantity)) {
            return SessionRejected;
        }
        if (checkQuantity(request.function, request.quantity) != SessionOk || !spanOk(request.channel, request.quantity)) {
            return SessionRejected;
        }
        QByteArray packed;
        if (packCoils(request.coils, &packed) != SessionOk) {
            return SessionRejected;
        }
        appendU16be(&pdu, request.quantity);
        appendByte(&pdu, static_cast<quint8>(packed.size()));
        pdu.append(packed);
        break;
    }
    case ModbusWriteMultipleRegisters: {
        if (request.registers.size() != static_cast<int>(request.quantity)) {
            return SessionRejected;
        }
        if (checkQuantity(request.function, request.quantity) != SessionOk || !spanOk(request.channel, request.quantity)) {
            return SessionRejected;
        }
        const int byteCount = request.registers.size() * 2;
        if (byteCount > 246) {
            return SessionRejected;
        }
        appendU16be(&pdu, request.quantity);
        appendByte(&pdu, static_cast<quint8>(byteCount));
        for (int i = 0; i < request.registers.size(); ++i) {
            appendU16be(&pdu, request.registers.at(i));
        }
        break;
    }
    default:
        return SessionRejected;
    }
    adu->clear();
    appendByte(adu, request.slaveAddress);
    adu->append(pdu);
    return SessionOk;
}

SessionError encodeResponseAdu(const ModbusMessage& message, QByteArray* adu,
                               bool allowExtendedUnitId)
{
    if (adu == 0 || (!allowExtendedUnitId && message.slaveAddress > 247)
        || !functionSupported(message.function)) {
        return SessionRejected;
    }
    adu->clear();
    appendByte(adu, message.slaveAddress);
    if (message.exception) {
        if (message.exceptionCode < 1 || message.exceptionCode > 11) {
            return SessionRejected;
        }
        appendByte(adu, static_cast<quint8>(message.function | 0x80));
        appendByte(adu, message.exceptionCode);
        return SessionOk;
    }
    appendByte(adu, static_cast<quint8>(message.function));
    switch (message.function) {
    case ModbusReadCoils:
    case ModbusReadDiscreteInputs: {
        if (message.coils.size() != static_cast<int>(message.quantity) || message.quantity < 1
            || message.quantity > 2000) {
            return SessionRejected;
        }
        QByteArray packed;
        if (packCoils(message.coils, &packed) != SessionOk) {
            return SessionRejected;
        }
        appendByte(adu, static_cast<quint8>(packed.size()));
        adu->append(packed);
        break;
    }
    case ModbusReadHoldingRegisters:
    case ModbusReadInputRegisters: {
        if (message.registers.size() != static_cast<int>(message.quantity) || message.quantity < 1 || message.quantity > 125) {
            return SessionRejected;
        }
        appendByte(adu, static_cast<quint8>(message.registers.size() * 2));
        for (int i = 0; i < message.registers.size(); ++i) {
            appendU16be(adu, message.registers.at(i));
        }
        break;
    }
    case ModbusWriteSingleCoil:
        if (message.coils.size() != 1 || message.coils.at(0) > 1) {
            return SessionRejected;
        }
        appendU16be(adu, message.channel);
        appendU16be(adu, message.coils.at(0) != 0 ? static_cast<quint16>(0xFF00) : static_cast<quint16>(0));
        break;
    case ModbusWriteSingleRegister:
        if (message.registers.size() != 1) {
            return SessionRejected;
        }
        appendU16be(adu, message.channel);
        appendU16be(adu, message.registers.at(0));
        break;
    case ModbusWriteMultipleCoils:
    case ModbusWriteMultipleRegisters:
        if (checkQuantity(message.function, message.quantity) != SessionOk) {
            return SessionRejected;
        }
        appendU16be(adu, message.channel);
        appendU16be(adu, message.quantity);
        break;
    default:
        return SessionRejected;
    }
    return SessionOk;
}

SessionError decodeAdu(const QByteArray& adu, bool asResponse, int expectQuantity, ModbusMessage* out)
{
    if (out == 0 || adu.size() < 2) {
        return SessionBadLength;
    }
    out->slaveAddress = at8(adu, 0);
    const QByteArray pdu = adu.mid(1);
    const quint8 functionByte = at8(pdu, 0);
    if ((functionByte & 0x80) != 0) {
        const int base = functionByte & 0x7F;
        if (!asResponse || !functionSupported(base) || pdu.size() != 2) {
            return SessionBadFrame;
        }
        out->isResponse = true;
        out->exception = true;
        out->function = base;
        out->exceptionCode = at8(pdu, 1);
        out->hasAddress = false;
        return SessionOk;
    }
    if (!functionSupported(functionByte)) {
        return SessionBadFrame;
    }
    out->function = functionByte;
    out->isResponse = asResponse;
    if (!asResponse) {
        if (functionByte <= ModbusWriteSingleRegister) {
            if (pdu.size() != 5) {
                return SessionBadLength;
            }
            out->channel = readU16be(reinterpret_cast<const quint8*>(pdu.constData()) + 1);
            const quint16 second = readU16be(reinterpret_cast<const quint8*>(pdu.constData()) + 3);
            out->hasAddress = true;
            if (functionByte == ModbusWriteSingleCoil) {
                if (second == 0xFF00) {
                    out->coils.append(1);
                } else if (second == 0) {
                    out->coils.append(0);
                } else {
                    return SessionBadFrame;
                }
                out->quantity = 1;
            } else if (functionByte == ModbusWriteSingleRegister) {
                out->registers.append(second);
                out->quantity = 1;
            } else {
                out->quantity = second;
                if (checkQuantity(functionByte, out->quantity) != SessionOk) {
                    return SessionRejected;
                }
            }
            return SessionOk;
        }
        if (pdu.size() < 6) {
            return SessionBadLength;
        }
        out->channel = readU16be(reinterpret_cast<const quint8*>(pdu.constData()) + 1);
        out->quantity = readU16be(reinterpret_cast<const quint8*>(pdu.constData()) + 3);
        if (checkQuantity(functionByte, out->quantity) != SessionOk) {
            return SessionRejected;
        }
        const int byteCount = at8(pdu, 5);
        if (pdu.size() != 6 + byteCount) {
            return SessionBadLength;
        }
        out->hasAddress = true;
        const QByteArray data = pdu.mid(6);
        if (functionByte == ModbusWriteMultipleCoils) {
            if ((out->quantity + 7) / 8 != byteCount) {
                return SessionBadLength;
            }
            out->coils = unpackCoils(data, out->quantity);
        } else if (functionByte == ModbusWriteMultipleRegisters) {
            if (byteCount != out->quantity * 2) {
                return SessionBadLength;
            }
            for (int i = 0; i + 1 < data.size(); i += 2) {
                const quint8 pair[2] = {at8(data, i), at8(data, i + 1)};
                out->registers.append(readU16be(pair));
            }
        } else {
            return SessionBadFrame;
        }
        return SessionOk;
    }

    if (functionByte == ModbusReadCoils || functionByte == ModbusReadDiscreteInputs
        || functionByte == ModbusReadHoldingRegisters || functionByte == ModbusReadInputRegisters) {
        if (pdu.size() < 2) {
            return SessionBadLength;
        }
        const int byteCount = at8(pdu, 1);
        if (pdu.size() != 2 + byteCount) {
            return SessionBadLength;
        }
        const QByteArray data = pdu.mid(2);
        out->hasAddress = false;
        if (functionByte == ModbusReadCoils || functionByte == ModbusReadDiscreteInputs) {
            int quantity = expectQuantity;
            if (quantity < 0) {
                quantity = byteCount * 8;
            }
            if (quantity < 1 || (quantity + 7) / 8 != byteCount) {
                return SessionBadLength;
            }
            out->quantity = static_cast<quint16>(quantity);
            out->coils = unpackCoils(data, quantity);
        } else {
            if ((byteCount % 2) != 0) {
                return SessionBadLength;
            }
            const int regs = byteCount / 2;
            if (expectQuantity >= 0 && expectQuantity != regs) {
                return SessionBadLength;
            }
            out->quantity = static_cast<quint16>(regs);
            for (int i = 0; i + 1 < data.size(); i += 2) {
                const quint8 pair[2] = {at8(data, i), at8(data, i + 1)};
                out->registers.append(readU16be(pair));
            }
        }
        return SessionOk;
    }

    if (pdu.size() != 5) {
        return SessionBadLength;
    }
    const quint8* raw = reinterpret_cast<const quint8*>(pdu.constData());
    out->channel = readU16be(raw + 1);
    const quint16 second = readU16be(raw + 3);
    out->hasAddress = true;
    if (functionByte == ModbusWriteSingleCoil) {
        if (second == 0xFF00) {
            out->coils.append(1);
        } else if (second == 0) {
            out->coils.append(0);
        } else {
            return SessionBadFrame;
        }
        out->quantity = 1;
    } else if (functionByte == ModbusWriteSingleRegister) {
        out->registers.append(second);
        out->quantity = 1;
    } else if (functionByte == ModbusWriteMultipleCoils || functionByte == ModbusWriteMultipleRegisters) {
        out->quantity = second;
    } else {
        return SessionBadFrame;
    }
    return SessionOk;
}

void wrapTcp(quint16 transactionId, const QByteArray& adu, QByteArray* out)
{
    out->clear();
    appendU16be(out, transactionId);
    appendU16be(out, 0);
    appendU16be(out, static_cast<quint16>(adu.size()));
    out->append(adu);
}

}  // namespace

SessionError modbusBindRead(const ModbusPoint& point, ModbusFunction function, quint8 slave,
                            quint16 quantity, ModbusRequest* request, bool allowExtendedUnitId)
{
    if (request == 0 || (!allowExtendedUnitId && slave > 247) || !channelOk(point.channel)) {
        return SessionRejected;
    }
    bool roleOk = false;
    if (point.role == RoleDigital) {
        roleOk = function == ModbusReadCoils || function == ModbusReadDiscreteInputs;
    } else if (point.role == RoleAnalog || point.role == RolePower) {
        roleOk = function == ModbusReadHoldingRegisters || function == ModbusReadInputRegisters;
    } else if (point.role == RoleSetpoint) {
        roleOk = function == ModbusReadHoldingRegisters;
    }
    if (!roleOk || checkQuantity(function, quantity) != SessionOk) {
        return SessionRejected;
    }
    if (!spanOk(static_cast<quint16>(point.channel), quantity)) {
        return SessionRejected;
    }
    *request = ModbusRequest();
    request->slaveAddress = slave;
    request->function = function;
    request->quantity = quantity;
    copyPoint(point, request);
    return SessionOk;
}

SessionError modbusBindWriteCoils(const ModbusPoint& point, ModbusFunction function, quint8 slave,
                                  const QVector<quint8>& coils, ModbusRequest* request,
                                  bool allowExtendedUnitId)
{
    if (request == 0 || (!allowExtendedUnitId && slave > 247) || point.role != RoleCommand
        || !channelOk(point.channel)) {
        return SessionRejected;
    }
    if (function != ModbusWriteSingleCoil && function != ModbusWriteMultipleCoils) {
        return SessionRejected;
    }
    if (coils.isEmpty() || coils.size() > 1968) {
        return SessionRejected;
    }
    if (function == ModbusWriteSingleCoil && coils.size() != 1) {
        return SessionRejected;
    }
    const quint16 quantity = static_cast<quint16>(coils.size());
    if (checkQuantity(function, quantity) != SessionOk || !spanOk(static_cast<quint16>(point.channel), quantity)) {
        return SessionRejected;
    }
    *request = ModbusRequest();
    request->slaveAddress = slave;
    request->function = function;
    request->quantity = quantity;
    request->coils = coils;
    copyPoint(point, request);
    return SessionOk;
}

SessionError modbusBindWriteRegisters(const ModbusPoint& point, ModbusFunction function,
                                      quint8 slave, const QVector<quint16>& registers,
                                      ModbusRequest* request, bool allowExtendedUnitId)
{
    if (request == 0 || (!allowExtendedUnitId && slave > 247) || point.role != RoleSetpoint
        || !channelOk(point.channel)) {
        return SessionRejected;
    }
    if (function != ModbusWriteSingleRegister && function != ModbusWriteMultipleRegisters) {
        return SessionRejected;
    }
    if (registers.isEmpty() || registers.size() > 123) {
        return SessionRejected;
    }
    if (function == ModbusWriteSingleRegister && registers.size() != 1) {
        return SessionRejected;
    }
    const quint16 quantity = static_cast<quint16>(registers.size());
    if (!spanOk(static_cast<quint16>(point.channel), quantity)) {
        return SessionRejected;
    }
    *request = ModbusRequest();
    request->slaveAddress = slave;
    request->function = function;
    request->quantity = quantity;
    request->registers = registers;
    copyPoint(point, request);
    return SessionOk;
}

SessionError modbusEncodeRtuRequest(const ModbusRequest& request, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray adu;
    const SessionError error = encodeRequestAdu(request, &adu, false);
    if (error != SessionOk) {
        return error;
    }
    const quint16 crc = crc16(adu);
    appendU16le(&adu, crc);
    *out = adu;
    return SessionOk;
}

SessionError modbusEncodeRtuResponse(const ModbusMessage& message, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray adu;
    const SessionError error = encodeResponseAdu(message, &adu, false);
    if (error != SessionOk) {
        return error;
    }
    appendU16le(&adu, crc16(adu));
    *out = adu;
    return SessionOk;
}

SessionError modbusDecodeRtu(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    *out = ModbusMessage();
    if (frame.size() < 4) {
        out->error = SessionBadLength;
        return SessionBadLength;
    }
    const QByteArray adu = frame.left(frame.size() - 2);
    const quint8 crcBytes[2] = {at8(frame, frame.size() - 2), at8(frame, frame.size() - 1)};
    if (readU16le(crcBytes) != crc16(adu)) {
        out->error = SessionBadChecksum;
        return SessionBadChecksum;
    }
    const SessionError error = decodeAdu(adu, asResponse, expectQuantity, out);
    out->error = error;
    return error;
}

SessionError modbusEncodeTcpRequest(const ModbusRequest& request, quint16 transactionId, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray adu;
    const SessionError error = encodeRequestAdu(request, &adu, true);
    if (error != SessionOk) {
        return error;
    }
    wrapTcp(transactionId, adu, out);
    return SessionOk;
}

SessionError modbusEncodeTcpResponse(const ModbusMessage& message, quint16 transactionId, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray adu;
    const SessionError error = encodeResponseAdu(message, &adu, true);
    if (error != SessionOk) {
        return error;
    }
    wrapTcp(transactionId, adu, out);
    return SessionOk;
}

SessionError modbusDecodeTcp(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    *out = ModbusMessage();
    if (frame.size() < 8) {
        out->error = SessionBadLength;
        return SessionBadLength;
    }
    const quint8 head[6] = {at8(frame, 0), at8(frame, 1), at8(frame, 2), at8(frame, 3), at8(frame, 4), at8(frame, 5)};
    const quint16 transactionId = readU16be(head);
    const quint16 protocolId = readU16be(head + 2);
    const int length = readU16be(head + 4);
    if (protocolId != 0) {
        out->error = SessionBadFrame;
        return SessionBadFrame;
    }
    if (length < 2 || frame.size() != 6 + length) {
        out->error = SessionBadLength;
        return SessionBadLength;
    }
    const SessionError error = decodeAdu(frame.mid(6), asResponse, expectQuantity, out);
    out->transactionId = transactionId;
    out->protocolId = protocolId;
    out->error = error;
    return error;
}

}  // namespace protocol
}  // namespace arp
