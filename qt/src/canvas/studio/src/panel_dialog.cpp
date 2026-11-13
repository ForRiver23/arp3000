#include "panel_dialog.h"

#include "arp/ui/metrics.h"

#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

PanelDialog::PanelDialog(QWidget *content, int columns, int lines, QWidget *parent)
    : QDialog(parent) {
    setModal(false);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QVBoxLayout *root = new QVBoxLayout(this);
    const int gap = arp::ui::Metrics::gap();
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    root->addWidget(content, 1);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * columns, metrics.height() * lines);
}

void PanelDialog::present() {
    show();
    raise();
    activateWindow();
}

}  // namespace canvas
}  // namespace arp
