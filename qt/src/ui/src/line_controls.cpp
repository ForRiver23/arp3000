#include "line_controls.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "line_glyphs.h"

#include <QAbstractSpinBox>
#include <QFontMetrics>
#include <QGroupBox>
#include <QMainWindow>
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

    // 滑块：中性灰圆角胶囊，横竖两边各让出一截，不贴边；悬停加深一档，拖动时再深一档。
    if (!enabled || !(bar->subControls & QStyle::SC_ScrollBarSlider)) {
        return;
    }
    QRect slider =
        style->subControlRect(QStyle::CC_ScrollBar, bar, QStyle::SC_ScrollBarSlider, widget);
    const int inset = qMax(2, (horizontal ? slider.height() : slider.width()) / 4);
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
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(thumb);
    const qreal radius = qMin(slider.width(), slider.height()) / 2.0;
    painter->drawRoundedRect(QRectF(slider), radius, radius);
    painter->restore();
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
    const QPalette &palette = option->palette;
    const QColor line = palette.color(QPalette::Mid);
    const QStyleOptionFrame *flat = qstyleoption_cast<const QStyleOptionFrame *>(option);
    if (flat != nullptr && (flat->features & QStyleOptionFrame::Flat)) {
        drawDeviceFrame(painter, QRect(frame.left(), frame.top(), frame.width(), 1), line);
        return;
    }
    if (Palette::isPaper(palette)) {
        const bool nested =
            widget != nullptr && qobject_cast<const QGroupBox *>(widget->parentWidget()) != nullptr;
        const QColor fill = nested ? palette.color(QPalette::Button) : palette.color(QPalette::Base);
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        QPen pen(line, 1.0);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(frame).adjusted(0.5, 0.5, -0.5, -0.5), 4.0, 4.0);
        painter->restore();
        return;
    }
    drawDeviceFrame(painter, frame, line);
}

void drawTipPanel(const QStyleOption *option, QPainter *painter) {
    const QPalette &palette = option->palette;
    painter->fillRect(option->rect, palette.color(QPalette::ToolTipBase));
    const QColor border = Palette::isPaper(palette)
                              ? mixed(palette.color(QPalette::Mid), palette.color(QPalette::Dark))
                              : palette.color(QPalette::Dark);
    drawDeviceFrame(painter, option->rect, border);
}

void drawSplitterHandle(const QStyleOption *option, QPainter *painter) {
    const bool enabled = (option->state & QStyle::State_Enabled) != 0;
    if (enabled && (option->state & (QStyle::State_MouseOver | QStyle::State_Sunken))) {
        painter->fillRect(option->rect,
                          tint(option->palette, (option->state & QStyle::State_Sunken) != 0));
    }
}

namespace {

QColor accentLineColor(const QPalette &palette) {
    return Palette::isPaper(palette) ? Palette::classicSelection()
                                     : palette.color(QPalette::Highlight);
}

bool isCustomButtonColor(const QColor &color) {
    const QPalette paper = Palette::paperPalette();
    return color != paper.color(QPalette::Button) && color != paper.color(QPalette::Window) &&
           color != paper.color(QPalette::Base);
}

}  // namespace

void drawLineEditPanel(const QStyleOption *option, QPainter *painter) {
    const QPalette &palette = option->palette;
    const bool enabled = (option->state & QStyle::State_Enabled) != 0;
    const bool focused = enabled && (option->state & QStyle::State_HasFocus) != 0;
    const bool hover = enabled && (option->state & QStyle::State_MouseOver) != 0;
    const QStyleOptionFrame *frame = qstyleoption_cast<const QStyleOptionFrame *>(option);
    const int lineWidth = frame != nullptr ? frame->lineWidth : 1;
    const QColor fill = palette.color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::Base);
    if (lineWidth <= 0) {
        painter->fillRect(option->rect, fill);
        return;
    }
    QColor border = palette.color(QPalette::Mid);
    if (focused) {
        border = accentLineColor(palette);
    } else if (hover) {
        border = palette.color(QPalette::Dark);
    } else if (!enabled) {
        border = mixed(palette.color(QPalette::Mid), palette.color(QPalette::Midlight));
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen pen(border, focused ? 1.5 : 1.0);
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(fill);
    const qreal inset = focused ? 0.75 : 0.5;
    painter->drawRoundedRect(QRectF(option->rect).adjusted(inset, inset, -inset, -inset), 3.0, 3.0);
    painter->restore();
}

