#ifndef ARP_PROTO_PAGE_UI_H
#define ARP_PROTO_PAGE_UI_H

#include <QObject>
#include <QString>

#include "aligned_record.h"

namespace arp {
namespace proto_page {

// UI strings: English source via tr(); translations live in studio qt/i18n/ .ts files.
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
