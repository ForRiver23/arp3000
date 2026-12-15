#include "arp/canvas/document.h"
#include "arp/canvas/chart_history_loader.h"
#include "arp/canvas/chart_style.h"
#include "arp/canvas/control_action.h"
#include "arp/canvas/decision_appearance.h"
#include "arp/canvas/decision_policy_codec.h"
#include "arp/canvas/element_info.h"
#include "arp/canvas/measure_color.h"
#include "arp/canvas/unit_text.h"
#include "arp/canvas/mock_data.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/shape_item.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_decision.h"
#include "arp/canvas/sld_refresher.h"
#include "arp/canvas/table_painter.h"
#include "arp/canvas/table_style.h"
#include "arp/canvas/wiring_scene.h"

#include "arp/core/service_launch.h"
#include "arp/hisstore/memory_backend.h"
#include "arp/hisstore/registration_list.h"
#include "arp/realtime/live_data_source.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/symbol_colors.h"

#include <QApplication>
#include <QCoreApplication>
#include <QGraphicsPathItem>
#include <QGraphicsSceneMouseEvent>
#include <QImage>
#include <QPainter>
#include <QColor>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFontMetricsF>
#include <QProcess>
#include <QRegularExpression>
#include <QStringList>
#include <QTextStream>
#include <QThread>

#include <cmath>

namespace {

namespace rtdb = arp::rtdb;
using namespace arp::canvas;

QTextStream &errorStream()
{
    static QTextStream stream(stderr);
    stream.setCodec("UTF-8");
    return stream;
}

int failures = 0;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        errorStream() << QStringLiteral("arp_canvas_runtime_check: 失败 ") << what << QStringLiteral("\n");
        errorStream().flush();
        ++failures;
    }
}

/* 测试用数据源：连通性可控，点值可写。 */
class StubSource : public arp::realtime::LiveDataSource {
public:
    StubSource() : m_connected(true) {}
    void setConnected(bool connected) { m_connected = connected; }
    void setDigital(qint64 id, double value, qint64 status, qint64 timeTag, bool unacked = false)
    {
        arp::realtime::LivePoint p;
        p.value = value;
        p.status = status;
        p.timeTag = timeTag;
        p.unacked = unacked;
        m_digital.insert(id, p);
    }
    void analogBatch(const QVector<qint64> &ids, QVector<arp::realtime::LivePoint> *out,
                     QVector<bool> *found) const override
    {
        out->clear();
        found->clear();
        out->reserve(ids.size());
        found->reserve(ids.size());
        for (int i = 0; i < ids.size(); ++i) {
            arp::realtime::LivePoint p;
            const bool here = analog(ids.at(i), &p);
            out->append(p);
            found->append(here);
        }
    }
    void digitalBatch(const QVector<qint64> &ids, QVector<arp::realtime::LivePoint> *out,
                      QVector<bool> *found) const override
    {
        out->clear();
        found->clear();
        out->reserve(ids.size());
        found->reserve(ids.size());
        for (int i = 0; i < ids.size(); ++i) {
            arp::realtime::LivePoint p;
            const bool here = digital(ids.at(i), &p);
            out->append(p);
            found->append(here);
        }
    }
    bool acknowledge(qint64 yxSignalId, qint64, const QString &) override
    {
        if (!m_digital.contains(yxSignalId)) return false;
        arp::realtime::LivePoint p = m_digital.value(yxSignalId);
        p.unacked = false;
        m_digital.insert(yxSignalId, p);
        return true;
    }
    void setAnalog(qint64 id, double value, qint64 status, qint64 timeTag)
    {
        arp::realtime::LivePoint p;
        p.value = value;
        p.status = status;
        p.timeTag = timeTag;
        m_analog.insert(id, p);
    }
    bool analog(qint64 id, arp::realtime::LivePoint *out) const override
    {
        if (!m_analog.contains(id)) return false;
        *out = m_analog.value(id);
        return true;
    }
    bool digital(qint64 id, arp::realtime::LivePoint *out) const override
    {
        if (!m_digital.contains(id)) return false;
        *out = m_digital.value(id);
        return true;
    }
    bool connected() const override { return m_connected; }

private:
    bool m_connected;
    QMap<qint64, arp::realtime::LivePoint> m_digital;
    QMap<qint64, arp::realtime::LivePoint> m_analog;
};

SwitchReading single(bool closed)
{
    SwitchReading r;
    r.doublePoint = false;
    r.closedBit = closed;
    r.openBit = !closed;
    return r;
}

SwitchReading doubled(bool closedBit, bool openBit)
{
    SwitchReading r;
    r.doublePoint = true;
    r.closedBit = closedBit;
    r.openBit = openBit;
    return r;
}

void checkSwitchTable()
{
    const DecisionStateEffect shown;
    DecisionStateEffect hidden;
    hidden.visible = false;
    const QString id = QStringLiteral("cb1");
    /* 第 3 节第 1 条：断链、品质无效、过期 → 通讯中断提示（白底块），按最后的位置画，不闪。 */
    DisplayState s = decideSwitch(id, Credibility::Disconnected, single(true), false, false, shown);
    expect(s.interrupted && !s.blink && s.position == SwitchPosition::Closed,
           "断链：白底块上画最后的合位，不闪");
    s = decideSwitch(id, Credibility::Invalid, single(true), true, false, shown);
    expect(s.interrupted && !s.blink && !s.unconfirmed, "品质无效：白底块、不闪（优先于变位闪烁）");
    s = decideSwitch(id, Credibility::Stale, single(false), false, false, shown);
    expect(s.interrupted && s.position == SwitchPosition::Open, "过期：白底块上画最后的分位");
    SwitchReading missing = single(true);
    missing.present = false;
    s = decideSwitch(id, Credibility::Invalid, missing, false, false, shown);
    expect(s.interrupted && s.position == SwitchPosition::Unknown, "读不到点：白底块，不画位置");
    s = decideSwitch(id, Credibility::Stale, doubled(true, true), false, false, shown);
    expect(s.interrupted && s.position == SwitchPosition::Indeterminate && !s.blink,
           "过期的双点 11：不定、不闪");
    /* 第 3 节第 2 条：双点 00、11 → 不定、闪烁。 */
    s = decideSwitch(id, Credibility::Normal, doubled(false, false), false, false, shown);
    expect(s.position == SwitchPosition::Indeterminate && s.blink, "双点 00 为不定并闪");
    s = decideSwitch(id, Credibility::Normal, doubled(true, true), false, false, shown);
    expect(s.position == SwitchPosition::Indeterminate && s.blink, "双点 11 为不定并闪");
    /* 第 3 节第 3 条：合、分。 */
    s = decideSwitch(id, Credibility::Normal, doubled(true, false), false, false, shown);
    expect(s.position == SwitchPosition::Closed && !s.blink, "双点 10 为合，不闪");
    s = decideSwitch(id, Credibility::Normal, doubled(false, true), false, false, shown);
    expect(s.position == SwitchPosition::Open && !s.blink, "双点 01 为分，不闪");
    s = decideSwitch(id, Credibility::Normal, single(true), false, false, shown);
    expect(s.position == SwitchPosition::Closed && !s.interrupted, "单点合");
    s = decideSwitch(id, Credibility::Normal, single(false), false, false, shown);
    expect(s.position == SwitchPosition::Open, "单点分");
    /* 第 3 节第 4 条：变位未确认闪烁。 */
    s = decideSwitch(id, Credibility::Normal, single(true), true, false, shown);
    expect(s.position == SwitchPosition::Closed && s.blink, "变位未确认时位置颜色上闪烁");
    /* 第 3 节第 5 条：挂牌不改位置。 */
    s = decideSwitch(id, Credibility::Normal, single(true), false, true, shown);
    expect(s.tagged && s.position == SwitchPosition::Closed && !s.interrupted,
           "挂牌只标志，不改位置");
    /* 策略只能控显隐和替换，不能覆盖颜色（开关类无颜色字段）。 */
    DecisionStateEffect colored;
    colored.fillColor = QColor(255, 0, 255);
    colored.morphFileId = 77;
    s = decideSwitch(id, Credibility::Normal, single(true), false, false, colored);
    expect(!s.fillColor.isValid() && s.morphFileId == 77, "开关类策略不带颜色，替换图元可传");
    s = decideSwitch(id, Credibility::Normal, single(true), false, false, hidden);
    expect(!s.visible, "策略可以隐藏开关");
    s = decideSwitch(id, Credibility::Stale, single(true), false, false, hidden);
    expect(s.visible && s.interrupted, "通讯中断时仍可见（白底块）");
}

void checkIndicatorTable()
{
    QList<DecisionStateEffect> states;
    for (int i = 0; i < 4; ++i) states.append(DecisionStateEffect());
    states[0].fillColor = QColor(10, 10, 10);
    states[1].fillColor = QColor(200, 0, 0);
    states[1].lampOn = true;
    states[2].blink = true;
    const QString id = QStringLiteral("lamp1");
    DisplayState s = decideIndicator(id, Credibility::Normal, 1, states);
    expect(s.fillColor == QColor(200, 0, 0) && s.lampOn && !s.interrupted,
           "非开关状态 1 按策略着色、灯亮");
    s = decideIndicator(id, Credibility::Normal, 2, states);
    expect(s.blink && !s.interrupted, "非开关状态 2（不定）闪烁");
    s = decideIndicator(id, Credibility::Normal, 9, states);
    expect(s.interrupted && !s.fillColor.isValid(), "非开关取值越界按品质无效：白底块");
    s = decideIndicator(id, Credibility::Disconnected, 1, states);
    expect(s.interrupted && !s.fillColor.isValid() && !s.blink && s.lampOn,
           "断链优先于策略：白底块，灯按最后的值");
    s = decideIndicator(id, Credibility::Stale, 1, states);
    expect(s.interrupted && s.visible, "过期优先于策略：白底块");
    s = decideIndicator(id, Credibility::Invalid, -1, states);
    expect(s.interrupted && !s.lampOn, "读不到点：白底块，灯不亮");
    s = decideIndicator(id, Credibility::Normal, 1, states, true);
    expect(s.blink && s.unconfirmed && s.lampOn && s.fillColor == QColor(200, 0, 0),
           "非开关变位未确认：按策略着色并闪烁，直到确认");
    s = decideIndicator(id, Credibility::Normal, 1, states, false);
    expect(!s.blink && !s.unconfirmed, "非开关确认后：不闪");
    s = decideIndicator(id, Credibility::Disconnected, 1, states, true);
    expect(s.interrupted && !s.blink, "非开关变位未确认但断链：白底块，不闪");
}

void checkTelemetryTable()
{
    TelemetryReading r;
    r.hasValue = false;
    TelemetryDisplay d = decideTelemetry(r);
    expect(d.text == QStringLiteral("--") && !d.interrupted, "无数据显示 --");
    r.hasValue = true;
    r.value = 12.5;
    d = decideTelemetry(r);
    expect(d.text == QStringLiteral("12.500") && !d.interrupted && !d.overLimit,
           "正常值按三位小数（缺省 ##.###），不着色");
    r.credibility = Credibility::Stale;
    d = decideTelemetry(r);
    expect(d.text == QStringLiteral("***") && d.interrupted, "过期显示 ***，不显示最后的值");
    r.credibility = Credibility::Disconnected;
    r.hasValue = false;
    d = decideTelemetry(r);
    expect(d.text == QStringLiteral("***") && d.interrupted, "断链显示 ***");
    r.hasValue = true;
    r.credibility = Credibility::Normal;
    r.credibility = Credibility::Normal;
    r.overTop = true;
    d = decideTelemetry(r);
    expect(d.overLimit && !d.flash, "越上限反色标志");
    r.flashFlag = true;
    d = decideTelemetry(r);
    expect(d.flash, "越限且闪烁标志为真时闪烁");
}

void checkCredibility()
{
    expect(credibilityOf(false, true, 0) == Credibility::Disconnected, "未附着为断链");
    expect(credibilityOf(true, false, 0) == Credibility::Invalid, "没有点为品质无效");
    expect(credibilityOf(true, true, 0x80) == Credibility::Invalid, "无效位为品质无效");
    expect(credibilityOf(true, true, 0x90) == Credibility::Invalid, "封锁也盖不过无效位");
    expect(credibilityOf(true, true, 0x40) == Credibility::Stale, "非当前值位按过期");
    expect(credibilityOf(true, true, 0x01) == Credibility::Normal, "溢出位不算通讯中断");
    expect(credibilityOf(true, true, 0x100) == Credibility::Normal, "测试位不算通讯中断");
    expect(credibilityOf(true, true, 0) == Credibility::Normal,
           "品质正常的点不按时标判过期：很久没变的开关仍是正常");
}

void checkRemark()
{
    QList<DecisionStateEffect> states;
    for (int i = 0; i < 4; ++i) states.append(DecisionStateEffect());
    states[1].fillColor = QColor(255, 0, 0);
    states[1].blink = true;
    states[3].visible = false;
    states[3].morphFileId = 9;
    const QString v2 = DecisionPolicyCodec::encodeRemarkV2(states);
    const QList<DecisionStateEffect> back = DecisionPolicyCodec::decodeRemarkV2(v2);
    expect(back.size() == 4, "版本 2 四个状态");
    expect(back.at(1).fillColor == QColor(255, 0, 0) && back.at(1).blink, "版本 2 颜色与闪烁往返");
    expect(!back.at(3).visible && back.at(3).morphFileId == 9, "版本 2 第 3 状态往返");
    const QString v1 = QStringLiteral("0|v=1,c=none,b=0,l=0,f=0;1|v=1,c=ff0000,b=1,l=0,f=0");
    const QList<DecisionStateEffect> old = DecisionPolicyCodec::decodeRemarkV2(v1);
    expect(old.at(1).fillColor == QColor(255, 0, 0) && old.at(1).blink, "版本 1 的状态 1 照旧可读");
    expect(old.at(2).blink && !old.at(2).fillColor.isValid(), "版本 1 缺的状态 2 补为闪烁");
    expect(old.at(3).fillColor.isValid() && old.at(3).visible, "版本 1 缺的状态 3 补为灰色");
    // 颜色决策的图形颜色：只在设了时写出「s=」，往返不丢；没设的状态编码不变。
    states[0].strokeColor = QColor(0, 160, 255);
    const QString withStroke = DecisionPolicyCodec::encodeRemarkV2(states);
    const QList<DecisionStateEffect> stroked = DecisionPolicyCodec::decodeRemarkV2(withStroke);
    expect(withStroke.contains(QStringLiteral(",s=00a0ff")) &&
               stroked.at(0).strokeColor == QColor(0, 160, 255) &&
               !stroked.at(1).strokeColor.isValid(),
           "图形颜色往返");
    expect(!v2.contains(QStringLiteral("s=")), "没设图形颜色时编码与原来一样");
    const DisplayState lit =
        decideIndicator(QStringLiteral("lamp"), Credibility::Normal, 0, stroked);
    expect(lit.strokeColor == QColor(0, 160, 255), "非开关类的显示状态带图形颜色");
}

