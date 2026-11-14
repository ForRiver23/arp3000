#ifndef ARP_PROTOCOL_MODBUS_TYPES_H
#define ARP_PROTOCOL_MODBUS_TYPES_H

#include "arp/protocol/types.h"

namespace arp {
namespace protocol {

enum ModbusFunction {
    ModbusReadCoils = 1,              // 遥信线圈，通道号 = RTDIGITAL.SEQINNODE
    ModbusReadDiscreteInputs = 2,     // 遥信，通道号 = RTDIGITAL.SEQINNODE
    ModbusReadHoldingRegisters = 3,   // 遥测 / 遥设读，通道号 = RTANALOG.SEQINNODE 或 ARPSET.SEQINNODE
    ModbusReadInputRegisters = 4,     // 遥测 / 遥脉，通道号 = RTANALOG.SEQINNODE 或 RTPOWER.SEQINNODE
    ModbusWriteSingleCoil = 5,        // 遥控，通道号 = RTCONTROL 的 CLOSE/TRIP/STOP SEQINNODE
    ModbusWriteSingleRegister = 6,    // 遥设，通道号 = ARPSET.SEQINNODE
    ModbusWriteMultipleCoils = 15,    // 遥控
    ModbusWriteMultipleRegisters = 16 // 遥设
};

struct ModbusPoint {
    PointRole role;
    int channel;      // 通道号
    int channelType;  // RTCONTROL.CHANNELTYPE 或 ARPSET.CHANNELTYPE，其他表没有该列时为 0
    qint64 signalId;  // YXSIGNALID / YCSIGNALID / YMSIGNALID / CTRLSIGNALID / YSSIGNALID

    ModbusPoint()
        : role(RoleNone)
        , channel(0)
        , channelType(0)
        , signalId(0)
    {
    }
};

// Modbus RTU 帧间静默：3.5 个字符时间（一个字符按 11 位算）。波特率高于 19200 时规范定为 1.75 毫秒。
// 返回向上取整的毫秒数，至少 2。
inline int modbusRtuSilenceMs(int baud)
{
    if (baud <= 0 || baud > 19200) {
        return 2;
    }
    const int ms = (38500 + baud - 1) / baud;
    return ms < 2 ? 2 : ms;
}

struct ModbusRequest {
    quint8 slaveAddress;
    int function;
    quint16 channel;
    quint16 quantity;
    QVector<quint16> registers;
    QVector<quint8> coils;
    PointRole role;
    qint64 signalId;
    int channelType;

    ModbusRequest()
        : slaveAddress(0)
        , function(0)
        , channel(0)
        , quantity(0)
        , role(RoleNone)
        , signalId(0)
        , channelType(0)
    {
    }
};

struct ModbusMessage {
    SessionError error;
    bool isResponse;
    bool exception;
    bool hasAddress;
    quint8 slaveAddress;
    int function;
    quint8 exceptionCode;
    quint16 channel;
    quint16 quantity;
    QVector<quint16> registers;
    QVector<quint8> coils;
    quint16 transactionId;
    quint16 protocolId;
    PointRole role;
    qint64 signalId;
    int channelType;

    ModbusMessage()
        : error(SessionOk)
        , isResponse(false)
        , exception(false)
        , hasAddress(false)
        , slaveAddress(0)
        , function(0)
        , exceptionCode(0)
        , channel(0)
        , quantity(0)
        , transactionId(0)
        , protocolId(0)
        , role(RoleNone)
        , signalId(0)
        , channelType(0)
    {
    }
};

}  // namespace protocol
}  // namespace arp

#endif
