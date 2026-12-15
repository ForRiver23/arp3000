#include "arp/scada/manual_overrides.h"
#include "arp/scada/quality.h"
#include "arp/scada/runtime.h"
#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QTimer>

#include <cmath>
#include <cstdio>
#include <limits>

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
    // 远方调度转发经工程量换算为 SetpointFloat 下发至物理设点 RTCONTROL 时必须放行。
    ControlCommand dispSetpoint = command;
    dispSetpoint.source = command_source::Dispatch;
    dispSetpoint.OPERVALUE = 125.5;
    CHECK(runtime.directExecute(dispSetpoint).ok);
    CHECK(runtime.confirm(50, true).ok);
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

// 挂牌硬闭锁（含远方调度 IEC 104 遥控、直控、选择后挂牌再执行、多牌叠加、设备/间隔/厂站范围）与间隔五防闭锁。
void testSafetySignAndBayLock()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(1000);
    // 故意把 ISWFEXIST=0、WFLOCK=0、REMOTELOCALLOCK=0，验证挂牌硬闭锁绝对不可旁路！
    SysInfo sys = openGate();
    sys.ISWFEXIST = 0;
    sys.WFLOCK = 0;
    sys.REMOTELOCALLOCK = 0;
    runtime.setSysInfo(sys);

    CfgBay bay1;
    bay1.BAYID = 1;
    bay1.SITEID = 1;
    bay1.BAYNAME = zh("1号主变间隔");
    bay1.BAYWFLOCKYXID = 301;
    CfgBay bay2;
    bay2.BAYID = 2;
    bay2.SITEID = 1;
    bay2.BAYNAME = zh("2号线路间隔");
    bay2.BAYWFLOCKYXID = -1;
    runtime.setBays(QVector<CfgBay>() << bay1 << bay2);

    CfgEquip eq1;
    eq1.EQUIPID = 101;
    eq1.BAYID = 1;
    eq1.EQUIPNAME = zh("101断路器");
    CfgEquip eq2;
    eq2.EQUIPID = 102;
    eq2.BAYID = 1;
    eq2.EQUIPNAME = zh("102隔离开关");
    CfgEquip eq3;
    eq3.EQUIPID = 201;
    eq3.BAYID = 2;
    eq3.EQUIPNAME = zh("201断路器");
    runtime.setEquips(QVector<CfgEquip>() << eq1 << eq2 << eq3);

    RtControl c1;
    c1.CTRLSIGNALID = 801;
    c1.CTRLSIGNALNAME = zh("101遥控");
    c1.SITEID = 1;
    c1.BAYID = 1;
    c1.EQUIPID = 101;
    c1.NEEDWFCHECK = 0;
    c1.WFINVALIDYK = 1;
    runtime.setControl(c1);

    RtControl c2 = c1;
    c2.CTRLSIGNALID = 802;
    c2.CTRLSIGNALNAME = zh("102遥控");
    c2.EQUIPID = 102;
    c2.NEEDWFCHECK = 1;
    runtime.setControl(c2);

    RtControl c3 = c1;
    c3.CTRLSIGNALID = 803;
    c3.CTRLSIGNALNAME = zh("201遥控");
    c3.BAYID = 2;
    c3.EQUIPID = 201;
    runtime.setControl(c3);

    CfgSignModel mClose;
    mClose.SIGNID = 1;
    mClose.SIGNNAME = zh("禁止合闸，有人工作");
    mClose.BANOBJECT = sign_ban_object::Equip;
    mClose.BANTYPE = sign_ban_type::Close;
    CfgSignModel mLine;
    mLine.SIGNID = 2;
    mLine.SIGNNAME = zh("禁止合闸，线路有人工作");
    mLine.BANOBJECT = sign_ban_object::Equip;
    mLine.BANTYPE = sign_ban_type::Close;
    CfgSignModel mInfo;
    mInfo.SIGNID = 3;
    mInfo.SIGNNAME = zh("在此工作");
    mInfo.BANOBJECT = sign_ban_object::Equip;
    mInfo.BANTYPE = sign_ban_type::None;
    CfgSignModel mBay;
    mBay.SIGNID = 4;
    mBay.SIGNNAME = zh("本间隔检修禁止操作");
    mBay.BANOBJECT = sign_ban_object::Bay;
    mBay.BANTYPE = sign_ban_type::All;
    runtime.setSignModels(QVector<CfgSignModel>() << mClose << mLine << mInfo << mBay);

    // 1. 叠加两块禁合牌 + 一块提示牌：远方调度 IEC 104 合闸选择与直控均强制硬闭锁！
    ActiveSign s1;
    s1.ID = 1;
    s1.MODELID = 1;
    s1.EQUIPID = 101;
    s1.CREATEPERSON = zh("张三");
    ActiveSign s2;
    s2.ID = 2;
    s2.MODELID = 2;
    s2.EQUIPID = 101;
    s2.CREATEPERSON = zh("李四");
    ActiveSign s3;
    s3.ID = 3;
    s3.MODELID = 3;
    s3.EQUIPID = 101;
    s3.CREATEPERSON = zh("王五");
    runtime.setActiveSigns(QVector<ActiveSign>() << s1 << s2 << s3);

    ControlCommand dispatchClose = closeCmd(801);
    dispatchClose.source = command_source::Dispatch;
    dispatchClose.sourceChannel = 1;
    dispatchClose.sourceName = zh("地调通道");
    const HtOperationLog r1 = runtime.select(dispatchClose);
    CHECK(!r1.ok);
    CHECK(r1.OPERATIONRESULT == zh("挂牌硬闭锁"));
    CHECK(r1.OPERATIONMSG.contains(zh("2 块")));
    CHECK(r1.ORIGSTATION == zh("调度：地调通道"));
    CHECK(!runtime.directExecute(dispatchClose).ok);

    // 仅挂禁合牌时，分闸放行。
    ControlCommand dispatchTrip = dispatchClose;
    dispatchTrip.OPERTYPE = oper_type::Trip;
    CHECK(runtime.select(dispatchTrip).ok);
    CHECK(runtime.cancel(dispatchTrip).ok);

    // 摘掉第一块禁合牌，第二块仍在：远方调度合闸仍必须硬闭锁！
    runtime.setActiveSigns(QVector<ActiveSign>() << s2 << s3);
    const HtOperationLog r2 = runtime.select(dispatchClose);
    CHECK(!r2.ok && r2.OPERATIONRESULT == zh("挂牌硬闭锁")
          && r2.OPERATIONMSG.contains(zh("线路有人工作")));

    // 摘掉第二块禁合牌，仅剩提示牌：允许选择；选择之后、执行之前再次挂牌（TOCTOU）→ 执行被硬闭锁，但撤销仍允许！
    runtime.setActiveSigns(QVector<ActiveSign>() << s3);
    CHECK(runtime.select(dispatchClose).ok);
    runtime.setActiveSigns(QVector<ActiveSign>() << s1 << s3);
    const HtOperationLog rToctou = runtime.execute(dispatchClose);
    CHECK(!rToctou.ok && rToctou.OPERATIONRESULT == zh("挂牌硬闭锁"));
    CHECK(runtime.controlPhase(801) == control_phase::Selected);
    CHECK(runtime.cancel(dispatchClose).ok);

    // 2. 间隔级挂牌（BANOBJECT=Bay）：挂在 101 上，闭锁同间隔 102，不影响间隔 2 的 201。
    ActiveSign sBay;
    sBay.ID = 4;
    sBay.MODELID = 4;
    sBay.EQUIPID = 101;
    sBay.CREATEPERSON = zh("赵六");
    runtime.setActiveSigns(QVector<ActiveSign>() << sBay);
    ControlCommand cmd102 = closeCmd(802);
    cmd102.source = command_source::Dispatch;
    CHECK(!runtime.select(cmd102).ok && runtime.select(cmd102).OPERATIONRESULT == zh("挂牌硬闭锁"));
    ControlCommand cmd201 = closeCmd(803);
    cmd201.source = command_source::Dispatch;
    CHECK(runtime.select(cmd201).ok);
    CHECK(runtime.cancel(cmd201).ok);

    // 3. 未知模板从严闭锁。
    ActiveSign sUnknown;
    sUnknown.ID = 5;
    sUnknown.MODELID = 9999;
    sUnknown.EQUIPID = 201;
    runtime.setActiveSigns(QVector<ActiveSign>() << sUnknown);
    CHECK(!runtime.select(cmd201).ok && runtime.select(cmd201).OPERATIONRESULT == zh("挂牌硬闭锁"));

    // 4. 间隔五防闭锁遥信（CFGBAY.BAYWFLOCKYXID=301）：ISWFEXIST=1, WFLOCK=1 时生效。
    runtime.setActiveSigns(QVector<ActiveSign>());
    sys.ISWFEXIST = 1;
    sys.WFLOCK = 1;
    runtime.setSysInfo(sys);
    RtDigital lockYx;
    lockYx.YXSIGNALID = 301;
    lockYx.REALVALUE = yx_value::Close;  // 间隔闭锁生效
    lockYx.CURRENTTIMETAG = 1000;
    runtime.setDigital(lockYx);
    const HtOperationLog rBayLock = runtime.select(cmd102);
    CHECK(!rBayLock.ok && rBayLock.OPERATIONRESULT == zh("间隔五防闭锁"));

    // 品质无效：按状态不明拒绝。
    lockYx.REALVALUE = yx_value::Open;
    lockYx.STATUS = quality::Invalid;
    runtime.setDigital(lockYx);
    CHECK(!runtime.select(cmd102).ok && runtime.select(cmd102).OPERATIONRESULT == zh("间隔五防闭锁"));

    // 闭锁信号恢复 0 且品质正常：放行。
    lockYx.STATUS = 0;
    runtime.setDigital(lockYx);
    CHECK(runtime.select(cmd102).ok);
    CHECK(runtime.cancel(cmd102).ok);
}

