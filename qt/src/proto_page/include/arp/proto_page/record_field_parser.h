#ifndef ARP_PROTO_PAGE_RECORD_FIELD_PARSER_H
#define ARP_PROTO_PAGE_RECORD_FIELD_PARSER_H

#include "arp/proto_page/aligned_record.h"

#include <QList>
#include <QString>

namespace arp {
namespace proto_page {

/* 解析树的一个节点。level 从 0 起，子节点比父节点大 1；offset、length 是在原文里的字节位置，
 * offset 为 -1 表示这一项不对应原文的字节（如时间、端口）。 */
struct ParsedField {
    int level = 0;
    int offset = -1;
    int length = 0;
    QString name;
    QString value;
};

/*
 * 字段级解析的来源（适配层）。现在的记录只有一行助记（DebugRecord.briefParse），逐字段的解析要
 * 前置通讯分道按规约提供（docs/ui/protocol-monitor.md 第 6 节第 1 条）。没有给的时候页面用
 * basicFields：一行助记加时间、方向、端口、类别、长度、双网通道这些记录本身的项。
 */
class RecordFieldParser {
public:
    virtual ~RecordFieldParser() {}
    virtual QList<ParsedField> parseFields(const MonitorRecord &record) const = 0;
};

/* 记录本身就有的各项，portLabel 是端口树里写的端口名。 */
QList<ParsedField> basicFields(const MonitorRecord &record, const QString &portLabel);

}  // namespace proto_page
}  // namespace arp

#endif
