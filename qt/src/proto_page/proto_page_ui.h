#ifndef ARP_PROTO_PAGE_UI_H
#define ARP_PROTO_PAGE_UI_H

#include <QObject>
#include <QString>

#include "aligned_record.h"

namespace arp {
namespace proto_page {

// 界面展示文案。供 studio 壳 lupdate 提取，与英／中 .ts 对齐。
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
