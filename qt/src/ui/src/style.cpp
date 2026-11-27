#include "arp/ui/style.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "line_controls.h"
#include "line_glyphs.h"
#include "line_icon_engine.h"

#include <QAbstractScrollArea>
#include <QFontMetrics>
#include <QIcon>
#include <QPainter>
#include <QStyleFactory>
#include <QStyleOption>
#include <QTabBar>
#include <QTableView>
#include <QToolBox>
#include <QTransform>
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

/* 方框加减号（用户 2026-11-25「重新设计」）：收起时「+」，展开时「−」。按设备像素画：边框一像素、
 * 边长取奇数、加减号的线粗也取奇数，横竖线正好居中，缩放 1.5 倍时也不糊、不缺角、粗细一致。
 * 底色取输入框底色，边取次要文字色，符号取文字色。 */
void drawPlusBox(QPainter *painter, const QRect &box, bool open, const QPalette &palette) {
    const QTransform device = toDevice(painter);
    bool invertible = false;
    const QTransform logical = device.inverted(&invertible);
    if (!invertible) {
        return;
    }
    const qreal scale = qMax(1.0, device.m11());
    const QRect outer = deviceSquare(device, QRectF(box), 7);
    const int side = outer.width();
    const int stroke = scale >= 2.0 ? 3 : 1;
    const int inset = 2 + (scale >= 2.0 ? 1 : 0);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    fillDevice(painter, logical, outer, palette.color(QPalette::PlaceholderText));
    fillDevice(painter, logical, outer.adjusted(1, 1, -1, -1), palette.color(QPalette::Base));
    const QColor ink = palette.color(QPalette::Text);
    const int middle = side / 2;
    const int arm = side - 2 * (1 + inset);
    fillDevice(painter, logical,
               QRect(outer.left() + 1 + inset, outer.top() + middle - stroke / 2, arm, stroke),
               ink);
    if (!open) {
        fillDevice(painter, logical,
                   QRect(outer.left() + middle - stroke / 2, outer.top() + 1 + inset, stroke, arm),
                   ink);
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
    const bool selected = (option->state & QStyle::State_Selected) != 0;
    const bool raised = (option->state & (QStyle::State_Selected | QStyle::State_MouseOver)) != 0;
    painter->fillRect(option->rect, palette.color(raised ? QPalette::Midlight : QPalette::Button));
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    // 选中分区左侧一条 3px 钴蓝指示条，清晰标出当前配置区，不影响中心平底色与底部分隔线。
    if (selected) {
        const QColor bar = Palette::isPaper(palette) ? Palette::classicSelection()
                                                     : palette.color(QPalette::Highlight);
        painter->fillRect(QRect(option->rect.left(), option->rect.top(), 3,
                                qMax(0, option->rect.height() - 1)),
                          bar);
    }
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
        // 箭头是一道细线折角（收起朝下、弹出朝上），线宽、圆头圆角同界面图标
        // （docs/ui/studio-frame.md 2.1），不画 Fusion 那块带渐变的按钮。
        drawChevron(painter, QRectF(arrow),
                    (box->state & QStyle::State_On) != 0 ? Qt::UpArrow : Qt::DownArrow, ink,
                    chevronHalfWidth(box->fontMetrics), glyphPenWidth(box->fontMetrics));
    }
}

/* 经典页签里没选中的矮这么多，选中的高出来、和页面连成一片。 */
const int kTabLift = 2;

bool northTab(int shape) {
    return shape == QTabBar::RoundedNorth || shape == QTabBar::TriangularNorth;
}

bool southTab(int shape) {
    return shape == QTabBar::RoundedSouth || shape == QTabBar::TriangularSouth;
}

/* 建筑工程风格平底页签（上、下两种方向）：
 * 选中页签纯白平底与页面相连，靠外侧一道 2px 钴蓝强调条；未选中页签略矮、柔和浅灰，悬停轻微提亮。 */
