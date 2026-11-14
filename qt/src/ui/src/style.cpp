#include "arp/ui/style.h"

#include "arp/ui/metrics.h"

#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTreeView>

namespace arp {
namespace ui {

namespace {

/* 细折线箭头：朝右（收起）或朝下（展开），线色取次要文字色，与界面图标同一种线框画法。 */
void drawChevron(QPainter *painter, const QRectF &box, bool open, const QColor &color) {
    const qreal half = qMin(box.width(), box.height()) / 4.0;
    const QPointF c = box.center();
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(
        QPen(color, qMax<qreal>(1.25, half / 3.0), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    if (open) {
        path.moveTo(c.x() - half, c.y() - half / 2.0);
        path.lineTo(c.x(), c.y() + half / 2.0);
        path.lineTo(c.x() + half, c.y() - half / 2.0);
    } else {
        path.moveTo(c.x() - half / 2.0, c.y() - half);
        path.lineTo(c.x() + half / 2.0, c.y());
        path.lineTo(c.x() - half / 2.0, c.y() + half);
    }
    painter->drawPath(path);
    painter->restore();
}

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
    // 箭头随字号变，和文字一起缩放；画法同导航树的展开指示。
    const int arrowSize = box->fontMetrics.height();
    const QRect arrow(rect.left() + gap * 2, rect.center().y() - arrowSize / 2, arrowSize,
                      arrowSize);
    drawChevron(painter, arrow, selected, box->palette.color(QPalette::ButtonText));

    int textLeft = arrow.right() + gap * 2;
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

void Style::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                          const QWidget *widget) const {
    const bool tree = qobject_cast<const QTreeView *>(widget) != nullptr;
    if (element == PE_IndicatorBranch && tree) {
        // 只画有子节点的展开指示，不画层级连线。
        if (option->state & State_Children) {
            drawChevron(painter, option->rect, (option->state & State_Open) != 0,
                        option->palette.color(QPalette::PlaceholderText));
        }
        return;
    }
    if (element == PE_PanelItemViewItem && tree && (option->state & State_MouseOver) &&
        !(option->state & State_Selected)) {
        QColor hover = option->palette.color(QPalette::Highlight);
        hover.setAlpha(110);
        painter->fillRect(option->rect, hover);
        return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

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
