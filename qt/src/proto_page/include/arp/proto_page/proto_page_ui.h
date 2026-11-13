#ifndef ARP_PROTO_PAGE_UI_H
#define ARP_PROTO_PAGE_UI_H

#include <QObject>
#include <QString>

#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

// 界面源串为中文，经 tr() 交给 studio 的 qt/i18n/。
class ProtoPageUi : public QObject {
    Q_OBJECT

public:
    static QString moduleText(MonitorModule module);
    static QString categoryText(MessageCategory category);
    static QString directionText(MessageDirection direction);
    // 按本地时间显示到毫秒。
    static QString recordTimeText(const QDateTime& time);
    // 双网通道的一项：原值照写，记录没带上该列（-1）时写「未上报」。
    static QString dualNetValueText(qint64 value);
    // 端口绑定（BOUNDNET）：1 写 A网，2 写 B网，其余同 dualNetValueText。
    static QString boundNetText(qint64 value);
    // 网号 1 为 A网，2 为 B网。
    static QString netName(int net);
    // CFGCOMMPORT.PORTID；记录没带端口时为空。
    static QString portText(qint64 portId);
    // 解开的写规约助记符那一行，解不开的写「未解析」，十六进制原文另有一列。
    static QString parseText(const MonitorRecord& record);
    static QString noSourceText();
    static QString sourceText(bool connected);

    static QString demoWindowTitle();
};

}  // namespace proto_page
}  // namespace arp

#endif