bool drawModernTab(const QStyleOptionTab *tab, QPainter *painter, int overlap) {
    const bool north = northTab(tab->shape);
    if (!north && !southTab(tab->shape)) {
        return false;
    }
    const bool selected = (tab->state & QStyle::State_Selected) != 0;
    const bool hover = !selected && (tab->state & QStyle::State_Enabled) != 0 &&
                       (tab->state & QStyle::State_MouseOver) != 0;
    QRect r = tab->rect;
    if (!selected) {
        const int baseGap = qMax(1, overlap);
        r = north ? r.adjusted(0, kTabLift, 0, -baseGap) : r.adjusted(0, baseGap, 0, -kTabLift);
    }
    const QPalette &palette = tab->palette;
    const bool paper = Palette::isPaper(palette);
    const QColor border = palette.color(QPalette::Mid);
    const QColor accent = paper ? Palette::classicSelection() : palette.color(QPalette::Highlight);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    if (selected) {
        const QColor fill = paper ? palette.color(QPalette::Base) : palette.color(QPalette::Window);
        painter->fillRect(r, fill);
        painter->setPen(border);
        painter->drawLine(r.left(), r.top(), r.left(), r.bottom());
        painter->drawLine(r.right(), r.top(), r.right(), r.bottom());
        // 外侧 2px 钴蓝强调条。
        const QRect stripe = north ? QRect(r.left(), r.top(), r.width(), 2)
                                   : QRect(r.left(), r.bottom() - 1, r.width(), 2);
        painter->fillRect(stripe, accent);
    } else {
        const QColor fill =
            paper ? (hover ? QColor(242, 245, 250) : palette.color(QPalette::Midlight))
                  : palette.color(hover ? QPalette::Button : QPalette::Midlight);
        painter->fillRect(r, fill);
        painter->setPen(border);
        const int outer = north ? r.top() : r.bottom();
        painter->drawLine(r.left(), outer, r.right(), outer);
        painter->drawLine(r.left(), r.top(), r.left(), r.bottom());
        painter->drawLine(r.right(), r.top(), r.right(), r.bottom());
    }
    painter->restore();
    return true;
}

/* 页签条靠页面一边的单像素柔和底线；选中页签覆盖其上，和内容区自然衔接。 */
bool drawModernTabBase(const QStyleOptionTabBarBase *base, QPainter *painter) {
    const bool north = northTab(base->shape);
    if (!north && !southTab(base->shape)) {
        return false;
    }
    const QRect r = base->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(base->palette.color(QPalette::Mid));
    const int y = north ? r.top() : r.bottom();
    painter->drawLine(r.left(), y, r.right(), y);
    painter->restore();
    return true;
}