void drawPushButtonBevel(const QStyleOptionButton *btn, QPainter *painter, const QWidget *widget) {
    const QPalette &palette = btn->palette;
    const bool enabled = (btn->state & QStyle::State_Enabled) != 0;
    const bool sunken = (btn->state & QStyle::State_Sunken) != 0;
    const bool checked = (btn->state & QStyle::State_On) != 0;
    const bool hover = enabled && (btn->state & QStyle::State_MouseOver) != 0;
    const bool focused = enabled && (btn->state & QStyle::State_HasFocus) != 0;
    const bool flat = (btn->features & QStyleOptionButton::Flat) != 0;
    if (flat && !hover && !sunken && !checked) {
        return;
    }
    const bool paper = Palette::isPaper(palette);
    const QColor btnColor =
        palette.color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::Button);
    const QColor accent = accentLineColor(palette);
    const bool custom = paper && isCustomButtonColor(btnColor);
    const bool isPrimary =
        paper && enabled && !custom &&
        ((btn->features & QStyleOptionButton::DefaultButton) != 0 ||
         (widget != nullptr && widget->font().bold() && btnColor == palette.color(QPalette::Base)));

    QColor fill = btnColor;
    QColor border = palette.color(QPalette::Mid);
    qreal borderWidth = 1.0;

    if (custom) {
        if (sunken) {
            fill = btnColor.darker(108);
        } else if (hover) {
            fill = btnColor.lighter(104);
        }
        border = focused ? accent : palette.color(QPalette::Dark);
    } else if (paper) {
        if (!enabled) {
            fill = palette.color(QPalette::Window);
            border = mixed(palette.color(QPalette::Mid), palette.color(QPalette::Midlight));
        } else if (isPrimary) {
            fill = sunken ? QColor(218, 234, 251)
                          : (hover ? QColor(238, 245, 253) : palette.color(QPalette::Base));
            border = accent;
            borderWidth = 1.5;
        } else if (sunken || checked) {
            fill = QColor(224, 236, 250);
            border = accent;
        } else if (hover) {
            fill = QColor(240, 245, 252);
            border = mixed(accent, palette.color(QPalette::Mid));
        } else {
            fill = palette.color(QPalette::Base);
            border = focused ? accent : QColor(196, 204, 216);
            borderWidth = focused ? 1.5 : 1.0;
        }
    } else {
        if (!enabled) {
            fill = palette.color(QPalette::Disabled, QPalette::Button);
            border = palette.color(QPalette::Mid);
        } else if (sunken || checked) {
            fill = btnColor.darker(115);
            border = accent;
        } else if (hover) {
            fill = btnColor.lighter(112);
            border = focused ? accent : palette.color(QPalette::Light);
        } else {
            border = focused ? accent : palette.color(QPalette::Mid);
        }
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen pen(border, borderWidth);
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(fill);
    const qreal inset = borderWidth > 1.0 ? 0.75 : 0.5;
    painter->drawRoundedRect(QRectF(btn->rect).adjusted(inset, inset, -inset, -inset), 3.0, 3.0);
    painter->restore();
}

void drawToolButtonPanel(const QStyleOption *option, QPainter *painter, const QWidget *widget) {
    const QPalette &palette = option->palette;
    const bool enabled = (option->state & QStyle::State_Enabled) != 0;
    const bool sunken = (option->state & QStyle::State_Sunken) != 0;
    const bool checked = (option->state & QStyle::State_On) != 0;
    const bool hover = enabled && (option->state & QStyle::State_MouseOver) != 0;
    const bool autoRaise = (option->state & QStyle::State_AutoRaise) != 0;
    const bool paper = Palette::isPaper(palette);
    const QColor btnColor =
        palette.color(enabled ? QPalette::Active : QPalette::Disabled, QPalette::Button);
    const bool custom = paper && isCustomButtonColor(btnColor);
    const QColor accent = accentLineColor(palette);

    QColor fill;
    QColor border;
    if (custom) {
        fill = sunken ? btnColor.darker(106) : btnColor;
        border = palette.color(QPalette::ButtonText);
        border.setAlpha(110);
    } else if (sunken || checked) {
        fill = paper ? QColor(220, 235, 251) : tint(palette, true);
        border = accent;
        if (!checked) {
            border.setAlpha(170);
        }
    } else if (hover) {
        fill = paper ? QColor(232, 240, 250) : tint(palette, false);
        border = paper ? QColor(181, 203, 228) : palette.color(QPalette::Mid);
    } else if (!autoRaise) {
        fill = paper ? (enabled ? palette.color(QPalette::Base) : palette.color(QPalette::Window))
                     : btnColor;
        border = paper ? (enabled ? QColor(196, 204, 216) : palette.color(QPalette::Midlight))
                       : palette.color(QPalette::Mid);
    } else {
        return;
    }

    painter->save();
    // 带状态底色且开了 autoFillBackground 的按钮（如任务栏告警灯），先用父底色盖掉直角外溢再画圆角胶囊。
    if (custom && widget != nullptr && widget->autoFillBackground() &&
        widget->parentWidget() != nullptr) {
        painter->fillRect(option->rect, widget->parentWidget()->palette().color(QPalette::Window));
    }
    painter->setRenderHint(QPainter::Antialiasing, true);
    QPen pen(border, 1.0);
    pen.setCosmetic(true);
    painter->setPen(pen);
    painter->setBrush(fill);
    painter->drawRoundedRect(QRectF(option->rect).adjusted(0.5, 0.5, -0.5, -0.5), 3.0, 3.0);
    painter->restore();
}

