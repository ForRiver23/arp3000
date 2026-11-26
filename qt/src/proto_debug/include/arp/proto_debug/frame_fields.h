#ifndef ARP_PROTO_DEBUG_FRAME_FIELDS_H
#define ARP_PROTO_DEBUG_FRAME_FIELDS_H

#include "arp/proto_debug/export.h"

#include "arp/proto_debug/monitor_types.h"

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace proto_debug {

// 报文按规约逐字段解析：报文监视页的解析树和原文高亮用
// （docs/ui/protocol-monitor.md 第 6 节第 1 条）。只读字节，不改原文，不依赖实时库和配置。规约的助记符（I 帧、M_ME_NC_1、FC 等）照标准写，
// 名称和取值说明给运行维护人员看。

// 规约编号（CFGCOMMPORT.PORTPROTOCOLID，记录里是 PortNodeRef.protocolId）。104、502 已确认；
// Modbus RTU、IEC 103、CAN 的取值是假定的，待现场确认（前置的 port_config.h 用这里的值）。
const qint64 kProtocolIdIec104 = 104;
const qint64 kProtocolIdModbusTcp = 502;
const qint64 kProtocolIdModbusRtu = 3;
const qint64 kProtocolIdIec103 = 103;
const qint64 kProtocolIdCan = 5;
const qint64 kProtocolIdIec61850 = 61850;

// 能逐字段解析的规约。前置现在没有 CDT 的端口通道，没有这种报文。
enum class FrameProtocol { Unknown, Iec104, Iec103, ModbusTcp, ModbusRtu, Can, Iec61850 };

ARP_PROTO_DEBUG_EXPORT FrameProtocol frameProtocolOf(qint64 protocolId);

// 解析树的一项。level 从 0 起，子项比父项大 1；offset、length 是在原文里的字节位置。
struct FrameField {
    int level = 0;
    int offset = 0;
    int length = 0;
    QString name;
    QString value;
};

// 一帧的解析结果。失败时 fields 里是失败之前解出的项，最后一项是「解析失败」，
// 落在出错的字节上（到原文末尾）；errorOffset 是出错的字节位置，error 是原因。
struct FrameFields {
    QString protocol;  // 规约名（IEC 104 等）；规约不认识时为空
    QVector<FrameField> fields;
    bool ok = false;
    int errorOffset = -1;
    QString error;
};

// fromMaster：这一帧是主站发出的（Modbus 据此分请求和应答，IEC 103 据此分启动站和从动站）。
ARP_PROTO_DEBUG_EXPORT FrameFields parseFrameFields(FrameProtocol protocol, const QByteArray& frame, bool fromMaster);

// 按记录的规约编号解析。前置是主站：本端发出的（kDirSend）按主站发出处理。
ARP_PROTO_DEBUG_EXPORT FrameFields parseRecordFields(const DebugRecord& record);

}  // namespace proto_debug
}  // namespace arp

#endif
