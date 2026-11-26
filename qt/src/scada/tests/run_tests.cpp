#include "arp/scada/manual_overrides.h"
#include "arp/scada/quality.h"
#include "arp/scada/runtime.h"
#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include <cstdio>

namespace {

int g_fails = 0;

void check(bool ok, const char* expr, int line)
{
    if (!ok) {
        std::fprintf(stderr, "FAIL %d %s\n", line, expr);
        ++g_fails;
    }
}

#define CHECK(expr) check(static_cast<bool>(expr), #expr, __LINE__)

QString zh(const char* text)
{
    return QString::fromUtf8(text);
}

arp::scada::SysInfo openGate()
{
    arp::scada::SysInfo info;
    info.YTYKOPERPERSONCHECK = 0;
    info.YTYKMONPERSONCHECK = 0;
    info.YKOPERCHECK = 0;
    info.YKMON = 0;
    info.OPERTIMEOUT = 15;
    info.REMOTELOCALLOCK = 0;
    info.ISWFEXIST = 0;
    info.WFLOCK = 0;
    info.FORCEOPENORCLOSECHECK = 1;
    return info;
}

arp::scada::ControlCommand closeCmd(qint64 id)
{
    arp::scada::ControlCommand command;
    command.CTRLSIGNALID = id;
    command.OPERTYPE = arp::scada::oper_type::Close;
    command.operatorChecked = true;
    command.supervisorChecked = true;
    command.conditionPassed = true;
    command.wfResult = arp::scada::wf_result::Passed;
    return command;
}

void testEngineer()
{
    using namespace arp::scada;
    RtAnalog row;
    row.SCALE = 10;
    row.SCOPE = 200;
    row.TIMESPARA = 2;
    row.ADDPARA = 1;
    row.PTORCT = 3;
    CHECK(engineerFromRaw(row, 100) == 33);
    row.SCOPE = 0;
    row.TIMESPARA = 0;
    row.PTORCT = 0;
    row.ADDPARA = 4;
    CHECK(engineerFromRaw(row, 100) == 104);
}

void testDigitalChange()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(1000);
    RtDigital row;
    row.YXSIGNALID = 5;
    row.YXSIGNALNAME = zh("yx-5");
    row.SITEID = 1;
    row.BAYID = 2;
    row.EQUIPID = 3;
    runtime.setDigital(row);

    DigitalSample sample;
    sample.hasValue = true;
    sample.REALVALUE = yx_value::Open;
    sample.timeMs = 1000;
    DigitalUpdateResult first = runtime.applyDigital(5, sample);
    CHECK(first.found);
    CHECK(!first.valueChanged);
    CHECK(first.cos.isEmpty());
    CHECK(runtime.digital(5).REALVALUE == yx_value::Open);

    sample.REALVALUE = yx_value::Close;
    sample.timeMs = 2000;
    DigitalUpdateResult second = runtime.applyDigital(5, sample);
    CHECK(second.valueChanged);
    CHECK(second.cos.size() == 1);
    CHECK(second.cos.at(0).YXID == 5);
    CHECK(second.cos.at(0).OLDVALUE == yx_value::Open);
    CHECK(second.cos.at(0).NEWVALUE == yx_value::Close);
    CHECK(second.cos.at(0).MSEC == 0);
    CHECK(second.cos.at(0).SITEID == 1);
    CHECK(runtime.digital(5).VALUEOLD == yx_value::Open);
    CHECK(runtime.digital(5).DVALUE == 1);

    sample.hasStatus = true;
    sample.STATUS = quality::Invalid;
    sample.REALVALUE = yx_value::Open;
    sample.timeMs = 3000;
    DigitalUpdateResult blocked = runtime.applyDigital(5, sample);
    CHECK(blocked.cos.isEmpty());
    CHECK(runtime.digital(5).REALVALUE == yx_value::Close);
    CHECK((runtime.digital(5).STATUS & quality::Invalid) != 0);

    RtDigital kept;
    kept.YXSIGNALID = 6;
    kept.STATUS = 0x1000;
    runtime.setDigital(kept);
    DigitalSample qualityOnly;
    qualityOnly.hasStatus = true;
    qualityOnly.STATUS = quality::Invalid;
    qualityOnly.timeMs = 3000;
    runtime.applyDigital(6, qualityOnly);
    CHECK(runtime.digital(6).STATUS == (0x1000 | quality::Invalid));

    RtDigital filtered;
    filtered.YXSIGNALID = 7;
    filtered.FILTERCOS = 1;
    runtime.setDigital(filtered);
    DigitalSample seed;
    seed.hasValue = true;
    seed.REALVALUE = yx_value::Open;
    seed.timeMs = 4000;
    runtime.applyDigital(7, seed);
    seed.REALVALUE = yx_value::Close;
    seed.timeMs = 5000;
    DigitalUpdateResult hidden = runtime.applyDigital(7, seed);
    CHECK(hidden.valueChanged);
    CHECK(hidden.cos.isEmpty());
    CHECK(runtime.digital(7).REALVALUE == yx_value::Close);

    RtDigital reversed;
    reversed.YXSIGNALID = 10;
    reversed.TYPE = 0;
    reversed.PROPERTY = signal_property::Reverse;
    runtime.setDigital(reversed);
    DigitalSample revSample;
    revSample.hasValue = true;
    revSample.REALVALUE = yx_value::Open;
    revSample.timeMs = 6000;
    runtime.applyDigital(10, revSample);
    CHECK(runtime.digital(10).REALVALUE == yx_value::Close);
    revSample.REALVALUE = yx_value::Close;
    revSample.timeMs = 7000;
    DigitalUpdateResult revChanged = runtime.applyDigital(10, revSample);
    CHECK(revChanged.valueChanged && runtime.digital(10).REALVALUE == yx_value::Open);
    CHECK(revChanged.cos.size() == 1 && revChanged.cos.at(0).OLDVALUE == yx_value::Close
          && revChanged.cos.at(0).NEWVALUE == yx_value::Open);
    // 人工置数不反转，按置入原值落断面。
    revSample.hasStatus = true;
    revSample.STATUS = quality::Substituted;
    revSample.REALVALUE = yx_value::Close;
    revSample.timeMs = 8000;
    runtime.applyDigital(10, revSample);
    CHECK(runtime.digital(10).REALVALUE == yx_value::Close);
}

