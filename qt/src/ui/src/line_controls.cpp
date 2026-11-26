#include "line_controls.h"

#include "line_glyphs.h"

#include <QAbstractSpinBox>
#include <QFontMetrics>
#include <QGroupBox>
#include <QMenu>
#include <QPainter>
#include <QPen>
#include <QStyleOption>
#include <QToolButton>

namespace arp {
namespace ui {

namespace {

// 分组框标题下面留的空（同 Fusion 的 groupBoxTopMargin），标题位置不变。
const int kGroupBoxTopMargin = 3;
// 悬停、按下时铺的选中色深浅（同下拉框、树的悬停）。
const int kHoverAlpha = 36;
const int kPressedAlpha = 72;

QColor tint(const QPalette &palette, bool pressed) {
    QColor color = palette.color(QPalette::Highlight);
    color.setAlpha(pressed ? kPressedAlpha : kHoverAlpha);
    return color;
}

QColor mixed(const QColor &a, const QColor &b) {
    return QColor((a.red() + b.red()) / 2, (a.green() + b.green()) / 2, (a.blue() + b.blue()) / 2);
}

/* 方框、圆圈的边：可用时取次要文字色（同树的加减框），不可用时浅一档。 */
QColor indicatorEdge(const QStyleOption *option) {
    const bool enabled = (option->state & QStyle::State_Enabled) != 0;
    return option->palette.color(enabled ? QPalette::PlaceholderText : QPalette::Dark);
}

/* 方框、圆圈的底：输入框底色，按下时浅灰。 */
QColor indicatorFace(const QStyleOption *option) {
    const bool pressed =
        (option->state & QStyle::State_Enabled) && (option->state & QStyle::State_Sunken);
    return option->palette.color(pressed ? QPalette::Midlight : QPalette::Base);
}

bool hovered(const QStyleOption *option) {
    return (option->state & QStyle::State_Enabled) && (option->state & QStyle::State_MouseOver) &&
           !(option->state & QStyle::State_Sunken);
}

}  // namespace

void drawCheckIndicator(const QStyleOption *option, QPainter *painter, const QWidget *widget) {
    const QPalette &palette = option->palette;
    const bool on = (option->state & QStyle::State_On) != 0;
    const qreal pen = glyphPenWidth(option->fontMetrics);
    if (qobject_cast<const QMenu *>(widget) != nullptr) {
        if (on) {
            const bool selected = (option->state & QStyle::State_Selected) != 0;
            drawCheckMark(painter, QRectF(option->rect),
                          palette.color(selected ? QPalette::HighlightedText : QPalette::Text),
                          pen);
        }
        return;
    }
    const QTransform device = toDevice(painter);
    bool invertible = false;
    const QTransform logical = device.inverted(&invertible);
    if (!invertible) {
        return;
    }
    const QRect outer = deviceSquare(device, QRectF(option->rect), 7);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    fillDevice(painter, logical, outer, indicatorEdge(option));
    fillDevice(painter, logical, outer.adjusted(1, 1, -1, -1), indicatorFace(option));
    if (hovered(option)) {
        fillDevice(painter, logical, outer.adjusted(1, 1, -1, -1), tint(palette, false));
    }
    painter->restore();
    const QRectF box = logical.mapRect(QRectF(outer));
    const QColor ink = palette.color(QPalette::Text);
    if (option->state & QStyle::State_NoChange) {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setPen(QPen(ink, pen, Qt::SolidLine, Qt::RoundCap));
        const qreal arm = box.width() * 0.24;
        painter->drawLine(QPointF(box.center().x() - arm, box.center().y()),
                          QPointF(box.center().x() + arm, box.center().y()));
        painter->restore();
    } else if (on) {
        drawCheckMark(painter, box, ink, pen);
    }
}

void drawRadioIndicator(const QStyleOption *option, QPainter *painter) {
    const QTransform device = toDevice(painter);
    bool invertible = false;
    const QTransform logical = device.inverted(&invertible);
    if (!invertible) {
        return;
    }
    const QRect outer = deviceSquare(device, QRectF(option->rect), 7);
    const QRectF ring = logical.mapRect(QRectF(outer).adjusted(0.5, 0.5, -0.5, -0.5));
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen edge(indicatorEdge(option), 1.0);
    edge.setCosmetic(true);
    painter->setPen(edge);
    painter->setBrush(indicatorFace(option));
    painter->drawEllipse(ring);
    if (hovered(option)) {
        painter->setBrush(tint(option->palette, false));
        painter->drawEllipse(ring);
    }
    if (option->state & QStyle::State_On) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(option->palette.color(QPalette::Text));
        const qreal radius = ring.width() * 0.22;
        painter->drawEllipse(ring.center(), radius, radius);
    }
    painter->restore();
}

void drawArrowIndicator(QStyle::PrimitiveElement element, const QStyleOption *option,
                        QPainter *painter, const QWidget *widget) {
    const QRect r = option->rect;
    if (r.width() <= 1 || r.height() <= 1) {
        return;
    }
    Qt::ArrowType direction = Qt::DownArrow;
    if (element == QStyle::PE_IndicatorArrowUp) {
        direction = Qt::UpArrow;
    } else if (element == QStyle::PE_IndicatorArrowLeft) {
        direction = Qt::LeftArrow;
    } else if (element == QStyle::PE_IndicatorArrowRight) {
        direction = Qt::RightArrow;
    }
    const qreal half =
        qMax(2.0, qMin(chevronHalfWidth(option->fontMetrics), qMin(r.width(), r.height()) * 0.42));
    // 工具按钮上的箭头和按钮字同色（日历选月份的按钮在选中色底上是白字）；菜单里的子菜单箭头取
    // WindowText（Fusion 在选中行上把它换成选中字色）。
    const QPalette::ColorRole role = qobject_cast<const QToolButton *>(widget) != nullptr
                                         ? QPalette::ButtonText
                                         : QPalette::WindowText;
    drawChevron(painter, QRectF(r), direction, option->palette.color(role), half,
                glyphPenWidth(option->fontMetrics));
}

void drawHeaderArrow(const QStyleOption *option, QPainter *painter) {
    const QStyleOptionHeader *header = qstyleoption_cast<const QStyleOptionHeader *>(option);
    if (header == nullptr) {
        return;
    }
    // QHeaderView 把升序记成 SortDown；同原来 Fusion 在 Windows 上的画法，升序朝上、降序朝下。
    Qt::ArrowType direction = Qt::UpArrow;
    if (header->sortIndicator & QStyleOptionHeader::SortUp) {
        direction = Qt::DownArrow;
    } else if (!(header->sortIndicator & QStyleOptionHeader::SortDown)) {
        return;
    }
    const QRect r = header->rect;
    const qreal half = qMax(
        2.0, qMin(chevronHalfWidth(header->fontMetrics) * 0.8, qMin(r.width(), r.height()) * 0.42));
    drawChevron(painter, QRectF(r), direction, header->palette.color(QPalette::ButtonText), half,
                glyphPenWidth(header->fontMetrics));
}

QRect spinBoxRect(const QStyle *style, const QStyleOptionSpinBox *box,
                  QStyle::SubControl subControl, const QWidget *widget) {
    const QRect r = box->rect;
    const int frame =
        box->frame ? style->pixelMetric(QStyle::PM_DefaultFrameWidth, box, widget) : 0;
    const int button =
        box->buttonSymbols == QAbstractSpinBox::NoButtons ? 0 : arrowCellWidth(box->fontMetrics);
    const int top = r.top() + frame;
    const int height = r.height() - 2 * frame;
    const int upHeight = height / 2;
    const int buttonLeft = r.right() - frame - button + 1;
    QRect area;
    switch (subControl) {
        case QStyle::SC_SpinBoxFrame:
            return r;
        case QStyle::SC_SpinBoxEditField:
            area = QRect(r.left() + frame, top, qMax(0, r.width() - 2 * frame - button), height);
            break;
        case QStyle::SC_SpinBoxUp:
            if (button == 0) {
                return QRect();
            }
            area = QRect(buttonLeft, top, button, upHeight);
            break;
        case QStyle::SC_SpinBoxDown:
            if (button == 0) {
                return QRect();
            }
            area = QRect(buttonLeft, top + upHeight, button, height - upHeight);
            break;
        default:
            return QRect();
    }
    return QStyle::visualRect(box->direction, r, area);
}

QSize spinBoxSize(const QStyle *style, const QStyleOptionSpinBox *box, const QSize &contents,
                  const QWidget *widget) {
    // contents 的高是里面那个无边框输入框的高，加上两边边框就和单行输入框一样高。宽度另加 4：
    // contents 只算了字宽和光标，里面的输入框左右还各留 2 像素（同下拉框的算法）。
    const int frame =
        box->frame ? style->pixelMetric(QStyle::PM_DefaultFrameWidth, box, widget) : 0;
    const int button =
        box->buttonSymbols == QAbstractSpinBox::NoButtons ? 0 : arrowCellWidth(box->fontMetrics);
    return QSize(contents.width() + 2 * frame + 4 + button, contents.height() + 2 * frame);
}

void drawSpinBox(const QStyle *style, const QStyleOptionSpinBox *box, QPainter *painter,
                 const QWidget *widget) {
    QStyleOptionFrame frame;
    frame.QStyleOption::operator=(*box);
    frame.lineWidth =
        box->frame ? style->pixelMetric(QStyle::PM_DefaultFrameWidth, box, widget) : 0;
    frame.midLineWidth = 0;
    frame.state &= ~(QStyle::State_Sunken | QStyle::State_Raised);
    if (frame.lineWidth > 0) {
        style->drawPrimitive(QStyle::PE_PanelLineEdit, &frame, painter, widget);
    } else {
        painter->fillRect(box->rect, box->palette.brush(QPalette::Base));
    }
    if (box->buttonSymbols == QAbstractSpinBox::NoButtons) {
        return;
    }
    const bool enabled = (box->state & QStyle::State_Enabled) != 0;
    const qreal half = chevronHalfWidth(box->fontMetrics) * 0.8;
    const qreal pen = glyphPenWidth(box->fontMetrics);
    for (int i = 0; i < 2; ++i) {
        const bool up = i == 0;
        const QStyle::SubControl control = up ? QStyle::SC_SpinBoxUp : QStyle::SC_SpinBoxDown;
        const QAbstractSpinBox::StepEnabledFlag step =
            up ? QAbstractSpinBox::StepUpEnabled : QAbstractSpinBox::StepDownEnabled;
        const QRect area = style->subControlRect(QStyle::CC_SpinBox, box, control, widget);
        const bool can = enabled && (box->stepEnabled & step);
        if (can && box->activeSubControls == control &&
            (box->state & (QStyle::State_Sunken | QStyle::State_MouseOver))) {
            painter->fillRect(area, tint(box->palette, (box->state & QStyle::State_Sunken) != 0));
        }
        const QColor ink =
            box->palette.color(can ? QPalette::Active : QPalette::Disabled, QPalette::Text);
        if (box->buttonSymbols == QAbstractSpinBox::PlusMinus) {
            const QPointF c = QRectF(area).center();
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);
            painter->setPen(QPen(ink, pen, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(QPointF(c.x() - half, c.y()), QPointF(c.x() + half, c.y()));
            if (up) {
                painter->drawLine(QPointF(c.x(), c.y() - half), QPointF(c.x(), c.y() + half));
            }
            painter->restore();
        } else {
            drawChevron(painter, QRectF(area), up ? Qt::UpArrow : Qt::DownArrow, ink, half, pen);
        }
    }
}

void drawScrollBar(const QStyle *style, const QStyleOptionSlider *bar, QPainter *painter,
                   const QWidget *widget) {
    const QPalette &palette = bar->palette;
    const bool horizontal = bar->orientation == Qt::Horizontal;
    const bool enabled = (bar->state & QStyle::State_Enabled) && bar->maximum > bar->minimum;
    const bool pressed = (bar->state & QStyle::State_Sunken) != 0;
    painter->fillRect(bar->rect, palette.color(QPalette::Window));

    // 两头的按钮：减的一头在左（从右往左的界面在右）或上，加的一头相反。
    const bool rightToLeft = horizontal && bar->direction == Qt::RightToLeft;
    struct Part {
        QStyle::SubControl control;
        Qt::ArrowType direction;
        bool can;
    };
    const Part parts[] = {
        {QStyle::SC_ScrollBarSubLine,
         horizontal ? (rightToLeft ? Qt::RightArrow : Qt::LeftArrow) : Qt::UpArrow,
         bar->sliderValue > bar->minimum},
        {QStyle::SC_ScrollBarAddLine,
         horizontal ? (rightToLeft ? Qt::LeftArrow : Qt::RightArrow) : Qt::DownArrow,
         bar->sliderValue < bar->maximum},
    };
    const qreal pen = glyphPenWidth(bar->fontMetrics);
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); ++i) {
        const Part &part = parts[i];
        const QRect area = style->subControlRect(QStyle::CC_ScrollBar, bar, part.control, widget);
        if (!(bar->subControls & part.control) || area.isEmpty()) {
            continue;
        }
        const bool can = enabled && part.can;
        if (can && (bar->activeSubControls & part.control) &&
            (pressed || (bar->state & QStyle::State_MouseOver))) {
            painter->fillRect(area, palette.color(pressed ? QPalette::Mid : QPalette::Midlight));
        }
        const qreal half = qMax(2.0, qMin(chevronHalfWidth(bar->fontMetrics) * 0.8,
                                          qMin(area.width(), area.height()) * 0.3));
        drawChevron(painter, QRectF(area), part.direction,
                    palette.color(can ? QPalette::Active : QPalette::Disabled, QPalette::Text),
                    half, pen);
    }

