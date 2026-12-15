#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QPolygonF>

namespace arp {
namespace symbols {
namespace detail {

namespace {

/* 没关联的暗色：网口的壳、双网元件「未关联」的状态灯和字。 */
QColor unlinkedColor()
{
    return ui::SymbolColors::netSubText().darker(170);
}

/* 网口壳的颜色，各处网口只从这里取。 */
QColor portColor(PortState state)
{
    switch (state) {
    case PortState::Up:
        return ui::SymbolColors::mark(ui::MarkTone::JackOk);
    case PortState::Down:
        return ui::SymbolColors::mark(ui::MarkTone::JackBroken);
    case PortState::Invalid:
        return ui::SymbolColors::mark(ui::MarkTone::CommBreakAccent);
    case PortState::Indeterminate:
        return ui::SymbolColors::indeterminate();
    case PortState::Maintenance:
        return ui::SymbolColors::maintenanceTag();
    case PortState::Unlinked:
        break;
    }
    return unlinkedColor();
}

/* 双网元件一路网络的状态（look.netStates）对应的网口状态。 */
PortState portStateOf(int netState)
{
    switch (netState) {
    case NetNormal:
        return PortState::Up;
    case NetFault:
        return PortState::Down;
    case NetInvalid:
        return PortState::Invalid;
    default:
        break;
    }
    return PortState::Unlinked;
}

/* 通讯状态：两网都好为正常（绿）；一网断为单网（黄）；两网都断为中断（红）；有一路数据无效为
 * 无效（白）；都没关联为未关联（暗色）（红绿黄白，用户 2026-11-17）。绿、红、白与网络状态牌的
 * 边和字同色。 */
void communication(int a, int b, QString *text, QColor *color)
{
    if (a == NetInvalid || b == NetInvalid) {
        *text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "数据无效");
        *color = ui::SymbolColors::mark(ui::MarkTone::CommBreakAccent);
    } else if (a == NetUnknown && b == NetUnknown) {
        *text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "未关联");
        *color = unlinkedColor();
    } else if ((a == NetFault || a == NetUnknown) && (b == NetFault || b == NetUnknown)) {
        *text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "通讯中断");
        *color = ui::SymbolColors::mark(ui::MarkTone::AlarmBright);
    } else if (a == NetFault) {
        *text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "A网中断");
        *color = ui::SymbolColors::maintenanceTag();
    } else if (b == NetFault) {
        *text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "B网中断");
        *color = ui::SymbolColors::maintenanceTag();
    } else {
        *text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "正常");
        *color = ui::SymbolColors::mark(ui::MarkTone::NetOk);
    }
}

void drawElided(QPainter *painter, const QRectF &box, const QString &text, const QFont &font,
                const QColor &color, Qt::Alignment align)
{
    if (text.isEmpty() || box.width() <= 0.0) {
        return;
    }
    painter->setFont(font);
    painter->setPen(color);
    const QFontMetricsF metrics(font);
    painter->drawText(box, int(align | Qt::AlignVCenter),
                      metrics.elidedText(text, Qt::ElideRight, box.width()));
}

/* 面板内长名称优先轻微缩字以完整展示，缩到 minPixel 仍放不下才末尾省略。 */
void drawFittedElided(QPainter *painter, const QRectF &box, const QString &text, const QFont &base,
                      int minPixel, const QColor &color, Qt::Alignment align)
{
    if (text.isEmpty() || box.width() <= 0.0) {
        return;
    }
    QFont font = base;
    const int startPx = qMax(minPixel, font.pixelSize());
    for (int px = startPx; px >= minPixel; --px) {
        font.setPixelSize(px);
        if (QFontMetricsF(font).horizontalAdvance(text) <= box.width() + 0.5) {
            break;
        }
    }
    drawElided(painter, box, text, font, color, align);
}

/* 装置：竖放的机箱，左上一排指示灯，下面两道插槽。 */
void deviceIcon(QPainter *painter, const QRectF &box, const QColor &ink, qreal pen)
{
    const QRectF body = box.adjusted(box.width() * 0.12, box.height() * 0.06, -box.width() * 0.12,
                                     -box.height() * 0.06);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(body, pen * 1.5, pen * 1.5);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ui::SymbolColors::open());
    const qreal dot = body.width() * 0.12;
    for (int i = 0; i < 3; ++i) {
        painter->drawEllipse(QRectF(body.left() + body.width() * (0.16 + 0.22 * i),
                                    body.top() + body.height() * 0.14, dot, dot));
    }
    painter->setPen(QPen(ink, pen));
    for (int i = 0; i < 2; ++i) {
        const qreal y = body.top() + body.height() * (0.52 + 0.2 * i);
        painter->drawLine(QPointF(body.left() + body.width() * 0.16, y),
                          QPointF(body.right() - body.width() * 0.16, y));
    }
}

