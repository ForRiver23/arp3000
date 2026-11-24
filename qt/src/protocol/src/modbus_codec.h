#ifndef ARP_PROTOCOL_MODBUS_CODEC_H
#define ARP_PROTOCOL_MODBUS_CODEC_H

#include "arp/protocol/modbus_types.h"

namespace arp {
namespace protocol {

SessionError modbusBindRead(const ModbusPoint& point, ModbusFunction function, quint8 slave,
                            quint16 quantity, ModbusRequest* request,
                            bool allowExtendedUnitId = false);
SessionError modbusBindWriteCoils(const ModbusPoint& point, ModbusFunction function, quint8 slave,
                                  const QVector<quint8>& coils, ModbusRequest* request,
                                  bool allowExtendedUnitId = false);
SessionError modbusBindWriteRegisters(const ModbusPoint& point, ModbusFunction function,
                                      quint8 slave, const QVector<quint16>& registers,
                                      ModbusRequest* request, bool allowExtendedUnitId = false);

SessionError modbusEncodeRtuRequest(const ModbusRequest& request, QByteArray* out);
SessionError modbusEncodeRtuResponse(const ModbusMessage& message, QByteArray* out);
SessionError modbusDecodeRtu(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out);

SessionError modbusEncodeTcpRequest(const ModbusRequest& request, quint16 transactionId, QByteArray* out);
SessionError modbusEncodeTcpResponse(const ModbusMessage& message, quint16 transactionId, QByteArray* out);
SessionError modbusDecodeTcp(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out);

}  // namespace protocol
}  // namespace arp

#endif
