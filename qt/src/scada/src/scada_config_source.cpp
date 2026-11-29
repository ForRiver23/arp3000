#include "scada_config_source.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_row.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"
#include "arp/wf/sign_store.h"

#include "arp/db/database.h"

#include <QSet>
#include <QVector>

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
SysInfo sysInfoOf(const QList<config::ConfigRow<arp::SYSINFOTABLE>> &rows)
{
    SysInfo info;
    if (!rows.isEmpty()) {
        const auto &sys = rows.first();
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

CfgBay toBay(const config::ConfigRow<arp::CFGBAY> &source)
{
    CfgBay out;
    out.BAYID = source.row.BAYID;
    out.SITEID = source.row.SITEID;
    out.BAYNAME = source.row.BAYNAME;
    out.BAYWFLOCKYXID = source.isNull(QStringLiteral("BAYWFLOCKYXID")) ? -1
                                                                       : source.row.BAYWFLOCKYXID;
    return out;
}

CfgEquip toEquip(const config::ConfigRow<arp::CFGEQUIP> &source)
{
    CfgEquip out;
    out.EQUIPID = source.row.EQUIPID;
    out.BAYID = source.row.BAYID;
    out.EQUIPNAME = source.row.EQUIPNAME;
    return out;
}

QVector<CfgSignModel> toSignModels(const QList<arp::CFGSIGNMODEL> &rows)
{
    QVector<CfgSignModel> out;
    out.reserve(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        const arp::CFGSIGNMODEL &m = rows.at(i);
        CfgSignModel row;
        row.SIGNID = m.SIGNID;
        row.SIGNNAME = m.SIGNNAME;
        row.BANOBJECT = m.BANOBJECT;
        row.BANTYPE = m.BANTYPE;
        out.append(row);
    }
    return out;
}

QVector<ActiveSign> toActiveSigns(const QList<arp::HISSIGNDATA> &rows)
{
    QVector<ActiveSign> out;
    out.reserve(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        const arp::HISSIGNDATA &s = rows.at(i);
        ActiveSign row;
        row.ID = s.ID;
        row.MODELID = s.MODELID;
        row.EQUIPID = s.EQUIPID;
        row.CREATEPERSON = s.CREATEPERSON;
        row.SIGNONLINE = s.SIGNONLINE;
        out.append(row);
    }
    return out;
}

bool loadSignData(arp::db::Database *db, QVector<CfgSignModel> *modelsOut,
                  QVector<ActiveSign> *signsOut, QString *error)
{
    QList<arp::CFGSIGNMODEL> models;
    QList<arp::HISSIGNDATA> signs;
    if (!wf::SignStore::loadModels(*db, &models, error)
        || !wf::SignStore::loadActiveSigns(*db, &signs, error)) {
        return false;
    }
    *modelsOut = toSignModels(models);
    *signsOut = toActiveSigns(signs);
    return true;
}

}  // namespace

QStringList ScadaConfigSource::tables()
{
    // 五防规则给拒绝记录取提示文字；CFGBAY/CFGEQUIP/CFGSIGNMODEL/HISSIGNDATA 用于挂牌硬闭锁与间隔五防闭锁。
    return QStringList() << QStringLiteral("RTANALOG") << QStringLiteral("RTDIGITAL")
                         << QStringLiteral("RTCONTROL") << QStringLiteral("SYSINFOTABLE")
                         << QStringLiteral("CFGBAY") << QStringLiteral("CFGEQUIP")
                         << QStringLiteral("CFGSIGNMODEL") << QStringLiteral("HISSIGNDATA")
                         << QStringLiteral("CFGWFRULE") << QStringLiteral("CFGWFRULEWARNINGTYPE");
}

bool ScadaConfigSource::reloadActiveSigns(arp::db::Database *db, ScadaRuntime *runtime,
                                          QString *error)
{
    if (db == nullptr || runtime == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("刷新挂牌的参数为空");
        }
        return false;
    }
    QVector<CfgSignModel> models;
    QVector<ActiveSign> signs;
    if (!loadSignData(db, &models, &signs, error)) {
        return false;
    }
    runtime->setSignModels(models);
    runtime->setActiveSigns(signs);
    return true;
}

