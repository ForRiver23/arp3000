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

QString trNet(const char *text)
{
    return QCoreApplication::translate("arp::symbols::SymbolRenderer", text);
}

/* 一路网络的颜色：正常绿、中断红、数据无效白，没关联暗色（红绿黄白，用户 2026-11-17）。 */
QColor netColor(int state)
{
    switch (state) {
    case NetNormal:
        return ui::SymbolColors::open();
    case NetFault:
        return ui::SymbolColors::closed();
    case NetInvalid:
        return ui::SymbolColors::interruptedBlock();
    default:
        break;
    }
    return ui::SymbolColors::netSubText().darker(170);
}

/* 通讯状态：两网都好为正常（绿）；一网断为单网（黄）；两网都断为中断（红）；有一路数据无效为
 * 无效（白）；都没关联为未关联（暗色）。 */
void communication(int a, int b, QString *text, QColor *color)
{
    if (a == NetInvalid || b == NetInvalid) {
        *text = trNet("数据无效");
        *color = ui::SymbolColors::interruptedBlock();
    } else if (a == NetUnknown && b == NetUnknown) {
        *text = trNet("未关联");
        *color = netColor(NetUnknown);
    } else if ((a == NetFault || a == NetUnknown) && (b == NetFault || b == NetUnknown)) {
        *text = trNet("通讯中断");
        *color = ui::SymbolColors::closed();
    } else if (a == NetFault) {
        *text = trNet("A网中断");
        *color = ui::SymbolColors::maintenanceTag();
    } else if (b == NetFault) {
        *text = trNet("B网中断");
        *color = ui::SymbolColors::maintenanceTag();
    } else {
        *text = trNet("正常");
        *color = ui::SymbolColors::open();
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

/* 交换机：扁平的机箱，下沿一排网口，右上两个指示灯。 */
void switchIcon(QPainter *painter, const QRectF &box, const QColor &ink, qreal pen)
{
    const QRectF body(box.left(), box.center().y() - box.height() * 0.24, box.width(),
                      box.height() * 0.48);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(body, pen * 1.5, pen * 1.5);
    const qreal port = body.width() * 0.1;
    for (int i = 0; i < 6; ++i) {
        painter->drawRect(QRectF(body.left() + body.width() * (0.1 + 0.135 * i),
                                 body.bottom() - body.height() * 0.42, port, port * 0.8));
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

/* 一个网口：上宽下窄的插孔，下沿中间一块卡口，插孔按网络状态着色，里面八根针脚；
 * hollow 时（数据无效）只描边不填色。 */
void portIcon(QPainter *painter, const QRectF &box, const QColor &fill, const QColor &ink,
              qreal pen, bool hollow)
{
    const auto at = [&box](qreal fx, qreal fy) {
        return QPointF(box.left() + box.width() * fx, box.top() + box.height() * fy);
    };
    QPolygonF jack;
    jack << at(0.0, 0.0) << at(1.0, 0.0) << at(1.0, 0.72) << at(0.72, 0.72) << at(0.72, 1.0)
         << at(0.28, 1.0) << at(0.28, 0.72) << at(0.0, 0.72);
    // 数据无效：插孔不填色，只描白边、白针脚，白色面积小，不在深蓝面板上刺眼（用户 2026-11-19）。
    painter->setPen(QPen(hollow ? fill : ink, hollow ? pen * 1.6 : pen));
    painter->setBrush(hollow ? ui::SymbolColors::netPanel() : fill);
    painter->drawPolygon(jack);
    painter->setPen(QPen(hollow ? fill : ui::SymbolColors::netPanel(), qMax<qreal>(1.0, pen * 0.7),
                         Qt::SolidLine, Qt::FlatCap));
    for (int i = 0; i < 8; ++i) {
        const qreal fx = 0.14 + 0.72 * i / 7.0;
        painter->drawLine(at(fx, 0.1), at(fx, 0.34));
    }
}

}  // namespace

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
    const QString label = trNet("通讯状态");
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

    // A网、B网两个网口，各带标签。
    const qreal portH = h * 0.20;
    const qreal portW = portH * 1.15;
    const qreal rowTop = rect.bottom() - pad * 1.1 - portH;
    const qreal half = (w - pad * 2.4) / 2.0;
    const QString names[2] = {trNet("A网"), trNet("B网")};
    const int states[2] = {a, b};
    for (int i = 0; i < 2; ++i) {
        const qreal left = rect.left() + pad * 1.2 + half * i;
        const QRectF port(left, rowTop, portW, portH);
        portIcon(painter, port, netColor(states[i]), text, pen * 0.8, states[i] == NetInvalid);
        drawElided(painter, QRectF(port.right() + pad * 0.7, rowTop, half - portW - pad, portH),
                   names[i], bodyFont, text, Qt::AlignLeft);
    }
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