void drawTableCorner(const QStyleOption *option, QPainter *painter) {
    const QPalette &palette = option->palette;
    const bool paper = Palette::isPaper(palette);
    const QRect r = option->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(r, paper ? QColor(238, 242, 247) : palette.color(QPalette::Button));
    painter->setPen(palette.color(QPalette::Mid));
    painter->drawLine(r.bottomLeft(), r.bottomRight());
    painter->drawLine(r.topRight(), r.bottomRight());
    painter->restore();
}

void drawHeaderSection(const QStyleOptionHeader *header, QPainter *painter) {
    const QPalette &palette = header->palette;
    const bool paper = Palette::isPaper(palette);
    const bool enabled = (header->state & QStyle::State_Enabled) != 0;
    const bool hover = enabled && (header->state & QStyle::State_MouseOver) != 0;
    const bool sunken = enabled && (header->state & QStyle::State_Sunken) != 0;
    const bool horizontal = header->orientation == Qt::Horizontal;

    QColor fill = paper ? QColor(238, 242, 247) : palette.color(QPalette::Button);
    if (sunken) {
        fill = paper ? QColor(222, 232, 244) : palette.color(QPalette::Midlight);
    } else if (hover) {
        fill = paper ? QColor(230, 237, 246) : palette.color(QPalette::Midlight);
    }
    const QRect r = header->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(r, fill);
    const QColor bottomLine = palette.color(QPalette::Mid);
    const QColor splitLine = paper ? QColor(218, 224, 233) : palette.color(QPalette::Mid);
    if (horizontal) {
        painter->setPen(bottomLine);
        painter->drawLine(r.bottomLeft(), r.bottomRight());
        painter->setPen(splitLine);
        painter->drawLine(r.right(), r.top() + 3, r.right(), r.bottom() - 3);
        if (sunken) {
            painter->fillRect(QRect(r.left(), r.bottom() - 1, r.width(), 2),
                              accentLineColor(palette));
        }
    } else {
        painter->setPen(bottomLine);
        painter->drawLine(r.topRight(), r.bottomRight());
        painter->setPen(splitLine);
        painter->drawLine(r.left() + 3, r.bottom(), r.right() - 3, r.bottom());
    }
    painter->restore();
}

void drawFramePanel(const QStyleOption *option, QPainter *painter) {
    if (option->rect.width() <= 2 || option->rect.height() <= 2) {
        return;
    }
    drawDeviceFrame(painter, option->rect, option->palette.color(QPalette::Mid));
}

void drawMenuPanel(const QStyleOption *option, QPainter *painter) {
    const QPalette &palette = option->palette;
    const QColor fill = Palette::isPaper(palette) ? palette.color(QPalette::Base)
                                                  : palette.color(QPalette::Window);
    painter->fillRect(option->rect, fill);
    const QColor border = Palette::isPaper(palette)
                              ? mixed(palette.color(QPalette::Mid), palette.color(QPalette::Dark))
                              : palette.color(QPalette::Mid);
    drawDeviceFrame(painter, option->rect, border);
}

void drawMenuSeparator(const QStyleOptionMenuItem *item, QPainter *painter) {
    const QRect r = item->rect;
    const int y = r.center().y();
    const int inset = Metrics::gap() * 2;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    const QColor line = Palette::isPaper(item->palette)
                            ? mixed(item->palette.color(QPalette::Mid),
                                    item->palette.color(QPalette::Midlight))
                            : item->palette.color(QPalette::Mid);
    painter->setPen(line);
    painter->drawLine(r.left() + inset, y, r.right() - inset, y);
    painter->restore();
}

void drawMenuBarPanel(const QStyleOption *option, QPainter *painter) {
    const QRect r = option->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(r, option->palette.color(QPalette::Window));
    painter->setPen(option->palette.color(QPalette::Mid));
    painter->drawLine(r.bottomLeft(), r.bottomRight());
    painter->restore();
}