void testDigitalDebounceAndAlways()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(1000);
    RtDigital row;
    row.YXSIGNALID = 8;
    row.CURRENTTIMETAG = 1000;
    row.REALVALUE = yx_value::Open;
    row.KEEPFROMOPENTOOTHER = 5;
    row.ALWAYSONOFF = 1;
    row.OPENALWAYSONOFF = 10;
    runtime.setDigital(row);

    DigitalSample sample;
    sample.hasValue = true;
    sample.REALVALUE = yx_value::Close;
    sample.timeMs = 1000;
    runtime.applyDigital(8, sample);
    CHECK(runtime.digital(8).REALVALUE == yx_value::Open);

    runtime.setNowMs(5999);
    ScadaEvents early = runtime.poll();
    CHECK(early.cos.isEmpty());
    CHECK(runtime.digital(8).REALVALUE == yx_value::Open);

    runtime.setNowMs(6000);
    ScadaEvents due = runtime.poll();
    CHECK(due.cos.size() == 1);
    CHECK(due.cos.at(0).OLDVALUE == yx_value::Open);
    CHECK(due.cos.at(0).NEWVALUE == yx_value::Close);
    CHECK(runtime.digital(8).REALVALUE == yx_value::Close);

    RtDigital held;
    held.YXSIGNALID = 9;
    held.CURRENTTIMETAG = 1000;
    held.REALVALUE = yx_value::Open;
    held.ALWAYSONOFF = 1;
    held.OPENALWAYSONOFF = 10;
    ScadaRuntime dwell;
    dwell.setNowMs(1000);
    dwell.setDigital(held);
    CHECK(dwell.poll().cos.isEmpty());
    CHECK(dwell.digital(9).ABNORMALTIMES == 0);
    dwell.setNowMs(11000);
    dwell.poll();
    CHECK(dwell.digital(9).ABNORMALTIMES == 1);
    dwell.setNowMs(20000);
    dwell.poll();
    CHECK(dwell.digital(9).ABNORMALTIMES == 1);
}

void testAnalogLimit()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(1000);
    RtAnalog row;
    row.YCSIGNALID = 11;
    row.YCSIGNALNAME = zh("yc-11");
    row.ALARMAVAILBLE = 1;
    row.ALARMTOP = 100;
    row.ALARMTOPDEATH = 5;
    row.SITEID = 4;
    row.BAYID = 5;
    row.EQUIPID = 6;
    runtime.setAnalog(row);

    AnalogSample sample;
    sample.hasValue = true;
    sample.REALVALUE = 99;
    sample.timeMs = 1000;
    AnalogUpdateResult below = runtime.applyAnalog(11, sample);
    CHECK(below.found);
    CHECK(below.limits.isEmpty());
    CHECK(runtime.analog(11).BREAKLIMIT == break_limit::Normal);

    sample.REALVALUE = 100;
    sample.timeMs = 2000;
    AnalogUpdateResult high = runtime.applyAnalog(11, sample);
    CHECK(high.limits.size() == 1);
    CHECK(high.limits.at(0).BREAKLIMITTYPE == break_limit::Top);
    CHECK(high.limits.at(0).LIMITVALUE == 100);
    CHECK(high.limits.at(0).BREAKVALUE == 100);
    CHECK(high.limits.at(0).RECOVERD == 0);
    CHECK(high.limits.at(0).SIGTYPE == sig_type::Analog);
    CHECK(runtime.analog(11).BREAKLIMIT == break_limit::Top);

    sample.REALVALUE = 96;
    sample.timeMs = 3000;
    AnalogUpdateResult held = runtime.applyAnalog(11, sample);
    CHECK(held.limits.isEmpty());
    CHECK(runtime.analog(11).BREAKLIMIT == break_limit::Top);

    sample.REALVALUE = 94;
    sample.timeMs = 4000;
    AnalogUpdateResult back = runtime.applyAnalog(11, sample);
    CHECK(back.limits.size() == 1);
    CHECK(back.limits.at(0).RECOVERD == 1);
    CHECK(back.limits.at(0).BREAKLIMITTYPE == break_limit::Top);
    CHECK(back.limits.at(0).ENDTIME == 4000);
    CHECK(runtime.analog(11).BREAKLIMIT == break_limit::Normal);

    RtAnalog low = row;
    low.YCSIGNALID = 12;
    low.ALARMAVAILBLE = analog_alarm_mask::Bottom;
    low.ALARMTOP = 0;
    low.ALARMTOPDEATH = 0;
    low.ALARMBOTTOM = 10;
    low.ALARMBOTTOMDEATH = 2;
    runtime.setAnalog(low);
    sample.REALVALUE = 10;
    sample.timeMs = 5000;
    AnalogUpdateResult bottom = runtime.applyAnalog(12, sample);
    CHECK(bottom.limits.size() == 1);
    CHECK(bottom.limits.at(0).BREAKLIMITTYPE == break_limit::Bottom);

    // 5 位独立掩码：0.0 作为下限时，只要 Bottom 位开启仍触发越下限；未开 Top 位时超上限不告警。
    RtAnalog zeroBottom;
    zeroBottom.YCSIGNALID = 15;
    zeroBottom.ALARMAVAILBLE = analog_alarm_mask::Bottom;
    zeroBottom.ALARMTOP = 50;
    zeroBottom.ALARMBOTTOM = 0.0;
    zeroBottom.ALARMBOTTOMDEATH = 0.0;
    runtime.setAnalog(zeroBottom);
    sample.REALVALUE = 80;
    sample.timeMs = 5100;
    CHECK(runtime.applyAnalog(15, sample).limits.isEmpty());
    sample.REALVALUE = -1.0;
    sample.timeMs = 5200;
    AnalogUpdateResult zb = runtime.applyAnalog(15, sample);
    CHECK(zb.limits.size() == 1 && zb.limits.at(0).BREAKLIMITTYPE == break_limit::Bottom);

    RtAnalog off = row;
    off.YCSIGNALID = 13;
    off.ALARMAVAILBLE = 0;
    runtime.setAnalog(off);
    sample.REALVALUE = 1000;
    sample.timeMs = 6000;
    AnalogUpdateResult silent = runtime.applyAnalog(13, sample);
    CHECK(silent.limits.isEmpty());
    CHECK(runtime.analog(13).REALVALUE == 1000);
    CHECK(runtime.analog(13).BREAKLIMIT == break_limit::Normal);

    RtAnalog hihi = row;
    hihi.YCSIGNALID = 14;
    hihi.ALARMAVAILBLE = analog_alarm_mask::Top | analog_alarm_mask::HiTop;
    hihi.ALARMHITOP = 120;
    hihi.ALARMHITOPDEATH = 5;
    runtime.setAnalog(hihi);
    sample.REALVALUE = 120;
    sample.timeMs = 7000;
    AnalogUpdateResult topTop = runtime.applyAnalog(14, sample);
    CHECK(topTop.limits.size() == 1);
    CHECK(topTop.limits.at(0).BREAKLIMITTYPE == break_limit::HiTop);
    CHECK(runtime.analog(14).BREAKLIMIT == break_limit::HiTop);
}

