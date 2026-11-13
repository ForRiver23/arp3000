#include "arp/ui/style.h"

#include "arp/ui/metrics.h"

#include <QPainter>
#include <QStyleFactory>
#include <QStyleOption>

namespace arp {
namespace ui {

namespace {

void drawSectionShape(const QStyleOption *option, QPainter *painter)
{
    const QPalette &palette = option->palette;
    const bool raised = (option->state & (QStyle::State_Selected | QStyle::State_MouseOver)) != 0;
    painter->fillRect(option->rect, palette.color(raised ? QPalette::Midlight : QPalette::Button));
    painter->save();
    painter->setPen(palette.color(QPalette::Mid));
    painter->drawLine(option->rect.bottomLeft(), option->rect.bottomRight());
    painter->restore();
}

void drawSectionLabel(const QStyle *style, const QStyleOptionToolBox *box, QPainter *painter,
                      const QWidget *widget)
{
    const int gap = Metrics::gap();
    const QRect rect = box->rect;
    const bool selected = (box->state & QStyle::State_Selected) != 0;
    // 箭头随字号变，和文字一起缩放。
    const int arrowSize = box->fontMetrics.height() / 2 + 2;
    QStyleOption arrow(*box);
    arrow.rect =
        QRect(rect.left() + gap * 2, rect.center().y() - arrowSize / 2, arrowSize, arrowSize);
    style->drawPrimitive(selected ? QStyle::PE_IndicatorArrowDown : QStyle::PE_IndicatorArrowRight,
                         &arrow, painter, widget);

    int textLeft = arrow.rect.right() + gap * 2;
    if (!box->icon.isNull()) {
        const int iconSize = style->pixelMetric(QStyle::PM_SmallIconSize, box, widget);
        const QIcon::Mode mode =
            (box->state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled;
        const QRect iconRect(textLeft, rect.center().y() - iconSize / 2, iconSize, iconSize);
        box->icon.paint(painter, iconRect, Qt::AlignCenter, mode);
        textLeft = iconRect.right() + gap * 2;
    }

    painter->save();
    QFont font = painter->font();
    font.setBold(selected);
    painter->setFont(font);
    const QRect textRect(textLeft, rect.top(), rect.right() - gap - textLeft, rect.height());
    style->drawItemText(painter, textRect, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextShowMnemonic,
                        box->palette, (box->state & QStyle::State_Enabled) != 0, box->text,
                        QPalette::ButtonText);
    painter->restore();
}

} // namespace

Style::Style()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion")))
{
}

void Style::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                        const QWidget *widget) const
{
    switch (element) {
    case CE_ToolBoxTabShape:
        drawSectionShape(option, painter);
        return;
    case CE_ToolBoxTabLabel:
        if (const QStyleOptionToolBox *box =
                qstyleoption_cast<const QStyleOptionToolBox *>(option)) {
            drawSectionLabel(this, box, painter, widget);
            return;
        }
        break;
    default:
        break;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

} // namespace ui
} // namespace arp