void drawMenuBarItem(const QStyle *style, const QStyleOptionMenuItem *item, QPainter *painter) {
    const QRect r = item->rect;
    const QPalette &palette = item->palette;
    const bool enabled = (item->state & QStyle::State_Enabled) != 0;
    const bool selected = enabled && (item->state & QStyle::State_Selected) != 0;
    const bool sunken = enabled && (item->state & QStyle::State_Sunken) != 0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(r, palette.color(QPalette::Window));
    painter->setPen(palette.color(QPalette::Mid));
    painter->drawLine(r.bottomLeft(), r.bottomRight());
    if (selected || sunken) {
        painter->setRenderHint(QPainter::Antialiasing, true);
        const bool paper = Palette::isPaper(palette);
        const QColor fill =
            paper ? (sunken ? QColor(220, 235, 251) : QColor(232, 240, 250)) : tint(palette, sunken);
        const QColor border = paper ? QColor(181, 203, 228) : palette.color(QPalette::Mid);
        QPen pen(border, 1.0);
        pen.setCosmetic(true);
        painter->setPen(pen);
        painter->setBrush(fill);
        painter->drawRoundedRect(QRectF(r).adjusted(2.5, 2.5, -2.5, -3.5), 3.0, 3.0);
    }
    const int flags = Qt::AlignCenter | Qt::TextShowMnemonic | Qt::TextDontClip | Qt::TextSingleLine;
    style->drawItemText(painter, r, flags, palette, enabled, item->text, QPalette::ButtonText);
    painter->restore();
}

void drawToolBarPanel(const QStyleOption *option, QPainter *painter, const QWidget *widget) {
    const QRect r = option->rect;
    const bool mainWindowBar =
        widget != nullptr && qobject_cast<const QMainWindow *>(widget->parentWidget()) != nullptr;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(r, option->palette.color(QPalette::Window));
    // 只有挂在 QMainWindow 上的通栏工具条才画底边分隔线；嵌入任务栏或局部顶栏的工具条不留截断细线。
    if (mainWindowBar) {
        painter->setPen(option->palette.color(QPalette::Mid));
        if (option->state & QStyle::State_Horizontal) {
            painter->drawLine(r.bottomLeft(), r.bottomRight());
        } else {
            painter->drawLine(r.topRight(), r.bottomRight());
        }
    }
    painter->restore();
}

void drawToolBarSeparator(const QStyleOption *option, QPainter *painter) {
    const QRect r = option->rect;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(option->palette.color(QPalette::Mid));
    if (option->state & QStyle::State_Horizontal) {
        const int x = r.center().x();
        painter->drawLine(x, r.top() + 5, x, r.bottom() - 5);
    } else {
        const int y = r.center().y();
        painter->drawLine(r.left() + 5, y, r.right() - 5, y);
    }
    painter->restore();
}

void drawDockTitle(const QStyle *style, const QStyleOptionDockWidget *dock, QPainter *painter,
                   const QWidget *widget) {
    const QRect r = dock->rect;
    const QPalette &palette = dock->palette;
    const bool paper = Palette::isPaper(palette);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->fillRect(r, paper ? QColor(235, 240, 246) : palette.color(QPalette::Midlight));
    painter->setPen(palette.color(QPalette::Mid));
    painter->drawLine(r.bottomLeft(), r.bottomRight());

    const int gap = Metrics::gap();
    int rightLimit = r.right() - gap;
    if (dock->closable) {
        const QRect closeRect = style->subElementRect(QStyle::SE_DockWidgetCloseButton, dock, widget);
        if (closeRect.isValid()) {
            rightLimit = qMin(rightLimit, closeRect.left() - gap);
        }
    }
    if (dock->floatable) {
        const QRect floatRect = style->subElementRect(QStyle::SE_DockWidgetFloatButton, dock, widget);
        if (floatRect.isValid()) {
            rightLimit = qMin(rightLimit, floatRect.left() - gap);
        }
    }
    QFont font = painter->font();
    font.setBold(true);
    painter->setFont(font);
    const QRect textRect(r.left() + gap * 2, r.top(), qMax(0, rightLimit - (r.left() + gap * 2)),
                         r.height());
    const QString shown =
        QFontMetrics(font).elidedText(dock->title, Qt::ElideRight, textRect.width());
    style->drawItemText(painter, textRect, Qt::AlignLeft | Qt::AlignVCenter, palette,
                        (dock->state & QStyle::State_Enabled) != 0, shown, QPalette::WindowText);
    painter->restore();
}

}  // namespace ui
}  // namespace arp
