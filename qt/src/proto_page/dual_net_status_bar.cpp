#include "dual_net_status_bar.h"

#include "proto_page_ui.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QSizePolicy>

namespace arp {
namespace proto_page {

DualNetStatusBar::DualNetStatusBar(QWidget* parent)
    : QWidget(parent),
      title_label_(new QLabel(this)),
      detail_label_(new QLabel(this)) {
    title_label_->setObjectName(QLatin1String("DualNetStatusBarTitle"));
    detail_label_->setObjectName(QLatin1String("DualNetStatusBarDetail"));
    title_label_->setText(ProtoPageUi::dualNetBarTitle());
    detail_label_->setText(ProtoPageUi::noSelectionText());
    detail_label_->setWordWrap(true);
    detail_label_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 8);
    layout->setSpacing(12);
    layout->addWidget(title_label_, 0);
    layout->addWidget(detail_label_, 1);
}

void DualNetStatusBar::setChannelStatus(const DualNetChannel& channel) {
    detail_label_->setText(ProtoPageUi::dualNetSummaryText(channel));
}

void DualNetStatusBar::clearStatus() {
    detail_label_->setText(ProtoPageUi::noSelectionText());
}

}  // namespace proto_page
}  // namespace arp
