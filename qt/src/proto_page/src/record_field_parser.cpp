#include "arp/proto_page/record_field_parser.h"

#include "arp/proto_page/proto_page_ui.h"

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
    fields << field(0, ProtoPageUi::tr("时间"), ProtoPageUi::recordFullTimeText(record.time));
    fields << field(0, ProtoPageUi::tr("方向"), ProtoPageUi::directionText(record.direction));
    fields << field(0, ProtoPageUi::tr("模块"), ProtoPageUi::moduleText(record.module));
    if (record.endpoint.portId >= 0) {
        fields << field(0, ProtoPageUi::tr("端口"), portLabel);
    }
    fields << field(0, ProtoPageUi::tr("类别"), ProtoPageUi::categoryText(record.category));
    fields << field(0, ProtoPageUi::tr("长度"), ProtoPageUi::tr("%1 字节").arg(record.raw.size()));
    fields << field(0, ProtoPageUi::tr("双网通道"), QString());
    fields << field(1, ProtoPageUi::tr("A/B网"),
                    ProtoPageUi::dualNetValueText(record.dualNet.bDoubleNet));
    fields << field(1, ProtoPageUi::tr("主备标志"),
                    ProtoPageUi::dualNetValueText(record.dualNet.abFlag));
    fields << field(1, ProtoPageUi::tr("A网通道"),
                    ProtoPageUi::dualNetValueText(record.dualNet.card1Status));
    fields << field(1, ProtoPageUi::tr("B网通道"),
                    ProtoPageUi::dualNetValueText(record.dualNet.card2Status));
    fields << field(1, ProtoPageUi::tr("端口绑定"),
                    ProtoPageUi::boundNetText(record.dualNet.boundNet));
    fields << field(1, ProtoPageUi::tr("端口打开"),
                    ProtoPageUi::dualNetValueText(record.dualNet.ifOpened));
    return fields;
}

}  // namespace proto_page
}  // namespace arp