void testAnalogDelayChangeAndQuality()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(5000);
    RtAnalog row;
    row.YCSIGNALID = 21;
    row.ALARMAVAILBLE = analog_alarm_mask::Top | analog_alarm_mask::Change;
    row.ALARMTOP = 100;
    row.ALARMDELAYTIMER = 10;
    row.ALARMCHANGEVALUE = 5;
    row.SENSITY = 1;
    row.YCMAXVALUE = 1000;
    runtime.setAnalog(row);

    AnalogSample sample;
    sample.hasValue = true;
    sample.REALVALUE = 10;
    sample.timeMs = 5000;
    runtime.applyAnalog(21, sample);
    sample.REALVALUE = 10.4;
    sample.timeMs = 5100;
    AnalogUpdateResult tiny = runtime.applyAnalog(21, sample);
    CHECK(!tiny.valueChanged);
    CHECK(runtime.analog(21).REALVALUE == 10);

    sample.REALVALUE = 16;
    sample.timeMs = 5200;
    AnalogUpdateResult jump = runtime.applyAnalog(21, sample);
    CHECK(jump.valueChanged);
    CHECK(jump.limits.size() == 1);
    CHECK(jump.limits.at(0).BREAKLIMITTYPE == break_limit::Change);
    CHECK(runtime.analog(21).BREAKLIMIT == break_limit::Normal);

    sample.REALVALUE = 130;
    sample.timeMs = 5300;
    AnalogUpdateResult pending = runtime.applyAnalog(21, sample);
    bool levelPending = false;
    for (int i = 0; i < pending.limits.size(); ++i) {
        if (pending.limits.at(i).BREAKLIMITTYPE == break_limit::Top) {
            levelPending = true;
        }
    }
    CHECK(!levelPending);
    CHECK(runtime.analog(21).BREAKLIMIT == break_limit::Normal);
    runtime.setNowMs(5300 + 9999);
    CHECK(runtime.poll().limits.isEmpty());
    runtime.setNowMs(5300 + 10000);
    ScadaEvents due = runtime.poll();
    CHECK(due.limits.size() == 1);
    CHECK(due.limits.at(0).BREAKLIMITTYPE == break_limit::Top);
    CHECK(runtime.analog(21).BREAKLIMIT == break_limit::Top);

    RtAnalog overflow;
    overflow.YCSIGNALID = 22;
    overflow.ALARMAVAILBLE = 1;
    overflow.ALARMTOP = 10;
    overflow.YCMAXVALUE = 100;
    runtime.setAnalog(overflow);
    AnalogSample hot;
    hot.hasValue = true;
    hot.REALVALUE = 150;
    hot.timeMs = 8000;
    AnalogUpdateResult over = runtime.applyAnalog(22, hot);
    CHECK(over.limits.isEmpty());
    CHECK(runtime.analog(22).REALVALUE == 150);
    CHECK((runtime.analog(22).STATUS & quality::Overflow) != 0);
    CHECK(runtime.analog(22).BREAKLIMIT == break_limit::Normal);
}

void testControl()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.setNowMs(1000);
    RtControl row;
    row.CTRLSIGNALID = 7;
    row.CTRLSIGNALNAME = zh("ctrl-7");
    row.CONTROLTYPE = 1;
    row.CLOSEPOINTID = 11;
    row.TRIPPOINTID = 12;
    row.STOPPOINTID = 13;
    row.YKALLOWSTOP = 0;
    row.SETTINGVALUE = 2.5;
    runtime.setControl(row);

    ControlCommand command = closeCmd(7);
    HtOperationLog selected = runtime.select(command);
    CHECK(selected.ok);
    CHECK(selected.OPERATIONRESULT == zh("选择成功"));
    CHECK(selected.CTRLSIGID == 7);
    CHECK(selected.CTRLTYPE == 1);
    CHECK(selected.OPERVALUE == 2.5);
    CHECK(runtime.controlPhase(7) == control_phase::Selected);
    CHECK(runtime.control(7).OPERTYPE == oper_type::Close);

    HtOperationLog again = runtime.select(command);
    CHECK(!again.ok);
    CHECK(again.OPERATIONRESULT == zh("已在选择或执行"));

    command.OPERTYPE = oper_type::Trip;
    HtOperationLog mismatch = runtime.execute(command);
    CHECK(!mismatch.ok);
    CHECK(mismatch.OPERATIONRESULT == zh("操作类型不一致"));
    CHECK(runtime.controlPhase(7) == control_phase::Selected);

    command.OPERTYPE = oper_type::Close;
    HtOperationLog issued = runtime.execute(command);
    CHECK(issued.ok);
    CHECK(issued.OPERATIONRESULT == zh("执行已下发"));
    CHECK(runtime.controlPhase(7) == control_phase::Executing);

    HtOperationLog confirmed = runtime.confirm(7, true);
    CHECK(confirmed.ok);
    CHECK(confirmed.OPERATIONRESULT == zh("执行成功"));
    CHECK(runtime.controlPhase(7) == control_phase::Idle);

    command.OPERTYPE = oper_type::Stop;
    HtOperationLog stopped = runtime.select(command);
    CHECK(!stopped.ok);
    CHECK(stopped.OPERATIONRESULT == zh("急停未允许"));

    row.YKALLOWSTOP = 1;
    row.NEEDCHECKSTATE = 1;
    runtime.setControl(row);
    command = closeCmd(7);
    command.hasDigital = true;
    command.REALVALUE = yx_value::Close;
    HtOperationLog sameState = runtime.select(command);
    CHECK(!sameState.ok);
    CHECK(sameState.OPERATIONRESULT == zh("状态不需操作"));
    command.REALVALUE = yx_value::Open;
    CHECK(runtime.select(command).ok);
    command.REALVALUE = yx_value::Close;
    HtOperationLog executeState = runtime.execute(command);
    CHECK(!executeState.ok);
    CHECK(runtime.controlPhase(7) == control_phase::Selected);
    CHECK(runtime.cancel(command).ok);
    CHECK(runtime.controlPhase(7) == control_phase::Idle);

    // 五防的放行规则见 testWfLock，远方/就地见 testRemoteLocal。

    ScadaRuntime plain;
    plain.setNowMs(1000);
    RtControl bare;
    bare.CTRLSIGNALID = 8;
    plain.setControl(bare);
    ControlCommand bareCmd = closeCmd(8);
    bareCmd.operatorChecked = false;
    CHECK(plain.select(bareCmd).OPERATIONRESULT == zh("未经操作人确认"));
}