/* 数值量的显示格式：d+.dd、前后缀、正负号、不显示数值；运行时的遥测文字按图元上的格式拼。 */
void checkAnalogText() {
    AnalogTextFormat format;
    format.format = QStringLiteral("d+.dd");
    expect(formatAnalogText(12.345, format) == QStringLiteral("12.35"),
           "d+.dd 把 12.345 显示成 12.35");
    expect(formatAnalogText(-12.345, format) == QStringLiteral("-12.35"), "负数带「-」");
    format.showMinus = false;
    expect(formatAnalogText(-12.345, format) == QStringLiteral("12.35"), "不显示「-」时显示绝对值");
    format.showPlus = true;
    expect(formatAnalogText(3.0, format) == QStringLiteral("+3.00"), "显示「+」时正数带「+」");
    expect(formatAnalogText(-0.001, format) == QStringLiteral("0.00"), "舍入成 0 的不带符号");
    format.prefix = QStringLiteral("P=");
    format.suffix = QStringLiteral("MW");
    format.showPlus = false;
    expect(formatAnalogText(1.5, format) == QStringLiteral("P=1.50MW"), "前缀、后缀");
    format.showValue = false;
    expect(formatAnalogText(1.5, format) == QStringLiteral("P=MW"), "不显示数值时只有前后缀");
    AnalogTextFormat padded;
    padded.format = QStringLiteral("ddd.d");
    expect(formatAnalogText(7.25, padded) == QStringLiteral("007.3"), "ddd.d 整数位补足三位");
    padded.format = QStringLiteral("##.##");
    expect(formatAnalogText(7.256, padded) == QStringLiteral("7.26"), "##.## 两位小数，整数部分不补零");
    AnalogTextFormat hashes;
    hashes.format = QStringLiteral("##.###");
    expect(formatAnalogText(12.34567, hashes) == QStringLiteral("12.346") &&
               formatAnalogText(1234.5, hashes) == QStringLiteral("1234.500") &&
               analogFormatDecimals(QStringLiteral("#.#")) == 1,
           "##.### 按 # 的个数保留小数，整数位不限");
    expect(analogFormatDecimals(QString()) == 3, "没写格式时三位小数");
    expect(!analogFormatValid(QStringLiteral("x.yy")) &&
               analogFormatDecimals(QStringLiteral("d+.ddd")) == 3,
           "格式校验与小数位");

    TelemetryReading reading;
    reading.hasValue = true;
    reading.value = 12.345;
    reading.textFormat.format = QStringLiteral("d+.dd");
    reading.textFormat.suffix = QStringLiteral("kV");
    expect(decideTelemetry(reading).text == QStringLiteral("12.35kV"),
           "运行时遥测文字按图元上的格式");
    TelemetryReading plain;
    plain.hasValue = true;
    plain.value = 1.0;
    expect(decideTelemetry(plain).text == QStringLiteral("1.000"), "没配格式时三位小数");
}

/* 隐藏关联：遥信为 1 时图元不显示，为 0 时照常；画面里改过的策略在库里没有时用画面里的副本。 */
void checkHideLink() {
    SceneData scene;
    Element lamp;
    lamp.id = QStringLiteral("lamp");
    lamp.graId = 4002;
    lamp.hideLink.tableKind = PointTableKind::RtDigital;
    lamp.hideLink.signalId = 2002;
    QList<DecisionStateEffect> states;
    for (int i = 0; i < 4; ++i) states.append(DecisionStateEffect());
    states[1].fillColor = QColor(10, 20, 30);
    lamp.decision.signalKind = PointTableKind::RtDigital;
    lamp.decision.signalId = 2001;
    lamp.decision.POLID = 77;
    lamp.decision.remark = DecisionPolicyCodec::encodeRemarkV2(states);
    scene.elements().append(lamp);
    const QList<ElementBinding> bindings = compileBindings(scene, RuntimeCatalog());
    expect(bindings.size() == 1 && bindings.first().hidePointId == 2002, "隐藏关联编进绑定表");
    expect(bindings.first().states.at(1).fillColor == QColor(10, 20, 30),
           "库里没有的策略用画面里的副本");
    StubSource source;
    source.setDigital(2001, 1.0, 0, 5000);
    source.setDigital(2002, 0.0, 0, 5000);
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(bindings);
    refresher.refreshAt(5000);
    expect(refresher.stateOf(QStringLiteral("lamp")).visible, "隐藏关联为 0 时显示");
    source.setDigital(2002, 1.0, 0, 6000);
    refresher.refreshAt(6000);
    expect(!refresher.stateOf(QStringLiteral("lamp")).visible, "隐藏关联为 1 时不显示");
}

void checkRefresherMemory()
{
    StubSource source;
    source.setDigital(1001, 1.0, 0, 5000);
    ElementBinding sw;
    sw.elementId = QStringLiteral("sw1");
    sw.kind = RuntimeKind::Switch;
    sw.closedPointId = 1001;
    sw.states.append(DecisionStateEffect());
    sw.states.append(DecisionStateEffect());
    sw.states.append(DecisionStateEffect());
    sw.states.append(DecisionStateEffect());
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(QList<ElementBinding>() << sw);
    refresher.refreshAt(5000);
    expect(refresher.stateOf(QStringLiteral("sw1")).position == SwitchPosition::Closed, "首次刷新得到合位");
    source.setDigital(1001, 0.0, 0, 6000, true);
    refresher.refreshAt(6000);
    DisplayState s = refresher.stateOf(QStringLiteral("sw1"));
    expect(s.position == SwitchPosition::Open && s.blink, "变位后为分，断面未确认时闪烁");
    expect(refresher.confirmChange(QStringLiteral("sw1"), QStringLiteral("值班员")),
           "确认写入确认队列");
    expect(!refresher.stateOf(QStringLiteral("sw1")).blink, "断面清除未确认后停止闪烁");
    source.setConnected(false);
    refresher.refreshAt(6100);
    expect(refresher.stateOf(QStringLiteral("sw1")).interrupted, "断链后全部为通讯中断");
    expect(!refresher.connected(), "断链状态可查");
}

/* 画面上的中断提示：本画面多少个点通讯中断、哪些图元，依次定位；点恢复后数目随之变。 */
void checkInterruptionCount() {
    StubSource source;
    source.setDigital(1001, 1.0, 0, 5000);
    source.setAnalog(3001, 5.0, 0x80, 5000);
    QList<ElementBinding> bindings;
    ElementBinding sw;
    sw.elementId = QStringLiteral("sw");
    sw.kind = RuntimeKind::Switch;
    sw.closedPointId = 1001;
    ElementBinding lamp;
    lamp.elementId = QStringLiteral("lamp");
    lamp.kind = RuntimeKind::Indicator;
    lamp.closedPointId = 2001;
    ElementBinding value;
    value.elementId = QStringLiteral("value");
    value.kind = RuntimeKind::Telemetry;
    value.analogPointId = 3001;
    ElementBinding twin = lamp;
    twin.elementId = QStringLiteral("twin");
    bindings << sw << lamp << value << twin;
    for (int i = 0; i < bindings.size(); ++i) {
        for (int k = 0; k < 4; ++k) {
            bindings[i].states.append(DecisionStateEffect());
        }
    }
    SldRefresher refresher;
    int signalled = 0;
    QObject::connect(&refresher, &SldRefresher::interruptionChanged,
                     [&signalled](int, const QStringList &) { ++signalled; });
    refresher.setSource(&source);
    refresher.setBindings(bindings);
    refresher.refreshAt(5000);
    expect(refresher.interruptedPointCount() == 2,
           "读不到的遥信 2001 和品质无效的遥测 3001 共 2 个点中断（同一点只算一次）");
    expect(refresher.interruptedElements() == QStringList() << QStringLiteral("lamp")
                                                            << QStringLiteral("value")
                                                            << QStringLiteral("twin"),
           "中断的图元按画面次序列出");
    expect(signalled == 1, "中断有变化时发一次信号");
    expect(refresher.stateOf(QStringLiteral("value")).text == QStringLiteral("***"),
           "中断的数值量显示 ***");
    source.setDigital(2001, 0.0, 0, 6000);
    source.setAnalog(3001, 5.0, 0, 6000);
    source.setDigital(1001, 1.0, 0, 6000);
    refresher.refreshAt(6000);
    expect(refresher.interruptedPointCount() == 0 && refresher.interruptedElements().isEmpty() &&
               signalled == 2,
           "全部恢复后没有中断");
}

void checkPerformance()
{
    StubSource source;
    QList<ElementBinding> bindings;
    for (int i = 0; i < 2000; ++i) {
        source.setDigital(10000 + i, i % 2, 0, 1000);
        ElementBinding b;
        b.elementId = QStringLiteral("e%1").arg(i);
        b.kind = RuntimeKind::Indicator;
        b.closedPointId = 10000 + i;
        for (int k = 0; k < 4; ++k) b.states.append(DecisionStateEffect());
        bindings.append(b);
    }
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(bindings);
    QElapsedTimer timer;
    timer.start();
    refresher.refreshAt(1000);
    const qint64 elapsed = timer.elapsed();
    expect(elapsed <= 20, QStringLiteral("2000 点单次刷新耗时 %1 ms，超过 20 ms").arg(elapsed));
}

NodeGraphicsItem *nodeOf(const WiringScene &scene, const QString &elementId) {
    const QList<QGraphicsItem *> all = scene.items();
    for (int i = 0; i < all.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == elementId) {
            return node;
        }
    }
    return nullptr;
}

QString toolTipOf(const WiringScene &scene, const QString &elementId) {
    const NodeGraphicsItem *node = nodeOf(scene, elementId);
    return node != nullptr ? node->toolTip() : QString();
}

/* 大站一屏：3000 个图元、2999 根连线。上电首刷、断链、复链时全部图元一起变状态，
 * 场景按图元号找图元、重走连线都不能随图元数平方增长，否则这一下把界面线程卡住。 */
void checkScenePerformance() {
    const int count = 3000;
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;
    for (int i = 0; i < count; ++i) {
        Element element;
        element.id = QStringLiteral("e%1").arg(i);
        element.layerId = layer;
        element.label = element.id;
        element.graId = arp::symbols::SymbolKindBreaker;
        element.x = (i % 60) * 40.0;
        element.y = (i / 60) * 60.0;
        data.elements().append(element);
        if (i > 0) {
            Wire wire;
            wire.id = QStringLiteral("w%1").arg(i);
            wire.layerId = layer;
            wire.fromElementId = QStringLiteral("e%1").arg(i - 1);
            wire.fromPort = 1;
            wire.toElementId = element.id;
            wire.toPort = 0;
            data.wires().append(wire);
        }
    }
    WiringScene scene;
    scene.setRuntimeLook(true);
    QElapsedTimer timer;
    timer.start();
    scene.setDocument(&document);
    const qint64 built = timer.restart();
    for (int i = 0; i < count; ++i) {
        DisplayState state;
        state.elementId = QStringLiteral("e%1").arg(i);
        state.credibility = Credibility::Disconnected;
        state.interrupted = true;
        state.blink = i % 2 == 0;
        scene.applyDisplayState(state);
    }
    const qint64 applied = timer.restart();
    scene.setFlashPhase(true);
    const qint64 flashed = timer.elapsed();
    int stated = 0;
    int routed = 0;
    const QList<QGraphicsItem *> all = scene.items();
    for (int i = 0; i < all.size(); ++i) {
        const NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->hasDisplayState()) {
            ++stated;
        }
        const QGraphicsPathItem *wire = dynamic_cast<QGraphicsPathItem *>(all.at(i));
        if (wire != nullptr && wire->isVisible() && !wire->path().isEmpty()) {
            ++routed;
        }
    }
    expect(stated == count, QStringLiteral("全部图元收到状态：%1 / %2").arg(stated).arg(count));
    expect(routed == count - 1,
           QStringLiteral("全部连线按两端图元走线：%1 / %2").arg(routed).arg(count - 1));
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral(
               "arp_canvas_runtime_check: 3000 图元建图 %1 ms，全部变状态 %2 ms，闪烁翻转 %3 ms\n")
               .arg(built)
               .arg(applied)
               .arg(flashed);
    expect(built <= 1000, QStringLiteral("3000 图元建图耗时 %1 ms，超过 1000 ms").arg(built));
    expect(applied <= 100,
           QStringLiteral("3000 图元全部变状态耗时 %1 ms，超过 100 ms").arg(applied));
    expect(flashed <= 50, QStringLiteral("3000 图元闪烁翻转耗时 %1 ms，超过 50 ms").arg(flashed));
}

/* 编辑画面上鼠标停在图元上显示图元名和信号描述：库里的描述优先，其次是绑点时记下的名称，都没有才给
 * 表和信号号。运行画面不给提示（由悬停信息卡显示）。图元移出场景后，按图元号找不到它。 */
void checkToolTips() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const QStringList ids = QStringList() << QStringLiteral("cb") << QStringLiteral("pt");
    for (int i = 0; i < ids.size(); ++i) {
        Element element;
        element.id = ids.at(i);
        element.layerId = data.layers().first().id;
        element.label = ids.at(i);
        element.graId = arp::symbols::SymbolKindBreaker;
        element.x = i * 80.0;
        data.elements().append(element);
    }
    PointBinding yx;
    yx.elementId = QStringLiteral("cb");
    yx.tableKind = PointTableKind::RtDigital;
    yx.signalId = 104;
    yx.signalName = QStringLiteral("画面里记下的名称");
    data.setBinding(yx);
    PointBinding yc;
    yc.elementId = QStringLiteral("pt");
    yc.tableKind = PointTableKind::RtAnalog;
    yc.signalId = 7;
    data.setBinding(yc);

    WiringScene runtime;
    runtime.setRuntimeLook(true);
    runtime.setDocument(&document);
    expect(toolTipOf(runtime, QStringLiteral("cb")).isEmpty(),
           QStringLiteral("运行画面不给悬停提示（由信息卡显示）"));
    WiringScene scene;
    scene.setDocument(&document);
    expect(toolTipOf(scene, QStringLiteral("cb")) == QStringLiteral("cb\n画面里记下的名称"),
           QStringLiteral("没有库里的描述时用绑点时的名称：") +
               toolTipOf(scene, QStringLiteral("cb")));
    expect(toolTipOf(scene, QStringLiteral("pt")) == QStringLiteral("pt\n遥测 7"),
           QStringLiteral("都没有时给表和信号号：") + toolTipOf(scene, QStringLiteral("pt")));
    QHash<qint64, QString> digitalNames;
    digitalNames.insert(104, QStringLiteral("101 断路器合位"));
    QHash<qint64, QString> analogNames;
    analogNames.insert(7, QStringLiteral("35kV 母线 Ua"));
    scene.setPointNames(PointTableKind::RtDigital, digitalNames);
    scene.setPointNames(PointTableKind::RtAnalog, analogNames);
    expect(toolTipOf(scene, QStringLiteral("cb")) == QStringLiteral("cb\n101 断路器合位"),
           QStringLiteral("遥信图元显示库里的信号描述：") + toolTipOf(scene, QStringLiteral("cb")));
    expect(toolTipOf(scene, QStringLiteral("pt")) == QStringLiteral("pt\n35kV 母线 Ua"),
           QStringLiteral("遥测图元显示库里的信号描述：") + toolTipOf(scene, QStringLiteral("pt")));

    NodeGraphicsItem *gone = nodeOf(scene, QStringLiteral("pt"));
    scene.removeItem(gone);
    delete gone;
    DisplayState state;
    state.elementId = QStringLiteral("pt");
    state.text = QStringLiteral("35.1");
    scene.applyDisplayState(state);
    scene.setFlashPhase(false);
    scene.rebuildFromDocument();
    expect(toolTipOf(scene, QStringLiteral("pt")) == QStringLiteral("pt\n35kV 母线 Ua"),
           "重建后图元回到场景且描述不丢");
}

