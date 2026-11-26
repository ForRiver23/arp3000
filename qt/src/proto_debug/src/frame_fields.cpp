#include "arp/proto_debug/frame_fields.h"

#include "field_writer.h"

namespace arp {
namespace proto_debug {

FrameProtocol frameProtocolOf(qint64 protocolId) {
    switch (protocolId) {
        case kProtocolIdIec104:
            return FrameProtocol::Iec104;
        case kProtocolIdModbusTcp:
            return FrameProtocol::ModbusTcp;
        case kProtocolIdModbusRtu:
            return FrameProtocol::ModbusRtu;
        case kProtocolIdIec103:
            return FrameProtocol::Iec103;
        case kProtocolIdCan:
            return FrameProtocol::Can;
        case kProtocolIdIec61850:
            return FrameProtocol::Iec61850;
        default:
            return FrameProtocol::Unknown;
    }
}

FrameFields parseFrameFields(FrameProtocol protocol, const QByteArray& frame, bool fromMaster) {
    switch (protocol) {
        case FrameProtocol::Iec104: {
            FieldWriter writer(QStringLiteral("IEC 104"), frame);
            parseIec104Fields(&writer);
            return writer.result();
        }
        case FrameProtocol::Iec103: {
            FieldWriter writer(QStringLiteral("IEC 103"), frame);
            parseIec103Fields(&writer, fromMaster);
            return writer.result();
        }
        case FrameProtocol::ModbusTcp: {
            FieldWriter writer(QStringLiteral("Modbus TCP"), frame);
            parseModbusTcpFields(&writer, fromMaster);
            return writer.result();
        }
        case FrameProtocol::ModbusRtu: {
            FieldWriter writer(QStringLiteral("Modbus RTU"), frame);
            parseModbusRtuFields(&writer, fromMaster);
            return writer.result();
        }
        case FrameProtocol::Can: {
            FieldWriter writer(QStringLiteral("CAN"), frame);
            parseCanFields(&writer);
            return writer.result();
        }
        case FrameProtocol::Iec61850: {
            FieldWriter writer(QStringLiteral("IEC 61850"), frame);
            parseIec61850Fields(&writer);
            return writer.result();
        }
        case FrameProtocol::Unknown:
            break;
    }
    FieldWriter writer(QString(), frame);
    writer.fail(0, FieldWriter::tr("不认识这个端口的规约，不能逐字段解析"));
    return writer.result();
}

FrameFields parseRecordFields(const DebugRecord& record) {
    return parseFrameFields(frameProtocolOf(record.endpoint.protocolId), record.raw,
                            record.direction == kDirSend);
}

}  // namespace proto_debug
}  // namespace arp
