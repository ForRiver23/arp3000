#include "panel_dialog.h"

#include "arp/ui/metrics.h"

#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QPushButton>
#include <QScreen>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

PanelDialog::PanelDialog(QWidget *content, int columns, int lines, QWidget *parent)
    : QDialog(parent) {
    setModal(false);
    // 标题栏不要「?」帮助按钮；按钮写中文「关闭」，不依赖 Qt 的译文是否装上。
    setWindowFlags(windowFlags() & ~Qt::WindowContextHelpButtonHint);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    buttons->button(QDialogButtonBox::Close)->setText(tr("关闭"));
    QVBoxLayout *root = new QVBoxLayout(this);
    const int gap = arp::ui::Metrics::gap();
    root->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    root->setSpacing(gap * 2);
    root->addWidget(content, 1);
    root->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const QFontMetrics metrics(font());
    QSize size(metrics.averageCharWidth() * columns, metrics.height() * lines);
    const QScreen *screen = parentWidget() != nullptr ? parentWidget()->screen() : nullptr;
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    const QWidget *host = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
    if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
        size = size.boundedTo(host->size() * 9 / 10);
    }
    resize(size);
}

void PanelDialog::present() {
    show();
    raise();
    activateWindow();
}

}  // namespace canvas
}  // namespace arp
