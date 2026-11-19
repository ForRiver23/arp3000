#include "arp/ui/style.h"

#include "arp/ui/metrics.h"

#include <QFontMetrics>
#include <QPainter>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTreeView>

namespace arp {
namespace ui {

namespace {

/* 树的连线：1 像素的点线，按 (x + y) 的奇偶落点，上下两行接得上，和 Windows 经典树一样。 */
void drawDottedLine(QPainter *painter, int x1, int y1, int x2, int y2) {
    if (x1 == x2) {
        for (int y = qMin(y1, y2); y <= qMax(y1, y2); ++y) {
            if (((x1 + y) & 1) == 0) {
                painter->drawPoint(x1, y);
            }
        }
    } else {
        for (int x = qMin(x1, x2); x <= qMax(x1, x2); ++x) {
            if (((x + y1) & 1) == 0) {
                painter->drawPoint(x, y1);
            }
        }
    }
}

/* 方框加减号：收起时「+」，展开时「−」。底色取输入框底色，边和符号取次要文字色。 */
void drawPlusBox(QPainter *painter, const QRect &box, bool open, const QPalette &palette) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(palette.color(QPalette::PlaceholderText));
    painter->setBrush(palette.color(QPalette::Base));
    painter->drawRect(box.adjusted(0, 0, -1, -1));
    painter->setPen(palette.color(QPalette::Text));
    const int cx = box.left() + box.width() / 2;
    const int cy = box.top() + box.height() / 2;
    const int arm = box.width() / 2 - 2;
    painter->drawLine(cx - arm, cy, cx + arm, cy);
    if (!open) {
        painter->drawLine(cx, cy - arm, cx, cy + arm);
    }
    painter->restore();
}

/* 树的展开指示与连线（docs/ui/studio-frame.md 图标与树形菜单）：
 * 有子节点的画方框加减号；同级之间、父子之间画点线，层级一眼看得出。 */
void drawTreeBranch(const QStyleOption *option, QPainter *painter) {
    const QRect r = option->rect;
    const int midX = r.left() + r.width() / 2;
    const int midY = r.top() + r.height() / 2;
    const int side = Metrics::treeBoxSide(option->fontMetrics);
    const bool children = (option->state & QStyle::State_Children) != 0;
    const int half = children ? side / 2 : 0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(option->palette.color(QPalette::Mid));
    if (option->state & QStyle::State_Item) {
        if (option->direction == Qt::RightToLeft) {
            drawDottedLine(painter, r.left(), midY, midX - half - 1, midY);
        } else {
            drawDottedLine(painter, midX + half + 1, midY, r.right(), midY);
        }
    }
    if (option->state & QStyle::State_Sibling) {
        drawDottedLine(painter, midX, midY + half + 1, midX, r.bottom());
    }
    if (option->state &
        (QStyle::State_Open | QStyle::State_Children | QStyle::State_Item | QStyle::State_Sibling)) {
        drawDottedLine(painter, midX, r.top(), midX, midY - half - 1);
    }
    painter->restore();
    if (children) {
        drawPlusBox(painter, QRect(midX - half, midY - half, side, side),
                    (option->state & QStyle::State_Open) != 0, option->palette);
    }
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
    // 展开方框随字号变，画法同树的展开指示：当前分区「−」，其余「+」。
    const int side = Metrics::treeBoxSide(box->fontMetrics);
    const QRect plus(rect.left() + gap * 2, rect.top() + (rect.height() - side) / 2, side, side);
    drawPlusBox(painter, plus, selected, box->palette);

    int textLeft = plus.right() + gap * 2;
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
        drawTreeBranch(option, painter);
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

int Style::styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                     QStyleHintReturn *returnData) const
{
    // 为真时 QComboBox 按菜单弹出、不管 maxVisibleItems；为假时是有行数上限的下拉列表。
    if (hint == SH_ComboBox_Popup) {
        return 0;
    }
    return QProxyStyle::styleHint(hint, option, widget, returnData);
}

} // namespace ui
} // namespace arp