// SEAM-01 回归：
//   1. ARPSET 经 EQUIPID/UNITID/BAYID 解析所属 BAYID/SITEID 并纳入 BAYWFLOCKYXID 与挂牌硬闭锁校验；
//   2. ScadaRuntime::wfVerdict() 支持服务端五防独立复核回调，不再盲信伪造的 wfResult==1（或 WFINVALIDYK 下的 Unavailable），
//      同时严格拒绝未携带有效 wfResult（Unchecked/非法值）的控制命令。
void testSeam01ServerWfAndArpSetBayLock()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setNowMs(2000);
    SysInfo sys = openGate();
    sys.ISWFEXIST = 1;
    sys.WFTYPE = 1;
    sys.WFLOCK = 1;
    runtime.setSysInfo(sys);

    CfgBay bay1;
    bay1.BAYID = 11;
    bay1.SITEID = 1;
    bay1.BAYNAME = zh("110kV保护间隔");
    bay1.BAYWFLOCKYXID = 401;
    runtime.setBays(QVector<CfgBay>() << bay1);

    RtUnit unit1;
    unit1.UNITID = 501;
    unit1.UNITMODELID = 1;
    unit1.SITEID = 1;
    unit1.BAYID = 11;
    runtime.setUnits(QVector<RtUnit>() << unit1);

    CfgEquip eq1;
    eq1.EQUIPID = 601;
    eq1.BAYID = 11;
    runtime.setEquips(QVector<CfgEquip>() << eq1);

    // 仅关联 UNITID（BAYID=0, SITEID=0, EQUIPID=0）的 ARPSET：必须经 RTUNITINFO 解析出 BAYID=11, SITEID=1。
    ArpSet spByUnit;
    spByUnit.YSSIGNALID = 7101;
    spByUnit.YSSIGNALNAME = zh("保护定值区切换点");
    spByUnit.UNITID = 501;
    runtime.setSetpoint(spByUnit);

    RtDigital lockYx;
    lockYx.YXSIGNALID = 401;
    lockYx.REALVALUE = yx_value::Close;  // 间隔五防闭锁置 1
    lockYx.CURRENTTIMETAG = 2000;
    runtime.setDigital(lockYx);

    ControlCommand spCmd;
    spCmd.CTRLSIGNALID = 7101;
    spCmd.targetKind = control_target::ArpSet;
    spCmd.CONTROLTYPE = control_type::SetpointScaled;
    spCmd.OPERTYPE = oper_type::Close;
    spCmd.hasOperValue = true;
    spCmd.OPERVALUE = 2;
    spCmd.operatorChecked = true;
    spCmd.supervisorChecked = true;
    spCmd.conditionPassed = true;
    const HtOperationLog spBayBlocked = runtime.select(spCmd);
    CHECK(!spBayBlocked.ok && spBayBlocked.OPERATIONRESULT == zh("间隔五防闭锁"));

    // 间隔五防闭锁信号品质无效时亦拒绝 ARPSET。
    lockYx.REALVALUE = yx_value::Open;
    lockYx.STATUS = quality::Invalid;
    runtime.setDigital(lockYx);
    CHECK(!runtime.select(spCmd).ok && runtime.select(spCmd).OPERATIONRESULT == zh("间隔五防闭锁"));

    // 解除间隔闭锁，但在同间隔设备 601 上挂间隔级牌 -> 无 EQUIPID 的 ARPSET 亦被挂牌硬闭锁。
    lockYx.STATUS = 0;
    runtime.setDigital(lockYx);
    CfgSignModel bayModel;
    bayModel.SIGNID = 11;
    bayModel.SIGNNAME = zh("本间隔检修禁止操作");
    bayModel.BANOBJECT = sign_ban_object::Bay;
    bayModel.BANTYPE = sign_ban_type::All;
    ActiveSign baySign;
    baySign.ID = 11;
    baySign.MODELID = 11;
    baySign.EQUIPID = 601;
    baySign.SIGNONLINE = 1;
    runtime.setSignModels(QVector<CfgSignModel>() << bayModel);
    runtime.setActiveSigns(QVector<ActiveSign>() << baySign);
    CHECK(!runtime.select(spCmd).ok && runtime.select(spCmd).OPERATIONRESULT == zh("挂牌硬闭锁"));

    // 摘牌后 ARPSET 正常放行。
    runtime.setActiveSigns(QVector<ActiveSign>());
    CHECK(runtime.select(spCmd).ok);
    CHECK(runtime.cancel(spCmd).ok);

    // 2. 服务端五防复核回调：挂载后绝不盲信客户端伪造的 wfResult == Passed。
    RtControl ctrl;
    ctrl.CTRLSIGNALID = 7201;
    ctrl.CTRLSIGNALNAME = zh("隔离刀闸遥控");
    ctrl.SITEID = 1;
    ctrl.BAYID = 11;
    ctrl.EQUIPID = 601;
    ctrl.NEEDWFCHECK = 1;
    ctrl.WFINVALIDYK = 1;
    ctrl.YKALLOWSTOP = 1;
    runtime.setControl(ctrl);

    bool serverAllows = false;
    runtime.setWfVerifier([&](const RtControl&, const ControlCommand&) {
        WfVerifyResult r;
        r.active = true;
        if (serverAllows) {
            r.wfResult = wf_result::Passed;
        } else {
            r.wfResult = wf_result::Rejected;
            r.wfRuleId = 77;
            r.wfHint = zh("接地刀闸未拉开");
        }
        return r;
    });

    // 2a. 客户端伪造 wfResult=Passed，服务端独立复算不通过 -> 强制拦截！
    ControlCommand forged = closeCmd(7201);
    forged.wfResult = wf_result::Passed;
    const HtOperationLog forgedRes = runtime.select(forged);
    CHECK(!forgedRes.ok && forgedRes.OPERATIONRESULT == zh("五防不通过")
          && forgedRes.OPERATIONMSG == zh("违反五防规则 77：接地刀闸未拉开"));

    // 2b. 客户端伪造 wfResult=Unavailable 试图利用 WFINVALIDYK=1 旁路，服务端复算不通过 -> 同样拦截！
    ControlCommand forgedUnavail = forged;
    forgedUnavail.wfResult = wf_result::Unavailable;
    CHECK(!runtime.select(forgedUnavail).ok
          && runtime.select(forgedUnavail).OPERATIONRESULT == zh("五防不通过"));

    // 2c. 即使服务端规则已满足，未携带有效 wfResult（Unchecked）的控制命令仍严格拒绝！
    serverAllows = true;
    ControlCommand unchecked = closeCmd(7201);
    unchecked.wfResult = wf_result::Unchecked;
    CHECK(!runtime.select(unchecked).ok && runtime.select(unchecked).OPERATIONRESULT == zh("未经五防"));

    // 2d. 前端通过且服务端独立复核亦通过 -> 放行！
    CHECK(runtime.select(forged).ok);
    CHECK(runtime.cancel(forged).ok);

    // 2e. 急停（oper_type::Stop）豁免五防规则校验（仍受 YKALLOWSTOP / 挂牌 / 间隔闭锁约束），
    //     避免调试端或站控层在 ISWFEXIST=1, WFLOCK=1, NEEDWFCHECK=1 下因 wfResult=0 无法急停。
    ControlCommand stopCmd = closeCmd(7201);
    stopCmd.OPERTYPE = oper_type::Stop;
    stopCmd.wfResult = wf_result::Unchecked;
    serverAllows = false;
    CHECK(runtime.select(stopCmd).ok);
    CHECK(runtime.cancel(stopCmd).ok);
}

