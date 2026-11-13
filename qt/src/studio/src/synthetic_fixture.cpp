#include "synthetic_fixture.h"

#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "studio_ui.h"

#include <initializer_list>
#include <utility>

namespace arp {
namespace studio {

namespace {

typedef std::pair<const char *, QString> Cell;

QString n(int value) {
    return QString::number(value);
}

/* 按列名填一行并放进缓存。列名不在结构里时报错，免得夹具和 oracle_structure.sql 走样。 */
bool put(StudioStore *store, const char *table, std::initializer_list<Cell> cells, QString *error) {
    const QString name = QLatin1String(table);
    const TableDef *def = findTable(name);
    if (def == nullptr) {
        *error = StudioUi::tr("示例数据与库结构不一致：表 %1 不存在").arg(name);
        return false;
    }
    RecordRow row = store->blankRow(name);
    for (std::initializer_list<Cell>::const_iterator it = cells.begin(); it != cells.end(); ++it) {
        const int column = def->indexOf(QLatin1String(it->first));
        if (column < 0) {
            *error = StudioUi::tr("示例数据与库结构不一致：%1 的列 %2 不存在")
                         .arg(name, QLatin1String(it->first));
            return false;
        }
        row[column] = it->second;
    }
    return store->appendFixture(name, row, error);
}

RecordRow modelPoint(const TableDef &def, std::initializer_list<Cell> cells) {
    RecordRow row(def.columns.size());
    for (std::initializer_list<Cell>::const_iterator it = cells.begin(); it != cells.end(); ++it) {
        const int column = def.indexOf(QLatin1String(it->first));
        if (column >= 0) {
            row[column] = it->second;
        }
    }
    return row;
}

bool fillStation(StudioStore *store, QString *error) {
    return put(store, "CFGSITE",
               {{"SITEID", n(1)}, {"SITENAME", StudioUi::tr("示例厂站")}, {"SITETYPE", n(1)}},
               error) &&
           put(store, "CFGBAY",
               {{"BAYID", n(1)},
                {"BAYNAME", StudioUi::tr("示例 10kV 1 号间隔")},
                {"SITEID", n(1)},
                {"ABNORMALFLASHFLAG", n(0)}},
               error) &&
           put(store, "CFGBAY",
               {{"BAYID", n(2)},
                {"BAYNAME", StudioUi::tr("示例 10kV 2 号间隔")},
                {"SITEID", n(1)},
                {"ABNORMALFLASHFLAG", n(0)}},
               error) &&
           put(store, "STDEQUIPTYPE",
               {{"EQUIPTYPEID", n(1)}, {"EQUIPTYPENAME", StudioUi::tr("断路器")}}, error) &&
           put(store, "STDEQUIPTYPE",
               {{"EQUIPTYPEID", n(2)}, {"EQUIPTYPENAME", StudioUi::tr("隔离开关")}}, error) &&
           put(store, "CFGEQUIP",
               {{"EQUIPID", n(1)},
                {"EQUIPNAME", StudioUi::tr("示例 101 断路器")},
                {"BAYID", n(1)},
                {"EQUIPTYPE", n(1)},
                {"LINKUNITID", n(1)},
                {"ABNORMALFLASHFLAG", n(0)}},
               error) &&
           put(store, "CFGEQUIP",
               {{"EQUIPID", n(2)},
                {"EQUIPNAME", StudioUi::tr("示例 1011 隔离开关")},
                {"BAYID", n(1)},
                {"EQUIPTYPE", n(2)},
                {"LINKUNITID", n(1)},
                {"ABNORMALFLASHFLAG", n(0)}},
               error) &&
           put(store, "CFGEQUIP",
               {{"EQUIPID", n(3)},
                {"EQUIPNAME", StudioUi::tr("示例 102 断路器")},
                {"BAYID", n(2)},
                {"EQUIPTYPE", n(1)},
                {"LINKUNITID", n(2)},
                {"ABNORMALFLASHFLAG", n(0)}},
               error);
}

bool fillUnits(StudioStore *store, QString *error) {
    if (!put(store, "CFGUNITMODEL", {{"UNITMODELID", n(1)}, {"UNITMODELNAME", syntheticModelName()}}, error)) {
        return false;
    }
    const TableDef &points = unitModelPointTable();
    QVector<RecordRow> rows;
    rows << modelPoint(points, {{"ID", n(1)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("Ia")}})
         << modelPoint(points, {{"ID", n(2)}, {"YCTYPE", n(1)}, {"YCPROPERTYNAME", QStringLiteral("P")}})
         << modelPoint(points, {{"ID", n(3)}, {"YXTYPE", n(1)}})
         << modelPoint(points, {{"ID", n(4)}, {"YKTYPE", n(1)}});
    store->setFixtureModelPoints(syntheticModelName(), rows);
    for (int i = 1; i <= 2; ++i) {
        if (!put(store, "RTUNITINFO",
                 {{"UNITID", n(i)},
                  {"UNITNAME", StudioUi::tr("示例保护测控 %1").arg(i)},
                  {"SITEID", n(1)},
                  {"BAYID", n(i)},
                  {"UNITMODELID", n(1)},
                  {"NODEALIAID", n(1)},
                  {"MAINPORTINSECTID", n(i)},
                  {"ONLINESTATUS", n(i == 1 ? 1 : 0)}},
                 error)) {
            return false;
        }
    }
    return put(store, "RTANALOG",
               {{"YCSIGNALID", n(1)},
                {"YCSIGNALNAME", StudioUi::tr("示例 1 号 Ia")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(1)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(1)}},
               error) &&
           put(store, "RTANALOG",
               {{"YCSIGNALID", n(2)},
                {"YCSIGNALNAME", StudioUi::tr("示例 1 号 P")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(1)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(2)}},
               error) &&
           put(store, "RTANALOG",
               {{"YCSIGNALID", n(3)},
                {"YCSIGNALNAME", StudioUi::tr("示例 2 号 Ia")},
                {"SITEID", n(1)},
                {"BAYID", n(2)},
                {"EQUIPID", n(3)},
                {"UNITID", n(2)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(1)}},
               error) &&
           put(store, "RTDIGITAL",
               {{"YXSIGNALID", n(1)},
                {"YXSIGNALNAME", StudioUi::tr("示例 101 断路器位置")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(1)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(3)}},
               error) &&
           put(store, "RTDIGITAL",
               {{"YXSIGNALID", n(2)},
                {"YXSIGNALNAME", StudioUi::tr("示例 1011 隔离开关位置")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(2)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(5)}},
               error) &&
           put(store, "RTDIGITAL",
               {{"YXSIGNALID", n(3)},
                {"YXSIGNALNAME", StudioUi::tr("示例 102 断路器位置")},
                {"SITEID", n(1)},
                {"BAYID", n(2)},
                {"EQUIPID", n(3)},
                {"UNITID", n(2)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(3)}},
               error) &&
           put(store, "RTCONTROL",
               {{"CTRLSIGNALID", n(1)},
                {"CTRLSIGNALNAME", StudioUi::tr("示例 101 断路器遥控")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(1)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"CLOSEPOINTID", n(4)}},
               error) &&
           put(store, "RTPOWER",
               {{"YMSIGNALID", n(1)},
                {"YMSIGNALNAME", StudioUi::tr("示例 1 号有功电度")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(1)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(1)}},
               error) &&
           put(store, "ARPSET",
               {{"YSSIGNALID", n(1)},
                {"YSSIGNALNAME", StudioUi::tr("示例 1 号定值")},
                {"SITEID", n(1)},
                {"BAYID", n(1)},
                {"EQUIPID", n(1)},
                {"UNITID", n(1)},
                {"UNITMODELID", n(1)},
                {"POINTID", n(1)}},
               error);
}

bool fillComm(StudioStore *store, QString *error) {
    const char *protocolIds[] = {"103", "104", "3", "4"};
    const char *protocolNames[] = {"IEC 103", "IEC 104", "Modbus RTU", "Modbus TCP"};
    for (int i = 0; i < 4; ++i) {
        if (!put(store, "PROTOCOLS",
                 {{"ID", n(i + 1)}, {"PROTOCOLID", QLatin1String(protocolIds[i])},
                  {"PROTOCOLNAME", QLatin1String(protocolNames[i])}, {"REALPROTOCOLID", QLatin1String(protocolIds[i])}},
                 error)) {
            return false;
        }
    }
    const QString portNames[] = {StudioUi::tr("示例串口 1"), StudioUi::tr("示例网口 1")};
    const char *portTypes[] = {"1", "2"};
    const char *portProtocols[] = {"103", "104"};
    for (int i = 0; i < 2; ++i) {
        if (!put(store, "CFGCOMMPORT",
                 {{"PORTID", n(i + 1)}, {"NODEALIAID", n(1)}, {"SITEID", n(1)}, {"PORTINSECTID", n(i + 1)},
                  {"PORTNAME", portNames[i]}, {"PORTTYPE", QLatin1String(portTypes[i])},
                  {"PORTPROTOCOLID", QLatin1String(portProtocols[i])}, {"IFOPENED", n(1)},
                  {"PARAASYNBAUD", i == 0 ? n(9600) : QString()}},
                 error)) {
            return false;
        }
    }
    for (int i = 1; i <= 2; ++i) {
        if (!put(store, "RTNODEINFO",
                 {{"NODEID", n(i)},
                  {"NODENAME", StudioUi::tr("示例服务器 %1").arg(i)},
                  {"NODEALIAID", n(i)},
                  {"SITEID", n(1)},
                  {"NODETYPE", n(2)},
                  {"HOSTSLAVEPROP", n(i == 1 ? 1 : 0)},
                  {"BDOUBLENET", n(1)}},
                 error)) {
            return false;
        }
    }
    return put(store, "CFGHOST",
               {{"ID", n(1)},
                {"SITEID", n(1)},
                {"NODEALIAID", n(1)},
                {"HOSTNO", n(1)},
                {"ISUSED", n(1)},
                {"PROTOCOLID", n(104)},
                {"HOSTPORTDESCRIPTION", StudioUi::tr("示例调度主站")}},
               error) &&
           put(store, "CFGDIAODU",
               {{"DIAODUID", n(1)},
                {"SITEID", n(1)},
                {"NODEALIAID", n(1)},
                {"DDNO", n(1)},
                {"ISUSED", n(1)},
                {"PROTOCOLID", n(104)},
                {"RES", StudioUi::tr("示例调度转发")}},
               error) &&
           put(store, "CFGDIAODUSIG",
               {{"ID", n(1)},
                {"SITEID", n(1)},
                {"NODEALIAID", n(1)},
                {"DDSEQID", n(1)},
                {"HTSEQID", n(1)},
                {"SIGTYPE", n(1)},
                {"DDNO", n(1)},
                {"UNITID", n(1)},
                {"CHANNELNAME", StudioUi::tr("示例 1 号 Ia")},
                {"VALIDFLAG", n(1)}},
               error);
}

bool fillSystem(StudioStore *store, QString *error) {
    return put(store, "SYSINFOTABLE",
               {{"ID", n(1)},
                {"PROJECTNAME", StudioUi::tr("示例工程")},
                {"NORMALDAYS", n(100)},
                {"NETMODE", n(1)},
                {"SERVERMODE", n(1)},
                {"OPERTIMEOUT", n(60)},
                {"ALALMAGAINDELAYTIME", n(30)},
                {"CHECKCHANGELESS", n(300)},
                {"TIMEOFFAULTYXCOSKEEPALIVE", n(5)},
                {"HISTORYDATASTOREYEAR", n(3)}},
               error) &&
           put(store, "WFHOSTCFG", {{"ID", n(1)}, {"ISWFHOSTEXIST", n(0)}}, error) &&
           put(store, "CFGWFSYSPARAM", {{"ID", n(1)}, {"ISWFFORCEDINTO", n(0)}}, error);
}

bool fillSequence(StudioStore *store, QString *error) {
    return put(store, "SEQDEVSTATUSGROUP",
               {{"DEVSTATUSGROUPID", n(1)},
                {"DEVSTATUSGROUPNAME", StudioUi::tr("示例 101 断路器状态")},
                {"LINKUNITID", n(1)},
                {"SITEID", n(1)},
                {"BAYID", n(1)}},
               error) &&
           put(store, "SEQDEVSTATUS",
               {{"DEVSTATUSID", n(1)},
                {"DEVSTATUSNAME", StudioUi::tr("运行")},
                {"DEVSTATUSGROUPID", n(1)},
                {"DEVSTATUSINGROUPNO", n(1)}},
               error) &&
           put(store, "SEQDEVSTATUS",
               {{"DEVSTATUSID", n(2)},
                {"DEVSTATUSNAME", StudioUi::tr("热备用")},
                {"DEVSTATUSGROUPID", n(1)},
                {"DEVSTATUSINGROUPNO", n(2)}},
               error) &&
           put(store, "SEQCTRLTICKET",
               {{"SEQCTRLTICKETID", n(1)},
                {"SEQCTRLTICKETNAME", StudioUi::tr("示例 101 运行转热备用")},
                {"DEVSTATUSGROUPID", n(1)},
                {"SOURCEDEVSTATEID", n(1)},
                {"TARGETDEVSTATEID", n(2)},
                {"TICKETTYPE", n(0)},
                {"SITEID", n(1)},
                {"BAYID", n(1)}},
               error) &&
           put(store, "SEQCTRLTICKETITEM",
               {{"SEQCTRLTICKETITEMID", n(1)},
                {"SEQCTRLTICKETITEMDESC", StudioUi::tr("断开 101 断路器")},
                {"SEQCTRLTICKETID", n(1)},
                {"SEQCTRLTICKETITEMNO", n(1)},
                {"DEVICEID", n(1)}},
               error) &&
           put(store, "SEQCTRLTICKETITEM",
               {{"SEQCTRLTICKETITEMID", n(2)},
                {"SEQCTRLTICKETITEMDESC", StudioUi::tr("检查 101 断路器在分位")},
                {"SEQCTRLTICKETID", n(1)},
                {"SEQCTRLTICKETITEMNO", n(2)},
                {"DEVICEID", n(1)}},
               error);
}

/* 维护组是超级用户组，监视组只有监视位。合成数据里不写口令，用空口令登录。 */
bool fillUsers(StudioStore *store, QString *error) {
    return put(store, "CFGSYSUSERGROUP",
               {{"ID", n(1)}, {"USERGROUPNAME", StudioUi::tr("维护")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(1)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSERGROUP",
               {{"ID", n(2)}, {"USERGROUPNAME", StudioUi::tr("监视")}, {"USERGROUPAUTHORITY", n(0)},
                {"SAMEAUTHORITY", n(0)}, {"SUPERUSERGROUP", n(0)}, {"ALLOWOPER", n(0)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(1)}, {"PERSONNAME", StudioUi::tr("维护")}, {"USERGROUPID", n(1)},
                {"USERAUTHORITY", n(0)}, {"ALLOWOPER", n(1)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "CFGSYSUSER",
               {{"PERSONID", n(2)}, {"PERSONNAME", StudioUi::tr("监视")}, {"USERGROUPID", n(2)},
                {"USERAUTHORITY", n(0)}, {"ALLOWOPER", n(0)}, {"ALLOWMON", n(1)}},
               error) &&
           put(store, "STDUSERGROUPAUTHORITY",
               {{"USERGROUPID", n(2)}, {"USERGROUPNAME", StudioUi::tr("监视")}, {"GROUPAUTHORITY", n(1)}}, error);
}

}  // namespace

QString syntheticModelName() { return StudioUi::tr("示例保护测控"); }

bool fillSyntheticFixture(StudioStore *store, QString *error) {
    QString local;
    QString *out = error != nullptr ? error : &local;
    store->beginBatch();
    const bool ok = fillStation(store, out) && fillUnits(store, out) && fillComm(store, out) &&
                    fillSystem(store, out) && fillSequence(store, out) && fillUsers(store, out);
    store->endBatch();
    return ok;
}

}  // namespace studio
}  // namespace arp
