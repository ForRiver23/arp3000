#include "task_button.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/widgets.h"

#include <QFontMetrics>
#include <QPainter>
#include <QTimerEvent>

namespace arp {
namespace client {

namespace {

const int kBlinkHalfPeriodMs = 500;
const qreal kCornerRadius = 3.0;

int advance(const QFontMetrics &metrics, const QString &text)
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 11, 0)
    return metrics.horizontalAdvance(text);
#else
    return metrics.width(text);
#endif
}

} // namespace

TaskButton::TaskButton(Kind kind, const QString &text, QWidget *parent)
    : QToolButton(parent),
      m_kind(kind),
      m_glyph(Glyph::None),
      m_active(false),
      m_filled(false),
      m_hasLamp(false),
      m_lampBlinking(false),
      m_lampLit(true),
      m_textShown(true)
{
    setText(text);
    setToolButtonStyle(Qt::ToolButtonTextOnly);
    setAutoRaise(true);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover, true);
    setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Expanding);
    if (kind == Kind::Start) {
        QFont bold = font();
        bold.setBold(true);
        setFont(bold);
    }
}

TaskButton::Kind TaskButton::kind() const
{
    return m_kind;
}

void TaskButton::setGlyph(Glyph glyph)
{
    m_glyph = glyph;
    updateGeometry();
    update();
}

void TaskButton::setActive(bool active)
{
    if (m_active != active) {
        m_active = active;
        update();
    }
}

bool TaskButton::isActive() const
{
    return m_active;
}

void TaskButton::setFilled(bool filled)
{
    if (m_filled != filled) {
        m_filled = filled;
        update();
    }
}

bool TaskButton::isFilled() const
{
    return m_filled;
}

void TaskButton::setLamp(const QColor &color, bool blinking)
{
    const bool grew = !m_hasLamp;
    m_hasLamp = true;
    m_lampColor = color;
    if (blinking != m_lampBlinking) {
        m_lampBlinking = blinking;
        m_lampLit = true;
        if (blinking) {
            m_blink.start(kBlinkHalfPeriodMs, this);
        } else {
            m_blink.stop();
        }
    }
    if (grew) {
        updateGeometry();
    }
    update();
}

void TaskButton::clearLamp()
{
    m_hasLamp = false;
    m_lampBlinking = false;
    m_blink.stop();
    updateGeometry();
    update();
}

bool TaskButton::hasLamp() const
{
    return m_hasLamp;
}

bool TaskButton::lampBlinking() const
{
    return m_hasLamp && m_lampBlinking;
}

void TaskButton::setTextShown(bool shown)
{
    if (m_textShown != shown) {
        m_textShown = shown;
        updateGeometry();
        update();
    }
}

bool TaskButton::textShown() const
{
    return m_textShown;
}

int TaskButton::padding() const
{
    return ui::Metrics::gap() * 3;
}

int TaskButton::glyphSize() const
{
    return fontMetrics().height() * 4 / 5;
}

QSize TaskButton::sizeHint() const
{
    const QFontMetrics metrics(font());
    const int gap = ui::Metrics::gap();
    int width = padding() * 2 + (m_textShown ? advance(metrics, text()) : 0);
    int marks = 0;
    if (m_hasLamp) {
        width += ui::StatusLamp::diameterFor(metrics);
        ++marks;
    }
    if (m_glyph != Glyph::None) {
        width += glyphSize();
        ++marks;
    }
    // 图形、灯和文字之间各隔两格；只剩图形或灯时不再留尾部的间隔。
    width += gap * 2 * (m_textShown ? marks : qMax(0, marks - 1));
    if (menu() != nullptr) {
        width += gap * 3;
    }
    return QSize(width, metrics.height() + gap * 3);
}

QSize TaskButton::minimumSizeHint() const
{
    return sizeHint();
}

