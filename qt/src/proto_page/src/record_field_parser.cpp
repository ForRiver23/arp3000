#include "arp/proto_page/record_field_parser.h"

#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"

#include "arp/proto_debug/frame_fields.h"

namespace arp {
namespace proto_page {
namespace {

ParsedField field(int level, const QString &name, const QString &value, int offset = -1,
                  int length = 0) {
    ParsedField item;
    item.level = level;
    item.name = name;
    item.value = value;
    item.offset = offset;
    item.length = length;
    return item;
}

}  // namespace

QList<ParsedField> basicFields(const MonitorRecord &record, const QString &portLabel) {
    QList<ParsedField> fields;
    // 第一项是整条的一行助记，对应全部原文；其余是记录本身的项，不对应原文字节。
    fields << field(0, ProtoPageUi::tr("解析"), ProtoPageUi::parseText(record), 0,
                    record.raw.size());
    // 逐字段解析由 proto_debug 按记录的规约编号给（前置通讯分道）：规约名一项，下面挂各字段；
    // 解不开时最后一项是「解析失败」，落在出错的字节上。规约不认识（其他模块的记录）时不加。
    const proto_debug::FrameFields parsed = proto_debug::parseRecordFields(record);
    if (!parsed.protocol.isEmpty()) {
        fields << field(0, parsed.protocol,
                        parsed.ok ? ProtoPageUi::tr("逐字段解析")
                                  : ProtoPageUi::tr("第 %1 字节解析失败：%2")
                                        .arg(parsed.errorOffset)
                                        .arg(parsed.error),
                        0, record.raw.size());
        for (const proto_debug::FrameField &item : parsed.fields) {
            fields << field(item.level + 1, item.name, item.value, item.offset, item.length);
        }
    }
    fields << field(0, ProtoPageUi::tr("时间"), ProtoPageUi::recordFullTimeText(record.time));
    fields << field(0, ProtoPageUi::tr("方向"), ProtoPageUi::directionText(record.direction));
    fields << field(0, ProtoPageUi::tr("模块"), ProtoPageUi::moduleText(record.module));
    if (hasPort(record.endpoint.portId)) {
        fields << field(0, ProtoPageUi::tr("端口"), portLabel);
    }
    if (!record.peerEndpoint.isEmpty()) {
        fields << field(0, ProtoPageUi::tr("对端地址"), record.peerEndpoint);
    }
    fields << field(0, ProtoPageUi::tr("类别"), ProtoPageUi::categoryText(record.category));
    fields << field(0, ProtoPageUi::tr("长度"), ProtoPageUi::tr("%1 字节").arg(record.raw.size()));
    fields << field(0, ProtoPageUi::tr("双网通道"), QString());
    fields << field(1, ProtoPageUi::tr("A/B网"),
                    ProtoPageUi::doubleNetText(record.dualNet.bDoubleNet));
    fields << field(1, ProtoPageUi::tr("主备标志"), ProtoPageUi::abFlagText(record.dualNet.abFlag));
    fields << field(1, ProtoPageUi::tr("A网通道"),
                    ProtoPageUi::channelStateText(record.dualNet.card1Status));
    fields << field(1, ProtoPageUi::tr("B网通道"),
                    ProtoPageUi::channelStateText(record.dualNet.card2Status));
    fields << field(1, ProtoPageUi::tr("端口绑定"),
                    ProtoPageUi::boundNetText(record.dualNet.boundNet));
    fields << field(1, ProtoPageUi::tr("端口打开"),
                    ProtoPageUi::portOpenedText(record.dualNet.ifOpened));
    return fields;
}

}  // namespace proto_page
}  // namespace arp
