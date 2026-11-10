#include "arp/proto_page/dual_net_status_bar.h"

#include "arp/proto_page/proto_page_ui.h"

#include <QFontMetrics>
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
    title_label_->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    const QFontMetrics metrics(title_label_->font());
    title_label_->setMinimumWidth(
        metrics.horizontalAdvance(title_label_->text()) + metrics.averageCharWidth());

    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 8);
    layout->setSpacing(16);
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