void checkSharedRoundTrip(const QString &hostExe)
{
    const QString instance = QStringLiteral("runtime_check_%1").arg(QCoreApplication::applicationPid());
    QProcess host;
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(hostExe,
                                    QStringList() << QStringLiteral("--instance") << instance
                                                  << QStringLiteral("--run-for-ms")
                                                  << QStringLiteral("15000"),
                                    &hostProg, &hostArgs);
    host.start(hostProg, hostArgs);
    expect(host.waitForStarted(5000), "宿主进程启动");
    arp::realtime::RtdbLiveDataSource source;
    QString error;
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (!source.attach(instance, &error) && waitTimer.elapsed() < 8000) {
        QThread::msleep(50);
    }
    expect(source.isAttached(), QStringLiteral("附着共享段：") + error);
    if (source.isAttached()) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        rtdb::DigitalValue yx;
        yx.YXSIGNALID = 1001;
        yx.REALVALUE = 1.0;
        yx.STATUS = 0;
        yx.CURRENTTIMETAG = now;
        expect(rtdb::RtdbMng::instance().writeYx(yx) == rtdb::kOk, "写入开关遥信");
        ElementBinding sw;
        sw.elementId = QStringLiteral("cb1");
        sw.kind = RuntimeKind::Switch;
        sw.closedPointId = 1001;
        for (int k = 0; k < 4; ++k) sw.states.append(DecisionStateEffect());
        SldRefresher refresher;
        refresher.setSource(&source);
        refresher.setBindings(QList<ElementBinding>() << sw);
        refresher.refreshAt(now);
        expect(refresher.stateOf(QStringLiteral("cb1")).position == SwitchPosition::Closed,
               "子进程写合位后，刷新器得到合位");
        yx.REALVALUE = 0.0;
        yx.CURRENTTIMETAG = now + 1;
        /* 未确认标志是 scada 回写的断面字段，测试里用同一条回写路径（updateYxImage）代替 scada。 */
        yx.unacked = 1;
        rtdb::RtdbMng::instance().updateYxImage(yx);
        refresher.refreshAt(now + 1);
        expect(refresher.stateOf(QStringLiteral("cb1")).position == SwitchPosition::Open,
               "子进程写分位后，图元变为分位");
        expect(refresher.stateOf(QStringLiteral("cb1")).blink, "分位变位断面未确认时闪烁");
        expect(refresher.confirmChange(QStringLiteral("cb1"), QStringLiteral("值班员")),
               "确认写入确认队列");
        rtdb::AckValue ack;
        const bool popped = rtdb::RtdbMng::instance().popAck(&ack);
        expect(popped && ack.YXSIGNALID == 1001 && ack.CURRENTTIMETAG == now + 1
                   && QString::fromUtf8(ack.ackPerson) == QStringLiteral("值班员"),
               "确认队列里是遥信号、变位时标与确认人");
        /* 没有 scada 在线时由测试代替它清断面的 unacked。 */
        yx.unacked = 0;
        rtdb::RtdbMng::instance().updateYxImage(yx);
        refresher.refreshAt(now + 1);
        expect(!refresher.stateOf(QStringLiteral("cb1")).blink, "断面清除未确认后不再闪烁");
        yx.CURRENTTIMETAG = now - 3600000;
        rtdb::RtdbMng::instance().writeYx(yx);
        refresher.refreshAt(now);
        expect(!refresher.stateOf(QStringLiteral("cb1")).interrupted,
               "一小时没变位、品质正常的遥信照常显示，不按时标判中断");
        yx.STATUS = 0x80;
        rtdb::RtdbMng::instance().writeYx(yx);
        refresher.refreshAt(now);
        expect(refresher.stateOf(QStringLiteral("cb1")).interrupted,
               "前置置了无效位的遥信按通讯中断显示");
    }
    rtdb::RtdbMng::instance().close();
    if (!host.waitForFinished(20000)) {
        host.kill();
        host.waitForFinished(3000);
    }
}

} // namespace

/* 名称标注（sld-style 第 6 节）在运行画面上：没挪过的按规范摆在图形右侧 8、垂直居中；挪过的在图元
 * 原点加保存的偏移处，图元动了跟着走；隐藏的、没挪过的避雷器不画名称；遥测值在名称下方一行；
 * 点名称等于点图元。 */
void checkNameLabels() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const struct {
        const char *id;
        qint64 graId;
        qreal x;
        bool placed;
        bool hidden;
    } rows[] = {
        {"auto", arp::symbols::SymbolKindBreaker, 0.0, false, false},
        {"moved", arp::symbols::SymbolKindBreaker, 200.0, true, false},
        {"hidden", arp::symbols::SymbolKindBreaker, 400.0, true, true},
        {"arrester", arp::symbols::SymbolKindArrester, 600.0, false, false},
        {"arrester2", arp::symbols::SymbolKindArrester, 800.0, true, false},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        Element element;
        element.id = QString::fromLatin1(rows[i].id);
        element.layerId = data.layers().first().id;
        element.label = QStringLiteral("名称%1").arg(i);
        element.graId = rows[i].graId;
        element.x = rows[i].x;
        element.y = 100.0;
        element.nameLabel.placed = rows[i].placed;
        element.nameLabel.dx = 30.0;
        element.nameLabel.dy = -40.0;
        element.nameLabel.hidden = rows[i].hidden;
        data.elements().append(element);
    }
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    NameLabelItem *autoLabel = scene.nameLabelOf(QStringLiteral("auto"));
    NameLabelItem *moved = scene.nameLabelOf(QStringLiteral("moved"));
    if (autoLabel == nullptr || moved == nullptr || autoLabel->node() == nullptr) {
        expect(false, QStringLiteral("运行画面的图元带名称标注"));
        return;
    }
    const QRectF body = autoLabel->node()->sceneSymbolRect();
    const QRectF name = autoLabel->mapRectToScene(autoLabel->nameRect());
    expect(qAbs(name.left() - body.right() - 8.0) < 0.01 &&
               qAbs(name.center().y() - body.center().y()) < 0.01,
           QStringLiteral("没挪过的名称在图形右侧 8、垂直居中"));
    expect(QLineF(moved->pos(), QPointF(230.0, 60.0)).length() < 0.01,
           QStringLiteral("挪过的名称在图元原点加偏移处"));
    moved->node()->setPos(250.0, 150.0);
    expect(QLineF(moved->pos(), QPointF(280.0, 110.0)).length() < 0.01,
           QStringLiteral("图元动了名称跟着走"));
    expect(autoLabel->nameShown() && moved->nameShown() &&
               !scene.nameLabelOf(QStringLiteral("hidden"))->nameShown() &&
               !scene.nameLabelOf(QStringLiteral("arrester"))->nameShown() &&
               scene.nameLabelOf(QStringLiteral("arrester2"))->nameShown(),
           QStringLiteral("隐藏的、没挪过的避雷器不画名称，其余画"));

    const QRectF before = autoLabel->boundingRect();
    DisplayState state;
    state.elementId = QStringLiteral("auto");
    state.text = QStringLiteral("12.50");
    scene.applyDisplayState(state);
    const QRectF after = autoLabel->boundingRect();
    expect(after.bottom() > before.bottom() + 10.0 && after.top() == before.top(),
           QStringLiteral("遥测值写在名称下方一行"));

    QStringList clicked;
    QObject::connect(&scene, &WiringScene::elementSelectionChanged,
                     [&clicked](const QString &id) { clicked << id; });
    QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
    press.setScenePos(name.center());
    press.setButton(Qt::LeftButton);
    press.setButtons(Qt::LeftButton);
    QCoreApplication::sendEvent(&scene, &press);
    expect(clicked == QStringList(QStringLiteral("auto")), QStringLiteral("点名称等于点图元"));
}

/* 悬停信息卡的内容（sld-runtime 第 6 节）：设备名取设备表，厂站、间隔；双点开关的合位、分位、关联的
 * 遥控、隐藏关联各一行，带当前值、品质、时标；遥测带单位；遥控图元只有描述；没有关联的不弹；
 * 品质变了下一次刷新后卡上跟着变。 */
void checkElementInfo() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;
    const struct {
        const char *id;
        qint64 graId;
    } rows[] = {{"cb", arp::symbols::SymbolKindBreaker},
                {"pt", arp::symbols::SymbolKindBreaker},
                {"plain", arp::symbols::SymbolKindBreaker},
                {"yk", arp::symbols::SymbolKindBreaker}};
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        Element element;
        element.id = QString::fromLatin1(rows[i].id);
        element.layerId = layer;
        element.label = element.id;
        element.graId = rows[i].graId;
        element.x = i * 100.0;
        data.elements().append(element);
    }
    data.elements()[0].equipId = 9;
    data.elements()[0].hideLink.tableKind = PointTableKind::RtDigital;
    data.elements()[0].hideLink.signalId = 106;
    data.elements()[0].hideLink.signalName = QStringLiteral("画面里的隐藏关联");
    data.elements()[1].graId = 0;
    const struct {
        const char *id;
        PointTableKind kind;
        qint64 signal;
    } binds[] = {{"cb", PointTableKind::RtDigital, 104},
                 {"pt", PointTableKind::RtAnalog, 7},
                 {"yk", PointTableKind::RtControl, 300}};
    for (size_t i = 0; i < sizeof(binds) / sizeof(binds[0]); ++i) {
        PointBinding binding;
        binding.elementId = QString::fromLatin1(binds[i].id);
        binding.tableKind = binds[i].kind;
        binding.signalId = binds[i].signal;
        data.setBinding(binding);
    }
    RuntimeCatalog catalog;
    DigitalPointInfo doublePoint;
    doublePoint.pointType = kDoublePointType;
    doublePoint.closedPointId = 104;
    doublePoint.openPointId = 105;
    catalog.digital.insert(104, doublePoint);
    catalog.digitalNames.insert(104, QStringLiteral("844 合位"));
    catalog.digitalNames.insert(105, QStringLiteral("844 分位"));
    catalog.linkedControlByYx.insert(104, 300);
    catalog.controlNames.insert(300, QStringLiteral("844 遥控"));
    catalog.analogNames.insert(7, QStringLiteral("35kV 母线 Uab"));
    catalog.analogUnits.insert(7, QStringLiteral("kV"));
    EquipPlace equip;
    equip.name = QStringLiteral("844 断路器");
    equip.bayId = 2;
    catalog.equips.insert(9, equip);
    catalog.bayNames.insert(2, QStringLiteral("844 间隔"));
    catalog.siteByBay.insert(2, 1);
    catalog.siteNames.insert(1, QStringLiteral("合成变电站"));

    StubSource source;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    source.setDigital(104, 1.0, 0, now);
    source.setDigital(105, 0.0, 0, now);
    source.setDigital(106, 0.0, 0, now);
    source.setAnalog(7, 36.512, 0, now);
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compileBindings(data, catalog));
    refresher.refreshAt(now);

    const ElementInfo cb = describeElement(data, catalog, &refresher, QStringLiteral("cb"));
    QStringList roles;
    for (int i = 0; i < cb.lines.size(); ++i) {
        roles << cb.lines.at(i).role + QLatin1Char(':') + cb.lines.at(i).name;
    }
    expect(cb.name == QStringLiteral("844 断路器") && cb.site == QStringLiteral("合成变电站") &&
               cb.bay == QStringLiteral("844 间隔"),
           QStringLiteral("信息卡：设备名、厂站、间隔"));
    expect(roles == QStringList() << QStringLiteral("合位:844 合位")
                                  << QStringLiteral("分位:844 分位")
                                  << QStringLiteral("遥控:844 遥控")
                                  << QStringLiteral("隐藏关联:画面里的隐藏关联"),
           QStringLiteral("信息卡：合位、分位、遥控、隐藏关联各一行：") +
               roles.join(QLatin1Char(',')));
    expect(cb.lines.size() == 4 && cb.lines.at(0).hasReading &&
               cb.lines.at(0).value == QStringLiteral("1") &&
               cb.lines.at(0).credibility == Credibility::Normal && cb.lines.at(0).time.isValid() &&
               !cb.lines.at(2).hasReading && cb.position == QStringLiteral("合"),
           QStringLiteral("信息卡：合位的值、品质、时标，遥控没有读数，开关位置为合"));
    expect(cb.digitalIds == QList<qint64>() << 104 << 105 << 106,
           QStringLiteral("信息卡：按合位、分位、隐藏关联的遥信找告警"));

    const ElementInfo pt = describeElement(data, catalog, &refresher, QStringLiteral("pt"));
    expect(pt.lines.size() == 1 && pt.lines.first().value == QStringLiteral("36.512 kV") &&
               pt.lines.first().name == QStringLiteral("35kV 母线 Uab"),
           QStringLiteral("信息卡：遥测带单位"));
    const ElementInfo yk = describeElement(data, catalog, &refresher, QStringLiteral("yk"));
    expect(yk.lines.size() == 1 && yk.lines.first().role == QStringLiteral("遥控") &&
               yk.lines.first().name == QStringLiteral("844 遥控") && !yk.lines.first().hasReading,
           QStringLiteral("信息卡：遥控图元只有描述"));
    expect(describeElement(data, catalog, &refresher, QStringLiteral("plain")).lines.isEmpty(),
           QStringLiteral("信息卡：没有关联的图元不弹"));

    source.setDigital(104, 1.0, 0x80, now);
    refresher.refreshAt(now);
    const ElementInfo invalid =
        describeElement(data, catalog, &refresher, QStringLiteral("cb"));
    expect(!invalid.lines.isEmpty() && invalid.lines.first().credibility == Credibility::Invalid &&
               credibilityText(invalid.lines.first().credibility) == QStringLiteral("无效"),
           QStringLiteral("信息卡：品质变了刷新后跟着变"));
    source.setConnected(false);
    refresher.refreshAt(now);
    const ElementInfo cut = describeElement(data, catalog, &refresher, QStringLiteral("cb"));
    expect(!cut.lines.isEmpty() &&
               credibilityText(cut.lines.first().credibility) == QStringLiteral("中断"),
           QStringLiteral("信息卡：断链时品质为中断"));
}

/* 人工置数、封锁（sld-runtime 第 7 节）：Substituted、Blocked
 * 两位不算品质无效，封锁的点时标不动也不算 过期；图元的 manual 是 1 置数、2
 * 封锁；信息卡的品质写「置数」「封锁」；别的品质位照样算无效。 */
void checkManualMarks() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element element;
    element.id = QStringLiteral("cb");
    element.layerId = data.layers().first().id;
    element.label = element.id;
    element.graId = arp::symbols::SymbolKindBreaker;
    data.elements().append(element);
    PointBinding binding;
    binding.elementId = element.id;
    binding.tableKind = PointTableKind::RtDigital;
    binding.signalId = 104;
    data.setBinding(binding);
    const RuntimeCatalog catalog;
    StubSource source;
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compileBindings(data, catalog));
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    source.setDigital(104, 1.0, 0x20, now);
    refresher.refreshAt(now);
    DisplayState state = refresher.stateOf(QStringLiteral("cb"));
    expect(state.manual == 1 && !state.interrupted && state.credibility == Credibility::Normal,
           QStringLiteral("置数的点按正常显示，标记为置数"));
    const ElementInfo set = describeElement(data, catalog, &refresher, QStringLiteral("cb"));
    expect(!set.lines.isEmpty() && qualityText(set.lines.first()) == QStringLiteral("置数"),
           QStringLiteral("信息卡的品质写置数"));

    source.setDigital(104, 1.0, 0x10, now - 3600000);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("cb"));
    expect(state.manual == 2 && !state.interrupted, QStringLiteral("封锁的点时标不动也不算过期"));

    source.setDigital(104, 1.0, 0xA0, now);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("cb"));
    expect(state.interrupted && state.manual == 1,
           QStringLiteral("置数的点带上无效位照样算通讯中断"));

    source.setDigital(104, 1.0, 0x21, now);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("cb"));
    expect(!state.interrupted && state.manual == 1, QStringLiteral("溢出位不算通讯中断"));
}

/* 实时曲线（用户 2026-11-17）：刷新器按配置的各条遥测取样，第一条没配遥测时用图元的曲线关联；
 * 横坐标是横轴刻度值，右端是最新的样；品质无效的样是缺数；超出横轴范围的旧样丢掉；
 * 运行画面上曲线元件按缺省 440×240 画整张图，收到样点。 */