/* 网口插孔的轮廓：上宽下窄，下沿中间是卡口；占满 box 的大半，四周只留一圈窄边。 */
QPolygonF jackShape(const QRectF &box)
{
    const auto at = [&box](qreal fx, qreal fy) {
        return QPointF(box.left() + box.width() * fx, box.top() + box.height() * fy);
    };
    QPolygonF jack;
    jack << at(0.1, 0.12) << at(0.9, 0.12) << at(0.9, 0.62) << at(0.7, 0.62) << at(0.7, 0.88)
         << at(0.3, 0.88) << at(0.3, 0.62) << at(0.1, 0.62);
    return jack;
}

/* 交换机：扁平的机箱，下沿一排网口（插孔同 paintRjPort 的形状），右上两个指示灯。 */
void switchIcon(QPainter *painter, const QRectF &box, const QColor &ink, qreal pen)
{
    const QRectF body(box.left(), box.center().y() - box.height() * 0.24, box.width(),
                      box.height() * 0.48);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(body, pen * 1.5, pen * 1.5);
    const qreal port = body.width() * 0.12;
    painter->setPen(QPen(ink, qMax<qreal>(1.0, pen * 0.6)));
    for (int i = 0; i < 6; ++i) {
        painter->drawPolygon(jackShape(QRectF(body.left() + body.width() * (0.08 + 0.135 * i),
                                              body.bottom() - body.height() * 0.46, port, port)));
    }
    painter->setPen(Qt::NoPen);
    painter->setBrush(ui::SymbolColors::open());
    const qreal dot = body.height() * 0.16;
    painter->drawEllipse(
        QRectF(body.right() - body.width() * 0.26, body.top() + body.height() * 0.16, dot, dot));
    painter->drawEllipse(
        QRectF(body.right() - body.width() * 0.14, body.top() + body.height() * 0.16, dot, dot));
}

/* 计算机：显示器、屏幕、支架和底座。 */
void computerIcon(QPainter *painter, const QRectF &box, const QColor &ink, qreal pen)
{
    const QRectF screen(box.left(), box.top() + box.height() * 0.06, box.width(),
                        box.height() * 0.62);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(screen, pen * 1.5, pen * 1.5);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ui::SymbolColors::netEdge());
    painter->drawRect(screen.adjusted(screen.width() * 0.1, screen.height() * 0.14,
                                      -screen.width() * 0.1, -screen.height() * 0.14));
    painter->setPen(QPen(ink, pen));
    const qreal cx = box.center().x();
    painter->drawLine(QPointF(cx, screen.bottom()),
                      QPointF(cx, box.bottom() - box.height() * 0.08));
    painter->drawLine(QPointF(cx - box.width() * 0.26, box.bottom() - box.height() * 0.06),
                      QPointF(cx + box.width() * 0.26, box.bottom() - box.height() * 0.06));
}

}  // namespace

