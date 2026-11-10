#ifndef ARP_PROTO_PAGE_DUAL_NET_STATUS_BAR_H
#define ARP_PROTO_PAGE_DUAL_NET_STATUS_BAR_H

#include <QWidget>

#include "arp/proto_page/aligned_record.h"

class QLabel;

namespace arp {
namespace proto_page {

class DualNetStatusBar : public QWidget {
    Q_OBJECT

public:
    explicit DualNetStatusBar(QWidget* parent = 0);

    void setChannelStatus(const DualNetChannel& channel);
    void clearStatus();

private:
    QLabel* title_label_;
    QLabel* detail_label_;
};

}  // namespace proto_page
}  // namespace arp

#endif