void checkChartSamples() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element element;
    element.id = QStringLiteral("trend");
    element.layerId = data.layers().first().id;
    element.graId = arp::symbols::SymbolKindRealtimeCurve;
    ChartStyle style = defaultChartStyle(element.graId);
    resizeCurves(&style, 2);
    style.curves[1].signalId = 202;
    element.chart.style = style;
    data.elements().append(element);
    PointBinding binding;
    binding.elementId = element.id;
    binding.tableKind = PointTableKind::RtAnalog;
    binding.signalId = 201;
    data.setBinding(binding);
    const QList<ElementBinding> compiled = compileBindings(data, RuntimeCatalog());
    expect(compiled.size() == 1 && compiled.first().kind == RuntimeKind::Chart &&
               compiled.first().chartPointIds == (QList<qint64>() << 201 << 202) &&
               compiled.first().chartWindowMs == 3600000 && compiled.first().chartXMax == 60.0,
           QStringLiteral("实时曲线编成曲线绑定：两条曲线的遥测、横轴一小时"));

    StubSource source;
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compiled);
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    QObject::connect(&refresher, &SldRefresher::chartSampled, &scene,
                     &WiringScene::applyChartSeries);
    QList<ChartSeries> last;
    int emitted = 0;
    QObject::connect(
        &refresher, &SldRefresher::chartSampled,
        [&last, &emitted](const QString &id, const QList<ChartSeries> &series, qint64) {
            if (id == QStringLiteral("trend")) {
                last = series;
                ++emitted;
            }
        });
    const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
    source.setAnalog(201, 10.0, 0, t0);
    source.setAnalog(202, 20.0, 0, t0);
    refresher.refreshAt(t0);
    source.setAnalog(201, 11.0, 0, t0 + 10000);
    source.setAnalog(202, 21.0, arp::realtime::kLiveQualityInvalid, t0 + 10000);
    refresher.refreshAt(t0 + 10000);
    const bool shape = last.size() == 2 && last.at(0).size() == 2 && last.at(1).size() == 2;
    expect(emitted == 2 && shape, QStringLiteral("每个周期发一次两条曲线的样点"));
    if (shape) {
        expect(last.at(0).last() == QPointF(60.0, 11.0) &&
                   qAbs(last.at(0).first().x() - (60.0 - 10.0 / 60.0)) < 1e-9 &&
                   last.at(0).first().y() == 10.0,
               QStringLiteral("横坐标按横轴刻度值，右端是最新的样"));
        expect(last.at(1).first().y() == 20.0 && std::isnan(last.at(1).last().y()),
               QStringLiteral("品质无效的样记缺数，曲线在那里断开"));
    }
    source.setAnalog(201, 12.0, 0, t0 + 3700000);
    source.setAnalog(202, 22.0, 0, t0 + 3700000);
    refresher.refreshAt(t0 + 3700000);
    expect(last.size() == 2 && last.at(0).size() == 1 && last.at(0).first() == QPointF(60.0, 12.0),
           QStringLiteral("超出一小时的旧样丢掉"));

    NodeGraphicsItem *node = nullptr;
    const QList<QGraphicsItem *> items = scene.items();
    for (int k = 0; k < items.size() && node == nullptr; ++k) {
        NodeGraphicsItem *candidate = dynamic_cast<NodeGraphicsItem *>(items.at(k));
        if (candidate != nullptr && candidate->elementId() == QStringLiteral("trend")) {
            node = candidate;
        }
    }
    expect(node != nullptr && node->isChart() && node->symbolRect().size() == QSizeF(440.0, 240.0),
           QStringLiteral("运行画面的实时曲线按 440×240 画整张图"));
}

/* 运行画面画基本图形（用户 2026-11-17，控件要在运行画面上能点）：文字、控件按编辑时的画法画，
 * 不能拖、不能选；连了画面跳转或系统量的控件是手形光标；「系统时间」显示当前时刻并随闪烁相位
 * 刷新；「遥控性质」按画面的遥控允许显示；点控件发出选择变化。 */
void checkRuntimeShapes() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;
    struct Row {
        const char *id;
        const char *shape;
        int linkType;
        SystemFunction function;
        qreal x;
    };
    const Row rows[] = {
        {"text", "text", 0, SystemFunction::SystemTime, 0.0},
        {"jump", "button", 1, SystemFunction::SystemTime, 200.0},
        {"clock", "button", 2, SystemFunction::SystemTime, 400.0},
        {"nature", "button", 2, SystemFunction::ControlNature, 600.0},
        {"reset", "button", 2, SystemFunction::StationReset, 800.0},
    };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        Element element;
        element.id = QString::fromLatin1(rows[i].id);
        element.layerId = layer;
        element.kind = QLatin1String(kShapeKindPrefix) + QLatin1String(rows[i].shape);
        element.label = QStringLiteral("控件");
        element.x = rows[i].x;
        element.y = 100.0;
        element.style.linkType = rows[i].linkType;
        element.style.targetPicId = rows[i].linkType == 1 ? 7 : 0;
        element.style.systemFunction = static_cast<int>(rows[i].function);
        data.elements().append(element);
    }
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    bool all = true;
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); ++i) {
        ShapeItem *item = scene.runtimeShape(QString::fromLatin1(rows[i].id));
        all = all && item != nullptr && !(item->flags() & QGraphicsItem::ItemIsMovable) &&
              !(item->flags() & QGraphicsItem::ItemIsSelectable);
    }
    expect(all, QStringLiteral("运行画面画出文字和控件，不能拖、不能选"));
    ShapeItem *text = scene.runtimeShape(QStringLiteral("text"));
    ShapeItem *jump = scene.runtimeShape(QStringLiteral("jump"));
    ShapeItem *clock = scene.runtimeShape(QStringLiteral("clock"));
    ShapeItem *nature = scene.runtimeShape(QStringLiteral("nature"));
    if (text == nullptr || jump == nullptr || clock == nullptr || nature == nullptr) {
        return;
    }
    expect(
        !text->hasCursor() && jump->hasCursor() && jump->cursor().shape() == Qt::PointingHandCursor,
        QStringLiteral("连了画面跳转的控件是手形光标，文字不是"));
    const QRegularExpression time(QStringLiteral("^\\d{4}-\\d{2}-\\d{2} \\d{2}:\\d{2}:\\d{2}$"));
    expect(time.match(clock->displayText()).hasMatch(),
           QStringLiteral("「系统时间」控件显示当前时刻：") + clock->displayText());
    clock->setDisplayText(QString());
    scene.setFlashPhase(false);
    expect(time.match(clock->displayText()).hasMatch(),
           QStringLiteral("「系统时间」随闪烁相位刷新"));
    expect(nature->displayText() == QStringLiteral("监护遥控"),
           QStringLiteral("画面允许遥控时「遥控性质」显示监护遥控：") + nature->displayText());

    QStringList clicked;
    QObject::connect(&scene, &WiringScene::elementSelectionChanged,
                     [&clicked](const QString &id) { clicked << id; });
    QGraphicsSceneMouseEvent press(QEvent::GraphicsSceneMousePress);
    press.setScenePos(jump->mapRectToScene(jump->body()).center());
    press.setButton(Qt::LeftButton);
    press.setButtons(Qt::LeftButton);
    QCoreApplication::sendEvent(&scene, &press);
    expect(clicked == QStringList(QStringLiteral("jump")), QStringLiteral("点控件发出选择变化"));

    data.props().allowControl = false;
    scene.setDocument(&document);
    ShapeItem *refused = scene.runtimeShape(QStringLiteral("nature"));
    expect(refused != nullptr && refused->displayText() == QStringLiteral("禁止遥控"),
           QStringLiteral("画面不允许遥控时「遥控性质」显示禁止遥控"));
    Element legacy;
    legacy.kind = QLatin1String(kShapeKindPrefix) + QStringLiteral("button");
    legacy.style.targetPicId = 3;
    expect(controlLinkOf(legacy) == ControlLink::Picture,
           QStringLiteral("只设了跳转画面的旧按钮照旧是画面跳转"));

    // 遥测数值框（@shape:analog）在运行画面上以 ShapeItem 显示实时值、越限反色与人工置数标记。
    Document analogDoc;
    analogDoc.sceneData().ensureDefaultLayers();
    Element analogBox;
    analogBox.id = QStringLiteral("ycbox");
    analogBox.layerId = analogDoc.sceneData().layers().first().id;
    analogBox.kind = QLatin1String(kShapeKindPrefix) + QStringLiteral("analog");
    analogBox.x = 120.0;
    analogBox.y = 80.0;
    analogBox.width = 180.0;
    analogBox.height = 36.0;
    analogBox.style.prefix = QStringLiteral("Ia=");
    analogBox.style.suffix = QStringLiteral("A");
    analogBox.style.valueFormat = QStringLiteral("###.#");
    analogDoc.sceneData().elements().append(analogBox);
    Element narrowTable;
    narrowTable.id = QStringLiteral("yxtbl");
    narrowTable.layerId = analogDoc.sceneData().layers().first().id;
    narrowTable.graId = arp::symbols::SymbolKindDigitalTable;
    narrowTable.label = QStringLiteral("遥信表");
    narrowTable.x = 120.0;
    narrowTable.y = 200.0;
    narrowTable.width = 240.0;
    narrowTable.height = 160.0;
    analogDoc.sceneData().elements().append(narrowTable);

    WiringScene analogScene;
    analogScene.setRuntimeLook(true);
    analogScene.setDocument(&analogDoc);
    ShapeItem *ycItem = analogScene.runtimeShape(QStringLiteral("ycbox"));
    expect(ycItem != nullptr && analogScene.nameLabelOf(QStringLiteral("ycbox")) == nullptr,
           QStringLiteral("运行画面 @shape:analog 走 ShapeItem，不落入空 NodeGraphicsItem"));
    if (ycItem != nullptr) {
        DisplayState st;
        st.elementId = QStringLiteral("ycbox");
        st.text = QStringLiteral("Ia=68.5A");
        st.overLimit = true;
        st.blink = true;
        st.manual = 1;
        analogScene.applyDisplayState(st);
        expect(ycItem->hasDisplayState() && ycItem->displayState().text == QStringLiteral("Ia=68.5A")
                   && ycItem->displayState().overLimit && ycItem->displayState().manual == 1,
               QStringLiteral("@shape:analog 接收实时 DisplayState（值/越限/置数）"));
    }
    NameLabelItem *tblLabel = analogScene.nameLabelOf(QStringLiteral("yxtbl"));
    NodeGraphicsItem *tblNode = tblLabel != nullptr ? tblLabel->node() : nullptr;
    expect(tblLabel != nullptr && tblNode != nullptr
               && tblLabel->pos().y() < tblNode->sceneSymbolRect().top()
               && qAbs(tblLabel->pos().x() - tblNode->sceneSymbolRect().left()) < 0.5,
           QStringLiteral("宽小于两倍高的信号表格名称仍摆在左上上方，不挤出右侧"));
}

/* A/B 双网元件（用户 2026-11-17）：编成双网绑定，A网、B网按遥信值和品质得出正常、中断、数据无效，
 * 没关联的一路是 0；有一路数据无效就算通讯中断；面板自己写名称，不挂名称标注。 */
void checkDualNetRuntime() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element element;
    element.id = QStringLiteral("net");
    element.layerId = data.layers().first().id;
    element.label = QStringLiteral("合成装置");
    element.graId = arp::symbols::SymbolKindDualNetDevice;
    element.netAYxId = 301;
    element.netBYxId = 302;
    data.elements().append(element);
    Element half = element;
    half.id = QStringLiteral("half");
    half.netBYxId = 0;
    half.x = 400.0;
    data.elements().append(half);
    const QList<ElementBinding> compiled = compileBindings(data, RuntimeCatalog());
    expect(compiled.size() == 2 && compiled.first().kind == RuntimeKind::DualNet &&
               compiled.first().closedPointId == 301 && compiled.first().openPointId == 302,
           QStringLiteral("双网元件编成双网绑定，A网、B网遥信各一路"));
    StubSource source;
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compiled);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    source.setDigital(301, 1.0, 0, now);
    source.setDigital(302, 0.0, 0, now);
    refresher.refreshAt(now);
    DisplayState state = refresher.stateOf(QStringLiteral("net"));
    const DisplayState halfState = refresher.stateOf(QStringLiteral("half"));
    expect(state.netA == 1 && state.netB == 2 && !state.interrupted && halfState.netA == 1 &&
               halfState.netB == 0,
           QStringLiteral("A网值 1 正常、B网值 0 中断，没关联的一路是 0"));
    source.setDigital(302, 1.0, arp::realtime::kLiveQualityInvalid, now);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("net"));
    expect(state.netB == 3 && state.interrupted,
           QStringLiteral("B网品质无效记数据无效，算通讯中断"));
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    expect(scene.nameLabelOf(QStringLiteral("net")) == nullptr,
           QStringLiteral("双网元件把名称写在面板里，不另挂名称标注"));
}

/* 新能源动态元件（用户 2026-11-17）：编成动态绑定，主测点是数据关联、辅助测点是图元上记的；
 * 字按显示格式写、后面跟单位；主测点不可信时字是 *** 并算通讯中断，辅助测点不可信只把它的字写 ***；
 * 风机出力有出力时叶片转动，没出力不转。 */
void checkGauges() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element soc;
    soc.id = QStringLiteral("soc");
    soc.layerId = data.layers().first().id;
    soc.graId = arp::symbols::SymbolKindStorageSoc;
    soc.auxYcId = 402;
    soc.style.valueFormat = QStringLiteral("##.#");
    data.elements().append(soc);
    Element wind;
    wind.id = QStringLiteral("wind");
    wind.layerId = soc.layerId;
    wind.graId = arp::symbols::SymbolKindWindOutput;
    wind.fullScale = 3.0;
    wind.x = 300.0;
    data.elements().append(wind);
    PointBinding main;
    main.elementId = soc.id;
    main.tableKind = PointTableKind::RtAnalog;
    main.signalId = 401;
    data.setBinding(main);
    PointBinding output = main;
    output.elementId = wind.id;
    output.signalId = 403;
    data.setBinding(output);
    RuntimeCatalog catalog;
    catalog.analogUnits.insert(401, QStringLiteral("%"));
    catalog.analogUnits.insert(402, QStringLiteral("MW"));
    const QList<ElementBinding> compiled = compileBindings(data, catalog);
    expect(compiled.size() == 2 && compiled.first().kind == RuntimeKind::Gauge &&
               compiled.first().analogPointId == 401 && compiled.first().auxPointId == 402 &&
               compiled.first().unit == QStringLiteral("%") &&
               compiled.first().auxUnit == QStringLiteral("MW"),
           QStringLiteral("新能源动态元件编成动态绑定：主测点、辅助测点和单位"));
    StubSource source;
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compiled);
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    QObject::connect(&refresher, &SldRefresher::stateChanged, &scene,
                     &WiringScene::applyDisplayState);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    source.setAnalog(401, 76.54, 0, now);
    source.setAnalog(402, -1.25, 0, now);
    source.setAnalog(403, 1.5, 0, now);
    refresher.refreshAt(now);
    DisplayState state = refresher.stateOf(QStringLiteral("soc"));
    expect(state.hasValue && state.value == 76.54 && state.text == QStringLiteral("76.5 %") &&
               state.hasAux && state.auxValue == -1.25 &&
               state.auxText.endsWith(QStringLiteral(" MW")) && !state.interrupted,
           QStringLiteral("SOC 按 ##.# 写成 76.5 %，充放电功率带单位：") + state.text +
               QStringLiteral(" / ") + state.auxText);
    source.setAnalog(402, 1.0, arp::realtime::kLiveQualityInvalid, now);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("soc"));
    expect(state.hasValue && !state.hasAux && state.auxText == QStringLiteral("***") &&
               !state.interrupted,
           QStringLiteral("辅助测点无效只把它的字写 ***，不算通讯中断"));
    source.setAnalog(401, 1.0, arp::realtime::kLiveQualityInvalid, now);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("soc"));
    expect(!state.hasValue && state.text == QStringLiteral("***") && state.interrupted,
           QStringLiteral("主测点无效时字是 ***，算通讯中断"));

    NodeGraphicsItem *turbine = nullptr;
    NameLabelItem *socLabel = nullptr;
    const QList<QGraphicsItem *> items = scene.items();
    for (int k = 0; k < items.size(); ++k) {
        NodeGraphicsItem *candidate = dynamic_cast<NodeGraphicsItem *>(items.at(k));
        if (candidate != nullptr && candidate->elementId() == QStringLiteral("wind")) {
            turbine = candidate;
        }
        NameLabelItem *lbl = dynamic_cast<NameLabelItem *>(items.at(k));
        if (lbl != nullptr && lbl->elementId() == QStringLiteral("soc")) {
            socLabel = lbl;
        }
    }
    expect(socLabel != nullptr && socLabel->shape().isEmpty(),
           QStringLiteral("新能源动态元件自绘数值，NameLabelItem 不再额外叠加重复数值框"));
    expect(turbine != nullptr && turbine->advanceAnimation(0.1),
           QStringLiteral("风机有出力时叶片转动"));
    // 储能：充放电功率有效、不为 0 时人字箭头走；功率无效（上面已置无效）时不走。
    NodeGraphicsItem *storage = nullptr;
    for (int k = 0; k < items.size(); ++k) {
        NodeGraphicsItem *candidate = dynamic_cast<NodeGraphicsItem *>(items.at(k));
        if (candidate != nullptr && candidate->elementId() == QStringLiteral("soc")) {
            storage = candidate;
        }
    }
    expect(storage != nullptr && !storage->advanceAnimation(0.1),
           QStringLiteral("储能充放电功率无效时箭头不走"));
    source.setAnalog(401, 76.54, 0, now);
    source.setAnalog(402, -1.25, 0, now);
    refresher.refreshAt(now);
    expect(storage != nullptr && storage->advanceAnimation(0.1),
           QStringLiteral("储能充电时箭头走"));
    source.setAnalog(402, 0.0, 0, now);
    refresher.refreshAt(now);
    expect(storage != nullptr && !storage->advanceAnimation(0.1),
           QStringLiteral("储能待机时箭头不走"));
    source.setAnalog(403, 0.0, 0, now);
    refresher.refreshAt(now);
    expect(turbine != nullptr && !turbine->advanceAnimation(0.1),
           QStringLiteral("风机没出力时叶片不转"));
}