void testControlTimeout()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.setNowMs(1000);
    RtControl row;
    row.CTRLSIGNALID = 30;
    row.YKALLOWSTOP = 1;
    runtime.setControl(row);
    ControlCommand command = closeCmd(30);
    CHECK(runtime.select(command).ok);
    runtime.setNowMs(15999);
    CHECK(runtime.poll().controls.isEmpty());
    CHECK(runtime.controlPhase(30) == control_phase::Selected);
    runtime.setNowMs(16000);
    ScadaEvents due = runtime.poll();
    CHECK(due.controls.size() == 1);
    CHECK(!due.controls.at(0).ok);
    CHECK(due.controls.at(0).OPERATIONRESULT == zh("选择超时"));
    CHECK(due.controls.at(0).CTRLSIGID == 30);
    CHECK(runtime.controlPhase(30) == control_phase::Idle);

    CHECK(runtime.select(command).ok);
    runtime.setNowMs(5000);
    CHECK(runtime.execute(command).ok);
    runtime.setNowMs(19999);
    CHECK(runtime.controlPhase(30) == control_phase::Executing);
    runtime.setNowMs(20000);
    ScadaEvents executeDue = runtime.poll();
    CHECK(executeDue.controls.size() == 1);
    CHECK(executeDue.controls.at(0).OPERATIONRESULT == zh("执行超时"));
    CHECK(runtime.controlPhase(30) == control_phase::Idle);

    CHECK(!runtime.execute(command).ok);
    CHECK(runtime.execute(command).OPERATIONRESULT == zh("未选择"));
}

// 操作人、监护人、操作票随命令进 HTOPERATIONLOG；前置回执、超时的记录取最近一次命令带来的。
void testControlPeople()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.setNowMs(1000);
    RtControl row;
    row.CTRLSIGNALID = 8;
    row.CTRLSIGNALNAME = zh("ctrl-8");
    row.CONTROLTYPE = 1;
    runtime.setControl(row);

    ControlCommand command = closeCmd(8);
    command.OPERATORNAME = zh("张三");
    command.SUPERVISORNAME = zh("李四");
    command.ticketId = 12;
    command.ticketItem = 3;
    command.requestId = 501;
    const HtOperationLog selected = runtime.select(command);
    CHECK(selected.ok);
    CHECK(selected.requestId == 501);
    ControlSessionInfo info;
    CHECK(runtime.controlSession(8, &info) && info.requestId == 501 && info.ticketId == 12
          && info.OPERATORNAME == zh("张三"));
    CHECK(selected.OPERATORNAME == zh("张三"));
    CHECK(selected.SUPERVISORNAME == zh("李四"));
    CHECK(selected.OPERATIONMSG == zh("操作票 12 第 3 项"));
    command.OPERATORNAME = zh("王五");
    command.requestId = 502;
    const HtOperationLog issued = runtime.execute(command);
    CHECK(issued.ok);
    CHECK(issued.OPERATORNAME == zh("王五"));
    CHECK(issued.requestId == 502);
    const HtOperationLog confirmed = runtime.confirm(8, true);
    // 执行被接受后，会话的请求编号换成执行请求的：装置回执的结论带它。
    CHECK(confirmed.requestId == 502);
    CHECK(!runtime.controlSession(8, &info));
    CHECK(confirmed.ok);
    CHECK(confirmed.OPERATORNAME == zh("王五"));
    CHECK(confirmed.SUPERVISORNAME == zh("李四"));
    CHECK(confirmed.OPERATIONMSG == zh("操作票 12 第 3 项"));
    // 给人机的结论用：回执记录带阶段与票号，不是超时。
    CHECK(confirmed.controlStep == control_phase::Executing);
    CHECK(confirmed.ticketId == 12 && confirmed.ticketItem == 3);
    CHECK(!confirmed.timedOut);

    // 单项遥控：没有票号，说明为空；没带人名时人名为空（写库时为 SQL NULL）。
    const HtOperationLog single = runtime.select(closeCmd(8));
    CHECK(single.ok);
    CHECK(single.OPERATIONMSG.isEmpty());
    CHECK(single.OPERATORNAME.isEmpty());
    CHECK(runtime.cancel(closeCmd(8)).ok);

    // 超时的记录取选择时的人名与请求编号。
    command.requestId = 503;
    CHECK(runtime.select(command).ok);
    runtime.setNowMs(16000);
    const ScadaEvents due = runtime.poll();
    CHECK(due.controls.size() == 1);
    CHECK(due.controls.at(0).OPERATIONRESULT == zh("选择超时"));
    CHECK(due.controls.at(0).OPERATORNAME == zh("王五"));
    CHECK(due.controls.at(0).OPERATIONMSG == zh("操作票 12 第 3 项"));
    CHECK(due.controls.at(0).timedOut);
    CHECK(due.controls.at(0).controlStep == control_phase::Selected);
    CHECK(due.controls.at(0).ticketId == 12);
    CHECK(due.controls.at(0).requestId == 503);
}