bool ScadaConfigSource::load(arp::db::Database *db, ScadaRuntime *runtime, QString *error)
{
    if (db == nullptr || runtime == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("装载配置的参数为空");
        }
        return false;
    }
    // 只装运行库实际用到的四张表，且逐张装载完立即释放临时 ConfigRow 列表，
    // 避免整库装载与 ConfigRow::nullColumns 在 10 万点规模下推高常驻内存。
    const config::ConfigLoader loader;
    {
        QList<config::ConfigRow<arp::RTANALOG>> rows;
        if (!loader.loadAnalogs(*db, &rows, error)) {
            return false;
        }
        for (int i = 0; i < rows.size(); ++i) {
            runtime->setAnalog(toAnalog(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::RTDIGITAL>> rows;
        if (!loader.loadDigitals(*db, &rows, error)) {
            return false;
        }
        for (int i = 0; i < rows.size(); ++i) {
            runtime->setDigital(toDigital(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::RTCONTROL>> rows;
        if (!loader.loadControls(*db, &rows, error)) {
            return false;
        }
        for (int i = 0; i < rows.size(); ++i) {
            runtime->setControl(toControl(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::SYSINFOTABLE>> rows;
        if (!loader.loadSysInfo(*db, &rows, error)) {
            return false;
        }
        runtime->setSysInfo(sysInfoOf(rows));
    }
    {
        QList<config::ConfigRow<arp::CFGBAY>> rows;
        if (!loader.loadBays(*db, &rows, error)) {
            return false;
        }
        QVector<CfgBay> bays;
        bays.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            bays.append(toBay(rows.at(i)));
        }
        runtime->setBays(bays);
    }
    {
        QList<config::ConfigRow<arp::CFGEQUIP>> rows;
        if (!loader.loadEquips(*db, &rows, error)) {
            return false;
        }
        QVector<CfgEquip> equips;
        equips.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            equips.append(toEquip(rows.at(i)));
        }
        runtime->setEquips(equips);
    }
    if (!reloadActiveSigns(db, runtime, error)) {
        return false;
    }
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
    // 先把四张表逐张转换成紧凑行结构再一次性提交给运行库：任何一张表读失败时运行库保持原样。
    const config::ConfigLoader loader;
    QVector<RtAnalog> analogRows;
    {
        QList<config::ConfigRow<arp::RTANALOG>> rows;
        if (!loader.loadAnalogs(*db, &rows, error)) {
            return false;
        }
        analogRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            analogRows.append(toAnalog(rows.at(i)));
        }
    }
    QVector<RtDigital> digitalRows;
    {
        QList<config::ConfigRow<arp::RTDIGITAL>> rows;
        if (!loader.loadDigitals(*db, &rows, error)) {
            return false;
        }
        digitalRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            digitalRows.append(toDigital(rows.at(i)));
        }
    }
    QVector<RtControl> controlRows;
    {
        QList<config::ConfigRow<arp::RTCONTROL>> rows;
        if (!loader.loadControls(*db, &rows, error)) {
            return false;
        }
        controlRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            controlRows.append(toControl(rows.at(i)));
        }
    }
    SysInfo sysInfo;
    {
        QList<config::ConfigRow<arp::SYSINFOTABLE>> rows;
        if (!loader.loadSysInfo(*db, &rows, error)) {
            return false;
        }
        sysInfo = sysInfoOf(rows);
    }
    QVector<CfgBay> bayRows;
    {
        QList<config::ConfigRow<arp::CFGBAY>> rows;
        if (!loader.loadBays(*db, &rows, error)) {
            return false;
        }
        bayRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            bayRows.append(toBay(rows.at(i)));
        }
    }
    QVector<CfgEquip> equipRows;
    {
        QList<config::ConfigRow<arp::CFGEQUIP>> rows;
        if (!loader.loadEquips(*db, &rows, error)) {
            return false;
        }
        equipRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            equipRows.append(toEquip(rows.at(i)));
        }
    }
    QVector<CfgSignModel> signModels;
    QVector<ActiveSign> activeSigns;
    if (!loadSignData(db, &signModels, &activeSigns, error)) {
        return false;
    }

    *report = ScadaReloadReport();
    QSet<qint64> analogs;
    analogs.reserve(analogRows.size());
    for (int i = 0; i < analogRows.size(); ++i) {
        const RtAnalog &row = analogRows.at(i);
        if (!runtime->hasAnalog(row.YCSIGNALID)) {
            report->addedAnalogs.append(row.YCSIGNALID);
        }
        runtime->reconfigureAnalog(row);
        analogs.insert(row.YCSIGNALID);
    }
    QSet<qint64> digitals;
    digitals.reserve(digitalRows.size());
    for (int i = 0; i < digitalRows.size(); ++i) {
        const RtDigital &row = digitalRows.at(i);
        if (!runtime->hasDigital(row.YXSIGNALID)) {
            report->addedDigitals.append(row.YXSIGNALID);
        }
        runtime->reconfigureDigital(row);
        digitals.insert(row.YXSIGNALID);
    }
    QSet<qint64> controls;
    controls.reserve(controlRows.size());
    for (int i = 0; i < controlRows.size(); ++i) {
        const RtControl &row = controlRows.at(i);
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
    runtime->setSysInfo(sysInfo);
    runtime->setBays(bayRows);
    runtime->setEquips(equipRows);
    runtime->setSignModels(signModels);
    runtime->setActiveSigns(activeSigns);
    return true;
}

}  // namespace scada
}  // namespace arp