/* 厂站高频补充的元件（2026-11-29）：负荷开关（含横向）按开关绑（合、分、不定、闪烁、遥控）；
 * 四遥显示的表盘、棒图、潮流方向、档位按动态元件绑，越限（限值同遥测显示）给 overLimit。 */
void checkStationKinds() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const qint64 kinds[] = {
        arp::symbols::SymbolKindLoadSwitch, arp::symbols::SymbolKindLoadSwitchHorizontal,
        arp::symbols::SymbolKindDialGauge,  arp::symbols::SymbolKindBarGauge,
        arp::symbols::SymbolKindPowerFlow,  arp::symbols::SymbolKindTapChanger};
    const qint64 points[] = {701, 702, 711, 712, 713, 714};
    for (int i = 0; i < 6; ++i) {
        Element element;
        element.id = QStringLiteral("k%1").arg(kinds[i]);
        element.layerId = data.layers().first().id;
        element.graId = kinds[i];
        element.x = 100.0 * i;
        // 主变档位按 8421 BCD 采集（用户 2026-11-30「挡位需要支撑 8421bcd 码解析」）。
        if (kinds[i] == arp::symbols::SymbolKindTapChanger) {
            element.style.valueFormat = QStringLiteral("BCD");
        }
        data.elements().append(element);
        PointBinding binding;
        binding.elementId = element.id;
        binding.tableKind = i < 2 ? PointTableKind::RtDigital : PointTableKind::RtAnalog;
        binding.signalId = points[i];
        data.setBinding(binding);
    }
    RuntimeCatalog catalog;
    AnalogLimits limits;
    limits.hasTop = true;
    limits.top = 80.0;
    catalog.analog.insert(711, limits);
    catalog.analog.insert(712, limits);
    const QList<ElementBinding> compiled = compileBindings(data, catalog);
    int switches = 0;
    int gauges = 0;
    for (int i = 0; i < compiled.size(); ++i) {
        switches += compiled.at(i).kind == RuntimeKind::Switch ? 1 : 0;
        gauges += compiled.at(i).kind == RuntimeKind::Gauge ? 1 : 0;
    }
    expect(compiled.size() == 6 && switches == 2 && gauges == 4,
           QStringLiteral("负荷开关（含横向）按开关绑，四个监视元件按动态元件绑：%1 / %2")
               .arg(switches)
               .arg(gauges));
    StubSource source;
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compiled);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    source.setDigital(701, 1.0, 0, now);
    source.setDigital(702, 0.0, 0, now);
    source.setAnalog(711, 92.0, 0, now);
    source.setAnalog(712, 40.0, 0, now);
    source.setAnalog(713, -12.5, 0, now);
    source.setAnalog(714, 9.0, 0, now);
    refresher.refreshAt(now);
    const QString dial = QStringLiteral("k%1").arg(arp::symbols::SymbolKindDialGauge);
    const QString bar = QStringLiteral("k%1").arg(arp::symbols::SymbolKindBarGauge);
    const QString flow = QStringLiteral("k%1").arg(arp::symbols::SymbolKindPowerFlow);
    expect(
        refresher.stateOf(QStringLiteral("k%1").arg(arp::symbols::SymbolKindLoadSwitch)).position ==
                SwitchPosition::Closed &&
            refresher
                    .stateOf(
                        QStringLiteral("k%1").arg(arp::symbols::SymbolKindLoadSwitchHorizontal))
                    .position == SwitchPosition::Open,
        QStringLiteral("负荷开关按遥信画合、分"));
    expect(refresher.stateOf(dial).overLimit && refresher.stateOf(dial).hasValue &&
               !refresher.stateOf(bar).overLimit && refresher.stateOf(bar).hasValue,
           QStringLiteral("表盘超上限给越限，棒图在限内不越限"));
    expect(refresher.stateOf(flow).hasValue && refresher.stateOf(flow).value == -12.5 &&
               !refresher.stateOf(flow).overLimit,
           QStringLiteral("潮流方向带负值（反向），没配限值不越限"));
    // 潮流方向箭杆里的人字按功率走（用户 2026-12-04）：反向也走，待机、数据不可信不走。
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    QObject::connect(&refresher, &SldRefresher::stateChanged, &scene,
                     &WiringScene::applyDisplayState);
    source.setAnalog(713, -20.0, 0, now);
    refresher.refreshAt(now);
    NodeGraphicsItem *arrow = nullptr;
    const QList<QGraphicsItem *> items = scene.items();
    for (int k = 0; k < items.size(); ++k) {
        NodeGraphicsItem *candidate = dynamic_cast<NodeGraphicsItem *>(items.at(k));
        if (candidate != nullptr && candidate->elementId() == flow) {
            arrow = candidate;
        }
    }
    expect(arrow != nullptr && arrow->advanceAnimation(0.1), QStringLiteral("潮流反向时人字走"));
    source.setAnalog(713, 0.0, 0, now);
    refresher.refreshAt(now);
    expect(arrow != nullptr && !arrow->advanceAnimation(0.1), QStringLiteral("潮流待机时人字不走"));
    source.setAnalog(713, 30.0, arp::realtime::kLiveQualityInvalid, now);
    refresher.refreshAt(now);
    expect(arrow != nullptr && !arrow->advanceAnimation(0.1),
           QStringLiteral("潮流数据不可信时人字不走"));
    source.setAnalog(711, 60.0, 0, now);
    refresher.refreshAt(now);
    expect(!refresher.stateOf(dial).overLimit, QStringLiteral("表盘回到限内越限消失"));

    // 8421 BCD：0x17（原值 23）是 17 档；0x1A（原值 26）不是 BCD 码，写 Err、值给 -1 画异常。
    qint64 decoded = 0;
    expect(decodeBcd8421(23.0, &decoded) && decoded == 17 && decodeBcd8421(0.0, &decoded) &&
               decoded == 0 && decodeBcd8421(double(0x1234), &decoded) && decoded == 1234 &&
               !decodeBcd8421(26.0, &decoded) && !decodeBcd8421(-1.0, &decoded) &&
               !decodeBcd8421(17.5, &decoded),
           QStringLiteral("8421 BCD 解码：0x17→17、0x1234→1234，0x1A、负数、小数不认"));
    expect(analogFormatValid(QStringLiteral("bcd")) && analogFormatIsBcd(QStringLiteral(" BCD ")) &&
               analogFormatDecimals(QStringLiteral("BCD")) == 0,
           QStringLiteral("显示格式认 BCD"));
    const QString tap = QStringLiteral("k%1").arg(arp::symbols::SymbolKindTapChanger);
    source.setAnalog(714, 23.0, 0, now);
    refresher.refreshAt(now);
    expect(refresher.stateOf(tap).hasValue && refresher.stateOf(tap).value == 17.0 &&
               refresher.stateOf(tap).text == QStringLiteral("17"),
           QStringLiteral("主变档位 BCD 原值 0x17 画 17 档：%1").arg(refresher.stateOf(tap).text));
    source.setAnalog(714, 26.0, 0, now);
    refresher.refreshAt(now);
    expect(refresher.stateOf(tap).value < 0.0 && refresher.stateOf(tap).text == bcdErrorText(),
           QStringLiteral("主变档位 BCD 码错写 Err：%1").arg(refresher.stateOf(tap).text));
}

/* 色调与 color 相近（差 12 度以内）、饱和、够亮的像素数。 */
int pixelsOfHue(const QImage &image, const QColor &color) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            const int diff = qAbs(c.hue() - color.hue());
            if (c.saturation() > 120 && c.value() > 120 && qMin(diff, 360 - diff) <= 12) {
                ++count;
            }
        }
    }
    return count;
}

/* 编辑画面（不是运行外观）里有分合位置的图元按「分」画，是绿色；变压器这类没有位置的不变
 * （用户 2026-11-17「元件应该默认在编辑时显示分的颜色」）。 */
void checkEditOpenColor() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const qint64 kinds[] = {arp::symbols::SymbolKindBreaker, arp::symbols::SymbolKindTransformer2};
    for (int i = 0; i < 2; ++i) {
        Element element;
        element.id = QStringLiteral("e%1").arg(i);
        element.layerId = data.layers().first().id;
        element.graId = kinds[i];
        element.x = 100.0 + 200.0 * i;
        element.y = 100.0;
        data.elements().append(element);
    }
    WiringScene scene;
    scene.setDocument(&document);
    const QColor green = arp::ui::SymbolColors::open();
    for (int i = 0; i < 2; ++i) {
        NodeGraphicsItem *node = nullptr;
        const QList<QGraphicsItem *> items = scene.items();
        for (int k = 0; k < items.size() && node == nullptr; ++k) {
            NodeGraphicsItem *candidate = dynamic_cast<NodeGraphicsItem *>(items.at(k));
            if (candidate != nullptr && candidate->elementId() == QStringLiteral("e%1").arg(i)) {
                node = candidate;
            }
        }
        if (node == nullptr) {
            expect(false, QStringLiteral("编辑画面有图元 e%1").arg(i));
            return;
        }
        const QRectF rect = node->sceneSymbolRect();
        QImage image(rect.size().toSize() * 2, QImage::Format_ARGB32);
        image.fill(Qt::black);
        QPainter painter(&image);
        scene.render(&painter, QRectF(QPointF(0.0, 0.0), QSizeF(image.size())), rect);
        painter.end();
        if (i == 0) {
            expect(pixelsOfHue(image, green) > 20,
                   QStringLiteral("编辑时断路器按分位画，是绿色：%1 个像素")
                       .arg(pixelsOfHue(image, green)));
        } else {
            expect(pixelsOfHue(image, green) == 0,
                   QStringLiteral("没有分合位置的变压器不按分位画：%1 个绿色像素")
                       .arg(pixelsOfHue(image, green)));
        }
    }
}

/* 运行画面上的历史曲线与统计图从 HTDAYSTORE / HTDAYSTORE_DATA 读数：
 * 日曲线原始点（含缺数断点、不越过 now）、日柱形统计（小时最大/平均）、月曲线按日、年曲线按月，
 * 并跳过实时曲线（curveType == 0）。 */
