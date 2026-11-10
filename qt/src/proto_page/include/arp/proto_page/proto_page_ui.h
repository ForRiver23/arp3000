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
    static QString recordTimeText(const QDateTime& time);
    static QString dualNetColumnText(const DualNetChannel& channel);
    static QString dualNetSummaryText(const DualNetChannel& channel);

    static QString demoWindowTitle();
    static QString dualNetBarTitle();
    static QString noSelectionText();
};

}  // namespace proto_page
}  // namespace arp

#endif