void paintRjPort(QPainter *painter, const QRectF &box, PortState state)
{
    const qreal side = qMin(box.width(), box.height());
    if (side < 3.0) {
        return;
    }
    const bool hollow = state == PortState::Invalid;
    const QColor color = portColor(state);
    const QColor cavity = ui::SymbolColors::mark(ui::MarkTone::ShellDark);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    // 壳：正方形的状态色圆角块，边压暗一档，深色面板和白底上都分得出轮廓。
    const qreal edge = qMax<qreal>(1.0, side * 0.05);
    QRectF shell(0.0, 0.0, side - edge, side - edge);
    shell.moveCenter(box.center());
    const auto at = [&shell](qreal fx, qreal fy) {
        return QPointF(shell.left() + shell.width() * fx, shell.top() + shell.height() * fy);
    };
    painter->setPen(QPen(hollow ? color : color.darker(150), edge));
    painter->setBrush(hollow ? cavity : color);
    painter->drawRoundedRect(shell, side * 0.12, side * 0.12);
    // 插孔占满壳的大半，壳只留一圈窄边。
    if (hollow) {
        painter->setPen(QPen(color, edge));
    } else {
        painter->setPen(Qt::NoPen);
    }
    painter->setBrush(cavity);
    painter->drawPolygon(jackShape(shell));
    // 针脚 6 根；只有缩到 14 像素以下才画 4 根，挤不成一片灰。
    const int pins = side >= 14.0 ? 6 : 4;
    painter->setPen(
        QPen(hollow ? color : ui::SymbolColors::brass(), edge, Qt::SolidLine, Qt::FlatCap));
    for (int i = 0; i < pins; ++i) {
        const qreal fx = 0.22 + 0.56 * i / (pins - 1);
        painter->drawLine(at(fx, 0.18), at(fx, 0.38));
    }
    if (state == PortState::Down) {
        painter->setPen(QPen(ui::SymbolColors::mark(ui::MarkTone::LightText),
                             qMax<qreal>(1.4, side * 0.1), Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(at(0.3, 0.26), at(0.7, 0.76));
        painter->drawLine(at(0.7, 0.26), at(0.3, 0.76));
    }
    painter->restore();
}

void paintDualNet(QPainter *painter, SymbolKind kind, const QRectF &rect, const SymbolLook &look)
{
    const qreal h = rect.height();
    const qreal w = rect.width();
    const qreal pad = h * 0.06;
    const qreal pen = qMax<qreal>(1.0, h * 0.018);
    const QColor text = ui::SymbolColors::netText();
    const QColor sub = ui::SymbolColors::netSubText();

    // 藏青圆角面板，上浅下深。
    QLinearGradient shade(rect.topLeft(), rect.bottomLeft());
    shade.setColorAt(0.0, ui::SymbolColors::netPanelTop());
    shade.setColorAt(1.0, ui::SymbolColors::netPanel());
    painter->setPen(QPen(ui::SymbolColors::netEdge(), pen));
    painter->setBrush(shade);
    painter->drawRoundedRect(rect.adjusted(pen / 2.0, pen / 2.0, -pen / 2.0, -pen / 2.0), h * 0.09,
                             h * 0.09);

    // 左上角设备图标，右边名称、型号。图标略收紧，给中文设备名与型号留出充足宽度。
    const QRectF icon(rect.left() + pad * 1.2, rect.top() + pad * 1.1, h * 0.34, h * 0.34);
    if (kind == SymbolKindDualNetSwitch) {
        switchIcon(painter, icon, text, pen);
    } else if (kind == SymbolKindDualNetComputer) {
        computerIcon(painter, icon, text, pen);
    } else {
        deviceIcon(painter, icon, text, pen);
    }
    const qreal textLeft = icon.right() + pad * 1.0;
    const qreal textWidth = rect.right() - pad * 1.2 - textLeft;
    // 从画笔的字体出发：图元样式的字体、字号（设了 fontPointSize 时按 96 DPI 折算，不超出面板高度）、粗体、斜体。
    const int configuredPx =
        look.fontPointSize > 0 ? qRound(look.fontPointSize * 96.0 / 72.0) : 0;
    const int namePx = configuredPx > 0 ? qBound(10, configuredPx, qMax(12, qRound(h * 0.22)))
                                        : qMax(10, qRound(h * 0.145));
    const int subPx = configuredPx > 0 ? qBound(9, qRound(namePx * 0.80), qMax(10, qRound(h * 0.16)))
                                       : qMax(9, qRound(h * 0.115));
    const int bodyPx = configuredPx > 0 ? qBound(9, qRound(namePx * 0.84), qMax(11, qRound(h * 0.17)))
                                        : qMax(10, qRound(h * 0.125));
    QFont nameFont = painter->font();
    nameFont.setPixelSize(namePx);
    nameFont.setBold(true);
    QFont subFont = painter->font();
    subFont.setPixelSize(subPx);
    QFont bodyFont = painter->font();
    bodyFont.setPixelSize(bodyPx);
    QFont statusFont = bodyFont;
    statusFont.setBold(true);
    drawFittedElided(painter, QRectF(textLeft, icon.top(), textWidth, h * 0.20), look.text,
                     nameFont, qMax(8, qRound(h * 0.10)), text, Qt::AlignLeft);
    drawFittedElided(painter, QRectF(textLeft, icon.top() + h * 0.20, textWidth, h * 0.17),
                     look.subText, subFont, qMax(7, qRound(h * 0.085)), sub, Qt::AlignLeft);

    // 通讯状态：标签、状态灯、状态字。
    const int a = look.netStates[0];
    const int b = look.netStates[1];
    QString stateText;
    QColor stateColor;
    communication(a, b, &stateText, &stateColor);
    const QRectF statusRow(rect.left() + pad * 1.2, rect.top() + h * 0.49, w - pad * 2.4, h * 0.18);
    const QString label = QCoreApplication::translate("arp::symbols::SymbolRenderer", "通讯状态");
    const qreal labelWidth = QFontMetricsF(bodyFont).horizontalAdvance(label);
    drawElided(painter,
               QRectF(statusRow.left(), statusRow.top(), labelWidth + 2.0, statusRow.height()),
               label, bodyFont, sub, Qt::AlignLeft);
    const qreal led = statusRow.height() * 0.56;
    const QRectF lamp(statusRow.left() + labelWidth + pad, statusRow.center().y() - led / 2.0, led,
                      led);
    painter->setPen(QPen(text, qMax<qreal>(1.0, pen * 0.6)));
    painter->setBrush(stateColor);
    painter->drawEllipse(lamp);
    drawElided(painter,
               QRectF(lamp.right() + pad * 0.7, statusRow.top(),
                      statusRow.right() - lamp.right() - pad * 0.7, statusRow.height()),
               stateText, statusFont, stateColor, Qt::AlignLeft);

    // A网、B网两个网口（同网络状态的网口画法），各带标签。
    const qreal portSide = h * 0.22;
    const qreal rowTop = rect.bottom() - pad * 1.1 - portSide;
    const qreal half = (w - pad * 2.4) / 2.0;
    const QString names[2] = {
        QCoreApplication::translate("arp::symbols::SymbolRenderer", "A网"),
        QCoreApplication::translate("arp::symbols::SymbolRenderer", "B网")};
    const int states[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
        const qreal left = rect.left() + pad * 1.2 + half * i;
        const QRectF port(left, rowTop, portSide, portSide);
        paintRjPort(painter, port, portStateOf(states[i]));
        drawElided(painter,
                   QRectF(port.right() + pad * 0.7, rowTop, half - portSide - pad, portSide),
                   names[i], bodyFont, text, Qt::AlignLeft);
    }
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