void checkChartHistory()
{
    arp::hisstore::MemoryBackend backend;
    arp::acquire::HTDAYSTORE reg;
    reg.ID = 701;
    reg.SIGTYPE = 1;
    reg.SIGID = 5001;
    reg.STOREMODE = 1;
    reg.STOREPERIOD = 15;
    arp::hisstore::RegistrationList regs;
    regs.setRegistrations(QList<arp::acquire::HTDAYSTORE>() << reg);

    const QDate day1(2026, 5, 10);
    const QDate day2(2026, 5, 11);
    const QDate aprDay(2026, 4, 15);
    QString err;

    // 4 月 15 日一天一段（供年曲线 4 月桶，25.0 低于 5 月的 50.0）。
    {
        arp::hisstore::Segment seg;
        seg.linkId = reg.ID;
        seg.storeMode = 1;
        seg.startMs = QDateTime(aprDay, QTime(0, 0, 0)).toMSecsSinceEpoch();
        seg.periodMs = 15 * 60 * 1000LL;
        arp::hisstore::HistoryPoint p;
        p.timeMs = QDateTime(aprDay, QTime(10, 0, 0)).toMSecsSinceEpoch();
        p.value = 25.0;
        p.quality = 0;
        seg.points.append(p);
        expect(backend.writeSegment(seg, &err), QStringLiteral("写 4 月测试段：") + err);
    }
    // 5 月 10 日一段（供月曲线 10 日桶）。
    {
        arp::hisstore::Segment seg;
        seg.linkId = reg.ID;
        seg.storeMode = 1;
        seg.startMs = QDateTime(day1, QTime(0, 0, 0)).toMSecsSinceEpoch();
        seg.periodMs = 15 * 60 * 1000LL;
        arp::hisstore::HistoryPoint p;
        p.timeMs = QDateTime(day1, QTime(8, 0, 0)).toMSecsSinceEpoch();
        p.value = 50.0;
        p.quality = 0;
        seg.points.append(p);
        expect(backend.writeSegment(seg, &err), QStringLiteral("写 5 月 10 日测试段：") + err);
    }
    // 5 月 11 日一段：01:00 = 10，01:30 = 30，02:00 无效（断点），03:00 = 40，14:00 = 99（未来）。
    {
        arp::hisstore::Segment seg;
        seg.linkId = reg.ID;
        seg.storeMode = 1;
        seg.startMs = QDateTime(day2, QTime(0, 0, 0)).toMSecsSinceEpoch();
        seg.periodMs = 15 * 60 * 1000LL;
        const struct {
            int hour;
            int min;
            double value;
            qint64 quality;
        } samples[] = {
            {1, 0, 10.0, 0},
            {1, 30, 30.0, 0},
            {2, 0, 0.0, arp::scada::quality::Invalid},
            {3, 0, 40.0, 0},
            {14, 0, 99.0, 0},
        };
        for (int i = 0; i < 5; ++i) {
            arp::hisstore::HistoryPoint p;
            p.timeMs = QDateTime(day2, QTime(samples[i].hour, samples[i].min, 0)).toMSecsSinceEpoch();
            p.value = samples[i].value;
            p.quality = samples[i].quality;
            seg.points.append(p);
        }
        expect(backend.writeSegment(seg, &err), QStringLiteral("写 5 月 11 日测试段：") + err);
    }

    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;

    // 0) 实时曲线应被跳过。
    Element rt;
    rt.id = QStringLiteral("rt");
    rt.layerId = layer;
    rt.graId = arp::symbols::SymbolKindRealtimeCurve;
    rt.chart.kind = ChartElementKind::RealtimeCurve;
    rt.chart.style = defaultChartStyle(rt.graId);
    rt.chart.style.curves[0].signalId = reg.SIGID;
    data.elements().append(rt);

    // 1) 日历史曲线（折线，时刻值）。
    Element dayLine;
    dayLine.id = QStringLiteral("dayLine");
    dayLine.layerId = layer;
    dayLine.graId = arp::symbols::SymbolKindHistCurve;
    dayLine.chart.kind = ChartElementKind::HistoryCurve;
    dayLine.chart.style = defaultChartStyle(dayLine.graId);
    dayLine.chart.style.curveType = 1;
    dayLine.chart.style.curves[0].style = 0;
    dayLine.chart.style.curves[0].valueType = 0;
    dayLine.chart.style.curves[0].signalId = reg.SIGID;
    data.elements().append(dayLine);

    // 2) 日统计柱形图（小时最大值）。
    Element dayBar;
    dayBar.id = QStringLiteral("dayBar");
    dayBar.layerId = layer;
    dayBar.graId = arp::symbols::SymbolKindStatChart;
    dayBar.chart.kind = ChartElementKind::StatisticChart;
    dayBar.chart.style = defaultChartStyle(dayBar.graId);
    dayBar.chart.style.curveType = 1;
    dayBar.chart.style.curves[0].style = 2;
    dayBar.chart.style.curves[0].valueType = 2;  // 最大值
    dayBar.chart.style.curves[0].signalId = reg.SIGID;
    data.elements().append(dayBar);

    // 3) 月曲线（日平均值）。
    Element monthLine;
    monthLine.id = QStringLiteral("monthLine");
    monthLine.layerId = layer;
    monthLine.graId = arp::symbols::SymbolKindHistCurve;
    monthLine.chart.kind = ChartElementKind::HistoryCurve;
    monthLine.chart.style = defaultChartStyle(monthLine.graId);
    monthLine.chart.style.curveType = 2;
    monthLine.chart.style.curves[0].valueType = 1;  // 平均值
    monthLine.chart.style.curves[0].signalId = reg.SIGID;
    data.elements().append(monthLine);

    // 4) 年曲线（月最大值）。
    Element yearBar;
    yearBar.id = QStringLiteral("yearBar");
    yearBar.layerId = layer;
    yearBar.graId = arp::symbols::SymbolKindStatChart;
    yearBar.chart.kind = ChartElementKind::StatisticChart;
    yearBar.chart.style = defaultChartStyle(yearBar.graId);
    yearBar.chart.style.curveType = 3;
    yearBar.chart.style.curves[0].valueType = 2;  // 最大值
    yearBar.chart.style.curves[0].signalId = reg.SIGID;
    data.elements().append(yearBar);

    expect(sceneHasHistoryCharts(data), QStringLiteral("场景应识别出历史曲线与统计图"));
    const QDateTime now(day2, QTime(12, 0, 0));
    const QList<ChartHistoryResult> results =
        loadChartHistoryScene(data, &backend, regs, now, &err);
    expect(err.isEmpty() && results.size() == 4,
           QStringLiteral("应只加载 4 个历史图元（跳过实时曲线）：%1 %2")
               .arg(results.size())
               .arg(err));

    QMap<QString, QList<ChartSeries> > byId;
    for (int i = 0; i < results.size(); ++i) {
        byId.insert(results.at(i).elementId, results.at(i).series);
    }

    // 日折线：应包含 01:00=10, 01:30=30, 02:00=NaN, 03:00=40，且不含 14:00 的未来样点。
    const ChartSeries dl = byId.value(QStringLiteral("dayLine")).value(0);
    bool saw10 = false;
    bool saw30 = false;
    bool sawGap = false;
    bool saw40 = false;
    bool sawFuture = false;
    for (int i = 0; i < dl.size(); ++i) {
        const QPointF pt = dl.at(i);
        if (std::isnan(pt.y())) {
            sawGap = true;
        } else {
            if (std::fabs(pt.x() - 1.0) < 1e-6 && std::fabs(pt.y() - 10.0) < 1e-6) saw10 = true;
            if (std::fabs(pt.x() - 1.5) < 1e-6 && std::fabs(pt.y() - 30.0) < 1e-6) saw30 = true;
            if (std::fabs(pt.x() - 3.0) < 1e-6 && std::fabs(pt.y() - 40.0) < 1e-6) saw40 = true;
            if (pt.x() >= 12.0) sawFuture = true;
        }
    }
    expect(saw10 && saw30 && sawGap && saw40 && !sawFuture,
           QStringLiteral("日折线应保留变化点和无效断点，且截断到当前时刻"));

    // 日柱形图：小时 1 的最大值应为 30（x = 1.5），小时 2 无效为 NaN，小时 3 为 40。
    const ChartSeries dbSeries = byId.value(QStringLiteral("dayBar")).value(0);
    bool barHour1Max30 = false;
    bool barHour2Nan = false;
    bool barHour3Max40 = false;
    for (int i = 0; i < dbSeries.size(); ++i) {
        const QPointF pt = dbSeries.at(i);
        if (std::fabs(pt.x() - 1.5) < 1e-6 && !std::isnan(pt.y())
            && std::fabs(pt.y() - 30.0) < 1e-6) {
            barHour1Max30 = true;
        }
        if (std::fabs(pt.x() - 2.5) < 1e-6 && std::isnan(pt.y())) {
            barHour2Nan = true;
        }
        if (std::fabs(pt.x() - 3.5) < 1e-6 && !std::isnan(pt.y())
            && std::fabs(pt.y() - 40.0) < 1e-6) {
            barHour3Max40 = true;
        }
    }
    expect(barHour1Max30 && barHour2Nan && barHour3Max40,
           QStringLiteral("日统计柱形图小时最大值与缺数桶正确"));

    // 月曲线：5 月 10 日应有 50.0，5 月 11 日应有正值。
    const ChartSeries ml = byId.value(QStringLiteral("monthLine")).value(0);
    bool sawMay10 = false;
    bool sawMay11 = false;
    for (int i = 0; i < ml.size(); ++i) {
        const QPointF pt = ml.at(i);
        if (std::fabs(pt.x() - 10.0) < 1e-6 && !std::isnan(pt.y())
            && std::fabs(pt.y() - 50.0) < 1e-6) {
            sawMay10 = true;
        }
        if (std::fabs(pt.x() - 11.0) < 1e-6 && !std::isnan(pt.y()) && pt.y() > 0.0) {
            sawMay11 = true;
        }
    }
    expect(sawMay10 && sawMay11, QStringLiteral("月曲线按日分桶正确"));

    // 年曲线：4 月最大值 25.0，5 月最大值 50.0（5 月 11 日 14:00 未来值 99 被截断）。
    const ChartSeries yb = byId.value(QStringLiteral("yearBar")).value(0);
    bool sawApr25 = false;
    bool sawMay50 = false;
    for (int i = 0; i < yb.size(); ++i) {
        const QPointF pt = yb.at(i);
        if (std::fabs(pt.x() - 4.0) < 1e-6 && !std::isnan(pt.y())
            && std::fabs(pt.y() - 25.0) < 1e-6) {
            sawApr25 = true;
        }
        if (std::fabs(pt.x() - 5.0) < 1e-6 && !std::isnan(pt.y())
            && std::fabs(pt.y() - 50.0) < 1e-6) {
            sawMay50 = true;
        }
    }
    expect(sawApr25 && sawMay50, QStringLiteral("年曲线按月分桶且不越过当前时刻"));
}

/* 场景里某个图元在 rect 上画出来的样子（黑底）。 */
/* 运行画面上一个基本图形画出来的样子：黑底，按它在场景里的范围截。 */
QImage renderShape(WiringScene &scene, const QString &elementId) {
    ShapeItem *shape = scene.runtimeShape(elementId);
    if (shape == nullptr) {
        return QImage();
    }
    const QRectF area = shape->sceneBoundingRect();
    QImage image(area.size().toSize() * 2, QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    scene.render(&painter, QRectF(QPointF(0.0, 0.0), image.size()), area);
    painter.end();
    return image;
}

/* 亮的白色像素（量测白的字）。 */
int whitePixels(const QImage &image) {
    int count = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = QColor::fromRgb(image.pixel(x, y));
            if (c.saturation() < 30 && c.value() > 200) {
                ++count;
            }
        }
    }
    return count;
}

/* 2026-11-30 实机「相序的颜色丢失 主变的接线方式丢失」（sld-style 第 3、7 节）：测点名认得出相别；
 * 样例主接线图的量测按相别着色（Ua、Ia 黄，Ub 绿，Uc 红，线电压按头一个相），其他量测白，运行
 * 画面上画出来也是这个颜色；#1 主变 YN/Δ，#1 接地站用变 YN/YN。 */
/* 单位文字（2026-11-30 Debian 13 实机：表格里油温、绕温的 ℃ 画成空白）：℃、℉ 换成 °C、°F，
 * 别的照原样；样例三张画面和两份点表里不再写 ℃。 */
void checkUnitText() {
    const QString degree(QChar(0x00B0));
    expect(displayUnitText(QString(QChar(0x2103))) == degree + QLatin1Char('C') &&
               displayUnitText(QStringLiteral("54.2 ") + QChar(0x2109)) ==
                   QStringLiteral("54.2 ") + degree + QLatin1Char('F') &&
               displayUnitText(QStringLiteral("MW")) == QStringLiteral("MW"),
           QStringLiteral("单位文字把 ℃、℉ 换成 °C、°F，其他不动"));
    QStringList units;
    QList<RtAnalogRow> analog;
    MockData::fillSamplePointTables(&analog, nullptr, nullptr, nullptr, nullptr);
    QList<RtAnalogRow> extra;
    MockData::fillMonitorPointTables(&extra, nullptr);
    analog << extra;
    for (int i = 0; i < analog.size(); ++i) {
        units << analog.at(i).valueUnitName;
    }
    Document documents[3];
    MockData::fillSampleDocument(&documents[0]);
    MockData::fillSampleOverviewDocument(&documents[1]);
    MockData::fillSampleMonitorDocument(&documents[2]);
    for (int d = 0; d < 3; ++d) {
        const QList<Element> &elements = documents[d].sceneData().elements();
        for (int i = 0; i < elements.size(); ++i) {
            units << elements.at(i).style.suffix;
            for (int r = 0; r < elements.at(i).table.rows.size(); ++r) {
                units << elements.at(i).table.rows.at(r).unit;
            }
        }
    }
    expect(!units.join(QString()).contains(QChar(0x2103)),
           QStringLiteral("样例画面和点表的单位写 °C，不写 ℃"));
}

void checkPhaseColorsAndWindings() {
    struct PhaseCase {
        const char *name;
        MeasurePhase phase;
    };
    const PhaseCase cases[] = {
        {"线路 PT Ua", MeasurePhase::A},   {"35kV I 母 Uab", MeasurePhase::A},
        {"Ubc", MeasurePhase::B},          {"Uca", MeasurePhase::C},
        {"844 Ia", MeasurePhase::A},       {"Ic", MeasurePhase::C},
        {"Uab(kV)", MeasurePhase::A},      {"A相电流", MeasurePhase::A},
        {"BC线电压", MeasurePhase::B},     {"844 P", MeasurePhase::None},
        {"#1 主变 油温1", MeasurePhase::None}, {"35kV 母线 PT Fr", MeasurePhase::None},
        {"844 COS", MeasurePhase::None},   {"#1 光伏集电线", MeasurePhase::None}};
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const QString name = QString::fromUtf8(cases[i].name);
        expect(measurePhaseOf(name) == cases[i].phase, QStringLiteral("认相别：") + name);
    }

    Document document;
    MockData::fillSampleDocument(&document);
    const SceneData &data = document.sceneData();
    int phases[4] = {0, 0, 0, 0};
    QString wrong;
    QString ub;
    QString power;
    for (int i = 0; i < data.elements().size(); ++i) {
        const Element &e = data.elements().at(i);
        if (shapeKindOf(e) != QLatin1String("analog")) {
            continue;
        }
        const MeasurePhase phase = measurePhaseOf(e.label);
        ++phases[static_cast<int>(phase)];
        if (e.style.textColor != measureTextColor(e.label)) {
            wrong += e.label + QLatin1Char(' ');
        }
        if (ub.isEmpty() && e.label.endsWith(QStringLiteral(" Ub"))) {
            ub = e.id;
        }
        if (power.isEmpty() && e.label.endsWith(QStringLiteral(" P"))) {
            power = e.id;
        }
    }
    expect(wrong.isEmpty() && phases[1] > 0 && phases[2] > 0 && phases[3] > 0 && phases[0] > 0,
           QStringLiteral("样例量测按相别着色：A %1、B %2、C %3、其他 %4；颜色不对的：%5")
               .arg(phases[1])
               .arg(phases[2])
               .arg(phases[3])
               .arg(phases[0])
               .arg(wrong));
    for (int i = 0; i < data.elements().size(); ++i) {
        const Element &e = data.elements().at(i);
        if (e.label == QStringLiteral("#1 主变")) {
            expect(e.windingHigh == arp::symbols::WindingYn &&
                       e.windingLow == arp::symbols::WindingDelta,
                   QStringLiteral("样例 #1 主变接线 YN/Δ"));
        } else if (e.label == QStringLiteral("#1 接地站用变")) {
            expect(e.windingHigh == arp::symbols::WindingYn &&
                       e.windingLow == arp::symbols::WindingYn,
                   QStringLiteral("样例 #1 接地站用变接线 YN/YN"));
        }
    }

    // 运行画面上画出来：Ub 绿字，P 白字（没有彩色）；越限照样红底白字。
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    DisplayState state;
    state.elementId = ub;
    state.hasValue = true;
    state.value = 20.4;
    state.text = QStringLiteral("Ub 20.40 kV");
    scene.applyDisplayState(state);
    const QImage green = renderShape(scene, ub);
    expect(!green.isNull() && pixelsOfHue(green, arp::ui::SymbolColors::phaseB()) > 20 &&
               pixelsOfHue(green, arp::ui::SymbolColors::phaseA()) == 0,
           QStringLiteral("运行画面 Ub 写成绿字：绿 %1")
               .arg(green.isNull() ? -1 : pixelsOfHue(green, arp::ui::SymbolColors::phaseB())));
    state.elementId = power;
    state.value = 34.8;
    state.text = QStringLiteral("P 34.80 MW");
    scene.applyDisplayState(state);
    const QImage white = renderShape(scene, power);
    expect(!white.isNull() && whitePixels(white) > 20 &&
               pixelsOfHue(white, arp::ui::SymbolColors::phaseA()) == 0 &&
               pixelsOfHue(white, arp::ui::SymbolColors::phaseB()) == 0,
           QStringLiteral("运行画面 P 写成白字：白 %1").arg(white.isNull() ? -1 : whitePixels(white)));
    state.elementId = ub;
    state.text = QStringLiteral("Ub 40.00 kV");
    state.overLimit = true;
    scene.applyDisplayState(state);
    const QImage alarm = renderShape(scene, ub);
    const QColor alarmFill = arp::ui::SymbolColors::mark(arp::ui::MarkTone::AlarmFill);
    expect(!alarm.isNull() && pixelsOfHue(alarm, alarmFill) > 100 &&
               whitePixels(alarm) > 20 &&
               pixelsOfHue(alarm, arp::ui::SymbolColors::phaseB()) == 0,
           QStringLiteral("越限仍是红底白字，不用相别色"));
}

