#include "scada_config_source.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_snapshot.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include "arp/db/database.h"

#include <QSet>

namespace arp {
namespace scada {
namespace {

// 限值与死区列。库里为 NULL 时按 0 处理，即不设限，与导出里「未置」的含义一致。
double limitValue(const config::ConfigRow<arp::RTANALOG> &source,
                  const char *column,
                  double value)
{
    return source.isNull(QString::fromLatin1(column)) ? 0.0 : value;
}

// 只映射运行库用到的列。其余列保留在 arp_config 里，需要时再加。
RtAnalog toAnalog(const config::ConfigRow<arp::RTANALOG> &source)
{
    const arp::RTANALOG &m = source.row;
    RtAnalog out;
    out.YCSIGNALID = m.YCSIGNALID;
    out.YCSIGNALNAME = m.YCSIGNALNAME;
    out.SITEID = m.SITEID;
    out.BAYID = m.BAYID;
    out.EQUIPID = m.EQUIPID;
    out.PROPERTY = m.PROPERTY;
    out.SIGNALGRADE = m.SIGNALGRADE;
    out.TYPE = m.TYPE;
    out.NODEALIAID = m.NODEALIAID;
    out.UNITID = m.UNITID;
    out.UNITMODELID = m.UNITMODELID;
    out.POINTID = m.POINTID;
    out.ALARMTOP = limitValue(source, "ALARMTOP", m.ALARMTOP);
    out.ALARMTOPDEATH = limitValue(source, "ALARMTOPDEATH", m.ALARMTOPDEATH);
    out.ALARMBOTTOM = limitValue(source, "ALARMBOTTOM", m.ALARMBOTTOM);
    out.ALARMBOTTOMDEATH = limitValue(source, "ALARMBOTTOMDEATH", m.ALARMBOTTOMDEATH);
    out.ALARMHITOP = limitValue(source, "ALARMHITOP", m.ALARMHITOP);
    out.ALARMHITOPDEATH = limitValue(source, "ALARMHITOPDEATH", m.ALARMHITOPDEATH);
    out.ALARMLOWBOTTOM = limitValue(source, "ALARMLOWBOTTOM", m.ALARMLOWBOTTOM);
    out.ALARMLOWBOTTOMDEATH = limitValue(source, "ALARMLOWBOTTOMDEATH", m.ALARMLOWBOTTOMDEATH);
    out.ALARMCHANGEVALUE = limitValue(source, "ALARMCHANGEVALUE", m.ALARMCHANGEVALUE);
    out.ALARMGRADE = m.ALARMGRADE;
    out.ALARMAVAILBLE = m.ALARMAVAILBLE;
    out.ALARMPICID = m.ALARMPICID;
    out.ALARMFLASHFLAG = m.ALARMFLASHFLAG;
    out.PTORCT = m.PTORCT;
    out.TIMESPARA = m.TIMESPARA;
    out.ADDPARA = m.ADDPARA;
    out.SENSITY = m.SENSITY;
    out.CALCID = m.CALCID;
    out.STOREMODE = m.STOREMODE;
    out.STOREPERIOD = m.STOREPERIOD;
    out.SEQINNODE = m.SEQINNODE;
    out.REALVALUE = m.REALVALUE;
    out.STATUS = m.STATUS;
    out.BREAKLIMIT = m.BREAKLIMIT;
    out.SCALE = m.SCALE;
    out.SCOPE = m.SCOPE;
    out.ALARMDELAYTIMER = m.ALARMDELAYTIMER;
    out.CHANGELESSONFLAG = m.CHANGELESSONFLAG;
    out.MMSVARNAME = m.MMSVARNAME;
    out.UNITLOGICID = m.UNITLOGICID;
    out.CPUADR = m.CPUADR;
    return out;
}

RtDigital toDigital(const config::ConfigRow<arp::RTDIGITAL> &source)
{
    const arp::RTDIGITAL &m = source.row;
    RtDigital out;
    out.YXSIGNALID = m.YXSIGNALID;
    out.YXSIGNALNAME = m.YXSIGNALNAME;
    out.SITEID = m.SITEID;
    out.BAYID = m.BAYID;
    out.EQUIPID = m.EQUIPID;
    out.PROPERTY = m.PROPERTY;
    out.TYPE = m.TYPE;
    out.NODEALIAID = m.NODEALIAID;
    out.UNITID = m.UNITID;
    out.UNITMODELID = m.UNITMODELID;
    out.POINTTYPE = m.POINTTYPE;
    out.POINTID = m.POINTID;
    out.CLOSEPOINTID = m.CLOSEPOINTID;
    out.OPENPOINTID = m.OPENPOINTID;
    out.CTRLBYTE = m.CTRLBYTE;
    out.ALARMFLAGOPEN = m.ALARMFLAGOPEN;
    out.ALARMFLAGCLOSE = m.ALARMFLAGCLOSE;
    out.ALARMOPENPICID = m.ALARMOPENPICID;
    out.ALARMCLOSEPICID = m.ALARMCLOSEPICID;
    out.ALARMOPENMSG = m.ALARMOPENMSG;
    out.ALARMCLOSEMSG = m.ALARMCLOSEMSG;
    out.CALCID = m.CALCID;
    out.SEQINNODE = m.SEQINNODE;
    out.VALUEOLD = m.VALUEOLD;
    out.REALVALUE = m.REALVALUE;
    out.STATUS = m.STATUS;
    out.ALWAYSONOFF = m.ALWAYSONOFF;
    out.OPENALWAYSONOFF = m.OPENALWAYSONOFF;
    out.CLOSEALWAYSONOFF = m.CLOSEALWAYSONOFF;
    out.FILTERCOS = m.FILTERCOS;
    out.FILTERSOE = m.FILTERSOE;
    out.REALARMFLAG = m.REALARMFLAG;
    out.ALARMSIGNALTYPE = m.ALARMSIGNALTYPE;
    out.ALARMDELAYTIMER = m.ALARMDELAYTIMER;
    out.DELAYALARMONFLAG = m.DELAYALARMONFLAG;
    out.FILTERALARMONFLAG = m.FILTERALARMONFLAG;
    out.MMSVARNAME = m.MMSVARNAME;
    out.UNITLOGICID = m.UNITLOGICID;
    out.CPUADR = m.CPUADR;
    return out;
}

RtControl toControl(const config::ConfigRow<arp::RTCONTROL> &source)
{
    const arp::RTCONTROL &m = source.row;
    RtControl out;
    out.CTRLSIGNALID = m.CTRLSIGNALID;
    out.CTRLSIGNALNAME = m.CTRLSIGNALNAME;
    out.SITEID = m.SITEID;
    out.BAYID = m.BAYID;
    out.EQUIPID = m.EQUIPID;
    out.NODEALIAID = m.NODEALIAID;
    out.UNITID = m.UNITID;
    out.UNITMODELID = m.UNITMODELID;
    out.CLOSEPOINTID = m.CLOSEPOINTID;
    out.TRIPPOINTID = m.TRIPPOINTID;
    out.STOPPOINTID = m.STOPPOINTID;
    out.CONTROLTYPE = m.CONTROLTYPE;
    out.OPERTYPE = m.OPERTYPE;
    out.NEEDCHECKSTATE = m.NEEDCHECKSTATE;
    out.NEEDWFCHECK = m.NEEDWFCHECK;
    out.YKALLOWSTOP = m.YKALLOWSTOP;
    out.WFINVALIDYK = m.WFINVALIDYK;
    out.CHANNELTYPE = m.CHANNELTYPE;
    out.UNITLOGICID = m.UNITLOGICID;
    return out;
}

// 系统参数：取是否有五防 ISWFEXIST、五防闭锁 WFLOCK、远方/就地闭锁 REMOTELOCALLOCK 与位置信号
// REMOTELOCALYXID（第一行，空值按 0：没有、退出、没配），其余列仍用运行库的缺省值
// （OPERTIMEOUT 15 秒、操作人与监护人按人机已核对）。
SysInfo sysInfoOf(const config::ConfigSnapshot &snapshot)
{
    SysInfo info;
    if (!snapshot.sysInfo.isEmpty()) {
        const auto &sys = snapshot.sysInfo.first();
        if (!sys.isNull(QStringLiteral("ISWFEXIST"))) {
            info.ISWFEXIST = sys.row.ISWFEXIST;
        }
        if (!sys.isNull(QStringLiteral("WFLOCK"))) {
            info.WFLOCK = sys.row.WFLOCK;
        }
        if (!sys.isNull(QStringLiteral("REMOTELOCALLOCK"))) {
            info.REMOTELOCALLOCK = sys.row.REMOTELOCALLOCK;
        }
        if (!sys.isNull(QStringLiteral("REMOTELOCALYXID"))) {
            info.REMOTELOCALYXID = sys.row.REMOTELOCALYXID;
        }
    }
    return info;
}

bool loadSnapshot(arp::db::Database *db, config::ConfigSnapshot *snapshot, QString *error)
{
    const config::ConfigLoader loader;
    return loader.load(*db, snapshot, error);
}

}  // namespace

QStringList ScadaConfigSource::tables()
{
    // 五防规则只用来给拒绝记录取提示文字（WfRuleHint）。
    return QStringList() << QStringLiteral("RTANALOG") << QStringLiteral("RTDIGITAL")
                         << QStringLiteral("RTCONTROL") << QStringLiteral("SYSINFOTABLE")
                         << QStringLiteral("CFGWFRULE") << QStringLiteral("CFGWFRULEWARNINGTYPE");
}

bool ScadaConfigSource::load(arp::db::Database *db, ScadaRuntime *runtime, QString *error)
{
    if (db == nullptr || runtime == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("装载配置的参数为空");
        }
        return false;
    }
    config::ConfigSnapshot snapshot;
    if (!loadSnapshot(db, &snapshot, error)) {
        return false;
    }
    for (const auto &analog : snapshot.analogs) {
        runtime->setAnalog(toAnalog(analog));
    }
    for (const auto &digital : snapshot.digitals) {
        runtime->setDigital(toDigital(digital));
    }
    for (const auto &control : snapshot.controls) {
        runtime->setControl(toControl(control));
    }
    runtime->setSysInfo(sysInfoOf(snapshot));
    return true;
}

bool ScadaConfigSource::reload(arp::db::Database *db, ScadaRuntime *runtime,
                               ScadaReloadReport *report, QString *error)
{
    if (db == nullptr || runtime == nullptr || report == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("重装配置的参数为空");
        }
        return false;
    }
    config::ConfigSnapshot snapshot;
    if (!loadSnapshot(db, &snapshot, error)) {
        return false;
    }
    *report = ScadaReloadReport();
    QSet<qint64> analogs;
    for (const auto &analog : snapshot.analogs) {
        const RtAnalog row = toAnalog(analog);
        if (!runtime->hasAnalog(row.YCSIGNALID)) {
            report->addedAnalogs.append(row.YCSIGNALID);
        }
        runtime->reconfigureAnalog(row);
        analogs.insert(row.YCSIGNALID);
    }
    QSet<qint64> digitals;
    for (const auto &digital : snapshot.digitals) {
        const RtDigital row = toDigital(digital);
        if (!runtime->hasDigital(row.YXSIGNALID)) {
            report->addedDigitals.append(row.YXSIGNALID);
        }
        runtime->reconfigureDigital(row);
        digitals.insert(row.YXSIGNALID);
    }
    QSet<qint64> controls;
    for (const auto &control : snapshot.controls) {
        const RtControl row = toControl(control);
        runtime->reconfigureControl(row);
        controls.insert(row.CTRLSIGNALID);
    }
    for (const qint64 id : runtime->analogIds()) {
        if (!analogs.contains(id)) {
            runtime->removeAnalog(id);
            report->removedAnalogs += 1;
        }
    }
    for (const qint64 id : runtime->digitalIds()) {
        if (!digitals.contains(id)) {
            runtime->removeDigital(id);
            report->removedDigitals += 1;
        }
    }
    for (const qint64 id : runtime->controlIds()) {
        if (!controls.contains(id)) {
            runtime->removeControl(id);
            report->removedControls += 1;
        }
    }
    runtime->setSysInfo(sysInfoOf(snapshot));
    return true;
}

}  // namespace scada
}  // namespace arp
