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
    // 双网通道的一项：原值照写，记录没带上该列（-1）时写「未上报」。下面几项认得的取值写成文字，
    // 别的取值（库里出现了没约定的值）退回这里照写原值。
    static QString dualNetValueText(qint64 value);
    // 是否双网（RTNODEINFO.BDOUBLENET、装置的 DOUBLENET）：0 单网，1 双网。
    static QString doubleNetText(qint64 value);
    // 主备标志（RTNODEINFO.ABFLAG，AB 机标志）：0 A机，1 B机（取值同组态工具的写法，待现场确认）。
    static QString abFlagText(qint64 value);
    // A、B 网通道（RTNODEINFO.CARD1STATUS、CARD2STATUS；前置报的是这一路连没连上）：0 断开，1 连通。
    static QString channelStateText(qint64 value);
    // 端口打开（CFGCOMMPORT.IFOPENED）：0 关闭，1 打开。
    static QString portOpenedText(qint64 value);
    // 端口绑定（BOUNDNET）：1 写 A网，2 写 B网，其余同 dualNetValueText。
    static QString boundNetText(qint64 value);
    // 网号 1 为 A网，2 为 B网。
    static QString netName(int net);
    // CFGCOMMPORT.PORTID；记录没带端口时为空。
    static QString portText(qint64 portId);
    // 端口名，同组态树：有端口信息时写「COM1 · IEC 103 · 采集」，没有时写「端口 编号」；
    // directory 可以为空。
    static QString portLabel(qint64 portId, const PortDirectory *directory);
    // 端口树上板卡一行，同组态树：「板卡 名称」。
    static QString boardText(const QString &boardName);
    // 端口在哪里，一行一级：节点、板卡、端口名（悬停提示用）。
    static QString portPlaceText(qint64 portId, const PortDirectory *directory);
    // 报文表的端口列：有端口时写端口名，归板卡的前面加板卡名（各块板卡都有 COM1，要分得开）；
    // 没有端口（服务器、实时库等模块）写模块名。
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