/* 页签关闭按钮：柔和微圆角悬停底 + 细线圆头叉。 */
void drawTabClose(const QStyleOption *option, QPainter *painter) {
    const QRect r = option->rect;
    const QPalette &palette = option->palette;
    const bool hover = (option->state & QStyle::State_MouseOver) != 0;
    const bool down = (option->state & QStyle::State_Sunken) != 0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    if (hover || down) {
        QColor pill = palette.color(QPalette::Shadow);
        pill.setAlpha(down ? 68 : 34);
        painter->setPen(Qt::NoPen);
        painter->setBrush(pill);
        painter->drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 3.0, 3.0);
    }
    const qreal arm = r.width() * 0.23;
    const QPointF center = QRectF(r).center();
    const QColor ink = (hover || down) ? palette.color(QPalette::WindowText)
                                       : palette.color(QPalette::PlaceholderText);
    painter->setPen(QPen(ink, qMax(1.25, r.width() / 12.0), Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(center + QPointF(-arm, -arm), center + QPointF(arm, arm));
    painter->drawLine(center + QPointF(-arm, arm), center + QPointF(arm, -arm));
    painter->restore();
}

/* 表格的当前格：一圈深色细框（NS3000 的样子），框在格子里面，不压格线。 */
void drawCurrentCellFrame(const QStyleOption *option, QPainter *painter) {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    QPen pen(option->palette.color(QPalette::WindowText));
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(option->rect.adjusted(0, 0, -1, -1));
    painter->restore();
}

/* 按细线风格重画的 Qt 自带小部件（line_controls.h）；画了返回 true。 */
bool drawLinePrimitive(const QStyle *style, QStyle::PrimitiveElement element,
                       const QStyleOption *option, QPainter *painter, const QWidget *widget) {
    switch (element) {
    case QStyle::PE_IndicatorCheckBox:
        drawCheckIndicator(option, painter, widget);
        return true;
    case QStyle::PE_IndicatorRadioButton:
        drawRadioIndicator(option, painter);
        return true;
    case QStyle::PE_IndicatorArrowUp:
    case QStyle::PE_IndicatorArrowDown:
    case QStyle::PE_IndicatorArrowLeft:
    case QStyle::PE_IndicatorArrowRight:
        drawArrowIndicator(element, option, painter, widget);
        return true;
    case QStyle::PE_IndicatorHeaderArrow:
        drawHeaderArrow(option, painter);
        return true;
    case QStyle::PE_FrameGroupBox:
        drawGroupFrame(style, option, painter, widget);
        return true;
    case QStyle::PE_PanelTipLabel:
        drawTipPanel(option, painter);
        return true;
    case QStyle::PE_PanelLineEdit:
        drawLineEditPanel(option, painter);
        return true;
    case QStyle::PE_PanelButtonTool:
        drawToolButtonPanel(option, painter, widget);
        return true;
    case QStyle::PE_PanelButtonBevel:
        if (widget != nullptr && widget->inherits("QTableCornerButton")) {
            drawTableCorner(option, painter);
            return true;
        }
        return false;
    case QStyle::PE_PanelMenu:
        drawMenuPanel(option, painter);
        return true;
    case QStyle::PE_PanelMenuBar:
        drawMenuBarPanel(option, painter);
        return true;
    case QStyle::PE_PanelToolBar:
        drawToolBarPanel(option, painter, widget);
        return true;
    case QStyle::PE_IndicatorToolBarSeparator:
        drawToolBarSeparator(option, painter);
        return true;
    case QStyle::PE_FrameTabWidget:
        drawFramePanel(option, painter);
        return true;
    case QStyle::PE_Frame:
        if (qobject_cast<const QAbstractScrollArea *>(widget) != nullptr ||
            (widget != nullptr && widget->inherits("QFrame"))) {
            drawFramePanel(option, painter);
            return true;
        }
        return false;
    default:
        return false;
    }
}

/* Qt 自带控件要的标准图标换成细线图（line_icon_engine.h）；不换的返回空图标。 */
QIcon lineStandardIcon(QStyle::StandardPixmap standardIcon) {
    typedef LineIconEngine::Glyph Glyph;
    switch (standardIcon) {
    case QStyle::SP_DockWidgetCloseButton:
    case QStyle::SP_TitleBarCloseButton:
    case QStyle::SP_LineEditClearButton:
        return LineIconEngine::icon(Glyph::Close);
    case QStyle::SP_TitleBarNormalButton:
        return LineIconEngine::icon(Glyph::Float);
    case QStyle::SP_MessageBoxWarning:
        return LineIconEngine::icon(Glyph::Warning);
    case QStyle::SP_MessageBoxInformation:
        return LineIconEngine::icon(Glyph::Information);
    case QStyle::SP_MessageBoxQuestion:
        return LineIconEngine::icon(Glyph::Question);
    case QStyle::SP_MessageBoxCritical:
        return LineIconEngine::icon(Glyph::Critical);
    case QStyle::SP_ArrowLeft:
    case QStyle::SP_ArrowBack:
        return LineIconEngine::icon(Glyph::ArrowLeft);
    case QStyle::SP_ArrowRight:
    case QStyle::SP_ArrowForward:
        return LineIconEngine::icon(Glyph::ArrowRight);
    case QStyle::SP_ArrowUp:
        return LineIconEngine::icon(Glyph::ArrowUp);
    case QStyle::SP_ArrowDown:
        return LineIconEngine::icon(Glyph::ArrowDown);
    case QStyle::SP_ToolBarHorizontalExtensionButton:
        return LineIconEngine::icon(Glyph::MoreHorizontal);
    case QStyle::SP_ToolBarVerticalExtensionButton:
        return LineIconEngine::icon(Glyph::MoreVertical);
    default:
        return QIcon();
    }
}

} // namespace