void TaskButton::paintGlyph(QPainter *painter, const QRectF &box, const QColor &color) const
{
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    const qreal w = box.width();
    const qreal h = box.height();
    switch (m_glyph) {
    case Glyph::Menu: {
        // 2 × 2 的小方块：开始菜单。
        const qreal cell = (w - 2.0) / 2.0;
        painter->setPen(Qt::NoPen);
        painter->setBrush(color);
        for (int row = 0; row < 2; ++row) {
            for (int column = 0; column < 2; ++column) {
                painter->drawRoundedRect(QRectF(box.left() + column * (cell + 2.0), box.top() + row * (cell + 2.0),
                                                cell, cell),
                                         1.0, 1.0);
            }
        }
        break;
    }
    case Glyph::Diagram: {
        // 一段母线、一条馈线和一个断路器：主接线图。
        painter->setPen(QPen(color, 2.0, Qt::SolidLine, Qt::FlatCap));
        const qreal busY = box.top() + h * 0.2;
        painter->drawLine(QPointF(box.left(), busY), QPointF(box.right(), busY));
        painter->setPen(QPen(color, 1.4));
        const qreal x = box.center().x();
        painter->drawLine(QPointF(x, busY), QPointF(x, box.bottom()));
        painter->setPen(Qt::NoPen);
        painter->setBrush(color);
        painter->drawRect(QRectF(x - w * 0.14, box.top() + h * 0.42, w * 0.28, h * 0.34));
        break;
    }
    case Glyph::Table: {
        // 表格：实时数据。
        painter->setPen(QPen(color, 1.2));
        painter->setBrush(Qt::NoBrush);
        const QRectF frame = box.adjusted(0.6, 1.2, -0.6, -1.2);
        painter->drawRoundedRect(frame, 1.0, 1.0);
        const qreal third = frame.height() / 3.0;
        painter->drawLine(QPointF(frame.left(), frame.top() + third), QPointF(frame.right(), frame.top() + third));
        painter->drawLine(QPointF(frame.left(), frame.top() + third * 2.0),
                          QPointF(frame.right(), frame.top() + third * 2.0));
        painter->drawLine(QPointF(frame.left() + frame.width() * 0.38, frame.top()),
                          QPointF(frame.left() + frame.width() * 0.38, frame.bottom()));
        break;
    }
    case Glyph::None:
        break;
    }
    painter->restore();
}

void TaskButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const int gap = ui::Metrics::gap();
    const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool hover = isEnabled() && underMouse();
    const bool down = isDown();

    QColor fillColor;
    if (m_kind == Kind::Start) {
        fillColor = ui::Palette::accent();
    } else if (m_filled) {
        fillColor = palette().color(QPalette::Button);
    } else if (down || hover || m_active) {
        fillColor = ui::Palette::button();
    }
    if (fillColor.isValid()) {
        if (down) {
            fillColor = fillColor.darker(115);
        } else if (hover) {
            fillColor = fillColor.lighter(118);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(fillColor);
        painter.drawRoundedRect(frame, kCornerRadius, kCornerRadius);
    }
    if (hasFocus() && focusPolicy() != Qt::NoFocus) {
        painter.setPen(QPen(ui::Palette::accentBright(), 1.0));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(frame.adjusted(1, 1, -1, -1), kCornerRadius, kCornerRadius);
    }
    if (m_kind == Kind::Window && m_active) {
        // 打开的窗口：底边一条强调色指示线，与 Windows 任务栏的习惯一致。
        const qreal inset = gap * 2.0;
        painter.setPen(Qt::NoPen);
        painter.setBrush(ui::Palette::accentBright());
        painter.drawRoundedRect(QRectF(frame.left() + inset, frame.bottom() - 2.5, frame.width() - inset * 2.0, 2.5),
                                1.0, 1.0);
    }

    const QColor ink = isEnabled() ? palette().color(QPalette::ButtonText)
                                   : palette().color(QPalette::Disabled, QPalette::ButtonText);
    const QFontMetrics metrics(font());
    qreal x = padding();
    const qreal middle = height() / 2.0;
    if (m_hasLamp) {
        const int diameter = ui::StatusLamp::diameterFor(metrics);
        ui::StatusLamp::paintLamp(&painter, QRectF(x, middle - diameter / 2.0, diameter, diameter), m_lampColor,
                                  !m_lampBlinking || m_lampLit);
        x += diameter + gap * 2;
    }
    if (m_glyph != Glyph::None) {
        const int size = glyphSize();
        const QColor glyphInk = m_kind == Kind::Start ? ink : (m_active ? ui::Palette::accentBright() : ink);
        paintGlyph(&painter, QRectF(x, middle - size / 2.0, size, size), glyphInk);
        x += size + gap * 2;
    }
    if (m_textShown) {
        painter.setPen(ink);
        painter.setFont(font());
        const QRectF textBox(x, 0, width() - x - padding(), height());
        painter.drawText(textBox, Qt::AlignLeft | Qt::AlignVCenter, text());
    }
    if (menu() != nullptr) {
        // 菜单向上弹出：右侧一个朝上的小三角。
        const qreal size = gap * 1.5;
        const qreal right = width() - padding() + gap * 1.5;
        QPolygonF arrow;
        arrow << QPointF(right - size, middle + size / 2.0) << QPointF(right, middle + size / 2.0)
              << QPointF(right - size / 2.0, middle - size / 2.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        painter.drawPolygon(arrow);
    }
}

void TaskButton::timerEvent(QTimerEvent *event)
{
    if (event->timerId() != m_blink.timerId()) {
        QToolButton::timerEvent(event);
        return;
    }
    m_lampLit = !m_lampLit;
    update();
}

} // namespace client
} // namespace arp
