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
    out.YCMAXVALUE = limitValue(source, "YCMAXVALUE", m.YCMAXVALUE);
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
    out.LINKCTRLID = source.isNull(QStringLiteral("LINKCTRLID")) ? 0 : m.LINKCTRLID;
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
    out.KEEPFROMCLOSETOOTHER = source.isNull(QStringLiteral("KEEPFROMCLOSETOOTHER"))
        ? 0
        : m.KEEPFROMCLOSETOOTHER;
    out.KEEPFROMOPENTOOTHER = source.isNull(QStringLiteral("KEEPFROMOPENTOOTHER"))
        ? 0
        : m.KEEPFROMOPENTOOTHER;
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
    out.CONDITIONEXPID = source.isNull(QStringLiteral("CONDITIONEXPID")) ? 0 : m.CONDITIONEXPID;
    out.SETTINGVALUE = source.isNull(QStringLiteral("SETTINGVALUE")) ? 0.0 : m.SETTINGVALUE;
    out.NEEDCHECKSTATE = m.NEEDCHECKSTATE;
    out.NEEDWFCHECK = m.NEEDWFCHECK;
    out.YKALLOWSTOP = m.YKALLOWSTOP;
    out.WFINVALIDYK = m.WFINVALIDYK;
    out.CHANNELTYPE = m.CHANNELTYPE;
    out.UNITLOGICID = m.UNITLOGICID;
    return out;
}

ArpSet toSetpoint(const config::ConfigRow<arp::ARPSET> &source)
{
    const arp::ARPSET &m = source.row;
    ArpSet out;
    out.YSSIGNALID = m.YSSIGNALID;
    out.YSSIGNALNAME = m.YSSIGNALNAME;
    out.SITEID = m.SITEID;
    out.BAYID = m.BAYID;
    out.EQUIPID = m.EQUIPID;
    out.CHANNELTYPE = m.CHANNELTYPE;
    out.NODEALIAID = m.NODEALIAID;
    out.UNITLOGICID = m.UNITLOGICID;
    out.UNITID = m.UNITID;
    out.UNITMODELID = m.UNITMODELID;
    out.CPUADR = m.CPUADR;
    out.MMSVARNAME = m.MMSVARNAME;
    out.SEQINNODE = m.SEQINNODE;
    out.POINTID = m.POINTID;
    out.SHORTADDR61850 = m.SHORTADDR61850;
    out.NEEDCHECKVALUE = m.NEEDCHECKVALUE;
    return out;
}

CfgUnitModel toUnitModel(const config::ConfigRow<arp::CFGUNITMODEL> &source)
{
    CfgUnitModel out;
    out.UNITMODELID = source.row.UNITMODELID;
    out.VIRTUALFLAG = source.isNull(QStringLiteral("VIRTUALFLAG")) ? 0 : source.row.VIRTUALFLAG;
    return out;
}

RtUnit toUnit(const config::ConfigRow<arp::RTUNITINFO> &source)
{
    RtUnit out;
    out.UNITID = source.row.UNITID;
    out.UNITMODELID = source.row.UNITMODELID;
    out.SITEID = source.row.SITEID;
    out.BAYID = source.isNull(QStringLiteral("BAYID")) ? 0 : source.row.BAYID;
    return out;
}

void hashMix64(quint64 *h, quint64 v)
{
    *h ^= v;
    *h *= 1099511628211ULL;
}

void hashMixString(quint64 *h, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    hashMix64(h, static_cast<quint64>(bytes.size()));
    for (int i = 0; i < bytes.size(); ++i) {
        hashMix64(h, static_cast<unsigned char>(bytes.at(i)));
    }
}