// 五防放行（统一规则）：没有五防（ISWFEXIST 0）或遥控 NEEDWFCHECK 为 0 时不查；闭锁 WFLOCK 是总开关，
// 投入时按五防结果放行或拒绝（不可用时 WFINVALIDYK 非 0 放行并写明），退出时都不拦，只把不通过、不可用照实写进记录。
void testWfLock()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    SysInfo info = openGate();
    info.ISWFEXIST = 1;
    info.WFLOCK = 1;
    runtime.setSysInfo(info);
    runtime.setNowMs(1000);
    RtControl row;
    row.CTRLSIGNALID = 9;
    row.CONTROLTYPE = 1;
    row.NEEDWFCHECK = 1;
    runtime.setControl(row);

    // 有五防、闭锁投入、要经五防：按结果判。
    ControlCommand command = closeCmd(9);
    command.wfResult = wf_result::Passed;
    CHECK(runtime.select(command).ok);
    CHECK(runtime.execute(command).ok);
    CHECK(runtime.confirm(9, true).ok);

    command.wfResult = wf_result::Unchecked;
    const HtOperationLog unchecked = runtime.select(command);
    CHECK(!unchecked.ok);
    CHECK(unchecked.OPERATIONRESULT == zh("未经五防"));
    CHECK(runtime.controlPhase(9) == control_phase::Idle);

    command.wfResult = wf_result::Rejected;
    command.wfRuleId = 77;
    command.ticketId = 5;
    command.ticketItem = 2;
    const HtOperationLog rejected = runtime.select(command);
    CHECK(!rejected.ok);
    CHECK(rejected.OPERATIONRESULT == zh("五防不通过"));
    CHECK(rejected.OPERATIONMSG == zh("违反五防规则 77；操作票 5 第 2 项"));
    // scada 进程按规则号求出的提示文字接在规则号后面。
    command.wfHint = zh("接地刀闸未拉开");
    CHECK(runtime.select(command).OPERATIONMSG
          == zh("违反五防规则 77：接地刀闸未拉开；操作票 5 第 2 项"));

    command.wfResult = wf_result::Unavailable;
    command.ticketId = 0;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("五防不可用"));
    command.wfResult = 9;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("五防结果无效"));

    // 选择时通过、执行时带来的结果不是通过：执行也拒绝，会话留在选择。
    command.wfResult = wf_result::Passed;
    CHECK(runtime.select(command).ok);
    command.wfResult = wf_result::Rejected;
    CHECK(runtime.execute(command).OPERATIONRESULT == zh("五防不通过"));
    CHECK(runtime.controlPhase(9) == control_phase::Selected);
    CHECK(runtime.cancel(command).ok);

    // WFINVALIDYK 非 0（五防不可用时仍允许）：不可用时放行并写明；未经五防、不通过照样拒绝。
    row.WFINVALIDYK = 1;
    runtime.setControl(row);
    command.wfResult = wf_result::Unavailable;
    command.ticketId = 5;
    const HtOperationLog allowed = runtime.select(command);
    CHECK(allowed.ok);
    CHECK(allowed.OPERATIONMSG == zh("五防不可用，按设置允许；操作票 5 第 2 项"));
    const HtOperationLog issued = runtime.execute(command);
    CHECK(issued.ok);
    CHECK(issued.OPERATIONMSG == zh("五防不可用，按设置允许；操作票 5 第 2 项"));
    CHECK(runtime.confirm(9, true).ok);
    command.ticketId = 0;
    command.wfResult = wf_result::Unchecked;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("未经五防"));
    command.wfResult = wf_result::Rejected;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("五防不通过"));
    row.WFINVALIDYK = 0;

    // NEEDWFCHECK 为 0：不查五防，闭锁投入也放行，记录不额外写。
    row.NEEDWFCHECK = 0;
    runtime.setControl(row);
    const HtOperationLog notNeeded = runtime.select(command);
    CHECK(notNeeded.ok);
    CHECK(notNeeded.OPERATIONMSG.isEmpty());
    CHECK(runtime.cancel(command).ok);
    row.NEEDWFCHECK = 1;
    runtime.setControl(row);

    // 闭锁退出：都不拦。不通过、不可用照实写进记录，通过与未经五防不额外写。
    info.WFLOCK = 0;
    runtime.setSysInfo(info);
    const HtOperationLog lockOffRejected = runtime.select(command);
    CHECK(lockOffRejected.ok);
    CHECK(lockOffRejected.OPERATIONMSG
          == zh("五防不通过（违反五防规则 77：接地刀闸未拉开），五防闭锁已退出，未拦"));
    CHECK(runtime.cancel(command).ok);
    command.wfResult = wf_result::Unavailable;
    const HtOperationLog lockOffUnavailable = runtime.select(command);
    CHECK(lockOffUnavailable.ok);
    CHECK(lockOffUnavailable.OPERATIONMSG == zh("五防不可用，五防闭锁已退出，未拦"));
    CHECK(runtime.cancel(command).ok);
    command.wfResult = wf_result::Unchecked;
    const HtOperationLog lockOffUnchecked = runtime.select(command);
    CHECK(lockOffUnchecked.ok);
    CHECK(lockOffUnchecked.OPERATIONMSG.isEmpty());
    CHECK(runtime.cancel(command).ok);
    command.wfResult = wf_result::Passed;
    const HtOperationLog lockOffPassed = runtime.select(command);
    CHECK(lockOffPassed.ok);
    CHECK(lockOffPassed.OPERATIONMSG.isEmpty());
    CHECK(runtime.cancel(command).ok);

    // 没有五防（ISWFEXIST 0）：闭锁投入也不查，记录不额外写。
    info.ISWFEXIST = 0;
    info.WFLOCK = 1;
    runtime.setSysInfo(info);
    command.wfResult = wf_result::Rejected;
    const HtOperationLog noWf = runtime.select(command);
    CHECK(noWf.ok);
    CHECK(noWf.OPERATIONMSG.isEmpty());
    CHECK(runtime.cancel(command).ok);
}

