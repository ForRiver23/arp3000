#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"
#include "seven_segment.h"
#include "symbol_text.h"

#include <QBrush>
#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QString>

namespace arp {
namespace symbols {
namespace detail {

/*
 * 标注型图元（远方就地、网络状态、遥测显示、遥控、遥调）。按实际矩形画，圆不随图元拉伸变椭圆。
 * 远方就地是正方形面板上的圆形旋钮，网络状态是一个网口（用户 2026-11-17），遥测显示是数码管读数，
 * 遥控是面板上合（红）分（绿）两个凸起方键，遥调是数码管设定值窗加升降键。
 */

namespace {

struct MarkColors {
    QColor ink;
    QColor reverse;
    QColor panel;
    QColor bezel;
    bool onDark;
};

MarkColors markColors(bool onDark)
{
    MarkColors colors;
    colors.ink = ui::SymbolColors::ink(onDark);
    colors.reverse = ui::SymbolColors::ink(!onDark);
    colors.panel = ui::SymbolColors::panel(onDark);
    colors.bezel = ui::SymbolColors::bezel(onDark);
    colors.onDark = onDark;
    return colors;
}

// 线宽随图元大小，1 到 2.4 像素。
qreal markWeight(const QRectF &rect)
{
    return qBound<qreal>(1.0, qMin(rect.width(), rect.height()) / 18.0, 2.4);
}

QPen markPen(const QRectF &rect, const QColor &color, qreal scale = 1.0)
{
    QPen pen(color, markWeight(rect) * scale);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    return pen;
}

QRectF square(const QPointF &center, qreal side)
{
    return QRectF(center.x() - side / 2.0, center.y() - side / 2.0, side, side);
}

/* 远方就地：占满面板（默认 108×44）的高对比三段式转换开关（sld-style 第 12 节）。
 * 宽面板显示「远方」+ 圆形旋转指针 + 「就地」；窄/正方形尺寸自动切换为「远」「就」。
 * 合/常态=远方（左亮红白字、红箭头指左）；分=就地（右亮绿黑字、绿箭头指右）；不定=品红竖指。 */
void paintRemoteLocalBadge(QPainter *painter, const QRectF &box, const QString &text,
                           bool active, const QColor &activeBg, const QColor &activeFg,
                           const QColor &activeEdge, bool onDark)
{
    const qreal radius = qMin(box.width(), box.height()) * 0.20;
    const QColor idleBg = onDark ? ui::SymbolColors::mark(ui::MarkTone::IdleBadgeDark) : ui::SymbolColors::mark(ui::MarkTone::IdleBadgePaper);
    const QColor idleFg = onDark ? ui::SymbolColors::mark(ui::MarkTone::IdleTextDark) : ui::SymbolColors::mark(ui::MarkTone::IdleTextPaper);
    const QColor idleEdge = onDark ? ui::SymbolColors::mark(ui::MarkTone::IdleEdgeDark) : ui::SymbolColors::mark(ui::MarkTone::IdleEdgePaper);

    if (active) {
        painter->setPen(QPen(activeEdge, 1.1));
        painter->setBrush(activeBg);
    } else {
        painter->setPen(QPen(idleEdge, 0.8));
        painter->setBrush(idleBg);
    }
    painter->drawRoundedRect(box, radius, radius);

    if (box.width() < 5.0 || box.height() < 5.0) {
        return;
    }
    painter->save();
    QFont font = painter->font();
    font.setBold(active);
    int px = qBound(8, qRound(qMin(box.height() * 0.56, box.width() * 0.60)), 18);
    while (px > 7) {
        font.setPixelSize(px);
        const QFontMetrics fm(font);
        if (fm.horizontalAdvance(text) <= box.width() - 2.0 && fm.height() <= box.height() + 2.0) {
            break;
        }
        --px;
    }
    font.setPixelSize(px);
    painter->setFont(font);
    painter->setPen(active ? activeFg : idleFg);
    painter->drawText(box, Qt::AlignCenter, text);
    painter->restore();
}

void paintRemoteLocalKnob(QPainter *painter, const QPointF &center, qreal diameter, qreal angleDeg,
                          const QColor &accent, bool onDark)
{
    const QRectF dial = square(center, diameter);
    const QColor dialBg = onDark ? ui::SymbolColors::mark(ui::MarkTone::DialFaceDark) : ui::SymbolColors::mark(ui::MarkTone::DialFacePaper);
    painter->setPen(QPen(accent, qMax<qreal>(1.6, diameter * 0.09)));
    painter->setBrush(dialBg);
    painter->drawEllipse(dial);

    painter->save();
    painter->translate(center);
    painter->rotate(angleDeg);
    const qreal r = diameter * 0.5;
    // 高对比实心指针：尖头直指当前位，尾端留短柄与中心圆轴。
    QPolygonF pointer;
    pointer << QPointF(0.0, -r * 0.80)
            << QPointF(r * 0.38, -r * 0.12)
            << QPointF(r * 0.16, -r * 0.12)
            << QPointF(r * 0.16, r * 0.56)
            << QPointF(-r * 0.16, r * 0.56)
            << QPointF(-r * 0.16, -r * 0.12)
            << QPointF(-r * 0.38, -r * 0.12);
    painter->setPen(Qt::NoPen);
    painter->setBrush(accent);
    painter->drawPolygon(pointer);
    painter->setBrush(dialBg);
    painter->drawEllipse(QPointF(0.0, 0.0), r * 0.12, r * 0.12);
    painter->restore();
}

void paintRemoteLocal(QPainter *painter, const QRectF &rect, const MarkColors &c, SymbolState state)
{
    const bool isLocal = state == SymbolState::Open;
    const bool isIndet = state == SymbolState::Indeterminate;
    const bool isCommBreak = state == SymbolState::CommBreak;
    const bool isMaint = state == SymbolState::Maintenance;
    const bool isRemote = !isLocal && !isIndet && !isCommBreak && !isMaint;

    const QColor remoteFill = ui::SymbolColors::mark(ui::MarkTone::AlarmFill);
    const QColor remoteBright = ui::SymbolColors::mark(ui::MarkTone::AlarmBright);
    const QColor localFill = ui::SymbolColors::mark(ui::MarkTone::RunFill);
    const QColor localBright = ui::SymbolColors::mark(ui::MarkTone::RunBright);
    const QColor indetColor = ui::SymbolColors::indeterminate();
    const QColor stateAccent = isCommBreak ? ui::SymbolColors::mark(ui::MarkTone::CommBreakAccent)
                                           : (isMaint ? ui::SymbolColors::maintenanceTag()
                                                      : (isLocal ? localBright
                                                                 : (isIndet ? indetColor : remoteBright)));

    const qreal border = qBound<qreal>(1.5, qMin(rect.width(), rect.height()) * 0.05, 2.5);
    const QRectF plate = rect.adjusted(border * 0.5, border * 0.5, -border * 0.5, -border * 0.5);
    const qreal radius = qMin(plate.width(), plate.height()) * 0.16;
    const QColor plateBg = isCommBreak ? ui::SymbolColors::mark(ui::MarkTone::PlateCommBreak)
                                       : (isMaint ? ui::SymbolColors::mark(ui::MarkTone::PlateMaintenance)
                                                  : (c.onDark ? ui::SymbolColors::mark(ui::MarkTone::PlateDark)
                                                              : ui::SymbolColors::mark(ui::MarkTone::PlatePaper)));
    painter->setPen(QPen(stateAccent, border));
    painter->setBrush(plateBg);
    painter->drawRoundedRect(plate, radius, radius);

    const qreal pad = qMax<qreal>(2.0, qMin(plate.width(), plate.height()) * 0.08);
    const QRectF inner = plate.adjusted(pad, pad, -pad, -pad);
    const qreal gap = qMax<qreal>(2.0, inner.width() * 0.03);
    const bool wideWords = inner.width() >= 76.0 && inner.width() >= inner.height() * 1.75;
    const QString leftText = wideWords ? QString::fromUtf8("远方") : QString::fromUtf8("远");
    const QString rightText = wideWords ? QString::fromUtf8("就地") : QString::fromUtf8("就");

    if (plate.width() >= plate.height() * 1.15) {
        // 横向宽面板（默认 108×44）：左「远方」块 + 中旋转指针 + 右「就地」块。
        const qreal badgeW = wideWords ? inner.width() * 0.34
                                       : qMax<qreal>(inner.width() * 0.30, inner.height() * 0.56);
        const qreal centerW = inner.width() - badgeW * 2.0 - gap * 2.0;
        const qreal dialD = qMax<qreal>(8.0, qMin(inner.height() * 0.92, centerW));
        const QRectF leftBox(inner.left(), inner.top(), badgeW, inner.height());
        const QRectF rightBox(inner.right() - badgeW, inner.top(), badgeW, inner.height());
        paintRemoteLocalBadge(painter, leftBox, leftText, isRemote, remoteFill,
                              ui::SymbolColors::mark(ui::MarkTone::LightText), remoteBright, c.onDark);
        paintRemoteLocalBadge(painter, rightBox, rightText, isLocal, localFill,
                              ui::SymbolColors::mark(ui::MarkTone::LocalText), localBright, c.onDark);
        const qreal angle = isRemote ? -90.0 : (isLocal ? 90.0 : 0.0);
        paintRemoteLocalKnob(painter, inner.center(), dialD, angle, stateAccent, c.onDark);
    } else {
        // 近似正方形面板：上排左右「远」「就」色块 + 下方旋钮指针（-45° / +45° / 0°）。
        const qreal topH = inner.height() * 0.36;
        const qreal badgeW = (inner.width() - gap) / 2.0;
        const QRectF leftBox(inner.left(), inner.top(), badgeW, topH);
        const QRectF rightBox(inner.left() + badgeW + gap, inner.top(), badgeW, topH);
        paintRemoteLocalBadge(painter, leftBox, QString::fromUtf8("远"), isRemote, remoteFill,
                              ui::SymbolColors::mark(ui::MarkTone::LightText), remoteBright, c.onDark);
        paintRemoteLocalBadge(painter, rightBox, QString::fromUtf8("就"), isLocal, localFill,
                              ui::SymbolColors::mark(ui::MarkTone::LocalText), localBright, c.onDark);
        const qreal dialAreaTop = inner.top() + topH + gap;
        const qreal dialD = qMax<qreal>(8.0, qMin(inner.width() * 0.68, inner.bottom() - dialAreaTop));
        const QPointF dialCenter(inner.center().x(), dialAreaTop + (inner.bottom() - dialAreaTop) * 0.5);
        const qreal angle = isRemote ? -45.0 : (isLocal ? 45.0 : 0.0);
        paintRemoteLocalKnob(painter, dialCenter, dialD, angle, stateAccent, c.onDark);
    }
}

/* 网络（通讯）状态（GRAID 5002，默认 88×36）：高对比工业网卡状态牌。
 * 左侧带针脚的 RJ45 网口图标（按当前链路状态填色：连通绿、断开红加白叉、不定品红），
 * 右侧带状态圆灯与粗体中文状态字（「正常」/「中断」/「不定」）；窄/正方形尺寸自动仅画高亮网口。 */
void paintNetStatus(QPainter *painter, const QRectF &rect, const MarkColors &c, SymbolState state)
{
    const bool broken = state == SymbolState::Open;
    const bool indet = state == SymbolState::Indeterminate;
    const bool commBreak = state == SymbolState::CommBreak;
    const bool maint = state == SymbolState::Maintenance;
    const QColor stateColor = commBreak ? ui::SymbolColors::mark(ui::MarkTone::CommBreakAccent)
                                        : (maint ? ui::SymbolColors::maintenanceTag()
                                                 : (broken ? ui::SymbolColors::mark(ui::MarkTone::AlarmBright)
                                                           : (indet ? ui::SymbolColors::indeterminate()
                                                                    : ui::SymbolColors::mark(ui::MarkTone::NetOk))));
    const QColor baseJack = commBreak ? ui::SymbolColors::mark(ui::MarkTone::JackCommBreak)
                                      : (maint ? ui::SymbolColors::maintenanceTag()
                                               : (broken ? ui::SymbolColors::mark(ui::MarkTone::JackBroken)
                                                         : (indet ? ui::SymbolColors::indeterminate()
                                                                  : ui::SymbolColors::mark(ui::MarkTone::JackOk))));
    const QString statusText = commBreak ? QString::fromUtf8("中断")
                                         : (maint ? QString::fromUtf8("检修")
                                                  : (broken ? QString::fromUtf8("中断")
                                                            : (indet ? QString::fromUtf8("不定")
                                                                     : QString::fromUtf8("正常"))));

    const qreal border = qBound<qreal>(1.4, qMin(rect.width(), rect.height()) * 0.055, 2.2);
    const QRectF plate = rect.adjusted(border * 0.5, border * 0.5, -border * 0.5, -border * 0.5);
    const qreal radius = qMin(plate.width(), plate.height()) * 0.22;
    const QColor plateBg = c.onDark ? ui::SymbolColors::mark(ui::MarkTone::NetPlateDark) : ui::SymbolColors::mark(ui::MarkTone::NetPlatePaper);
    painter->setPen(QPen(stateColor, border));
    painter->setBrush(plateBg);
    painter->drawRoundedRect(plate, radius, radius);

    const qreal pad = qMax<qreal>(3.0, qMin(plate.width(), plate.height()) * 0.12);
    const QRectF inner = plate.adjusted(pad, pad, -pad, -pad);
    const bool showText = inner.width() >= inner.height() * 1.45 && inner.width() >= 48.0;
    const qreal iconSide = showText ? inner.height() : qMin(inner.width(), inner.height());
    const QRectF shell = showText
                             ? QRectF(inner.left(), inner.center().y() - iconSide * 0.5, iconSide, iconSide)
                             : square(inner.center(), iconSide);

    // 左侧 RJ45 发光网口壳体与卡口插槽
    const auto at = [&shell](qreal fx, qreal fy) {
        return QPointF(shell.left() + shell.width() * fx, shell.top() + shell.height() * fy);
    };
    painter->setPen(QPen(stateColor, qMax<qreal>(1.1, iconSide * 0.05)));
    painter->setBrush(c.onDark ? ui::SymbolColors::mark(ui::MarkTone::ShellDark) : ui::SymbolColors::mark(ui::MarkTone::LightText));
    painter->drawRoundedRect(shell, iconSide * 0.14, iconSide * 0.14);

    QPolygonF jack;
    jack << at(0.16, 0.24) << at(0.84, 0.24) << at(0.84, 0.72) << at(0.68, 0.72) << at(0.68, 0.88)
         << at(0.32, 0.88) << at(0.32, 0.72) << at(0.16, 0.72);
    painter->setPen(Qt::NoPen);
    painter->setBrush(baseJack);
    painter->drawPolygon(jack);

    // 顶部铜针脚
    painter->setPen(QPen(ui::SymbolColors::brass(), qMax<qreal>(1.0, iconSide * 0.05),
                         Qt::SolidLine, Qt::FlatCap));
    for (int i = 0; i < 6; ++i) {
        const qreal fx = 0.27 + 0.46 * i / 5.0;
        painter->drawLine(at(fx, 0.28), at(fx, 0.44));
    }
    if (broken) {
        // 断线时插孔中央画醒目白色斜叉
        painter->setPen(QPen(ui::SymbolColors::mark(ui::MarkTone::LightText), qMax<qreal>(1.4, iconSide * 0.09), Qt::SolidLine,
                             Qt::RoundCap));
        painter->drawLine(at(0.34, 0.50), at(0.66, 0.78));
        painter->drawLine(at(0.66, 0.50), at(0.34, 0.78));
    }

    if (!showText) {
        return;
    }

    // 右侧状态圆灯 + 粗体中文状态字
    const qreal rightLeft = shell.right() + qMax<qreal>(4.0, pad * 1.1);
    const qreal dotD = qBound<qreal>(5.0, inner.height() * 0.30, 9.0);
    const QRectF dotRect(rightLeft, inner.center().y() - dotD * 0.5, dotD, dotD);
    painter->setPen(Qt::NoPen);
    painter->setBrush(stateColor);
    painter->drawEllipse(dotRect);

    const QRectF textBox(dotRect.right() + 3.0, inner.top(),
                         qMax<qreal>(0.0, inner.right() - dotRect.right() - 3.0), inner.height());
    painter->save();
    QFont font = painter->font();
    font.setBold(true);
    int px = qBound(9, qRound(inner.height() * 0.56), 17);
    while (px > 8) {
        font.setPixelSize(px);
        if (QFontMetrics(font).horizontalAdvance(statusText) <= textBox.width()) {
            break;
        }
        --px;
    }
    font.setPixelSize(px);
    painter->setFont(font);
    painter->setPen(c.onDark ? stateColor : stateColor.darker(145));
    painter->drawText(textBox, Qt::AlignVCenter | Qt::AlignLeft, statusText);
    painter->restore();
}

/* 凸起的按键面：上亮下暗的竖向渐变，外圈一道深色边，像面板上压得下去的键。 */
QBrush raisedBrush(const QRectF &rect, const QColor &base)
{
    QLinearGradient gradient(rect.topLeft(), rect.bottomLeft());
    gradient.setColorAt(0.0, base.lighter(150));
    gradient.setColorAt(0.45, base);
    gradient.setColorAt(1.0, base.darker(135));
    return QBrush(gradient);
}

/* 四遥标注共用的底板：圆角面板，外框用墨色细线，图元在黑底、白底上都看得出边界。 */
QRectF paintMarkPlate(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const qreal w = markWeight(rect);
    const QRectF plate = rect.adjusted(w * 0.5, w * 0.5, -w * 0.5, -w * 0.5);
    const qreal radius = qMin(plate.width(), plate.height()) * 0.16;
    painter->setPen(markPen(rect, c.bezel, 0.9));
    painter->setBrush(c.panel);
    painter->drawRoundedRect(plate, radius, radius);
    return plate;
}

/* 凹进去的数码管窗：黑底，上沿一道暗线、下沿一道亮线，看起来嵌在面板里。 */
void paintLedWindow(QPainter *painter, const QRectF &window)
{
    const qreal radius = qMin(window.width(), window.height()) * 0.14;
    // 窗框一道灰边：黑底画面上面板也是深色，没有这道边数码管窗就和面板糊成一片。
    painter->setPen(QPen(ui::SymbolColors::mark(ui::MarkTone::LedBezel), qMax<qreal>(0.6, window.height() * 0.04)));
    painter->setBrush(ui::SymbolColors::ledFace());
    painter->drawRoundedRect(window, radius, radius);
    const qreal line = qMax<qreal>(0.6, window.height() * 0.05);
    painter->setPen(QPen(ui::SymbolColors::mark(ui::MarkTone::LedShadow), line));
    painter->drawLine(QPointF(window.left() + radius, window.top() + line / 2.0),
                      QPointF(window.right() - radius, window.top() + line / 2.0));
    painter->setPen(QPen(ui::SymbolColors::mark(ui::MarkTone::LedGlint), line));
    painter->drawLine(QPointF(window.left() + radius, window.bottom() - line / 2.0),
                      QPointF(window.right() - radius, window.bottom() - line / 2.0));
}

/* 判断字符串是否全为七段数码管支持的字符（数字、小数点、负号、冒号、空格）。 */
bool canDrawSevenSegment(const QString &text)
{
    if (text.isEmpty()) {
        return false;
    }
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (!ch.isDigit() && ch != QLatin1Char('.') && ch != QLatin1Char('-') &&
            ch != QLatin1Char(':') && ch != QLatin1Char(' ')) {
            return false;
        }
    }
    return true;
}

/* 在数码管窗内画实时值：纯数值用七段数码管，含 *** 或单位/符号时用等宽粗体字；越限时窗底换告警红、
 * 字换白。 */
void paintLedReading(QPainter *painter, const QRectF &window, const QRectF &digits,
                     const QString &shown, SymbolState state, const SymbolLook &look)
{
    const bool interrupted = state == SymbolState::CommBreak || shown == QLatin1String("***");
    const bool noData = shown == QLatin1String("--");
    const bool alarm = look.overLimit && !interrupted;
    const QColor alarmFill = ui::SymbolColors::mark(ui::MarkTone::AlarmFill);
    const QColor alarmEdge = ui::SymbolColors::mark(ui::MarkTone::AlarmEdge);

    if (alarm) {
        const qreal radius = qMin(window.width(), window.height()) * 0.14;
        painter->setPen(QPen(alarmEdge, 1.4));
        painter->setBrush(alarmFill);
        painter->drawRoundedRect(window, radius, radius);
    } else {
        paintLedWindow(painter, window);
    }

    QColor onColor = ui::SymbolColors::ledOn();
    QColor offColor = ui::SymbolColors::ledOff();
    if (alarm) {
        onColor = ui::SymbolColors::mark(ui::MarkTone::LightText);
        offColor = ui::SymbolColors::mark(ui::MarkTone::LedAlarmOff);
    } else if (interrupted) {
        onColor = ui::SymbolColors::mark(ui::MarkTone::LightText);
        offColor = ui::SymbolColors::mark(ui::MarkTone::LedInterruptedOff);
    } else if (noData) {
        onColor = ui::SymbolColors::mark(ui::MarkTone::LedNoDataOn);
        offColor = ui::SymbolColors::mark(ui::MarkTone::LedNoDataOff);
    }

    if (canDrawSevenSegment(shown)) {
        drawSevenSegment(painter, digits, shown, onColor, offColor);
    } else {
        painter->save();
        QFont font = painter->font();
        font.setBold(true);
        int px = qBound(7, qRound(digits.height() * 0.78), 20);
        while (px > 7) {
            font.setPixelSize(px);
            if (QFontMetrics(font).horizontalAdvance(shown) <= digits.width()) {
                break;
            }
            --px;
        }
        font.setPixelSize(px);
        painter->setFont(font);
        painter->setPen(onColor);
        painter->drawText(digits, Qt::AlignCenter, shown);
        painter->restore();
    }
}

/* 遥测显示：面板上嵌黑底数码管窗，编辑态示意 0.00，运行态显示关联遥测实时值（look.text）与品质灯
 * （正常绿、越限红闪、通讯中断白、无数据灰）。 */
void paintAnalogDisplay(QPainter *painter, const QRectF &rect, const MarkColors &c,
                        SymbolState state, const SymbolLook &look)
{
    const QRectF plate = paintMarkPlate(painter, rect, c);
    const qreal inset = qMin(plate.width(), plate.height()) * 0.12;
    const QRectF window = plate.adjusted(inset, inset, -inset, -inset);
    const QString shown = look.text.isEmpty() ? QStringLiteral("0.00") : look.text;
    const bool interrupted = state == SymbolState::CommBreak || shown == QLatin1String("***");
    const bool noData = shown == QLatin1String("--");
    const bool alarm = look.overLimit && !interrupted;
    const qreal dot = qMax<qreal>(2.0, window.height() * 0.20);
    const qreal pad = window.height() * 0.16;
    const QRectF digits(window.left() + pad, window.top() + pad,
                        qMax<qreal>(4.0, window.width() - pad * 2.2 - dot),
                        qMax<qreal>(4.0, window.height() - pad * 2.0));
    paintLedReading(painter, window, digits, shown, state, look);

    QColor led = ui::SymbolColors::open();
    if (interrupted) {
        led = ui::SymbolColors::interruptedBlock();
    } else if (alarm) {
        led = ui::SymbolColors::mark(ui::MarkTone::AlarmBright);
    } else if (noData) {
        led = ui::SymbolColors::mark(ui::MarkTone::LedDotNoData);
    }
    const QRectF dotRect(window.right() - pad * 0.6 - dot, window.top() + pad * 0.6, dot, dot);
    painter->setPen(Qt::NoPen);
    painter->setBrush(led);
    painter->drawEllipse(dotRect);
}

/* 遥控：编辑态（Normal）画左红「合」、右绿「分」双键以示元件类型；
 * 运行态只按关联开关的实际位置画当前状态（合=红「合」，分=绿「分」，不定=品红「不定」，
 * 通讯中断=灰白「中断」）。 */
void paintRemoteControl(QPainter *painter, const QRectF &rect, const MarkColors &c,
                        SymbolState state)
{
    const QRectF plate = paintMarkPlate(painter, rect, c);
    const qreal gap = qMin(plate.width(), plate.height()) * 0.12;
    if (state == SymbolState::Normal) {
        const qreal keyW = (plate.width() - gap * 3.0) / 2.0;
        const qreal keyH = plate.height() - gap * 2.0;
        const QColor fills[] = {ui::SymbolColors::closed(), ui::SymbolColors::open()};
        const char *labels[] = {"合", "分"};
        for (int i = 0; i < 2; ++i) {
            const QRectF key(plate.left() + gap + i * (keyW + gap), plate.top() + gap, keyW, keyH);
            const qreal radius = qMin(key.width(), key.height()) * 0.2;
            painter->setPen(markPen(rect, fills[i].darker(170), 0.7));
            painter->setBrush(raisedBrush(key, fills[i]));
            painter->drawRoundedRect(key, radius, radius);
            const qreal m = qMin(key.width(), key.height()) * 0.14;
            drawCenterLabel(painter, key.adjusted(m, m, -m, -m), QString::fromUtf8(labels[i]),
                            i == 0 ? ui::SymbolColors::mark(ui::MarkTone::LightText) : ui::SymbolColors::mark(ui::MarkTone::KeyGreenText));
        }
        return;
    }

    QColor fill = ui::SymbolColors::closed();
    QColor edge = ui::SymbolColors::mark(ui::MarkTone::AlarmBright);
    QColor textColor = ui::SymbolColors::mark(ui::MarkTone::LightText);
    QString text = QString::fromUtf8("合");
    if (state == SymbolState::Open) {
        fill = ui::SymbolColors::mark(ui::MarkTone::RunFill);
        edge = ui::SymbolColors::mark(ui::MarkTone::RunBright);
        textColor = ui::SymbolColors::mark(ui::MarkTone::RunText);
        text = QString::fromUtf8("分");
    } else if (state == SymbolState::Indeterminate) {
        fill = ui::SymbolColors::indeterminate();
        edge = ui::SymbolColors::mark(ui::MarkTone::IndeterminateEdge);
        textColor = ui::SymbolColors::mark(ui::MarkTone::LightText);
        text = QString::fromUtf8("不定");
    } else if (state == SymbolState::CommBreak) {
        fill = ui::SymbolColors::interruptedBlock();
        edge = ui::SymbolColors::mark(ui::MarkTone::CommBreakEdge);
        textColor = ui::SymbolColors::mark(ui::MarkTone::PaperText);
        text = QString::fromUtf8("中断");
    } else if (state == SymbolState::Maintenance) {
        fill = ui::SymbolColors::maintenanceTag();
        edge = ui::SymbolColors::mark(ui::MarkTone::MaintenanceEdge);
        textColor = ui::SymbolColors::mark(ui::MarkTone::MaintenanceText);
        text = QString::fromUtf8("检修");
    }

    const QRectF key = plate.adjusted(gap, gap, -gap, -gap);
    const qreal radius = qMin(key.width(), key.height()) * 0.2;
    painter->setPen(QPen(edge, 1.1));
    painter->setBrush(raisedBrush(key, fill));
    painter->drawRoundedRect(key, radius, radius);

    painter->save();
    QFont font = painter->font();
    font.setBold(true);
    int px = qBound(9, qRound(key.height() * 0.62), 20);
    while (px > 8) {
        font.setPixelSize(px);
        if (QFontMetrics(font).horizontalAdvance(text) <= key.width() - 4.0) {
            break;
        }
        --px;
    }
    font.setPixelSize(px);
    painter->setFont(font);
    painter->setPen(textColor);
    painter->drawText(key, Qt::AlignCenter, text);
    painter->restore();
}

/* 遥调：面板左边是数码管设定值窗（编辑态示意 0.00，运行态显示关联遥测实时值），右边上下两个凸起的升、降键。 */
void paintSetpoint(QPainter *painter, const QRectF &rect, const MarkColors &c,
                   SymbolState state, const SymbolLook &look)
{
    const QRectF plate = paintMarkPlate(painter, rect, c);
    const qreal gap = qMin(plate.width(), plate.height()) * 0.12;
    const qreal keyW = qMin(plate.height() * 0.55, plate.width() * 0.27);
    const QRectF window(plate.left() + gap, plate.top() + gap, plate.width() - keyW - gap * 3.0,
                        plate.height() - gap * 2.0);
    const QString shown = look.text.isEmpty() ? QStringLiteral("0.00") : look.text;
    const qreal pad = window.height() * 0.14;
    paintLedReading(painter, window, window.adjusted(pad, pad, -pad, -pad), shown, state, look);
    const qreal keyH = (plate.height() - gap * 2.0 - gap * 0.6) / 2.0;
    const QColor keyBase = c.onDark ? ui::SymbolColors::mark(ui::MarkTone::KeyBaseDark) : ui::SymbolColors::mark(ui::MarkTone::KeyBasePaper);
    const QColor arrow = c.onDark ? ui::SymbolColors::mark(ui::MarkTone::ArrowDark) : ui::SymbolColors::mark(ui::MarkTone::ArrowPaper);
    for (int i = 0; i < 2; ++i) {
        const QRectF key(window.right() + gap, plate.top() + gap + i * (keyH + gap * 0.6), keyW, keyH);
        const qreal radius = qMin(key.width(), key.height()) * 0.22;
        painter->setPen(markPen(rect, keyBase.darker(170), 0.6));
        painter->setBrush(raisedBrush(key, keyBase));
        painter->drawRoundedRect(key, radius, radius);
        const qreal tw = key.width() * 0.26;
        const qreal th = key.height() * 0.24;
        const QPointF mid = key.center();
        QPolygonF tri;
        if (i == 0) {
            tri << QPointF(mid.x(), mid.y() - th) << QPointF(mid.x() - tw, mid.y() + th)
                << QPointF(mid.x() + tw, mid.y() + th);
        } else {
            tri << QPointF(mid.x(), mid.y() + th) << QPointF(mid.x() - tw, mid.y() - th)
                << QPointF(mid.x() + tw, mid.y() - th);
        }
        painter->setPen(Qt::NoPen);
        painter->setBrush(arrow);
        painter->drawPolygon(tri);
    }
}

}  // namespace

void paintCatalogMark(QPainter *painter, SymbolKind kind, const QRectF &rect, SymbolState state,
                      const SymbolLook &look)
{
    if (painter == nullptr || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    const MarkColors c = markColors(look.onDark);
    painter->save();
    switch (kind) {
    case SymbolKindRemoteLocal:
        paintRemoteLocal(painter, rect, c, state);
        break;
    case SymbolKindNetStatus:
        paintNetStatus(painter, rect, c, state);
        break;
    case SymbolKindAnalogDisplay:
        paintAnalogDisplay(painter, rect, c, state, look);
        break;
    case SymbolKindRemoteControl:
        paintRemoteControl(painter, rect, c, state);
        break;
    case SymbolKindSetpoint:
        paintSetpoint(painter, rect, c, state, look);
        break;
    default:
        break;
    }
    painter->restore();
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