// 系统参数：取第一行运行参数（含超时、五防、远方/就地、操作人与监护人校验、强制分合校验）。
// 库列为 NULL（或 OPERTIMEOUT <= 0）时保留 SysInfo 缺省值，避免精简测试夹具里 NULL 列覆盖默认策略。
SysInfo sysInfoOf(const QList<config::ConfigRow<arp::SYSINFOTABLE>> &rows)
{
    SysInfo info;
    if (!rows.isEmpty()) {
        const auto &sys = rows.first();
        if (!sys.isNull(QStringLiteral("OPERTIMEOUT")) && sys.row.OPERTIMEOUT > 0) {
            info.OPERTIMEOUT = sys.row.OPERTIMEOUT;
        }
        if (!sys.isNull(QStringLiteral("ISWFEXIST"))) {
            info.ISWFEXIST = sys.row.ISWFEXIST;
        }
        if (!sys.isNull(QStringLiteral("WFTYPE"))) {
            info.WFTYPE = sys.row.WFTYPE;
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
        if (!sys.isNull(QStringLiteral("YKOPERCHECK"))) {
            info.YKOPERCHECK = sys.row.YKOPERCHECK;
        }
        if (!sys.isNull(QStringLiteral("YKMON"))) {
            info.YKMON = sys.row.YKMON;
        }
        if (!sys.isNull(QStringLiteral("YTYKOPERPERSONCHECK"))) {
            info.YTYKOPERPERSONCHECK = sys.row.YTYKOPERPERSONCHECK;
        }
        if (!sys.isNull(QStringLiteral("YTYKMONPERSONCHECK"))) {
            info.YTYKMONPERSONCHECK = sys.row.YTYKMONPERSONCHECK;
        }
        if (!sys.isNull(QStringLiteral("FORCEOPENORCLOSECHECK"))) {
            info.FORCEOPENORCLOSECHECK = sys.row.FORCEOPENORCLOSECHECK;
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
    // 五防规则给拒绝记录取提示文字；CFGBAY/CFGEQUIP/CFGSIGNMODEL/HISSIGNDATA 用于挂牌硬闭锁与间隔五防闭锁；
    // ARPSET/CFGUNITMODEL/RTUNITINFO 用于遥设与虚装置（VIRTUALFLAG）识别；
    // RTSCRIPTEXPRESSINFO/RTCALCULATION/FUNCTABLE 用于 RTCONTROL.CONDITIONEXPID 闭锁条件实时求值。
    return QStringList() << QStringLiteral("RTANALOG") << QStringLiteral("RTDIGITAL")
                         << QStringLiteral("RTCONTROL") << QStringLiteral("ARPSET")
                         << QStringLiteral("CFGUNITMODEL") << QStringLiteral("RTUNITINFO")
                         << QStringLiteral("SYSINFOTABLE")
                         << QStringLiteral("CFGBAY") << QStringLiteral("CFGEQUIP")
                         << QStringLiteral("CFGSIGNMODEL") << QStringLiteral("HISSIGNDATA")
                         << QStringLiteral("CFGWFRULE") << QStringLiteral("CFGWFRULEWARNINGTYPE")
                         << QStringLiteral("RTSCRIPTEXPRESSINFO") << QStringLiteral("RTCALCULATION")
                         << QStringLiteral("FUNCTABLE");
}

quint64 ScadaConfigSource::signFingerprint(const QVector<CfgSignModel> &models,
                                           const QVector<ActiveSign> &signs)
{
    quint64 h = 14695981039346656037ULL;
    hashMix64(&h, static_cast<quint64>(models.size()));
    for (int i = 0; i < models.size(); ++i) {
        const CfgSignModel &m = models.at(i);
        hashMix64(&h, static_cast<quint64>(m.SIGNID));
        hashMix64(&h, static_cast<quint64>(m.BANOBJECT));
        hashMix64(&h, static_cast<quint64>(m.BANTYPE));
        hashMixString(&h, m.SIGNNAME);
    }
    hashMix64(&h, static_cast<quint64>(signs.size()));
    for (int i = 0; i < signs.size(); ++i) {
        const ActiveSign &s = signs.at(i);
        hashMix64(&h, static_cast<quint64>(s.ID));
        hashMix64(&h, static_cast<quint64>(s.MODELID));
        hashMix64(&h, static_cast<quint64>(s.EQUIPID));
        hashMix64(&h, static_cast<quint64>(s.SIGNONLINE));
        hashMixString(&h, s.CREATEPERSON);
    }
    return h;
}

bool ScadaConfigSource::reloadActiveSigns(arp::db::Database *db, ScadaRuntime *runtime,
                                          QString *error, quint64 *fingerprintOut,
                                          QVector<CfgSignModel> *modelsOut,
                                          QVector<ActiveSign> *signsOut)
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
    if (fingerprintOut != nullptr) {
        *fingerprintOut = signFingerprint(models, signs);
    }
    if (modelsOut != nullptr) {
        *modelsOut = models;
    }
    if (signsOut != nullptr) {
        *signsOut = signs;
    }
    return true;
}

bool ScadaConfigSource::load(arp::db::Database *db, ScadaRuntime *runtime, QString *error,
                             quint64 *signFingerprintOut)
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
        QList<config::ConfigRow<arp::ARPSET>> rows;
        if (!loader.loadSetpoints(*db, &rows, error)) {
            return false;
        }
        for (int i = 0; i < rows.size(); ++i) {
            runtime->setSetpoint(toSetpoint(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::CFGUNITMODEL>> rows;
        if (!loader.loadUnitModels(*db, &rows, error)) {
            return false;
        }
        QVector<CfgUnitModel> models;
        models.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            models.append(toUnitModel(rows.at(i)));
        }
        runtime->setUnitModels(models);
    }
    {
        QList<config::ConfigRow<arp::RTUNITINFO>> rows;
        if (!loader.loadUnits(*db, &rows, error)) {
            return false;
        }
        QVector<RtUnit> units;
        units.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            units.append(toUnit(rows.at(i)));
        }
        runtime->setUnits(units);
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
    if (!reloadActiveSigns(db, runtime, error, signFingerprintOut)) {
        return false;
    }
    return true;
}

bool ScadaConfigSource::loadSnapshot(arp::db::Database *db, ScadaConfigSnapshot *snapshot,
                                     QString *error)
{
    if (db == nullptr || snapshot == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("装载配置快照的参数为空");
        }
        return false;
    }
    ScadaConfigSnapshot out;
    const config::ConfigLoader loader;
    {
        QList<config::ConfigRow<arp::RTANALOG>> rows;
        if (!loader.loadAnalogs(*db, &rows, error)) {
            return false;
        }
        out.analogs.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.analogs.append(toAnalog(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::RTDIGITAL>> rows;
        if (!loader.loadDigitals(*db, &rows, error)) {
            return false;
        }
        out.digitals.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.digitals.append(toDigital(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::RTCONTROL>> rows;
        if (!loader.loadControls(*db, &rows, error)) {
            return false;
        }
        out.controls.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.controls.append(toControl(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::ARPSET>> rows;
        if (!loader.loadSetpoints(*db, &rows, error)) {
            return false;
        }
        out.setpoints.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.setpoints.append(toSetpoint(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::CFGUNITMODEL>> rows;
        if (!loader.loadUnitModels(*db, &rows, error)) {
            return false;
        }
        out.unitModels.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.unitModels.append(toUnitModel(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::RTUNITINFO>> rows;
        if (!loader.loadUnits(*db, &rows, error)) {
            return false;
        }
        out.units.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.units.append(toUnit(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::SYSINFOTABLE>> rows;
        if (!loader.loadSysInfo(*db, &rows, error)) {
            return false;
        }
        out.sysInfo = sysInfoOf(rows);
    }
    {
        QList<config::ConfigRow<arp::CFGBAY>> rows;
        if (!loader.loadBays(*db, &rows, error)) {
            return false;
        }
        out.bays.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.bays.append(toBay(rows.at(i)));
        }
    }
    {
        QList<config::ConfigRow<arp::CFGEQUIP>> rows;
        if (!loader.loadEquips(*db, &rows, error)) {
            return false;
        }
        out.equips.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            out.equips.append(toEquip(rows.at(i)));
        }
    }
    if (!loadSignData(db, &out.signModels, &out.activeSigns, error)) {
        return false;
    }
    out.signFingerprint = signFingerprint(out.signModels, out.activeSigns);
    *snapshot = out;
    return true;
}

void ScadaConfigSource::applySnapshot(const ScadaConfigSnapshot &snapshot, ScadaRuntime *runtime,
                                      ScadaReloadReport *report)
{
    if (runtime == nullptr || report == nullptr) {
        return;
    }
    *report = ScadaReloadReport();
    QSet<qint64> analogs;
    analogs.reserve(snapshot.analogs.size());
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const RtAnalog &row = snapshot.analogs.at(i);
        if (!runtime->hasAnalog(row.YCSIGNALID)) {
            report->addedAnalogs.append(row.YCSIGNALID);
        }
        runtime->reconfigureAnalog(row);
        analogs.insert(row.YCSIGNALID);
    }
    QSet<qint64> digitals;
    digitals.reserve(snapshot.digitals.size());
    for (int i = 0; i < snapshot.digitals.size(); ++i) {
        const RtDigital &row = snapshot.digitals.at(i);
        if (!runtime->hasDigital(row.YXSIGNALID)) {
            report->addedDigitals.append(row.YXSIGNALID);
        }
        runtime->reconfigureDigital(row);
        digitals.insert(row.YXSIGNALID);
    }
    QSet<qint64> controls;
    controls.reserve(snapshot.controls.size());
    for (int i = 0; i < snapshot.controls.size(); ++i) {
        const RtControl &row = snapshot.controls.at(i);
        runtime->reconfigureControl(row);
        controls.insert(row.CTRLSIGNALID);
    }
    QSet<qint64> setpoints;
    setpoints.reserve(snapshot.setpoints.size());
    for (int i = 0; i < snapshot.setpoints.size(); ++i) {
        const ArpSet &row = snapshot.setpoints.at(i);
        runtime->reconfigureSetpoint(row);
        setpoints.insert(row.YSSIGNALID);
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
    for (const qint64 id : runtime->setpointIds()) {
        if (!setpoints.contains(id)) {
            runtime->removeSetpoint(id);
            report->removedSetpoints += 1;
        }
    }
    runtime->setUnitModels(snapshot.unitModels);
    runtime->setUnits(snapshot.units);
    runtime->setSysInfo(snapshot.sysInfo);
    runtime->setBays(snapshot.bays);
    runtime->setEquips(snapshot.equips);
    runtime->setSignModels(snapshot.signModels);
    runtime->setActiveSigns(snapshot.activeSigns);
    report->signsChanged = true;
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
    ScadaConfigSnapshot snapshot;
    if (!loadSnapshot(db, &snapshot, error)) {
        return false;
    }
    applySnapshot(snapshot, runtime, report);
    return true;
}

bool ScadaConfigSource::canApplyIncremental(const QVector<operate::ConfigChangeRecord> &records)
{
    if (records.isEmpty()) {
        return false;
    }
    const QStringList known = tables();
    for (int i = 0; i < records.size(); ++i) {
        const operate::ConfigChangeRecord &rec = records.at(i);
        if (rec.recordId <= 0 || !known.contains(rec.tableName)) {
            return false;
        }
        // 装置模板、装置列表及条件表达式相关表变更走后台全量重装，确保映射与条件求值引擎一致。
        if (rec.tableName == QLatin1String("CFGUNITMODEL")
            || rec.tableName == QLatin1String("RTUNITINFO")
            || rec.tableName == QLatin1String("RTSCRIPTEXPRESSINFO")
            || rec.tableName == QLatin1String("RTCALCULATION")
            || rec.tableName == QLatin1String("FUNCTABLE")) {
            return false;
        }
    }
    return true;
}

bool ScadaConfigSource::applyIncremental(arp::db::Database *db,
                                         const QVector<operate::ConfigChangeRecord> &records,
                                         ScadaRuntime *runtime, ScadaReloadReport *report,
                                         bool *wfHintsChanged, QString *error)
{
    if (db == nullptr || runtime == nullptr || report == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("增量重装配置的参数为空");
        }
        return false;
    }
    if (wfHintsChanged != nullptr) {
        *wfHintsChanged = false;
    }

    QVector<qint64> analogIds;
    QVector<qint64> digitalIds;
    QVector<qint64> controlIds;
    QVector<qint64> setpointIds;
    QVector<qint64> bayIds;
    QVector<qint64> equipIds;
    bool reloadSysInfo = false;
    bool reloadSigns = false;
    bool reloadWfHints = false;

    for (int i = 0; i < records.size(); ++i) {
        const operate::ConfigChangeRecord &rec = records.at(i);
        if (rec.tableName == QLatin1String("RTANALOG")) {
            analogIds.append(rec.recordId);
        } else if (rec.tableName == QLatin1String("RTDIGITAL")) {
            digitalIds.append(rec.recordId);
        } else if (rec.tableName == QLatin1String("RTCONTROL")) {
            controlIds.append(rec.recordId);
            reloadWfHints = true;
        } else if (rec.tableName == QLatin1String("ARPSET")) {
            setpointIds.append(rec.recordId);
        } else if (rec.tableName == QLatin1String("CFGBAY")) {
            bayIds.append(rec.recordId);
            reloadWfHints = true;
        } else if (rec.tableName == QLatin1String("CFGEQUIP")) {
            equipIds.append(rec.recordId);
            reloadWfHints = true;
        } else if (rec.tableName == QLatin1String("SYSINFOTABLE")) {
            reloadSysInfo = true;
            reloadWfHints = true;
        } else if (rec.tableName == QLatin1String("CFGSIGNMODEL")
                   || rec.tableName == QLatin1String("HISSIGNDATA")) {
            reloadSigns = true;
            reloadWfHints = true;
        } else if (rec.tableName == QLatin1String("CFGWFRULE")
                   || rec.tableName == QLatin1String("CFGWFRULEWARNINGTYPE")) {
            reloadWfHints = true;
        }
    }

    // 先把受影响主键全部读完再一次性应用，任一步读库失败时运行库保持原样。
    const config::ConfigLoader loader;
    QVector<RtAnalog> analogRows;
    if (!analogIds.isEmpty()) {
        QList<config::ConfigRow<arp::RTANALOG>> rows;
        if (!loader.loadAnalogsByIds(*db, analogIds, &rows, error)) {
            return false;
        }
        analogRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            analogRows.append(toAnalog(rows.at(i)));
        }
    }
    QVector<RtDigital> digitalRows;
    if (!digitalIds.isEmpty()) {
        QList<config::ConfigRow<arp::RTDIGITAL>> rows;
        if (!loader.loadDigitalsByIds(*db, digitalIds, &rows, error)) {
            return false;
        }
        digitalRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            digitalRows.append(toDigital(rows.at(i)));
        }
    }
    QVector<RtControl> controlRows;
    if (!controlIds.isEmpty()) {
        QList<config::ConfigRow<arp::RTCONTROL>> rows;
        if (!loader.loadControlsByIds(*db, controlIds, &rows, error)) {
            return false;
        }
        controlRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            controlRows.append(toControl(rows.at(i)));
        }
    }
    QVector<ArpSet> setpointRows;
    if (!setpointIds.isEmpty()) {
        QList<config::ConfigRow<arp::ARPSET>> rows;
        if (!loader.loadSetpointsByIds(*db, setpointIds, &rows, error)) {
            return false;
        }
        setpointRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            setpointRows.append(toSetpoint(rows.at(i)));
        }
    }
    QVector<CfgBay> bayRows;
    if (!bayIds.isEmpty()) {
        QList<config::ConfigRow<arp::CFGBAY>> rows;
        if (!loader.loadBaysByIds(*db, bayIds, &rows, error)) {
            return false;
        }
        bayRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            bayRows.append(toBay(rows.at(i)));
        }
    }
    QVector<CfgEquip> equipRows;
    if (!equipIds.isEmpty()) {
        QList<config::ConfigRow<arp::CFGEQUIP>> rows;
        if (!loader.loadEquipsByIds(*db, equipIds, &rows, error)) {
            return false;
        }
        equipRows.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            equipRows.append(toEquip(rows.at(i)));
        }
    }
    SysInfo sysInfo;
    if (reloadSysInfo) {
        QList<config::ConfigRow<arp::SYSINFOTABLE>> rows;
        if (!loader.loadSysInfo(*db, &rows, error)) {
            return false;
        }
        sysInfo = sysInfoOf(rows);
    }
    QVector<CfgSignModel> signModels;
    QVector<ActiveSign> activeSigns;
    if (reloadSigns && !loadSignData(db, &signModels, &activeSigns, error)) {
        return false;
    }

    // 所有查询均已成功，原地提交变更到运行库。
    *report = ScadaReloadReport();
    if (!analogIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < analogRows.size(); ++i) {
            const RtAnalog &row = analogRows.at(i);
            if (!runtime->hasAnalog(row.YCSIGNALID)) {
                report->addedAnalogs.append(row.YCSIGNALID);
            }
            runtime->reconfigureAnalog(row);
            report->modifiedAnalogs.append(row.YCSIGNALID);
            found.insert(row.YCSIGNALID);
        }
        QSet<qint64> visited;
        for (int i = 0; i < analogIds.size(); ++i) {
            const qint64 id = analogIds.at(i);
            if (!found.contains(id) && !visited.contains(id) && runtime->hasAnalog(id)) {
                runtime->removeAnalog(id);
                report->removedAnalogs += 1;
            }
            visited.insert(id);
        }
    }
    if (!digitalIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < digitalRows.size(); ++i) {
            const RtDigital &row = digitalRows.at(i);
            if (!runtime->hasDigital(row.YXSIGNALID)) {
                report->addedDigitals.append(row.YXSIGNALID);
            }
            runtime->reconfigureDigital(row);
            found.insert(row.YXSIGNALID);
        }
        QSet<qint64> visited;
        for (int i = 0; i < digitalIds.size(); ++i) {
            const qint64 id = digitalIds.at(i);
            if (!found.contains(id) && !visited.contains(id) && runtime->hasDigital(id)) {
                runtime->removeDigital(id);
                report->removedDigitals += 1;
            }
            visited.insert(id);
        }
    }
    if (!controlIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < controlRows.size(); ++i) {
            const RtControl &row = controlRows.at(i);
            runtime->reconfigureControl(row);
            found.insert(row.CTRLSIGNALID);
        }
        QSet<qint64> visited;
        for (int i = 0; i < controlIds.size(); ++i) {
            const qint64 id = controlIds.at(i);
            if (!found.contains(id) && !visited.contains(id) && runtime->hasControl(id)) {
                runtime->removeControl(id);
                report->removedControls += 1;
            }
            visited.insert(id);
        }
    }
    if (!setpointIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < setpointRows.size(); ++i) {
            const ArpSet &row = setpointRows.at(i);
            runtime->reconfigureSetpoint(row);
            found.insert(row.YSSIGNALID);
        }
        QSet<qint64> visited;
        for (int i = 0; i < setpointIds.size(); ++i) {
            const qint64 id = setpointIds.at(i);
            if (!found.contains(id) && !visited.contains(id) && runtime->hasSetpoint(id)) {
                runtime->removeSetpoint(id);
                report->removedSetpoints += 1;
            }
            visited.insert(id);
        }
    }
    if (!bayIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < bayRows.size(); ++i) {
            runtime->reconfigureBay(bayRows.at(i));
            found.insert(bayRows.at(i).BAYID);
        }
        for (int i = 0; i < bayIds.size(); ++i) {
            if (!found.contains(bayIds.at(i))) {
                runtime->removeBay(bayIds.at(i));
            }
        }
    }
    if (!equipIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < equipRows.size(); ++i) {
            runtime->reconfigureEquip(equipRows.at(i));
            found.insert(equipRows.at(i).EQUIPID);
        }
        for (int i = 0; i < equipIds.size(); ++i) {
            if (!found.contains(equipIds.at(i))) {
                runtime->removeEquip(equipIds.at(i));
            }
        }
    }
    if (reloadSysInfo) {
        runtime->setSysInfo(sysInfo);
    }
    if (reloadSigns) {
        runtime->setSignModels(signModels);
        runtime->setActiveSigns(activeSigns);
        report->signsChanged = true;
    }
    if (wfHintsChanged != nullptr) {
        *wfHintsChanged = reloadWfHints;
    }
    return true;
}

}  // namespace scada
}  // namespace arp