// 远方/就地（用户 2026-11-17 定）：闭锁 REMOTELOCALLOCK 退出时不拦；投入时按 REMOTELOCALYXID 指的遥信，
// 远方（合）只收调度来的，就地（分）只收本站的，位置不明一律拒；执行、撤销要与选择同一来源；
// HTOPERATIONLOG.ORIGSTATION 按来源写。
void testRemoteLocal()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(1000);
    SysInfo info = openGate();
    info.REMOTELOCALLOCK = 1;
    info.REMOTELOCALYXID = 500;
    runtime.setSysInfo(info);
    RtControl row;
    row.CTRLSIGNALID = 11;
    row.CONTROLTYPE = 1;
    runtime.setControl(row);
    RtDigital position;
    position.YXSIGNALID = 500;
    position.REALVALUE = yx_value::Close;
    runtime.setDigital(position);

    ControlCommand local = closeCmd(11);
    local.source = command_source::LocalHmi;
    local.sourceName = zh("操作员站一");
    ControlCommand ticket = closeCmd(11);
    ticket.source = command_source::Ticket;
    ticket.ticketId = 3;
    ticket.ticketItem = 1;
    ControlCommand dispatch = closeCmd(11);
    dispatch.source = command_source::Dispatch;
    dispatch.sourceChannel = 2;
    dispatch.sourceName = zh("省调");
    ControlCommand otherChannel = dispatch;
    otherChannel.sourceChannel = 3;
    const ControlCommand legacy = closeCmd(11);

    // 远方：调度的放行，本站人机、操作票、没填来源的都拒；来源照写。
    const HtOperationLog fromHmi = runtime.select(local);
    CHECK(!fromHmi.ok);
    CHECK(fromHmi.OPERATIONRESULT == zh("远方位置，本站不能操作"));
    CHECK(fromHmi.ORIGSTATION == zh("本站人机（操作员站一）"));
    const HtOperationLog fromTicket = runtime.select(ticket);
    CHECK(fromTicket.OPERATIONRESULT == zh("远方位置，本站不能操作"));
    CHECK(fromTicket.ORIGSTATION == zh("操作票"));
    const HtOperationLog fromLegacy = runtime.select(legacy);
    CHECK(fromLegacy.OPERATIONRESULT == zh("远方位置，本站不能操作"));
    CHECK(fromLegacy.ORIGSTATION == zh("本站人机"));
    const HtOperationLog fromDispatch = runtime.select(dispatch);
    CHECK(fromDispatch.ok);
    CHECK(fromDispatch.ORIGSTATION == zh("调度：省调"));

    // 执行、撤销要与选择同一来源：别的调度通道不能执行、撤销这次选择。
    CHECK(runtime.execute(otherChannel).OPERATIONRESULT == zh("来源与选择时不一致"));
    CHECK(runtime.cancel(otherChannel).OPERATIONRESULT == zh("来源与选择时不一致"));
    CHECK(runtime.controlPhase(11) == control_phase::Selected);
    CHECK(runtime.execute(dispatch).ok);
    const HtOperationLog done = runtime.confirm(11, true);
    CHECK(done.ok);
    CHECK(done.ORIGSTATION == zh("调度：省调"));

    // 就地：本站的放行，调度的拒；本站选的调度不能撤销。
    position.REALVALUE = yx_value::Open;
    runtime.setDigital(position);
    CHECK(runtime.select(dispatch).OPERATIONRESULT == zh("就地位置，调度不能操作"));
    CHECK(runtime.select(local).ok);
    CHECK(runtime.cancel(dispatch).OPERATIONRESULT == zh("来源与选择时不一致"));
    CHECK(runtime.execute(ticket).OPERATIONRESULT == zh("来源与选择时不一致"));
    CHECK(runtime.cancel(local).ok);
    CHECK(runtime.select(ticket).ok);
    CHECK(runtime.execute(ticket).ok);
    CHECK(runtime.confirm(11, true).ORIGSTATION == zh("操作票"));

    // 选择之后切到远方：执行被拒，会话仍在，本站可以撤销。
    CHECK(runtime.select(local).ok);
    position.REALVALUE = yx_value::Close;
    runtime.setDigital(position);
    CHECK(runtime.execute(local).OPERATIONRESULT == zh("远方位置，本站不能操作"));
    CHECK(runtime.controlPhase(11) == control_phase::Selected);
    CHECK(runtime.cancel(local).ok);

    // 位置不明：品质无效、没配位置信号，本站和调度都拒。
    position.STATUS = quality::Invalid;
    runtime.setDigital(position);
    CHECK(runtime.select(dispatch).OPERATIONRESULT == zh("远方/就地位置不明"));
    CHECK(runtime.select(local).OPERATIONRESULT == zh("远方/就地位置不明"));
    position.STATUS = 0;
    runtime.setDigital(position);
    info.REMOTELOCALYXID = 0;
    runtime.setSysInfo(info);
    CHECK(runtime.select(local).OPERATIONRESULT == zh("远方/就地位置不明"));

    // 闭锁退出：都不拦。
    info.REMOTELOCALLOCK = 0;
    runtime.setSysInfo(info);
    CHECK(runtime.select(dispatch).ok);
    CHECK(runtime.cancel(dispatch).ok);
    CHECK(runtime.select(local).ok);
    CHECK(runtime.cancel(local).ok);
}

void testControlDeadlineGatesExecute()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.setNowMs(1000);
    RtControl row;
    row.CTRLSIGNALID = 40;
    runtime.setControl(row);
    ControlCommand command = closeCmd(40);

    CHECK(runtime.select(command).ok);
    runtime.setNowMs(16000);
    HtOperationLog lateExecute = runtime.execute(command);
    CHECK(!lateExecute.ok);
    CHECK(lateExecute.OPERATIONRESULT == zh("选择超时"));
    CHECK(lateExecute.OPERTYPE == oper_type::Close);
    CHECK(runtime.controlPhase(40) == control_phase::Idle);

    CHECK(runtime.select(command).ok);
    runtime.setNowMs(31000);
    HtOperationLog lateCancel = runtime.cancel(command);
    CHECK(!lateCancel.ok);
    CHECK(lateCancel.OPERATIONRESULT == zh("选择超时"));
    CHECK(runtime.controlPhase(40) == control_phase::Idle);

    runtime.setNowMs(40000);
    CHECK(runtime.select(command).ok);
    CHECK(runtime.execute(command).ok);
    runtime.setNowMs(55000);
    HtOperationLog lateConfirm = runtime.confirm(40, true);
    CHECK(!lateConfirm.ok);
    CHECK(lateConfirm.OPERATIONRESULT == zh("执行超时"));
    CHECK(runtime.controlPhase(40) == control_phase::Idle);

    runtime.setNowMs(60000);
    CHECK(runtime.select(command).ok);
    runtime.setNowMs(74999);
    HtOperationLog issued = runtime.execute(command);
    CHECK(issued.ok);
    CHECK(issued.OPERATIONRESULT == zh("执行已下发"));
    CHECK(runtime.controlPhase(40) == control_phase::Executing);
    CHECK(runtime.cancel(command).OPERATIONRESULT == zh("撤销"));
    CHECK(runtime.controlPhase(40) == control_phase::Idle);
}