QImage renderNode(WiringScene &scene, const QString &elementId) {
    NodeGraphicsItem *node = nullptr;
    const QList<QGraphicsItem *> items = scene.items();
    for (int k = 0; k < items.size() && node == nullptr; ++k) {
        NodeGraphicsItem *candidate = dynamic_cast<NodeGraphicsItem *>(items.at(k));
        if (candidate != nullptr && candidate->elementId() == elementId) {
            node = candidate;
        }
    }
    if (node == nullptr) {
        return QImage();
    }
    const QRectF rect = node->sceneSymbolRect();
    QImage image(rect.size().toSize(), QImage::Format_ARGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    scene.render(&painter, QRectF(QPointF(0.0, 0.0), QSizeF(image.size())), rect);
    painter.end();
    return image;
}

/* 信号表格（用户 2026-11-23「设置一个表格元件用于遥测 遥信显示」）：编成表格绑定（各行的点按行的
 * 次序），刷新器给每行写值：遥测按显示格式、没数据 --、不可信 ***；遥信写合、分并给灯，灯合红分绿；
 * 画面上按图元尺寸画出来，灯的颜色看得到。 */
void checkSignalTables() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element yc;
    yc.id = QStringLiteral("yc");
    yc.layerId = data.layers().first().id;
    yc.graId = arp::symbols::SymbolKindTelemetryTable;
    yc.style.valueFormat = QStringLiteral("##.##");
    yc.table = defaultTableStyle(yc.graId);
    resizeTableRows(&yc.table, 4);
    appendTableSignal(&yc.table, PointTableKind::RtAnalog, 501, QStringLiteral("1#主变高压侧有功"),
                      QStringLiteral("MW"));
    appendTableSignal(&yc.table, PointTableKind::RtAnalog, 502, QStringLiteral("1#主变油温"),
                      QStringLiteral("℃"));
    appendTableSignal(&yc.table, PointTableKind::RtAnalog, 503, QStringLiteral("备用"), QString());
    data.elements().append(yc);
    Element yx;
    yx.id = QStringLiteral("yx");
    yx.layerId = yc.layerId;
    yx.graId = arp::symbols::SymbolKindDigitalTable;
    yx.x = 400.0;
    yx.table = defaultTableStyle(yx.graId);
    resizeTableRows(&yx.table, 3);
    appendTableSignal(&yx.table, PointTableKind::RtDigital, 601, QStringLiteral("101 断路器"),
                      QString());
    appendTableSignal(&yx.table, PointTableKind::RtDigital, 602, QStringLiteral("1011 刀闸"),
                      QString());
    data.elements().append(yx);
    const QList<ElementBinding> compiled = compileBindings(data, RuntimeCatalog());
    expect(compiled.size() == 2 && compiled.at(0).kind == RuntimeKind::Table &&
               !compiled.at(0).tableDigital &&
               compiled.at(0).tablePointIds == (QList<qint64>() << 501 << 502 << 503) &&
               compiled.at(1).kind == RuntimeKind::Table && compiled.at(1).tableDigital &&
               compiled.at(1).tablePointIds == (QList<qint64>() << 601 << 602),
           QStringLiteral("信号表格编成表格绑定，各行的点按行的次序"));
    StubSource source;
    SldRefresher refresher;
    refresher.setSource(&source);
    refresher.setBindings(compiled);
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    QObject::connect(&refresher, &SldRefresher::stateChanged, &scene,
                     &WiringScene::applyDisplayState);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    source.setAnalog(501, 123.456, 0, now);
    source.setAnalog(502, 61.0, arp::realtime::kLiveQualityInvalid, now);
    source.setDigital(601, 1.0, 0, now);
    source.setDigital(602, 0.0, 0, now);
    refresher.refreshAt(now);
    DisplayState state = refresher.stateOf(QStringLiteral("yc"));
    expect(state.rowTexts == (QStringList() << QStringLiteral("123.46") << QStringLiteral("***")
                                            << QStringLiteral("--")) &&
               state.interrupted,
           QStringLiteral("遥测表格按显示格式写值，不可信 ***，没数据 --：") +
               state.rowTexts.join(QLatin1Char('|')));
    state = refresher.stateOf(QStringLiteral("yx"));
    expect(state.rowLamps == (QList<int>() << TableLampClosed << TableLampOpen) &&
               state.rowTexts == (QStringList() << QStringLiteral("合") << QStringLiteral("分")) &&
               !state.interrupted,
           QStringLiteral("遥信表格合、分给灯：") + state.rowTexts.join(QLatin1Char('|')));
    expect(refresher.elementsOfPoint(false, 502) == QStringList(QStringLiteral("yc")) &&
               refresher.elementsOfPoint(true, 602) == QStringList(QStringLiteral("yx")),
           QStringLiteral("按点定位能找到表格"));

    const QColor red = arp::ui::SymbolColors::closed();
    const QColor green = arp::ui::SymbolColors::open();
    QImage image = renderNode(scene, QStringLiteral("yx"));
    expect(!image.isNull() && image.size() == QSize(320, 216) && pixelsOfHue(image, red) > 40 &&
               pixelsOfHue(image, green) > 40,
           QStringLiteral("运行画面上遥信表格按缺省尺寸画，一盏红灯一盏绿灯：红 %1，绿 %2")
               .arg(pixelsOfHue(image, red))
               .arg(pixelsOfHue(image, green)));
    source.setDigital(601, 0.0, 0, now);
    refresher.refreshAt(now);
    image = renderNode(scene, QStringLiteral("yx"));
    expect(pixelsOfHue(image, red) == 0 && pixelsOfHue(image, green) > 80,
           QStringLiteral("遥信分了以后两盏都是绿灯：红 %1").arg(pixelsOfHue(image, red)));
    source.setConnected(false);
    refresher.refreshAt(now);
    state = refresher.stateOf(QStringLiteral("yx"));
    expect(state.rowTexts == (QStringList() << QStringLiteral("***") << QStringLiteral("***")) &&
               state.rowLamps ==
                   (QList<int>() << TableLampInterrupted << TableLampInterrupted) &&
               state.interrupted,
           QStringLiteral("断链时遥信表格各行写 ***，灯画白"));
    source.setConnected(true);

    // 编辑画面画示意值：遥信合、分交替，红灯绿灯都看得到。
    WiringScene editing;
    editing.setDarkCanvas(true);
    editing.setDocument(&document);
    image = renderNode(editing, QStringLiteral("yx"));
    expect(pixelsOfHue(image, red) > 40 && pixelsOfHue(image, green) > 40,
           QStringLiteral("编辑画面的遥信表格画示意灯：红 %1，绿 %2")
               .arg(pixelsOfHue(image, red))
               .arg(pixelsOfHue(image, green)));

    // 改图元尺寸只改格子，字号不变：宽一倍的表格，第一列的格子宽一倍。
    TableStyle style = tableStyleOf(yc);
    const QRectF narrow = tableCellRect(QRectF(0, 0, 360, 120), style, 0, 0);
    const QRectF wide = tableCellRect(QRectF(0, 0, 720, 120), style, 0, 0);
    expect(qAbs(wide.width() - narrow.width() * 2.0) < 0.01 && qAbs(narrow.height() - 24.0) < 0.01,
           QStringLiteral("格子按宽度比例和行数分"));
}

/* 信号表格描述、单位留空的行按点表显示（用户 2026-11-23「信号描述与单位都应该从拖动数据关联时
 * 自动填入」）：老画面、拖入时点表还没填的行，运行画面拿到点表的描述和单位后照样显示；已填的不动；
 * 遥信表格不补单位。 */
void checkTableFallback() {
    TableStyle style = defaultTableStyle(arp::symbols::SymbolKindTelemetryTable);
    appendTableSignal(&style, PointTableKind::RtAnalog, 501, QStringLiteral("自己写的描述"),
                      QStringLiteral("kW"));
    appendTableSignal(&style, PointTableKind::RtAnalog, 502, QString(), QString());
    appendTableSignal(&style, PointTableKind::RtAnalog, 503, QString(), QString());
    QHash<qint64, QString> names;
    names.insert(501, QStringLiteral("点表描述 501"));
    names.insert(502, QStringLiteral("1#主变油温"));
    QHash<qint64, QString> units;
    units.insert(501, QStringLiteral("MW"));
    units.insert(502, QStringLiteral("℃"));
    TableStyle filled = style;
    fillTableBlanks(&filled, names, units);
    expect(filled.rows.at(0).name == QStringLiteral("自己写的描述") &&
               filled.rows.at(0).unit == QStringLiteral("kW") &&
               filled.rows.at(1).name == QStringLiteral("1#主变油温") &&
               filled.rows.at(1).unit == QStringLiteral("℃") && filled.rows.at(2).name.isEmpty() &&
               filled.rows.at(2).unit.isEmpty(),
           QStringLiteral("留空的描述、单位按点表补，已填的不动，点表没有的仍空"));
    TableStyle digital = defaultTableStyle(arp::symbols::SymbolKindDigitalTable);
    appendTableSignal(&digital, PointTableKind::RtDigital, 502, QString(), QString());
    fillTableBlanks(&digital, names, units);
    expect(digital.rows.at(0).name == QStringLiteral("1#主变油温") && digital.rows.at(0).unit.isEmpty(),
           QStringLiteral("遥信表格只补描述，不补单位"));

    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element table;
    table.id = QStringLiteral("yc");
    table.layerId = data.layers().first().id;
    table.graId = arp::symbols::SymbolKindTelemetryTable;
    table.table = style;
    data.elements().append(table);
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDocument(&document);
    NodeGraphicsItem *node = nodeOf(scene, QStringLiteral("yc"));
    expect(node != nullptr && node->tableStyle().rows.at(1).name.isEmpty(),
           QStringLiteral("没给点表时留空的行照样空着"));
    // 运行程序先装画面、后给运行目录（SldView::setPointNames），给了以后表格跟着补上。
    scene.setPointNames(PointTableKind::RtAnalog, names);
    scene.setAnalogUnits(units);
    node = nodeOf(scene, QStringLiteral("yc"));
    expect(node != nullptr && node->tableStyle().rows.at(1).name == QStringLiteral("1#主变油温") &&
               node->tableStyle().rows.at(1).unit == QStringLiteral("℃") &&
               node->tableStyle().rows.at(0).name == QStringLiteral("自己写的描述"),
           QStringLiteral("运行画面拿到点表后，留空的行显示点表的描述和单位"));
    scene.rebuildFromDocument();
    node = nodeOf(scene, QStringLiteral("yc"));
    expect(node != nullptr && node->tableStyle().rows.at(1).unit == QStringLiteral("℃"),
           QStringLiteral("切画面重建后仍按点表补"));
    expect(document.sceneData().elements().first().table.rows.at(1).name.isEmpty(),
           QStringLiteral("补的只是显示，画面内容不改"));

    // 悬停信息卡单位与表格一致：行里填了自定义单位用自定义的，留空再回退点表目录。
    RuntimeCatalog hoverCatalog;
    hoverCatalog.analogNames = names;
    hoverCatalog.analogUnits = units;
    StubSource hoverSource;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    hoverSource.setAnalog(501, 12.5, 0, now);
    hoverSource.setAnalog(502, 48.0, 0, now);
    SldRefresher hoverRefresher;
    hoverRefresher.setSource(&hoverSource);
    hoverRefresher.setBindings(compileBindings(data, hoverCatalog));
    hoverRefresher.refreshAt(now);
    const ElementInfo hoverInfo =
        describeElement(data, hoverCatalog, &hoverRefresher, QStringLiteral("yc"));
    expect(hoverInfo.lines.size() == 3 &&
               hoverInfo.lines.at(0).value.endsWith(QStringLiteral(" kW")) &&
               hoverInfo.lines.at(1).value.endsWith(QStringLiteral(" ℃")),
           QStringLiteral("信号表格悬停信息卡优先取行内自定义单位，留空回退点表单位"));
}

/* 光字牌上的字（用户 2026-11-23「光字牌也是拖动时将描述展示在光字牌」）：描述写在牌面里，
 * 折行居中，放不下时缩字号（最小 9 像素），再放不下末尾省略；运行和编辑画面都画得出来。 */
void checkAnnunciatorText() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    // 第二块是缺省 84×36 的牌子，描述长到最小字号也放不下。
    const char *labels[] = {"全站事故总", "1号主变本体重瓦斯动作及冷却器全停延时跳闸告警信号",
                            "全站事故总"};
    const double widths[] = {0.0, 0.0, 160.0};
    for (int i = 0; i < 3; ++i) {
        Element tile;
        tile.id = QStringLiteral("gzp%1").arg(i);
        tile.layerId = data.layers().first().id;
        tile.graId = arp::symbols::SymbolKindAnnunciatorPanel;
        tile.label = QString::fromUtf8(labels[i]);
        tile.x = i * 200.0;
        tile.width = widths[i];
        tile.height = widths[i] > 0.0 ? 60.0 : 0.0;
        data.elements().append(tile);
    }
    for (int pass = 0; pass < 2; ++pass) {
        const bool runtime = pass == 0;
        WiringScene scene;
        scene.setRuntimeLook(runtime);
        scene.setDarkCanvas(true);
        scene.setDocument(&document);
        for (int i = 0; i < 3; ++i) {
            const QString id = QStringLiteral("gzp%1").arg(i);
            NodeGraphicsItem *node = nodeOf(scene, id);
            NameLabelItem *label = scene.nameLabelOf(id);
            if (node == nullptr || label == nullptr) {
                expect(false, QStringLiteral("光字牌 %1 有名称标注").arg(id));
                continue;
            }
            const QRectF body = node->sceneSymbolRect();
            const QRectF text = label->mapRectToScene(label->nameRect());
            const QFont base = nameLabelFont(label->label(), false);
            const QFont font = fitAnnunciatorFont(label->text(), base, text.size());
            const QString shown = elideAnnunciatorText(label->text(), font, text.size());
            const QRectF used = QFontMetricsF(font).boundingRect(
                QRectF(QPointF(0.0, 0.0), text.size()), Qt::AlignCenter | Qt::TextWordWrap, shown);
            expect(body.contains(text) && label->nameShown() && font.pixelSize() >= 9 &&
                       used.width() <= text.width() + 0.5 && used.height() <= text.height() + 0.5,
                   QStringLiteral("%1光字牌 %2 的字在牌面里放得下：字号 %3，%4")
                       .arg(runtime ? QStringLiteral("运行画面") : QStringLiteral("编辑画面"), id)
                       .arg(font.pixelSize())
                       .arg(shown));
            if (i == 1) {
                expect(shown.endsWith(QChar(0x2026)) && font.pixelSize() == 9,
                       QStringLiteral("放不下的长描述缩到最小字号并省略：") + shown);
            }
            if (i == 2) {
                expect(font.pixelSize() == base.pixelSize() && shown == label->text(),
                       QStringLiteral("大牌子上不缩字：%1 像素").arg(font.pixelSize()));
            }
            // 牌面绿底上要有黑字：渲染出来的牌子里有一片暗色像素（字），而不只是牌面和边框。
            const QImage image = renderNode(scene, id);
            int ink = 0;
            for (int y = 0; y < image.height(); ++y) {
                for (int x = 0; x < image.width(); ++x) {
                    const QColor c = QColor::fromRgb(image.pixel(x, y));
                    const QPoint at(x, y);
                    if (c.value() < 90 && QRectF(text.topLeft() - body.topLeft(), text.size()).contains(at)) {
                        ++ink;
                    }
                }
            }
            expect(ink > 15, QStringLiteral("%1光字牌 %2 牌面上画出了字：%3 个暗像素")
                                 .arg(runtime ? QStringLiteral("运行画面") : QStringLiteral("编辑画面"), id)
                                 .arg(ink));
        }
    }
}

/* 通讯中断（用户 2026-11-27「通讯中断反白不应该保留原色彩吗」）：动作的光字牌、信号灯留红色，
 * 光字牌边框整圈白，信号灯画在白底块上。 */
void checkInterruptedFaces() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const qint64 kinds[] = {arp::symbols::SymbolKindAnnunciatorPanel,
                            arp::symbols::SymbolKindSignalLamp};
    for (int i = 0; i < 2; ++i) {
        Element element;
        element.id = QStringLiteral("cut%1").arg(i);
        element.layerId = data.layers().first().id;
        element.graId = kinds[i];
        element.x = i * 200.0;
        data.elements().append(element);
    }
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDarkCanvas(true);
    scene.setDocument(&document);
    for (int i = 0; i < 2; ++i) {
        DisplayState state;
        state.elementId = QStringLiteral("cut%1").arg(i);
        state.position = SwitchPosition::Closed;
        state.lampOn = true;
        state.interrupted = true;
        scene.applyDisplayState(state);
        const QImage image = renderNode(scene, state.elementId);
        const QColor centre = image.isNull() ? QColor() : image.pixelColor(image.width() / 2,
                                                                           image.height() / 2);
        const QColor corner = image.isNull() ? QColor() : image.pixelColor(image.width() - 2,
                                                                           image.height() - 2);
        expect(!image.isNull() && centre.red() > 200 && centre.green() < 80 &&
                   qGray(corner.rgb()) > 240,
               QStringLiteral("%1通讯中断留最后的红色、外圈白：中 %2 角 %3")
                   .arg(i == 0 ? QStringLiteral("光字牌") : QStringLiteral("信号灯"),
                        centre.name(), corner.name()));
    }
}

/* 通讯中断的白底块只铺在图形本体上（用户 2026-11-27「优化反白区域」）：电流互感器的圈外是白块，
 * 图元框的角上不铺白；伸出块外的引线在黑底上照常是亮的，不是深色墨。 */
void checkInterruptedBlock() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    Element element;
    element.id = QStringLiteral("ct");
    element.layerId = data.layers().first().id;
    element.graId = arp::symbols::SymbolKindCurrentTransformer;
    data.elements().append(element);
    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDarkCanvas(true);
    scene.setDocument(&document);
    DisplayState state;
    state.elementId = element.id;
    state.interrupted = true;
    scene.applyDisplayState(state);
    const QImage image = renderNode(scene, element.id);
    const bool rendered = image.width() == 48 && image.height() == 48;
    const QColor corner = rendered ? image.pixelColor(2, 2) : QColor();
    const QColor block = rendered ? image.pixelColor(13, 24) : QColor();
    const QColor lead = rendered ? image.pixelColor(24, 2) : QColor();
    expect(rendered && qGray(corner.rgb()) < 20 && qGray(block.rgb()) > 240 &&
               qGray(lead.rgb()) > 128,
           QStringLiteral("通讯中断白底块不贴身或引线变暗：角 %1 块 %2 引线 %3")
               .arg(corner.name(), block.name(), lead.name()));
}