void Style::drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                          const QWidget *widget) const {
    if (drawLinePrimitive(this, element, option, painter, widget)) {
        return;
    }
    const bool tree = qobject_cast<const QTreeView *>(widget) != nullptr;
    if (element == PE_IndicatorBranch && tree) {
        drawTreeBranch(option, painter);
        return;
    }
    if (element == PE_PanelItemViewItem && tree && (option->state & State_MouseOver) &&
        !(option->state & State_Selected)) {
        // 经典样子里选中色深（导航树的钢蓝）时悬停只铺一层很浅的；其余照旧铺得重一些。
        QColor hover = option->palette.color(QPalette::Highlight);
        hover.setAlpha(m_classicLook && hover.lightness() < 160 ? 40 : 110);
        painter->fillRect(option->rect, hover);
        return;
    }
    if (element == PE_FrameTabBarBase) {
        if (const QStyleOptionTabBarBase *base =
                qstyleoption_cast<const QStyleOptionTabBarBase *>(option)) {
            if (drawModernTabBase(base, painter)) {
                return;
            }
        }
    }
    if (element == PE_IndicatorTabClose) {
        drawTabClose(option, painter);
        return;
    }
    if (m_classicLook && element == PE_FrameFocusRect &&
        qobject_cast<const QTableView *>(widget) != nullptr) {
        drawCurrentCellFrame(option, painter);
        return;
    }
    QProxyStyle::drawPrimitive(element, option, painter, widget);
}

Style::Style()
    : QProxyStyle(QStyleFactory::create(QStringLiteral("Fusion"))), m_classicLook(false)
{
}