// IEC 104 设点与步调节：类型约定、取值范围、选择与执行同值、类型一致、不查位置遥信。
void testSetpointAndStep()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.setNowMs(1000);
    RtControl setpoint;
    setpoint.CTRLSIGNALID = 50;
    setpoint.CONTROLTYPE = control_type::SetpointScaled;
    setpoint.NEEDCHECKSTATE = 1;
    runtime.setControl(setpoint);
    RtControl normalized;
    normalized.CTRLSIGNALID = 51;
    normalized.CONTROLTYPE = control_type::SetpointNormalized;
    runtime.setControl(normalized);
    RtControl step;
    step.CTRLSIGNALID = 52;
    step.CONTROLTYPE = control_type::RegulatingStep;
    step.NEEDCHECKSTATE = 1;
    runtime.setControl(step);

    ControlCommand command = closeCmd(50);
    command.CONTROLTYPE = control_type::SetpointScaled;
    command.hasOperValue = true;
    command.OPERVALUE = 40000;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("设定值超出范围"));
    command.OPERVALUE = 12.5;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("设定值超出范围"));
    command.OPERVALUE = -1200;
    command.OPERTYPE = oper_type::Trip;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("操作类型无效"));
    command.OPERTYPE = oper_type::Close;
    command.CONTROLTYPE = control_type::SetpointFloat;
    CHECK(runtime.select(command).OPERATIONRESULT == zh("控制类型不一致"));
    command.CONTROLTYPE = control_type::SetpointScaled;
    // NEEDCHECKSTATE 只管开关，设点不要位置遥信。
    const HtOperationLog selected = runtime.select(command);
    CHECK(selected.ok);
    CHECK(selected.CTRLTYPE == control_type::SetpointScaled);
    CHECK(selected.OPERVALUE == -1200);
    command.OPERVALUE = -1100;
    CHECK(runtime.execute(command).OPERATIONRESULT == zh("设定值与选择时不一致"));
    CHECK(runtime.controlPhase(50) == control_phase::Selected);
    command.OPERVALUE = -1200;
    const HtOperationLog issued = runtime.execute(command);
    CHECK(issued.ok);
    CHECK(issued.OPERVALUE == -1200);
    const HtOperationLog done = runtime.confirm(50, true);
    CHECK(done.ok && done.OPERVALUE == -1200 && done.CTRLTYPE == control_type::SetpointScaled);

    ControlCommand ratio = closeCmd(51);
    ratio.hasOperValue = true;
    ratio.OPERVALUE = 1.0;
    CHECK(runtime.select(ratio).OPERATIONRESULT == zh("设定值超出范围"));
    ratio.OPERVALUE = -1.0;
    CHECK(runtime.select(ratio).ok);
    CHECK(runtime.cancel(ratio).ok);

    // 步调节：合升、分降，不查位置遥信；遥控请求类型对不上时拒绝。
    ControlCommand raise = closeCmd(52);
    raise.CONTROLTYPE = control_type::RegulatingStep;
    CHECK(runtime.select(raise).ok);
    CHECK(runtime.execute(raise).ok);
    CHECK(runtime.confirm(52, true).ok);
    ControlCommand lower = closeCmd(52);
    lower.OPERTYPE = oper_type::Trip;
    lower.CONTROLTYPE = control_type::DoublePoint;
    CHECK(runtime.select(lower).OPERATIONRESULT == zh("控制类型不一致"));
    lower.CONTROLTYPE = -1;
    CHECK(runtime.select(lower).ok);

    CHECK(control_type::settingInRange(control_type::SetpointNormalized, 1.0 - 1.0 / 32768.0));
    CHECK(!control_type::settingInRange(control_type::SetpointFloat, 1e39));
    CHECK(control_type::settingInRange(control_type::SinglePoint, 1e39));
}

void testControlTimer()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.useSystemClock();
    runtime.setOperTimeoutOverrideMs(40);
    RtControl row;
    row.CTRLSIGNALID = 3;
    runtime.setControl(row);
    ControlCommand command = closeCmd(3);
    CHECK(runtime.select(command).ok);
    CHECK(runtime.controlPhase(3) == control_phase::Selected);

    QEventLoop loop;
    bool timed = false;
    QObject::connect(&runtime, &ScadaRuntime::controlTimedOut, &loop, [&](qint64 id) {
        timed = id == 3;
        loop.quit();
    });
    QTimer::singleShot(2000, &loop, &QEventLoop::quit);
    loop.exec();
    CHECK(timed);
    CHECK(runtime.controlPhase(3) == control_phase::Idle);
    // 定时器到时结算的超时记录不丢，下一次 poll 交给调用方写 HTOPERATIONLOG。
    const ScadaEvents later = runtime.poll();
    CHECK(later.controls.size() == 1);
    CHECK(!later.controls.isEmpty() && later.controls.at(0).CTRLSIGID == 3
          && later.controls.at(0).OPERATIONRESULT == zh("选择超时"));
    CHECK(runtime.poll().controls.isEmpty());
}

}  // namespace