    // 滑块：灰色平块，横竖两边各让出一截，不贴边；悬停加深一档，拖动时再深一档。
    if (!enabled || !(bar->subControls & QStyle::SC_ScrollBarSlider)) {
        return;
    }
    QRect slider =
        style->subControlRect(QStyle::CC_ScrollBar, bar, QStyle::SC_ScrollBarSlider, widget);
    const int inset = qMax(2, (horizontal ? slider.height() : slider.width()) / 5);
    slider =
        horizontal ? slider.adjusted(1, inset, -1, -inset) : slider.adjusted(inset, 1, -inset, -1);
    QColor thumb = mixed(palette.color(QPalette::Mid), palette.color(QPalette::Midlight));
    if (bar->activeSubControls & QStyle::SC_ScrollBarSlider) {
        if (pressed) {
            thumb = palette.color(QPalette::Dark);
        } else if (bar->state & QStyle::State_MouseOver) {
            thumb = palette.color(QPalette::Mid);
        }
    }
    painter->fillRect(slider, thumb);
}

void drawProgressGroove(const QStyleOption *option, QPainter *painter) {
    painter->fillRect(option->rect, option->palette.color(QPalette::Base));
    drawDeviceFrame(painter, option->rect, option->palette.color(QPalette::Mid));
}