void Style::drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                        const QWidget *widget) const
{
    switch (element) {
    case CE_PushButtonBevel:
        if (const QStyleOptionButton *btn = qstyleoption_cast<const QStyleOptionButton *>(option)) {
            drawPushButtonBevel(btn, painter, widget);
            return;
        }
        break;
    case CE_HeaderSection:
        if (const QStyleOptionHeader *header =
                qstyleoption_cast<const QStyleOptionHeader *>(option)) {
            drawHeaderSection(header, painter);
            return;
        }
        break;
    case CE_MenuBarEmptyArea:
        drawMenuBarPanel(option, painter);
        return;
    case CE_MenuBarItem:
        if (const QStyleOptionMenuItem *item =
                qstyleoption_cast<const QStyleOptionMenuItem *>(option)) {
            drawMenuBarItem(this, item, painter);
            return;
        }
        break;
    case CE_MenuItem:
        if (const QStyleOptionMenuItem *item =
                qstyleoption_cast<const QStyleOptionMenuItem *>(option)) {
            if (item->menuItemType == QStyleOptionMenuItem::Separator && item->text.isEmpty()) {
                drawMenuSeparator(item, painter);
                return;
            }
        }
        break;
    case CE_DockWidgetTitle:
        if (const QStyleOptionDockWidget *dock =
                qstyleoption_cast<const QStyleOptionDockWidget *>(option)) {
            if (!dock->verticalTitleBar) {
                drawDockTitle(this, dock, painter, widget);
                return;
            }
        }
        break;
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
    case CE_ItemViewItem:
        // 经典样子的表格：有焦点的当前格不铺选中色，白底黑字加一圈细框；选中的其余格、整行照常
        // 铺钢蓝。
        if (m_classicLook && qobject_cast<const QTableView *>(widget) != nullptr) {
            if (const QStyleOptionViewItem *item =
                    qstyleoption_cast<const QStyleOptionViewItem *>(option)) {
                if ((item->state & State_HasFocus) && (item->state & State_Selected)) {
                    // 行底可能已经按选中铺过一层（整行选中时），先铺回白底。
                    QStyleOptionViewItem current(*item);
                    current.state &= ~State_Selected;
                    painter->fillRect(current.rect, current.palette.brush(QPalette::Base));
                    QProxyStyle::drawControl(element, &current, painter, widget);
                    return;
                }
            }
        }
        break;
    case CE_TabBarTabShape:
        if (const QStyleOptionTab *tab = qstyleoption_cast<const QStyleOptionTab *>(option)) {
            if (drawModernTab(tab, painter, pixelMetric(PM_TabBarBaseOverlap, option, widget))) {
                return;
            }
        }
        break;
    case CE_ProgressBarGroove:
        drawProgressGroove(option, painter);
        return;
    case CE_ProgressBarContents:
        if (const QStyleOptionProgressBar *bar =
                qstyleoption_cast<const QStyleOptionProgressBar *>(option)) {
            if (drawProgressContents(bar, painter)) {
                return;
            }
        }
        break;
    case CE_Splitter:
        drawSplitterHandle(option, painter);
        return;
    default:
        break;
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

QIcon Style::standardIcon(StandardPixmap standardIcon, const QStyleOption *option,
                          const QWidget *widget) const
{
    const QIcon line = lineStandardIcon(standardIcon);
    return line.isNull() ? QProxyStyle::standardIcon(standardIcon, option, widget) : line;
}

int Style::styleHint(StyleHint hint, const QStyleOption *option, const QWidget *widget,
                     QStyleHintReturn *returnData) const
{
    // 为真时 QComboBox 按菜单弹出、不管 maxVisibleItems；为假时是有行数上限的下拉列表。
    if (hint == SH_ComboBox_Popup) {
        return 0;
    }
    // 经典样子的格线深一档（NS3000 的表格格线比 Fusion 的明显）。
    if (hint == SH_Table_GridLineColor && m_classicLook) {
        const QPalette palette = option != nullptr ? option->palette
                                                   : (widget != nullptr ? widget->palette()
                                                                        : QPalette());
        return static_cast<int>(palette.color(QPalette::Mid).rgba());
    }
    return QProxyStyle::styleHint(hint, option, widget, returnData);
}

void Style::drawComplexControl(ComplexControl control, const QStyleOptionComplex *option,
                               QPainter *painter, const QWidget *widget) const
{
    if (control == CC_ToolButton) {
        if (const QStyleOptionToolButton *btn =
                qstyleoption_cast<const QStyleOptionToolButton *>(option)) {
            const bool instantMenu =
                (btn->features & QStyleOptionToolButton::HasMenu) &&
                !(btn->features & QStyleOptionToolButton::MenuButtonPopup) &&
                !btn->text.isEmpty();
            if (instantMenu) {
                if (btn->subControls & SC_ToolButton) {
                    drawPrimitive(PE_PanelButtonTool, btn, painter, widget);
                }
                const int arrowW = arrowCellWidth(btn->fontMetrics);
                QStyleOptionToolButton label = *btn;
                label.features &= ~QStyleOptionToolButton::HasMenu;
                label.rect = visualRect(
                    btn->direction, btn->rect,
                    btn->rect.adjusted(0, 0, -qMax(0, arrowW - 2), 0));
                drawControl(CE_ToolButtonLabel, &label, painter, widget);
                const QRect arrowRect = visualRect(
                    btn->direction, btn->rect,
                    QRect(btn->rect.right() - arrowW + 1, btn->rect.top(), arrowW,
                          btn->rect.height()));
                const bool enabled = (btn->state & State_Enabled) != 0;
                const QColor ink = btn->palette.color(
                    enabled ? QPalette::Active : QPalette::Disabled, QPalette::ButtonText);
                drawChevron(painter, QRectF(arrowRect), Qt::DownArrow, ink,
                            chevronHalfWidth(btn->fontMetrics) * 0.9,
                            glyphPenWidth(btn->fontMetrics));
                return;
            }
        }
    }
    if (control == CC_ComboBox) {
        if (const QStyleOptionComboBox *box = qstyleoption_cast<const QStyleOptionComboBox *>(option)) {
            drawComboBox(this, box, painter, widget);
            return;
        }
    }
    if (control == CC_SpinBox) {
        if (const QStyleOptionSpinBox *box =
                qstyleoption_cast<const QStyleOptionSpinBox *>(option)) {
            drawSpinBox(this, box, painter, widget);
            return;
        }
    }
    if (control == CC_ScrollBar) {
        if (const QStyleOptionSlider *bar = qstyleoption_cast<const QStyleOptionSlider *>(option)) {
            drawScrollBar(this, bar, painter, widget);
            return;
        }
    }
    QProxyStyle::drawComplexControl(control, option, painter, widget);
}

QRect Style::subControlRect(ComplexControl control, const QStyleOptionComplex *option,
                            SubControl subControl, const QWidget *widget) const
{
    if (control == CC_SpinBox) {
        if (const QStyleOptionSpinBox *spin =
                qstyleoption_cast<const QStyleOptionSpinBox *>(option)) {
            return spinBoxRect(this, spin, subControl, widget);
        }
    }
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
    const int arrow = arrowCellWidth(box->fontMetrics);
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
    if (type == CT_ToolButton) {
        if (const QStyleOptionToolButton *btn =
                qstyleoption_cast<const QStyleOptionToolButton *>(option)) {
            if ((btn->features & QStyleOptionToolButton::HasMenu) &&
                !(btn->features & QStyleOptionToolButton::MenuButtonPopup) &&
                !btn->text.isEmpty()) {
                QSize result = QProxyStyle::sizeFromContents(type, option, size, widget);
                result.rwidth() += qMax(0, arrowCellWidth(btn->fontMetrics) - 2);
                return result;
            }
        }
    }
    if (type == CT_SpinBox) {
        if (const QStyleOptionSpinBox *spin =
                qstyleoption_cast<const QStyleOptionSpinBox *>(option)) {
            return spinBoxSize(this, spin, size, widget);
        }
    }
    if (type == CT_ComboBox) {
        if (const QStyleOptionComboBox *box = qstyleoption_cast<const QStyleOptionComboBox *>(option)) {
            // 高度同单行输入框（Fusion 原来按按钮算，比输入框高出一截）；宽度是内容、两边边框、
            // 文字两边的空隙和箭头一格。
            const QStyleOptionFrame frame = comboFrameOption(this, box, widget);
            const QSize line = proxy()->sizeFromContents(CT_LineEdit, &frame, size, widget);
            const int width =
                size.width() + 2 * frame.lineWidth + 4 + arrowCellWidth(box->fontMetrics);
            return QSize(width, line.height());
        }
    }
    if (type == CT_HeaderSection && m_classicLook) {
        // 表头字两边各多留一个间距，按表头量的列（含按内容定宽的列）不让字贴着格线（用户 2026-11-25
        // 「列宽注意」）。
        QSize result = QProxyStyle::sizeFromContents(type, option, size, widget);
        result.rwidth() += 2 * Metrics::gap();
        return result;
    }
    if (type == CT_TabBarTab && m_classicLook) {
        if (const QStyleOptionTab *tab = qstyleoption_cast<const QStyleOptionTab *>(option)) {
            // 经典页签矮而紧：字高上下各留一个间距，加上选中时高出的一截和压住页签条底线的一截。
            QSize result = QProxyStyle::sizeFromContents(type, option, size, widget);
            if (northTab(tab->shape) || southTab(tab->shape)) {
                result.setHeight(tab->fontMetrics.height() + 2 * Metrics::gap() + kTabLift +
                                 pixelMetric(PM_TabBarBaseOverlap, option, widget));
            }
            return result;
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
    // 消息框的图标按 Windows 的 32（Fusion 是 48）：细线图标太大时线显得粗笨。
    if (metric == PM_MessageBoxIconSize) {
        return 32;
    }
    // 经典样子的表格：格子里的字左右各留一个间距、不贴格线。Qt 按这个边距画字、量格子大小，列宽按
    // 内容量时一起算进去；格子里的编辑框还是占满整格。
    if (metric == PM_FocusFrameHMargin && m_classicLook &&
        qobject_cast<const QTableView *>(widget) != nullptr) {
        return Metrics::gap();
    }
    // 非经典模式的页签也让选中页签往下盖住 1px 面板边框，和页面连成一片。
    if (!m_classicLook && metric == PM_TabBarBaseOverlap) {
        return 1;
    }
    if (m_classicLook) {
        switch (metric) {
        case PM_TabBarBaseOverlap:
            return 2;
        case PM_TabBarTabShiftVertical:
            return 1;
        case PM_TabBarTabHSpace:
            return 3 * Metrics::gap();
        case PM_TabCloseIndicatorWidth:
        case PM_TabCloseIndicatorHeight: {
            // 关闭按钮随字高：字高的六成，不小于 10 像素。
            const QFontMetrics metrics =
                option != nullptr ? option->fontMetrics
                                  : (widget != nullptr ? widget->fontMetrics()
                                                       : QFontMetrics(QFont()));
            return qMax(10, metrics.height() * 6 / 10);
        }
        default:
            break;
        }
    }
    return QProxyStyle::pixelMetric(metric, option, widget);
}

} // namespace ui
} // namespace arp