// 人工置数与封锁：置数期间现场值只记下不覆盖，取消恢复最近现场值；没收到现场值时恢复置数前的值；
// 封锁冻结并加 Blocked；置数与封锁互斥；遥信置数值只收 0 到 3 的整数；JSON 往返不丢字段。
void testManualOverrides()
{
    using namespace arp::scada;
    ManualOverrides manual;
    ManualImage current;
    current.present = true;
    current.value = 12.5;
    current.status = quality::Invalid;
    current.timeMs = 1000;

    ManualResult set = manual.apply(manual_action::Set, manual_point::Analog, 7, 99.0, 2000,
                                    zh("张三"), current);
    CHECK(set.ok && set.state == manual_state::Set);
    CHECK(set.after.value == 99.0 && set.after.status == quality::Substituted
          && set.after.timeMs == 2000);
    CHECK(set.before.value == 12.5);
    CHECK(manual.contains(manual_point::Analog, 7));
    CHECK(manual.point(manual_point::Analog, 7).operatorName == zh("张三"));

    ManualImage field;
    field.value = 13.0;
    field.status = 0;
    field.timeMs = 3000;
    CHECK(manual.recordField(manual_point::Analog, 7, field));
    field.value = 14.0;
    field.timeMs = 4000;
    CHECK(manual.recordField(manual_point::Analog, 7, field));
    CHECK(!manual.recordField(manual_point::Analog, 8, field));

    ManualResult reset = manual.apply(manual_action::Set, manual_point::Analog, 7, 98.0, 4500,
                                      zh("李四"), set.after);
    CHECK(reset.ok && reset.after.value == 98.0 && reset.before.value == 99.0);
    CHECK(!manual.apply(manual_action::Block, manual_point::Analog, 7, 0, 5000, zh("李四"),
                        reset.after).ok);

    ManualResult cancel = manual.apply(manual_action::Cancel, manual_point::Analog, 7, 0, 6000,
                                       zh("李四"), reset.after);
    CHECK(cancel.ok && cancel.state == manual_state::None && cancel.fromField);
    CHECK(cancel.after.value == 14.0 && cancel.after.status == 0 && cancel.after.timeMs == 4000);
    CHECK(!manual.contains(manual_point::Analog, 7));
    CHECK(!manual.apply(manual_action::Cancel, manual_point::Analog, 7, 0, 6000, zh("李四"),
                        cancel.after).ok);

    // 没收到现场值：恢复置数前的断面，去掉人工品质位。
    ManualImage digital;
    digital.present = true;
    digital.value = 1.0;
    digital.status = 0;
    digital.timeMs = 100;
    CHECK(!manual.apply(manual_action::Set, manual_point::Digital, 5, 1.5, 200, zh("王五"),
                        digital).ok);
    CHECK(!manual.apply(manual_action::Set, manual_point::Digital, 5, 4.0, 200, zh("王五"),
                        digital).ok);
    CHECK(manual.apply(manual_action::Set, manual_point::Digital, 5, 2.0, 200, zh("王五"),
                       digital).ok);
    ManualResult back = manual.apply(manual_action::Cancel, manual_point::Digital, 5, 0, 300,
                                     zh("王五"), digital);
    CHECK(back.ok && !back.fromField && back.after.value == 1.0 && back.after.status == 0
          && back.after.timeMs == 100);

    // 封锁：冻结当前值，加 Blocked；封锁中不能置数；解除恢复。
    ManualResult block = manual.apply(manual_action::Block, manual_point::Power, 3, 0, 700,
                                      zh("赵六"), current);
    CHECK(block.ok && block.after.value == 12.5
          && block.after.status == (quality::Invalid | quality::Blocked)
          && block.after.timeMs == 1000);
    CHECK(!manual.apply(manual_action::Set, manual_point::Power, 3, 1.0, 800, zh("赵六"),
                        block.after).ok);
    CHECK(!manual.apply(manual_action::Unblock, manual_point::Analog, 3, 0, 800, zh("赵六"),
                        block.after).ok);
    ManualImage absent;
    CHECK(!manual.apply(manual_action::Block, manual_point::Analog, 9, 0, 800, zh("赵六"),
                        absent).ok);
    CHECK(!manual.apply(9, manual_point::Analog, 9, 0, 800, zh("赵六"), absent).ok);
    CHECK(!manual.apply(manual_action::Set, 9, 9, 0, 800, zh("赵六"), absent).ok);

    // 点原来不在断面里：取消后值不变、品质 Invalid。
    CHECK(manual.apply(manual_action::Set, manual_point::Analog, 11, 5.0, 900, zh("赵六"),
                       absent).ok);

    // JSON 往返。
    ManualOverrides copy;
    QString error;
    CHECK(copy.fromJson(manual.toJson(), &error));
    CHECK(copy.size() == 2);
    const ManualPoint blocked = copy.point(manual_point::Power, 3);
    CHECK(blocked.state == manual_state::Blocked && blocked.image.status == (quality::Invalid
                                                                            | quality::Blocked)
          && blocked.original.value == 12.5 && blocked.operatorName == zh("赵六"));
    QJsonObject broken = manual.toJson();
    broken[QStringLiteral("version")] = 99;
    CHECK(!copy.fromJson(broken, &error) && copy.size() == 2);

    ManualResult unblock = copy.apply(manual_action::Unblock, manual_point::Power, 3, 0, 1000,
                                      zh("赵六"), blocked.image);
    CHECK(unblock.ok && unblock.after.value == 12.5 && unblock.after.status == quality::Invalid);
    ManualResult never = copy.apply(manual_action::Cancel, manual_point::Analog, 11, 0, 1000,
                                    zh("赵六"), absent);
    CHECK(never.ok && never.after.value == 5.0 && never.after.status == quality::Invalid);
    CHECK(copy.size() == 0);
}

void testDirectExecute()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(1000);
    SysInfo sys = openGate();
    sys.REMOTELOCALLOCK = 1;
    sys.REMOTELOCALYXID = 200;
    sys.ISWFEXIST = 1;
    sys.WFLOCK = 1;
    runtime.setSysInfo(sys);

    RtDigital pos;
    pos.YXSIGNALID = 200;
    pos.REALVALUE = yx_value::Close;  // 远方位置
    pos.CURRENTTIMETAG = 1000;
    runtime.setDigital(pos);

    RtControl sp;
    sp.CTRLSIGNALID = 77;
    sp.CTRLSIGNALNAME = zh("yt-77");
    sp.CONTROLTYPE = control_type::SetpointFloat;
    sp.NEEDWFCHECK = 1;
    runtime.setControl(sp);

    ControlCommand cmd = closeCmd(77);
    cmd.CONTROLTYPE = control_type::SetpointFloat;
    cmd.hasOperValue = true;
    cmd.OPERVALUE = 123.5;
    cmd.source = command_source::Dispatch;
    cmd.sourceChannel = 1;
    cmd.requestId = 8801;

    // 1. 远方位置 + 五防通过：未先选择直接执行成功进入 Executing 阶段，确认后完成。
    HtOperationLog direct = runtime.directExecute(cmd);
    CHECK(direct.ok);
    CHECK(runtime.controlPhase(77) == control_phase::Executing);
    CHECK(runtime.control(77).SETTINGVALUE == 123.5);
    // 并发重入拒绝。
    CHECK(!runtime.directExecute(cmd).ok);
    HtOperationLog done = runtime.confirm(77, true);
    CHECK(done.ok && done.requestId == 8801);
    CHECK(runtime.controlPhase(77) == control_phase::Idle);

    // 2. 五防不通过时拒绝直控。
    ControlCommand wfBad = cmd;
    wfBad.wfResult = wf_result::Rejected;
    wfBad.wfRuleId = 9;
    CHECK(!runtime.directExecute(wfBad).ok);
    CHECK(runtime.controlPhase(77) == control_phase::Idle);

    // 3. 切到就地位置后拒绝调度直控。
    DigitalSample toLocal;
    toLocal.hasValue = true;
    toLocal.REALVALUE = yx_value::Open;
    toLocal.timeMs = 2000;
    runtime.applyDigital(200, toLocal);
    CHECK(!runtime.directExecute(cmd).ok);
    CHECK(runtime.controlPhase(77) == control_phase::Idle);
}

int main(int argc, char** argv)
{
    arp::core::Cli cli("arp_scada_run_check", "用法：arp_scada_run_check [选项]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QCoreApplication app(argc, argv);
    testEngineer();
    testDigitalChange();
    testDigitalDebounceAndAlways();
    testAnalogLimit();
    testAnalogDelayChangeAndQuality();
    testControl();
    testControlTimeout();
    testControlPeople();
    testWfLock();
    testRemoteLocal();
    testControlDeadlineGatesExecute();
    testControlTimer();
    testSetpointAndStep();
    testManualOverrides();
    testDirectExecute();
    if (g_fails != 0) {
        std::fprintf(stderr, "failures=%d\n", g_fails);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
