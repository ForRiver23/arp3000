#ifndef ARP_PROTO_PAGE_UI_H
#define ARP_PROTO_PAGE_UI_H

#include "arp/proto_page/aligned_record.h"

#include <QColor>
#include <QObject>
#include <QString>

namespace arp {
namespace proto_page {

class PortDirectory;

// 界面源串为中文，经 tr() 交给 studio 的 qt/i18n/。
class ProtoPageUi : public QObject {
    Q_OBJECT

public:
    static QString moduleText(MonitorModule module);
    static QString categoryText(MessageCategory category);
    static QString directionText(MessageDirection direction);
    // 报文表的方向列：「→ 收」「← 发」。
    static QString directionMark(MessageDirection direction);
    // 收、发两种字色（docs/ui/protocol-monitor.md 第 8 节第 4 条的缺省：深蓝、深绿，不用红绿对比）。
    static QColor directionColor(MessageDirection direction);
    // 按本地时间显示到毫秒：报文表只写时刻，跨日的那条和保存的文件带日期。
    static QString recordTimeText(const QDateTime &time);
    static QString recordDayTimeText(const QDateTime &time);
    static QString recordFullTimeText(const QDateTime &time);
    // 双网通道的一项：原值照写，记录没带上该列（-1）时写「未上报」。
    static QString dualNetValueText(qint64 value);
    // 端口绑定（BOUNDNET）：1 写 A网，2 写 B网，其余同 dualNetValueText。
    static QString boundNetText(qint64 value);
    // 网号 1 为 A网，2 为 B网。
    static QString netName(int net);
    // CFGCOMMPORT.PORTID；记录没带端口时为空。
    static QString portText(qint64 portId);
    // 端口名：有端口信息时写「名称 规约名」，没有时写「端口 编号」；directory 可以为空。
    static QString portLabel(qint64 portId, const PortDirectory *directory);
    // 报文表的端口列：有端口写端口名，没有端口（服务器、实时库等模块）写模块名。
    static QString recordPortText(const MonitorRecord &record, const PortDirectory *directory);
    // 解析失败：记录说解析不了（parseOk 为假）。
    static bool parseFailed(const MonitorRecord &record);
    // 解开的写规约助记符那一行，解不开的写「解析失败：原因」。
    static QString parseText(const MonitorRecord &record);
    static QString noSourceText();
    static QString sourceText(bool connected);
    static QString fileSourceText(const QString &fileName);

    static QString demoWindowTitle();
};

}  // namespace proto_page
}  // namespace arp

#endif