/* 电力 SCADA 双相闪烁、软压板字号对齐、远方就地、遥控实际状态与遥测显示实时值。 */
void checkBlinkAndWidgets() {
    Document document;
    SceneData &data = document.sceneData();
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;

    auto addEl = [&](const QString &id, arp::symbols::SymbolKind kind, const QString &label,
                     qreal x, qreal y, qreal w, qreal h) {
        Element e;
        e.id = id;
        e.layerId = layer;
        e.graId = kind;
        e.label = label;
        e.x = x;
        e.y = y;
        e.width = w;
        e.height = h;
        data.elements().append(e);
    };
    addEl(QStringLiteral("soft"), arp::symbols::SymbolKindSoftStrap, QStringLiteral("保护软压板"), 40, 40, 0.0, 0.0);
    addEl(QStringLiteral("inout"), arp::symbols::SymbolKindInOut, QStringLiteral("投退压板"), 40, 120, 0.0, 0.0);
    addEl(QStringLiteral("bus"), arp::symbols::SymbolKindBusbar, QStringLiteral("35kV母线"), 40, 200, 0.0, 0.0);
    addEl(QStringLiteral("cb"), arp::symbols::SymbolKindBreaker, QStringLiteral("844"), 40, 280, 0.0, 0.0);
    addEl(QStringLiteral("tile"), arp::symbols::SymbolKindAnnunciatorPanel, QStringLiteral("线路保护"), 160, 280, 110, 44);
    addEl(QStringLiteral("rl"), arp::symbols::SymbolKindRemoteLocal, QStringLiteral("远方就地"), 320, 280, 0.0, 0.0);
    addEl(QStringLiteral("yk"), arp::symbols::SymbolKindRemoteControl, QStringLiteral("844遥控"), 440, 280, 0.0, 0.0);
    addEl(QStringLiteral("yc6001"), arp::symbols::SymbolKindAnalogDisplay, QStringLiteral("Ia"),
          620, 280, 0.0, 0.0);
    addEl(QStringLiteral("door"), arp::symbols::SymbolKindBayDoor, QString(), 760, 280, 0.0, 0.0);

    PointBinding ykBind;
    ykBind.elementId = QStringLiteral("yk");
    ykBind.tableKind = PointTableKind::RtControl;
    ykBind.signalId = 7001;
    data.setBinding(ykBind);

    PointBinding ycBind;
    ycBind.elementId = QStringLiteral("yc6001");
    ycBind.tableKind = PointTableKind::RtAnalog;
    ycBind.signalId = 5001;
    data.setBinding(ycBind);

    RuntimeCatalog catalog;
    catalog.linkedControlByYx.insert(4001, 7001);
    catalog.linkedDigitalByCtrl.insert(7001, 4001);
    const QList<ElementBinding> compiled = compileBindings(data, catalog);
    bool ykMapped = false;
    for (int i = 0; i < compiled.size(); ++i) {
        if (compiled.at(i).elementId == QStringLiteral("yk")) {
            ykMapped = compiled.at(i).kind == RuntimeKind::Switch && compiled.at(i).closedPointId == 4001;
        }
    }
    expect(ykMapped, QStringLiteral("遥控按钮按 LINKCTRLID 关联开关遥信显示实际合分状态"));

    WiringScene scene;
    scene.setRuntimeLook(true);
    scene.setDarkCanvas(true);
    scene.setDocument(&document);

    // 软压板与投入退出不按母线算（字号 14pt 非粗体，摆在图元右侧而非上方）。
    NameLabelItem *softLbl = scene.nameLabelOf(QStringLiteral("soft"));
    NameLabelItem *inoutLbl = scene.nameLabelOf(QStringLiteral("inout"));
    NameLabelItem *busLbl = scene.nameLabelOf(QStringLiteral("bus"));
    expect(softLbl != nullptr && inoutLbl != nullptr && busLbl != nullptr &&
               softLbl->pos().x() > softLbl->node()->sceneSymbolRect().right() &&
               inoutLbl->pos().x() > inoutLbl->node()->sceneSymbolRect().right() &&
               busLbl->pos().y() < busLbl->node()->sceneSymbolRect().top() &&
               softLbl->nameRect().height() < busLbl->nameRect().height(),
           QStringLiteral("软压板与投退压板按普通元件 14pt 右置标注，不再误判为母线"));

    // 闪烁同 NS3000（sld-style 第 4 节）：亮相照常画，灭相整个图元不画。亮着的像素按灰度 > 40 数。
    const auto litPixels = [](const QImage &img) {
        int count = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x) {
                count += qGray(img.pixel(x, y)) > 40 ? 1 : 0;
            }
        }
        return count;
    };
    const auto blinksOnOff = [&](const DisplayState &state) {
        scene.applyDisplayState(state);
        scene.setFlashPhase(true);
        const int on = litPixels(renderNode(scene, state.elementId));
        scene.setFlashPhase(false);
        const int off = litPixels(renderNode(scene, state.elementId));
        scene.setFlashPhase(true);
        return on > 0 && off == 0;
    };

    DisplayState cbSt;
    cbSt.elementId = QStringLiteral("cb");
    cbSt.position = SwitchPosition::Closed;
    cbSt.blink = true;
    expect(blinksOnOff(cbSt), QStringLiteral("断路器闪烁：亮相照常画，灭相整个不画"));

    DisplayState tileSt;
    tileSt.elementId = QStringLiteral("tile");
    tileSt.position = SwitchPosition::Closed;
    tileSt.blink = true;
    expect(blinksOnOff(tileSt), QStringLiteral("光字牌闪烁：牌子连字一起隐现"));

    DisplayState rlSt;
    rlSt.elementId = QStringLiteral("rl");
    rlSt.position = SwitchPosition::Closed;
    scene.applyDisplayState(rlSt);
    const QImage rlRemote = renderNode(scene, QStringLiteral("rl"));
    rlSt.position = SwitchPosition::Open;
    scene.applyDisplayState(rlSt);
    const QImage rlLocal = renderNode(scene, QStringLiteral("rl"));
    expect(rlRemote != rlLocal, QStringLiteral("远方就地元件远方态与就地态高对比区分"));

    DisplayState ykSt;
    ykSt.elementId = QStringLiteral("yk");
    ykSt.position = SwitchPosition::Closed;
    scene.applyDisplayState(ykSt);
    const QImage ykClosed = renderNode(scene, QStringLiteral("yk"));
    ykSt.position = SwitchPosition::Open;
    scene.applyDisplayState(ykSt);
    const QImage ykOpen = renderNode(scene, QStringLiteral("yk"));
    expect(ykClosed != ykOpen, QStringLiteral("遥控按钮运行态仅显示实际合/分状态"));

    NameLabelItem *ycLbl = scene.nameLabelOf(QStringLiteral("yc6001"));
    const QRectF ycLblBefore = ycLbl != nullptr ? ycLbl->boundingRect() : QRectF();
    DisplayState ycSt;
    ycSt.elementId = QStringLiteral("yc6001");
    ycSt.text = QStringLiteral("38.5");
    scene.applyDisplayState(ycSt);
    const QImage ycNorm = renderNode(scene, QStringLiteral("yc6001"));
    ycSt.text = QStringLiteral("68.0");
    ycSt.overLimit = true;
    ycSt.blink = true;
    scene.applyDisplayState(ycSt);
    const QImage ycAlarm = renderNode(scene, QStringLiteral("yc6001"));
    expect(ycNorm != ycAlarm && blinksOnOff(ycSt) && ycLbl != nullptr &&
               qAbs(ycLbl->boundingRect().height() - ycLblBefore.height()) < 0.5,
           QStringLiteral("遥测显示元件越限红底白字、闪烁时隐现，标注不再重复画值"));

    // 没有位置色的图元（网门接了遥信、变位未确认）同样隐现。
    DisplayState doorSt;
    doorSt.elementId = QStringLiteral("door");
    doorSt.position = SwitchPosition::Closed;
    doorSt.blink = true;
    expect(blinksOnOff(doorSt), QStringLiteral("网门这类图元闪烁时同样隐现"));

    // 编辑画面预览决策的闪烁：画面自己按 500 ms 翻相位隐现，不再铺淡黄底；清掉预览后回到亮相。
    WiringScene editor;
    editor.setDarkCanvas(true);
    editor.setDocument(&document);
    DecisionPreviewStyle preview;
    preview.fillColor = QColor(0, 204, 0);
    editor.applyDecisionPreview(QStringLiteral("cb"), preview);
    const QImage steady = renderNode(editor, QStringLiteral("cb"));
    preview.blink = true;
    editor.applyDecisionPreview(QStringLiteral("cb"), preview);
    const QImage previewOn = renderNode(editor, QStringLiteral("cb"));
    QImage previewOff = previewOn;
    QElapsedTimer waited;
    waited.start();
    while (previewOff == previewOn && waited.elapsed() < 2000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        previewOff = renderNode(editor, QStringLiteral("cb"));
    }
    editor.clearDecisionPreview(QStringLiteral("cb"));
    const QImage cleared = renderNode(editor, QStringLiteral("cb"));
    expect(previewOn == steady && litPixels(previewOff) * 10 < litPixels(steady) &&
               litPixels(cleared) > 0,
           QStringLiteral("编辑画面预览闪烁按 500 ms 隐现，清掉预览后回到亮相"));
}

void checkPhase4RuntimeFixes()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    // UI-21：双点遥信 11 故障态命中 stateIndex=2（不定态），而非合位 stateIndex=1。
    {
        Document doc;
        SceneData &data = doc.sceneData();
        data.ensureDefaultLayers();
        Element cb;
        cb.id = QStringLiteral("dp-cb");
        cb.layerId = data.layers().first().id;
        cb.graId = arp::symbols::SymbolKindBreaker;
        cb.decision.GRPID = 1;
        cb.decision.POLID = 10;
        data.elements().append(cb);
        PointBinding bind;
        bind.elementId = cb.id;
        bind.tableKind = PointTableKind::RtDigital;
        bind.signalId = 500;
        data.setBinding(bind);

        RuntimeCatalog catalog;
        DigitalPointInfo dp;
        dp.pointType = kDoublePointType;
        dp.closedPointId = 501;
        dp.openPointId = 502;
        catalog.digital.insert(500, dp);
        // 组 1 策略 10：状态 2（不定态）f=888（合位状态 1 f=111）；组 2 同号策略 10：状态 2 f=0（验证跨组隔离）。
        catalog.remarkByGroupPolicy.insert(
            RuntimeCatalog::policyKey(1, 10),
            QStringLiteral("v2;0|v=1,c=none,b=0,l=0,f=0;1|v=1,c=none,b=0,l=0,f=111;2|v=1,c=none,b=1,l=0,f=888"));
        catalog.remarkByGroupPolicy.insert(
            RuntimeCatalog::policyKey(2, 10),
            QStringLiteral("v2;0|v=1,c=none,b=0,l=0,f=0;1|v=1,c=none,b=0,l=0,f=0;2|v=1,c=none,b=0,l=0,f=0"));
        catalog.remarkByPolicy.insert(
            10,
            QStringLiteral("v2;0|v=1,c=none,b=0,l=0,f=0;1|v=1,c=none,b=0,l=0,f=0;2|v=1,c=none,b=0,l=0,f=0"));

        StubSource source;
        source.setDigital(501, 1.0, 0, now);
        source.setDigital(502, 1.0, 0, now);
        SldRefresher refresher;
        refresher.setSource(&source);
        refresher.setBindings(compileBindings(data, catalog));
        refresher.refreshAt(now);
        const DisplayState st = refresher.stateOf(cb.id);
        expect(st.position == SwitchPosition::Indeterminate && st.blink && st.morphFileId == 888,
               QStringLiteral("UI-21 双点 11 取不定态策略（且按 GRPID+POLID 隔离跨组同号策略）"));
    }

    // UI-21：Gauge 采 tagPointId + manual 角标；Unbound 图元支持 hideLink 隐藏。
    {
        Document doc;
        SceneData &data = doc.sceneData();
        data.ensureDefaultLayers();
        Element gauge;
        gauge.id = QStringLiteral("pv");
        gauge.layerId = data.layers().first().id;
        gauge.graId = arp::symbols::SymbolKindPvOutput;
        data.elements().append(gauge);
        PointBinding gBind;
        gBind.elementId = gauge.id;
        gBind.tableKind = PointTableKind::RtAnalog;
        gBind.signalId = 601;
        data.setBinding(gBind);

        Element labelOnly;
        labelOnly.id = QStringLiteral("unbound-hide");
        labelOnly.layerId = data.layers().first().id;
        labelOnly.kind = QLatin1String(kShapeKindPrefix) + QStringLiteral("text");
        labelOnly.hideLink.tableKind = PointTableKind::RtDigital;
        labelOnly.hideLink.signalId = 702;
        data.elements().append(labelOnly);

        RuntimeCatalog catalog;
        catalog.tagPointByElement.insert(gauge.id, 701);

        StubSource source;
        source.setAnalog(601, 42.0, arp::realtime::kLiveQualitySubstituted, now);
        source.setDigital(701, 1.0, 0, now);
        source.setDigital(702, 1.0, 0, now);

        SldRefresher refresher;
        refresher.setSource(&source);
        refresher.setBindings(compileBindings(data, catalog));
        refresher.refreshAt(now);
        const DisplayState gs = refresher.stateOf(gauge.id);
        const DisplayState hs = refresher.stateOf(labelOnly.id);
        expect(gs.tagged && gs.manual == 1,
               QStringLiteral("UI-21 动态元件采集 tagPointId 并计算人工置数 manual=1"));
        expect(!hs.visible, QStringLiteral("UI-21 未绑点图元的隐藏关联生效"));
    }

    // UI-17：运行态 WiringScene 右键端子不进入连线编辑，不篡改 Document。
    {
        Document doc;
        SceneData &data = doc.sceneData();
        data.ensureDefaultLayers();
        Element cb1;
        cb1.id = QStringLiteral("el-50");
        cb1.layerId = data.layers().first().id;
        cb1.graId = arp::symbols::SymbolKindBreaker;
        cb1.x = 100.0;
        cb1.y = 100.0;
        data.elements().append(cb1);
        Element cb2 = cb1;
        cb2.id = QStringLiteral("el-51");
        cb2.y = 220.0;
        data.elements().append(cb2);

        WiringScene scene;
        scene.setRuntimeLook(true);
        scene.setDocument(&doc);
        const int itemsBefore = scene.items().size();
        QGraphicsSceneMouseEvent press1(QEvent::GraphicsSceneMousePress);
        press1.setScenePos(QPointF(128.0, 156.0));
        press1.setButton(Qt::RightButton);
        press1.setButtons(Qt::RightButton);
        QCoreApplication::sendEvent(&scene, &press1);
        QGraphicsSceneMouseEvent press2(QEvent::GraphicsSceneMousePress);
        press2.setScenePos(QPointF(128.0, 220.0));
        press2.setButton(Qt::RightButton);
        press2.setButtons(Qt::RightButton);
        QCoreApplication::sendEvent(&scene, &press2);
        expect(data.wires().isEmpty() && scene.items().size() == itemsBefore,
               QStringLiteral("UI-17 运行态右键端子不拉出虚线也不新增连线"));
    }
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    checkSwitchTable();
    checkIndicatorTable();
    checkTelemetryTable();
    checkCredibility();
    checkRemark();
    checkAnalogText();
    checkHideLink();
    checkRefresherMemory();
    checkInterruptionCount();
    checkPerformance();
    checkScenePerformance();
    checkToolTips();
    checkNameLabels();
    checkElementInfo();
    checkManualMarks();
    checkEditOpenColor();
    checkChartSamples();
    checkChartHistory();
    checkRuntimeShapes();
    checkDualNetRuntime();
    checkGauges();
    checkStationKinds();
    checkSignalTables();
    checkTableFallback();
    checkAnnunciatorText();
    checkPhaseColorsAndWindings();
    checkUnitText();
    checkInterruptedFaces();
    checkInterruptedBlock();
    checkBlinkAndWidgets();
    checkPhase4RuntimeFixes();
    const QStringList args = app.arguments();
    if (args.size() < 2) {
        expect(false, QStringLiteral("缺少 arp_rtdbmng 路径参数"));
    } else {
        checkSharedRoundTrip(args.at(1));
    }
    if (failures != 0) {
        return 1;
    }
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_canvas_runtime_check: 通过\n");
    out.flush();
    return 0;
}
