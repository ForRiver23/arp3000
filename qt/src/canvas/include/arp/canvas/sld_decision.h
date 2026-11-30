#ifndef ARP_CANVAS_SLD_DECISION_H
#define ARP_CANVAS_SLD_DECISION_H

#include "arp/canvas/export.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/decision_policy_codec.h"

#include <QColor>
#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace canvas {

/* RTDIGITAL.POINTTYPE 中表示双点遥信的取值。待用户确认，确认前只在这里定义，别处不写魔数。 */
const qint64 kDoublePointType = 2;

/* 可信度。优先级：断链 > 品质无效 > 过期 >
 * 正常。非正常一律按通讯中断提示（开关和状态信号画在白底块上、 数值量显示
 * ***），不闪（docs/ui/sld-runtime.md 第 3～5 节，用户 2026-11-13 要求）。 */
enum class Credibility {
    Normal,
    Invalid,
    Stale,
    Disconnected
};

/* 开关位置。Unknown 只用于非正常可信度，此时不表示任何位置。 */
enum class SwitchPosition {
    Unknown,
    Open,
    Closed,
    Indeterminate
};

/* 一个图元在某一刻的显示状态。颜色和闪烁样式由显示层决定，这里只给语义和策略结果。 */
struct ARP_CANVAS_EXPORT DisplayState {
    DisplayState();

    QString elementId;
    SwitchPosition position;
    Credibility credibility;
    /* 通讯中断（断链、品质无效、过期）：开关和状态信号在白底块上画最后的位置，数值量显示 ***。 */
    bool interrupted;
    bool blink;
    /* 变位未确认：位置是合或分，且断面的未确认标志为真。单击确认时用它判断是否提示。 */
    bool unconfirmed;
    bool visible;
    bool lampOn;
    bool tagged;
    bool overLimit;
    qint64 morphFileId;
    /* 策略给的底色（背景决策）和图形颜色（颜色决策），无效色表示不改。 */
    QColor fillColor;
    QColor strokeColor;
    QString text;
    /* 人工操作（sld-runtime 第 7 节）：0 没有、1 置数、2 封锁。关联的点有一个封锁就算封锁，
     * 否则有一个置数就算置数。图元上另画标记（sld-style 第 11 节）。 */
    int manual;
    /* 双网元件 A网、B网的状态（symbols::NetState：0 没关联、1 正常、2 中断、3 数据无效）。 */
    int netA;
    int netB;
    /* 新能源动态元件：主遥测和辅助遥测的值（有没有、数值、按显示格式和单位排好的字）。主遥测的字
     * 放在 text；数据不可信时 hasValue 为假、字是 ***。 */
    bool hasValue;
    double value;
    bool hasAux;
    double auxValue;
    QString auxText;
    /* 表盘、棒图按正负两向画（量程 -满量程～+满量程）：主测点配了小于 0 的下限（RTANALOG 的告警
     * 下限，运行目录装入）时为真，如光伏站夜间倒送的有功。 */
    bool bidirectional;
    /* 信号表格（用户 2026-11-23）：每个关联行一项，次序同表格的行。遥测是按显示格式写好的值
     * （没数据 --、不可信 ***），遥信是状态字；rowLamps 是遥信灯（table_painter.h 的
     * TableLamp）。 */
    QStringList rowTexts;
    QList<int> rowLamps;

    bool operator==(const DisplayState &other) const;
    bool operator!=(const DisplayState &other) const;
};

/* 开关的遥信读数：单点时 closedBit 即合位，openBit 为
 * !closedBit；双点时两位分别来自合位点与分位点。 present
 * 为假表示实时库里没有这个点（连最后的值也没有）。 */
struct ARP_CANVAS_EXPORT SwitchReading {
    SwitchReading();

    bool doublePoint;
    bool closedBit;
    bool openBit;
    bool present;
};

/* 遥测读数与显示结果。越限优先用断面的 BREAKLIMIT（breakLimitKnown 为真时），
 * 没有断面越限状态时才用 overTop、overBottom 这两个限值比较结果作后备。 */
struct ARP_CANVAS_EXPORT TelemetryReading {
    TelemetryReading();

    bool hasValue;
    double value;
    Credibility credibility;
    bool overTop;
    bool overBottom;
    bool flashFlag;
    int decimals;
    bool breakLimitKnown;
    qint64 breakLimit;
    /* 图元上配的显示格式、前后缀和符号（数值量属性窗）；格式为空时按 decimals 位小数。 */
    AnalogTextFormat textFormat;
};

struct ARP_CANVAS_EXPORT TelemetryDisplay {
    TelemetryDisplay();

    QString text;
    bool interrupted;
    bool overLimit;
    bool flash;
};

/* 可信度判定。connected 为假时是断链；没有点或品质有无效位（0x80）是品质无效；品质有非当前值位
 * （0x40）是过期；品质的其余位（溢出、测试）不影响可信度。位定义同 scada 的 quality.h。
 * 不按时标的远近判过期：IEC 104、103 只在变化和总召时上送，一个很久没动的开关时标就是很久以前，
 * 通讯是好的。通讯断了由前置把端口下的点置无效（前置启动、停止时也置），整个前置停了由实时数据中断表示。 */
ARP_CANVAS_EXPORT Credibility credibilityOf(bool connected, bool present, qint64 status);

/* 开关类（sld-runtime 第 3 节）。effect 只用它的 visible 与 morphFileId，颜色不由策略决定。 */
ARP_CANVAS_EXPORT DisplayState decideSwitch(const QString &elementId, Credibility credibility,
                          const SwitchReading &reading, bool unconfirmedChange,
                          bool tagged, const DecisionStateEffect &effect);

/* 非开关类（sld-runtime 第 4 节）。value 为 0、1、2（不定），其它值按品质无效处理（通讯中断提示）；
 * 读不到点时传 -1。states 为版本 2 的四个状态。
 * unconfirmedChange：断面的变位未确认标志。和开关一样，变位后闪烁直到确认（光字牌、信号灯、压板、
 * 远方就地），不管策略里这个状态配没配闪烁；通讯中断时不闪。 */
ARP_CANVAS_EXPORT DisplayState decideIndicator(const QString &elementId, Credibility credibility, int value,
                             const QList<DecisionStateEffect> &states,
                             bool unconfirmedChange = false);

/* 遥测显示（sld-runtime 第 5 节）。 */
ARP_CANVAS_EXPORT TelemetryDisplay decideTelemetry(const TelemetryReading &reading);

} // namespace canvas
} // namespace arp

#endif