// SCADA-01：LINKCTRLID 自动反查关联位置遥信、品质有效性校验、操作人/监护人同名拦截与条件失败原因透传。
void testScada01LinkedDigitalAndChecks()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    SysInfo sys = openGate();
    sys.YKOPERCHECK = 1;
    sys.YKMON = 1;
    sys.YTYKOPERPERSONCHECK = 1;
    sys.YTYKMONPERSONCHECK = 1;
    sys.FORCEOPENORCLOSECHECK = 1;
    runtime.setSysInfo(sys);
    runtime.setNowMs(1000);

    RtControl ctrl;
    ctrl.CTRLSIGNALID = 8101;
    ctrl.CTRLSIGNALNAME = zh("110kV断路器遥控");
    ctrl.CONTROLTYPE = control_type::DoublePoint;
    ctrl.NEEDCHECKSTATE = 1;
    runtime.setControl(ctrl);

    // 多个遥信关联同一 LINKCTRLID 时取最小 YXSIGNALID，且随 reconfigureDigital / removeDigital 同步维护。
    RtDigital yxHi;
    yxHi.YXSIGNALID = 8202;
    yxHi.YXSIGNALNAME = zh("辅助位置2");
    yxHi.LINKCTRLID = 8101;
    runtime.setDigital(yxHi);
    CHECK(runtime.linkedDigitalId(8101) == 8202);

    RtDigital yxLo;
    yxLo.YXSIGNALID = 8201;
    yxLo.YXSIGNALNAME = zh("主位置1");
    yxLo.LINKCTRLID = 8101;
    runtime.setDigital(yxLo);
    CHECK(runtime.linkedDigitalId(8101) == 8201);

    // 未收到任何位置遥信样本前：不填 command.hasDigital 时必须拒收「缺少位置遥信」。
    ControlCommand cmd = closeCmd(8101);
    cmd.OPERATORNAME = zh("值班甲");
    cmd.SUPERVISORNAME = zh("值班乙");
    HtOperationLog noSample = runtime.select(cmd);
    CHECK(!noSample.ok && noSample.OPERATIONRESULT == zh("缺少位置遥信"));

    // 位置遥信品质无效（Invalid / Blocked）必须拒收「位置遥信品质无效」。
    DigitalSample invalidSample;
    invalidSample.hasValue = true;
    invalidSample.REALVALUE = yx_value::Open;
    invalidSample.hasStatus = true;
    invalidSample.STATUS = quality::Invalid;
    invalidSample.timeMs = 1100;
    runtime.applyDigital(8201, invalidSample);
    HtOperationLog badQuality = runtime.select(cmd);
    CHECK(!badQuality.ok && badQuality.OPERATIONRESULT == zh("位置遥信品质无效"));

    // 人工置数（Substituted）品质允许参与位置核验：合位再合拒「状态不需操作」，分位合放行。
    DigitalSample subClose;
    subClose.hasValue = true;
    subClose.REALVALUE = yx_value::Close;
    subClose.hasStatus = true;
    subClose.STATUS = quality::Substituted;
    subClose.timeMs = 1200;
    runtime.applyDigital(8201, subClose);
    HtOperationLog alreadyClosed = runtime.select(cmd);
    CHECK(!alreadyClosed.ok && alreadyClosed.OPERATIONRESULT == zh("状态不需操作"));

    // FORCEOPENORCLOSECHECK=1 时 force 可强制旁路；置 0 后 force 不可旁路。
    ControlCommand forced = cmd;
    forced.force = true;
    CHECK(runtime.select(forced).ok);
    CHECK(runtime.cancel(forced).ok);
    sys.FORCEOPENORCLOSECHECK = 0;
    runtime.setSysInfo(sys);
    CHECK(!runtime.select(forced).ok && runtime.select(forced).OPERATIONRESULT == zh("状态不需操作"));
    sys.FORCEOPENORCLOSECHECK = 1;
    runtime.setSysInfo(sys);

    // 切到分位（有效品质）：自动反查 LINKCTRLID 放行。
    DigitalSample openGood;
    openGood.hasValue = true;
    openGood.REALVALUE = yx_value::Open;
    openGood.hasStatus = true;
    openGood.STATUS = 0;
    openGood.timeMs = 1300;
    runtime.applyDigital(8201, openGood);
    CHECK(runtime.select(cmd).ok);
    CHECK(runtime.cancel(cmd).ok);

    // reconfigureDigital 改绑 LINKCTRLID 与 removeDigital 清除反查索引。
    yxLo.LINKCTRLID = 0;
    runtime.reconfigureDigital(yxLo);
    CHECK(runtime.linkedDigitalId(8101) == 8202);
    runtime.removeDigital(8202);
    CHECK(runtime.linkedDigitalId(8101) == 0);

    // 操作人与监护人同名：即使 supervisorChecked 置 true 也必须拦截并写明原因。
    ControlCommand samePerson = cmd;
    samePerson.hasDigital = true;
    samePerson.REALVALUE = yx_value::Open;
    samePerson.OPERATORNAME = zh("值班甲");
    samePerson.SUPERVISORNAME = zh("值班甲");
    HtOperationLog samePersonRes = runtime.select(samePerson);
    CHECK(!samePersonRes.ok && samePersonRes.OPERATIONRESULT == zh("未经监护人确认")
          && samePersonRes.OPERATIONMSG == zh("监护人不能与操作人相同"));

    // CONDITIONEXPID 失败原因透传到 OPERATIONMSG。
    ctrl.CONDITIONEXPID = 501;
    ctrl.NEEDCHECKSTATE = 0;
    runtime.setControl(ctrl);
    ControlCommand condFail = cmd;
    condFail.conditionPassed = false;
    condFail.conditionDetail = zh("母线刀闸未合");
    HtOperationLog condRes = runtime.select(condFail);
    CHECK(!condRes.ok && condRes.OPERATIONRESULT == zh("条件不满足")
          && condRes.OPERATIONMSG == zh("母线刀闸未合"));
}

