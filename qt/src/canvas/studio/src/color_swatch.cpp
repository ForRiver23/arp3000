#include "color_swatch.h"

#include <QFontMetrics>
#include <QIcon>
#include <QPainter>
#include <QPixmap>
#include <QToolButton>

namespace arp {
namespace canvas {

QPixmap colorSwatch(const QFontMetrics &metrics, const QColor &color) {
    const int side = metrics.height();
    QPixmap pixmap(side * 2, side);
    pixmap.fill(color.isValid() ? color : QColor(0, 0, 0, 0));
    QPainter painter(&pixmap);
    painter.setPen(QColor(128, 128, 128));
    painter.drawRect(0, 0, pixmap.width() - 1, pixmap.height() - 1);
    if (!color.isValid()) {
        painter.drawLine(0, pixmap.height() - 1, pixmap.width() - 1, 0);
    }
    return pixmap;
}

void paintSwatch(QToolButton *button, const QColor &color, const QString &none) {
    const QPixmap pixmap = colorSwatch(button->fontMetrics(), color);
    button->setIcon(QIcon(pixmap));
    button->setIconSize(pixmap.size());
    button->setText(color.isValid() ? color.name() : none);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
}

}  // namespace canvas
}  // namespace arp
