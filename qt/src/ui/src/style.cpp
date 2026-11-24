#include "arp/ui/style.h"

#include "arp/ui/metrics.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QStyleFactory>
#include <QStyleOption>
#include <QToolBox>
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

/* 下拉框右边放箭头的一格，宽度随字高，字号变了跟着变。 */
int comboArrowWidth(const QFontMetrics &metrics)
{
    return qMax(16, metrics.height());
}

/* 下拉框的外框按单行输入框画（底色、边框、圆角、焦点色都一样），表单里两者上下并排时看不出差别。
 * 弹出列表时边框同有焦点。 */
QStyleOptionFrame comboFrameOption(const QStyle *style, const QStyleOptionComboBox *box,
                                   const QWidget *widget)
{
    QStyleOptionFrame frame;
    frame.QStyleOption::operator=(*box);
    frame.lineWidth = box->frame ? style->pixelMetric(QStyle::PM_DefaultFrameWidth, box, widget) : 0;
    frame.midLineWidth = 0;
    frame.state &= ~(QStyle::State_Sunken | QStyle::State_Raised);
    if (box->state & QStyle::State_On) {
        frame.state |= QStyle::State_HasFocus;
    }
    return frame;
}

/* 箭头是一道细线折角（收起朝下、弹出朝上），线宽、圆头圆角同界面图标（docs/ui/studio-frame.md 2.1），
 * 不画 Fusion 那块带渐变的按钮。 */
void drawComboChevron(QPainter *painter, const QRect &area, bool up, const QColor &color,
                      const QFontMetrics &metrics)
{
    const qreal half = qMax(3.0, metrics.height() * 0.24);
    const qreal rise = half * 0.55;
    const QPointF center = QRectF(area).center();
    const qreal tip = up ? -rise : rise;
    QPainterPath path;
    path.moveTo(center.x() - half, center.y() - tip);
    path.lineTo(center.x(), center.y() + tip);
    path.lineTo(center.x() + half, center.y() - tip);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(color, qMax(1.25, metrics.height() / 14.0), Qt::SolidLine, Qt::RoundCap,
                         Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPath(path);
    painter->restore();
}

void drawComboBox(const QStyle *style, const QStyleOptionComboBox *box, QPainter *painter,
                  const QWidget *widget)
{
    const QStyleOptionFrame frame = comboFrameOption(style, box, widget);
    if (frame.lineWidth > 0) {
        style->drawPrimitive(QStyle::PE_PanelLineEdit, &frame, painter, widget);
    } else {
        painter->fillRect(box->rect, box->palette.brush(QPalette::Base));
    }
    const bool enabled = (box->state & QStyle::State_Enabled) != 0;
    const QRect arrow =
        style->subControlRect(QStyle::CC_ComboBox, box, QStyle::SC_ComboBoxArrow, widget);
    // 悬停铺一层浅的选中色（同树的悬停）：不可编辑的整个框都能点，铺满；可编辑的只有箭头一格能点。
    if (enabled && (box->state & QStyle::State_MouseOver) && !(box->state & QStyle::State_On)) {
        const int inset = frame.lineWidth;
        const QRect inner = box->rect.adjusted(inset, inset, -inset, -inset);
        QColor hover = box->palette.color(QPalette::Highlight);
        hover.setAlpha(36);
        painter->fillRect(box->editable ? arrow.intersected(inner) : inner, hover);
    }
    if (box->subControls & QStyle::SC_ComboBoxArrow) {
        const QColor ink = box->palette.color(enabled ? QPalette::Active : QPalette::Disabled,
                                              QPalette::Text);
        drawComboChevron(painter, arrow, (box->state & QStyle::State_On) != 0, ink,
                         box->fontMetrics);
    }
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

void Style::drawComplexControl(ComplexControl control, const QStyleOptionComplex *option,
                               QPainter *painter, const QWidget *widget) const
{
    if (control == CC_ComboBox) {
        if (const QStyleOptionComboBox *box = qstyleoption_cast<const QStyleOptionComboBox *>(option)) {
            drawComboBox(this, box, painter, widget);
            return;
        }
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

QRect Style::subControlRect(ComplexControl control, const QStyleOptionComplex *option,
                            SubControl subControl, const QWidget *widget) const
{
    const QStyleOptionComboBox *box =
        control == CC_ComboBox ? qstyleoption_cast<const QStyleOptionComboBox *>(option) : nullptr;
    if (box == nullptr || (subControl != SC_ComboBoxArrow && subControl != SC_ComboBoxEditField &&
                           subControl != SC_ComboBoxFrame)) {
        return QProxyStyle::subControlRect(control, option, subControl, widget);
    }
    const QRect rect = box->rect;
    if (subControl == SC_ComboBoxFrame) {
        return rect;
    }
    const int frame = comboFrameOption(this, box, widget).lineWidth;
    const int arrow = comboArrowWidth(box->fontMetrics);
    QRect area;
    if (subControl == SC_ComboBoxArrow) {
        area = QRect(rect.right() - frame - arrow + 1, rect.top() + frame, arrow,
                     rect.height() - 2 * frame);
    } else {
        // 文字和单行输入框对齐：可编辑的里面的输入框自己再缩进 2，不可编辑的标签缩进 1，
        // 所以不可编辑的多让 1 像素，两种的字和输入框的字落在同一竖线上。
        const int left = frame + (box->editable ? 0 : 1);
        area = QRect(rect.left() + left, rect.top() + frame,
                     qMax(0, rect.width() - left - frame - arrow), rect.height() - 2 * frame);
    }
    return visualRect(box->direction, rect, area);
}

QSize Style::sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                              const QWidget *widget) const
{
    if (type == CT_ComboBox) {
        if (const QStyleOptionComboBox *box = qstyleoption_cast<const QStyleOptionComboBox *>(option)) {
            // 高度同单行输入框（Fusion 原来按按钮算，比输入框高出一截）；宽度是内容、两边边框、
            // 文字两边的空隙和箭头一格。
            const QStyleOptionFrame frame = comboFrameOption(this, box, widget);
            const QSize line = proxy()->sizeFromContents(CT_LineEdit, &frame, size, widget);
            const int width =
                size.width() + 2 * frame.lineWidth + 4 + comboArrowWidth(box->fontMetrics);
            return QSize(width, line.height());
        }
    }
    return QProxyStyle::sizeFromContents(type, option, size, widget);
}

int Style::pixelMetric(PixelMetric metric, const QStyleOption *option, const QWidget *widget) const
{
    // 配置导航（QToolBox）的分区标题之间只隔标题底边那一条线，不再留布局间距（用户 2026-11-24
    // 「优化控件间隔」）。QToolBox 加减分区时会重建自己的布局，所以在这里按控件给，不在 polish 里设。
    if (metric == PM_LayoutVerticalSpacing && qobject_cast<const QToolBox *>(widget) != nullptr) {
        return 0;
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

} // namespace ui
} // namespace arp