void testPhase3RuntimeRegressions()
{
    using namespace arp::scada;
    ScadaRuntime runtime;
    runtime.setSysInfo(openGate());
    runtime.setNowMs(1000);

    // 1. SCADA-03：迟到历史 SOE 仅写 HTSOELOG，严禁倒推覆盖更新时标的当前 REALVALUE 或造假反向 COS。
    RtDigital yx;
    yx.YXSIGNALID = 9101;
    yx.YXSIGNALNAME = zh("历史SOE测试遥信");
    yx.KEEPFROMOPENTOOTHER = 1;  // 1s 防抖
    runtime.setDigital(yx);

    DigitalSample initOpen;
    initOpen.hasValue = true;
    initOpen.REALVALUE = yx_value::Open;
    initOpen.hasStatus = true;
    initOpen.STATUS = 0;
    initOpen.timeMs = 1000;
    runtime.applyDigital(9101, initOpen);

    // 防抖变位 0 -> 1：在 t=2000 触发，t=3000 poll() 到期时必须上报 updatedDigitals 以便回写 RTDB。
    DigitalSample toClose;
    toClose.hasValue = true;
    toClose.REALVALUE = yx_value::Close;
    toClose.hasStatus = true;
    toClose.STATUS = 0;
    toClose.timeMs = 2000;
    DigitalUpdateResult debouncing = runtime.applyDigital(9101, toClose);
    CHECK(debouncing.cos.isEmpty());
    CHECK(runtime.digital(9101).REALVALUE == yx_value::Open);

    runtime.setNowMs(3000);
    ScadaEvents polledYx = runtime.poll();
    CHECK(polledYx.cos.size() == 1 && polledYx.cos.at(0).NEWVALUE == yx_value::Close);
    CHECK(polledYx.updatedDigitals.contains(9101));
    CHECK(runtime.digital(9101).REALVALUE == yx_value::Close);
    CHECK(runtime.digital(9101).CURRENTTIMETAG == 2000);

    // 迟到的历史 SOE（timeMs = 1500 < CURRENTTIMETAG = 2000，值为 Open）：只产 SOE，不改现值、不产假 COS。
    DigitalSample lateSoe;
    lateSoe.hasValue = true;
    lateSoe.REALVALUE = yx_value::Open;
    lateSoe.hasStatus = true;
    lateSoe.STATUS = 0;
    lateSoe.timeMs = 1500;
    lateSoe.soe = true;
    DigitalUpdateResult lateRes = runtime.applyDigital(9101, lateSoe);
    CHECK(lateRes.soe.size() == 1 && lateRes.soe.at(0).STARTTIME == 1500
          && lateRes.soe.at(0).VALUETYPE == yx_value::Open);
    CHECK(lateRes.cos.isEmpty());
    CHECK(runtime.digital(9101).REALVALUE == yx_value::Close);
    CHECK(runtime.digital(9101).CURRENTTIMETAG == 2000);

    // 2. SCADA-04：abortSession 无条件释放 Selected 与 Executing 会话。
    RtControl ctrl;
    ctrl.CTRLSIGNALID = 9201;
    ctrl.CONTROLTYPE = control_type::DoublePoint;
    runtime.setControl(ctrl);
    ControlCommand selCmd = closeCmd(9201);
    CHECK(runtime.select(selCmd).ok);
    CHECK(runtime.controlPhase(9201) == control_phase::Selected);
    CHECK(runtime.abortSession(control_target::Control, 9201));
    CHECK(runtime.controlPhase(9201) == control_phase::Idle);
    // 释放后立即可重新 select，不锁死 15s。
    CHECK(runtime.select(selCmd).ok);
    CHECK(runtime.execute(selCmd).ok);
    CHECK(runtime.controlPhase(9201) == control_phase::Executing);
    CHECK(runtime.abortSession(9201));
    CHECK(runtime.controlPhase(9201) == control_phase::Idle);

    // 3. SCADA-05：(a) 品质位保留、(b) 坏/检修品质恢复跳过死区重判越限、(c) 恢复日志保留真实峰值、(d) 关告警复位 BREAKLIMIT。
    RtAnalog yc;
    yc.YCSIGNALID = 9301;
    yc.YCSIGNALNAME = zh("越限峰值遥测");
    yc.ALARMAVAILBLE = analog_alarm_mask::Top | analog_alarm_mask::Bottom;
    yc.ALARMTOP = 100.0;
    yc.ALARMTOPDEATH = 2.0;
    yc.ALARMBOTTOM = 10.0;
    yc.ALARMBOTTOMDEATH = 1.0;
    yc.SENSITY = 5.0;
    yc.YCMAXVALUE = 500.0;
    runtime.setAnalog(yc);

    // (a) 带 Test 品质输入超量程与 NaN：叠加 Overflow / Invalid 而不擦除已有 Test 位。
    AnalogSample s;
    s.hasValue = true;
    s.hasStatus = true;
    s.STATUS = quality::Test;
    s.REALVALUE = 600.0;
    s.timeMs = 3100;
    runtime.applyAnalog(9301, s);
    CHECK((runtime.analog(9301).STATUS & (quality::Test | quality::Overflow))
          == (quality::Test | quality::Overflow));

    s.STATUS = quality::Substituted;
    s.REALVALUE = std::numeric_limits<double>::quiet_NaN();
    s.timeMs = 3200;
    runtime.applyAnalog(9301, s);
    CHECK((runtime.analog(9301).STATUS & (quality::Substituted | quality::Invalid))
          == (quality::Substituted | quality::Invalid));

    // (b) 检修态（Test）下值为 105.0（> ALARMTOP 100.0，因 Test 抑制越限），随后品质恢复 Good 且值为 105.2
    // （变化 0.2 < SENSITY 5.0）：必须跳过死区早退立即补报越上限！
    s.STATUS = quality::Test;
    s.REALVALUE = 105.0;
    s.timeMs = 3300;
    AnalogUpdateResult inTest = runtime.applyAnalog(9301, s);
    CHECK(inTest.limits.isEmpty());
    CHECK(runtime.analog(9301).BREAKLIMIT == break_limit::Normal);

    s.STATUS = 0;
    s.REALVALUE = 105.2;
    s.timeMs = 3400;
    AnalogUpdateResult recoveredQual = runtime.applyAnalog(9301, s);
    CHECK(recoveredQual.limits.size() == 1
          && recoveredQual.limits.at(0).BREAKLIMITTYPE == break_limit::Top
          && recoveredQual.limits.at(0).RECOVERD == 0);
    CHECK(runtime.analog(9301).BREAKLIMIT == break_limit::Top);

    // (c) 越限期间冲高到 128.5，回落到 90.0 恢复：恢复日志 BREAKVALUE 必须保留峰值 128.5，RECOVERVALUE 为 90.0。
    s.REALVALUE = 128.5;
    s.timeMs = 3500;
    runtime.applyAnalog(9301, s);
    s.REALVALUE = 99.0;  // 仍在回差死区内
    s.timeMs = 3600;
    runtime.applyAnalog(9301, s);
    s.REALVALUE = 90.0;  // 恢复正常
    s.timeMs = 3700;
    AnalogUpdateResult recLog = runtime.applyAnalog(9301, s);
    CHECK(recLog.limits.size() == 1 && recLog.limits.at(0).RECOVERD == 1);
    CHECK(std::fabs(recLog.limits.at(0).BREAKVALUE - 128.5) < 1e-6);
    CHECK(std::fabs(recLog.limits.at(0).RECOVERVALUE - 90.0) < 1e-6);

    // 越下限期间探底到 1.5，回升到 20.0 恢复：恢复日志 BREAKVALUE 必须保留谷值 1.5。
    s.REALVALUE = 8.0;
    s.timeMs = 3800;
    runtime.applyAnalog(9301, s);
    s.REALVALUE = 1.5;
    s.timeMs = 3900;
    runtime.applyAnalog(9301, s);
    s.REALVALUE = 20.0;
    s.timeMs = 4000;
    AnalogUpdateResult recLow = runtime.applyAnalog(9301, s);
    CHECK(recLow.limits.size() == 1 && recLow.limits.at(0).RECOVERD == 1);
    CHECK(std::fabs(recLow.limits.at(0).BREAKVALUE - 1.5) < 1e-6);
    CHECK(std::fabs(recLow.limits.at(0).RECOVERVALUE - 20.0) < 1e-6);

    // (d) 再次进入越上限后，通过 reconfigureAnalog 在线关闭 ALARMAVAILBLE = 0：BREAKLIMIT 立即复位 Normal。
    s.REALVALUE = 115.0;
    s.timeMs = 4100;
    runtime.applyAnalog(9301, s);
    CHECK(runtime.analog(9301).BREAKLIMIT == break_limit::Top);
    RtAnalog disabled = yc;
    disabled.ALARMAVAILBLE = 0;
    disabled.ALARMDELAYTIMER = 10;
    runtime.reconfigureAnalog(disabled);
    CHECK(runtime.analog(9301).BREAKLIMIT == break_limit::Normal);
    ScadaEvents disEvents = runtime.poll();
    CHECK(disEvents.updatedAnalogs.contains(9301));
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
    testSafetySignAndBayLock();
    testSeam01ServerWfAndArpSetBayLock();
    testScada01LinkedDigitalAndChecks();
    testPhase3RuntimeRegressions();
    if (g_fails != 0) {
        std::fprintf(stderr, "failures=%d\n", g_fails);
        return 1;
    }
    std::printf("ok\n");
    return 0;
}