bool drawProgressContents(const QStyleOptionProgressBar *bar, QPainter *painter) {
    if (bar->minimum == 0 && bar->maximum == 0) {
        return false;
    }
    // 进度块填在边框里面，紧贴一个设备像素的边框。
    const qreal px = 1.0 / qMax(1.0, toDevice(painter).m11());
    const QRectF inner = QRectF(bar->rect).adjusted(px, px, -px, -px);
    const bool vertical = bar->orientation == Qt::Vertical;
    const qint64 total = qMax<qint64>(1, qint64(bar->maximum) - bar->minimum);
    const qint64 done = qBound<qint64>(0, qint64(bar->progress) - bar->minimum, total);
    const qreal filled = (vertical ? inner.height() : inner.width()) * done / total;
    if (filled <= 0.0) {
        return true;
    }
    // 横的从左往右（从右往左的界面反过来），竖的从下往上；invertedAppearance 再反过来。
    bool reverse = vertical || bar->direction == Qt::RightToLeft;
    if (bar->invertedAppearance) {
        reverse = !reverse;
    }
    QRectF block = inner;
    if (vertical) {
        block.setHeight(filled);
        if (reverse) {
            block.moveBottom(inner.bottom());
        }
    } else {
        block.setWidth(filled);
        if (reverse) {
            block.moveRight(inner.right());
        }
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(block, bar->palette.color(QPalette::Highlight));
    painter->restore();
    return true;
}

void drawGroupFrame(const QStyle *style, const QStyleOption *option, QPainter *painter,
                    const QWidget *widget) {
    // 标题占的高同 Fusion：没有标题又不能勾选的只留一点空，其余留一行字高。
    int top = kGroupBoxTopMargin;
    const QGroupBox *group = qobject_cast<const QGroupBox *>(widget);
    if (group == nullptr || group->isCheckable() || !group->title().isEmpty()) {
        top += qMax(style->pixelMetric(QStyle::PM_ExclusiveIndicatorHeight, option, widget),
                    option->fontMetrics.height());
    }
    const QRect frame = option->rect.adjusted(0, top, 0, 0);
    const QColor line = option->palette.color(QPalette::Mid);
    const QStyleOptionFrame *flat = qstyleoption_cast<const QStyleOptionFrame *>(option);
    if (flat != nullptr && (flat->features & QStyleOptionFrame::Flat)) {
        drawDeviceFrame(painter, QRect(frame.left(), frame.top(), frame.width(), 1), line);
        return;
    }
    drawDeviceFrame(painter, frame, line);
}

void drawTipPanel(const QStyleOption *option, QPainter *painter) {
    painter->fillRect(option->rect, option->palette.color(QPalette::ToolTipBase));
    drawDeviceFrame(painter, option->rect, option->palette.color(QPalette::Dark));
}

void drawSplitterHandle(const QStyleOption *option, QPainter *painter) {
    const bool enabled = (option->state & QStyle::State_Enabled) != 0;
    if (enabled && (option->state & (QStyle::State_MouseOver | QStyle::State_Sunken))) {
        painter->fillRect(option->rect,
                          tint(option->palette, (option->state & QStyle::State_Sunken) != 0));
    }
}

}  // namespace ui
}  // namespace arp
