#include "arp/canvas/decision_policy_codec.h"
#include "arp/canvas/sld_binding.h"
#include "arp/canvas/sld_decision.h"
#include "arp/canvas/sld_refresher.h"

#include "arp/realtime/live_data_source.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QColor>
#include <QDateTime>
#include <QElapsedTimer>
#include <QProcess>
#include <QStringList>
#include <QTextStream>
#include <QThread>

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
    void analogBatch(const QList<qint64> &ids, QList<arp::realtime::LivePoint> *out,
                     QList<bool> *found) const override
    {
        out->clear();
        found->clear();
        for (int i = 0; i < ids.size(); ++i) {
            arp::realtime::LivePoint p;
            const bool here = analog(ids.at(i), &p);
            out->append(p);
            found->append(here);
        }
    }
    void digitalBatch(const QList<qint64> &ids, QList<arp::realtime::LivePoint> *out,
                      QList<bool> *found) const override
    {
        out->clear();
        found->clear();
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
    /* 第 3 节第 1 条：断链、品质无效、过期 → 灰色、不闪。 */
    DisplayState s = decideSwitch(id, Credibility::Disconnected, single(true), false, false, shown);
    expect(s.grey && !s.blink && s.position == SwitchPosition::Unknown, "断链为灰、不闪");
    s = decideSwitch(id, Credibility::Invalid, single(true), true, false, shown);
    expect(s.grey && !s.blink, "品质无效为灰、不闪（优先于变位闪烁）");
    s = decideSwitch(id, Credibility::Stale, single(false), false, false, shown);
    expect(s.grey && s.position == SwitchPosition::Unknown, "过期为灰");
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
    expect(s.position == SwitchPosition::Closed && !s.grey, "单点合");
    s = decideSwitch(id, Credibility::Normal, single(false), false, false, shown);
    expect(s.position == SwitchPosition::Open, "单点分");
    /* 第 3 节第 4 条：变位未确认闪烁。 */
    s = decideSwitch(id, Credibility::Normal, single(true), true, false, shown);
    expect(s.position == SwitchPosition::Closed && s.blink, "变位未确认时位置颜色上闪烁");
    /* 第 3 节第 5 条：挂牌不改位置。 */
    s = decideSwitch(id, Credibility::Normal, single(true), false, true, shown);
    expect(s.tagged && s.position == SwitchPosition::Closed && !s.grey, "挂牌只标志，不改位置");
    /* 策略只能控显隐和替换，不能覆盖颜色（开关类无颜色字段）。 */
    DecisionStateEffect colored;
    colored.fillColor = QColor(255, 0, 255);
    colored.morphFileId = 77;
    s = decideSwitch(id, Credibility::Normal, single(true), false, false, colored);
    expect(!s.fillColor.isValid() && s.morphFileId == 77, "开关类策略不带颜色，替换图元可传");
    s = decideSwitch(id, Credibility::Normal, single(true), false, false, hidden);
    expect(!s.visible, "策略可以隐藏开关");
    s = decideSwitch(id, Credibility::Stale, single(true), false, false, hidden);
    expect(s.visible && s.grey, "非正常时仍可见（灰色）");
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
    expect(s.fillColor == QColor(200, 0, 0) && s.lampOn && !s.grey, "非开关状态 1 按策略着色、灯亮");
    s = decideIndicator(id, Credibility::Normal, 2, states);
    expect(s.blink && !s.grey, "非开关状态 2（不定）闪烁");
    s = decideIndicator(id, Credibility::Normal, 9, states);
    expect(s.grey, "非开关取值越界按品质无效灰色");
    s = decideIndicator(id, Credibility::Disconnected, 1, states);
    expect(s.grey && !s.fillColor.isValid() && !s.blink, "断链优先于策略，显示灰色");
    s = decideIndicator(id, Credibility::Stale, 1, states);
    expect(s.grey, "过期优先于策略");
}

void checkTelemetryTable()
{
    TelemetryReading r;
    r.hasValue = false;
    TelemetryDisplay d = decideTelemetry(r);
    expect(d.text == QStringLiteral("--") && !d.grey, "无数据显示 --");
    r.hasValue = true;
    r.value = 12.5;
    d = decideTelemetry(r);
    expect(d.text == QStringLiteral("12.50") && !d.grey && !d.overLimit, "正常值按两位小数，不着色");
    r.credibility = Credibility::Stale;
    d = decideTelemetry(r);
    expect(d.text == QStringLiteral("12.50") && d.grey, "过期显示最后一次的值，灰色");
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
    expect(credibilityOf(false, true, 0, 1000, 1000, 1000) == Credibility::Disconnected, "未附着为断链");
    expect(credibilityOf(true, false, 0, 1000, 1000, 1000) == Credibility::Invalid, "没有点为品质无效");
    expect(credibilityOf(true, true, 1, 1000, 1000, 1000) == Credibility::Invalid, "品质非零为品质无效");
    expect(credibilityOf(true, true, 0, 1000, 1000 + 9999, 1000) == Credibility::Normal, "未到 10 s 不过期");
    expect(credibilityOf(true, true, 0, 1000, 1000 + 10001, 1000) == Credibility::Stale, "超过 10 s 过期");
    expect(credibilityOf(true, true, 0, 0, 10000 * 3 + 1, 10000) == Credibility::Stale, "周期长时按 3 倍周期");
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
    expect(refresher.stateOf(QStringLiteral("sw1")).grey, "断链后全部为灰");
    expect(!refresher.connected(), "断链状态可查");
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

void checkSharedRoundTrip(const QString &hostExe)
{
    const QString instance = QStringLiteral("runtime_check_%1").arg(QCoreApplication::applicationPid());
    QProcess host;
    host.start(hostExe, QStringList() << QStringLiteral("--instance") << instance
                                      << QStringLiteral("--run-for-ms") << QStringLiteral("15000"));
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
        yx.CURRENTTIMETAG = now - 60000;
        rtdb::RtdbMng::instance().writeYx(yx);
        refresher.refreshAt(now);
        expect(refresher.stateOf(QStringLiteral("cb1")).grey, "时标过期的遥信显示为灰色");
    }
    rtdb::RtdbMng::instance().close();
    if (!host.waitForFinished(20000)) {
        host.kill();
        host.waitForFinished(3000);
    }
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    checkSwitchTable();
    checkIndicatorTable();
    checkTelemetryTable();
    checkCredibility();
    checkRemark();
    checkRefresherMemory();
    checkPerformance();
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
