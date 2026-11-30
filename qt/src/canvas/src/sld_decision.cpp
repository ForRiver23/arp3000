#include "arp/canvas/sld_decision.h"

#include "arp/realtime/live_data_source.h"

#include <QtGlobal>

#include <cmath>

namespace arp {
namespace canvas {

namespace {


/* 图元没配显示格式时按位数拼一个 ##.### 式的格式，前后缀和符号仍按图元上的配。 */
QString formatValue(double value, int decimals, AnalogTextFormat format) {
    if (format.format.trimmed().isEmpty()) {
        format.format = decimals > 0 ? QStringLiteral("##.") + QString(decimals, QLatin1Char('#'))
                                     : QStringLiteral("##");
    }
    return formatAnalogText(value, format);
}

} // namespace

DisplayState::DisplayState()
    : position(SwitchPosition::Unknown),
      credibility(Credibility::Normal),
      interrupted(false),
      blink(false),
      unconfirmed(false),
      visible(true),
      lampOn(false),
      tagged(false),
      overLimit(false),
      morphFileId(0),
      manual(0),
      netA(0),
      netB(0),
      hasValue(false),
      value(0.0),
      hasAux(false),
      auxValue(0.0),
      bidirectional(false) {}

bool DisplayState::operator==(const DisplayState &other) const
{
    return elementId == other.elementId && position == other.position &&
           credibility == other.credibility && interrupted == other.interrupted &&
           blink == other.blink && unconfirmed == other.unconfirmed && visible == other.visible &&
           lampOn == other.lampOn && tagged == other.tagged && overLimit == other.overLimit &&
           morphFileId == other.morphFileId && fillColor == other.fillColor &&
           strokeColor == other.strokeColor && text == other.text && manual == other.manual &&
           netA == other.netA && netB == other.netB && hasValue == other.hasValue &&
           value == other.value && hasAux == other.hasAux && auxValue == other.auxValue &&
           auxText == other.auxText && bidirectional == other.bidirectional &&
           rowTexts == other.rowTexts && rowLamps == other.rowLamps;
}

bool DisplayState::operator!=(const DisplayState &other) const
{
    return !(*this == other);
}

SwitchReading::SwitchReading()
    : doublePoint(false), closedBit(false), openBit(false), present(true) {}

TelemetryReading::TelemetryReading()
    : hasValue(false),
      value(0.0),
      credibility(Credibility::Normal),
      overTop(false),
      overBottom(false),
      flashFlag(false),
      decimals(3),
      breakLimitKnown(false),
      breakLimit(0)
{
}

TelemetryDisplay::TelemetryDisplay() : interrupted(false), overLimit(false), flash(false) {}

Credibility credibilityOf(bool connected, bool present, qint64 status)
{
    if (!connected) {
        return Credibility::Disconnected;
    }
    /* 品质按 scada 的 quality.h：无效位（通讯中断时前置置上，值保持）是品质无效，非当前值位按
     * 过期，人工置数也盖不过它们；溢出、测试等别的位不算通讯中断，照常显示值。 */
    if (!present || (status & arp::realtime::kLiveQualityInvalid) != 0) {
        return Credibility::Invalid;
    }
    if ((status & arp::realtime::kLiveQualityNonTopical) != 0) {
        return Credibility::Stale;
    }
    return Credibility::Normal;
}

DisplayState decideSwitch(const QString &elementId, Credibility credibility,
                          const SwitchReading &reading, bool unconfirmedChange,
                          bool tagged, const DecisionStateEffect &effect)
{
    DisplayState state;
    state.elementId = elementId;
    state.credibility = credibility;
    state.tagged = tagged;
    state.morphFileId = effect.morphFileId;
    if (credibility != Credibility::Normal) {
        /* 第 3 节第 1 条：断链、品质无效、过期 →
         * 通讯中断提示：白底块上画最后的位置（没有值时不画位置）， 不闪。策略不能覆盖。 */
        state.interrupted = true;
        state.visible = true;
        state.morphFileId = 0;
        if (!reading.present) {
            state.position = SwitchPosition::Unknown;
        } else if (reading.doublePoint && reading.closedBit == reading.openBit) {
            state.position = SwitchPosition::Indeterminate;
        } else {
            state.position = reading.closedBit ? SwitchPosition::Closed : SwitchPosition::Open;
        }
        return state;
    }
    state.visible = effect.visible;
    if (reading.doublePoint && reading.closedBit == reading.openBit) {
        /* 第 3 节第 2 条：双点 00 或 11 → 不定，闪烁。 */
        state.position = SwitchPosition::Indeterminate;
        state.blink = true;
        return state;
    }
    /* 第 3 节第 3 条：合 → 红，分 → 绿。颜色由显示层按位置取，这里只给位置。 */
    state.position = reading.closedBit ? SwitchPosition::Closed : SwitchPosition::Open;
    /* 第 3 节第 4 条：变位未确认时在位置颜色上闪烁，直到确认。 */
    state.blink = unconfirmedChange;
    state.unconfirmed = unconfirmedChange;
    return state;
}

namespace {

/* 非开关的两位图元（压板、投入退出、五防锁、远方就地旋钮、网口指示灯）按值画位置：
 * 1 合（投入、闭锁、远方、连通），0 分，2 不定。 */
SwitchPosition indicatorPosition(int value)
{
    switch (value) {
    case 0:
        return SwitchPosition::Open;
    case 1:
        return SwitchPosition::Closed;
    case 2:
        return SwitchPosition::Indeterminate;
    default:
        return SwitchPosition::Unknown;
    }
}

} // namespace

DisplayState decideIndicator(const QString &elementId, Credibility credibility, int value,
                             const QList<DecisionStateEffect> &states, bool unconfirmedChange)
{
    DisplayState state;
    state.elementId = elementId;
    state.credibility = credibility;
    const bool known = value == 0 || value == 1 || value == 2;
    if (credibility != Credibility::Normal || !known) {
        /* 第 4 节：断链、品质无效、过期，或取值不是 0、1、2（按品质无效）→
         * 通讯中断提示，优先于策略：
         * 白底块上按最后的值画灯的亮灭和换的图符，不闪、不用策略的底色和图形颜色。 */
        state.interrupted = true;
        state.visible = true;
        state.position = indicatorPosition(known ? value : -1);
        if (known && value < states.size()) {
            state.lampOn = states.at(value).lampOn;
            state.morphFileId = states.at(value).morphFileId;
        }
        return state;
    }
    state.position = indicatorPosition(value);
    if (value >= states.size()) {
        return state;
    }
    const DecisionStateEffect &effect = states.at(value);
    state.visible = effect.visible;
    state.fillColor = effect.fillColor;
    state.strokeColor = effect.strokeColor;
    /* 变位未确认时闪烁直到确认，同开关（第 3 节第 4 条）；策略配的闪烁照旧。 */
    state.blink = effect.blink || unconfirmedChange;
    state.unconfirmed = unconfirmedChange;
    state.lampOn = effect.lampOn;
    state.morphFileId = effect.morphFileId;
    return state;
}

TelemetryDisplay decideTelemetry(const TelemetryReading &reading)
{
    TelemetryDisplay display;
    if (reading.credibility != Credibility::Normal) {
        /* 第 5 节：品质无效、过期、断链显示 ***，不再显示最后一次的值。 */
        display.text = QStringLiteral("***");
        display.interrupted = true;
        return display;
    }
    if (!reading.hasValue) {
        /* 第 5 节：无数据显示「--」。 */
        display.text = QStringLiteral("--");
        return display;
    }
    display.text = formatValue(reading.value, reading.decimals, reading.textFormat);
    bool overTop = reading.overTop;
    bool overBottom = reading.overBottom;
    if (reading.breakLimitKnown) {
        /* scada 的越限区：1 上限、3 上上限算上限越限；2 下限、4 下下限算下限越限；0 正常、5 变化不算越限。 */
        overTop = reading.breakLimit == 1 || reading.breakLimit == 3;
        overBottom = reading.breakLimit == 2 || reading.breakLimit == 4;
    }
    display.overLimit = overTop || overBottom;
    display.flash = display.overLimit && reading.flashFlag;
    return display;
}

} // namespace canvas
} // namespace arp
