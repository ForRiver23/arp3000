#include "arp/dbmaint/table_titles.h"

#include <QCoreApplication>

namespace arp {
namespace dbmaint {

namespace {

const char kContext[] = "arp::dbmaint::TableTitles";

struct RawCategory {
    const char *title;
    bool history;
    const char *tables;  // 空格分隔
};

/* 配置表的类别按 db/ghlxagc-scada/README.md 的分节整理；历史与日志的分组见 docs/data/backup-design.md 附录 A。 */
const RawCategory kCategories[] = {
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "厂站与间隔"), false, "CFGSITE CFGBAY CFGSECTION"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "一次设备"), false, "CFGEQUIP STDEQUIPTYPE STDVOLTAGETYPE"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "装置与模板"), false,
     "RTUNITINFO RTUNITINFO1 CFGUNITMODEL CFGCVT PORTMODEL PORTMODEL1 SECTMODEL YCDDSCOPEMODEL "
     "后台AGVC_1 升压站数据 通讯机虚装置模板 虚装置模版 远景风机scada数据 LDTABLE61850 RCBTABLE61850 "
     "GOCBTABLE61850 SGCBTABLE61850 SOEASSOCTABLE61850 VARASSOCTABLE61850"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "四遥点"), false,
     "RTANALOG RTDIGITAL RTCONTROL RTPOWER ARPSET STDVALUNIT SIGYXANDOR SIGYXANDOR_CONTENT "
     "RTCOMPOSITESIGNAL WHOLEYKSIGS CFGSIGNMODEL SIGNDATA"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "计算量"), false, "RTCALCULATION RTSCRIPTEXPRESSINFO FUNCTABLE"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "通讯与转发"), false,
     "CFGCOMMPORT CFGHOST CFGDIAODU CFGDIAODUSIG PROTOCOLS STDPROTOCOL RTNODEINFO"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "画面与图元"), false,
     "PICFILEINFO PICCONTROLINFO PICENGINEERINFO SCENEFILEINFO SYMBOLFILEINFO SYMBOLGRPINFO "
     "SYMBOLGRPPOLICYINFO POLICYFILEINFO FILECONF"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "报表"), false,
     "CELLINFO CELLINFOU REPORTFILEINFO REPORTFILEINFOU REPORTINFO REPORTINFO1 REPORTINFOU REPORTMODEL "
     "RPTTIMECELL RPTTIMECELLU RULEINFO RULEINFOU"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "历史存储登记"), false, "HTDAYSTORE"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "五防与操作票"), false,
     "CFGWFDEFAULTOPERTERM CFGWFEQUIPLOCK CFGWFEQUIPOPERTERM CFGWFKEYCOMMPARAM CFGWFLINKDEFINE CFGWFRULE "
     "CFGWFRULEWARNINGTYPE CFGWFSYSPARAM CFGWFTICKETTEMPLATEPARA STDWFLOCKTYPE STDWFRUNMODE WFDEFAULTOPERTERM "
     "WFEQUIPLOCK WFEQUIPOPERTERM WFEXECUTETICKET WFHOSTCFG WFKEYVIEW WFPRESAVEDTICKET WFSIGMAP WFSYSINFO "
     "WFTEMPSAVEDTICKET WFTICKET WFTICKETITEM WFTICKETTEMPLATEPARA WFTYPICALTICKET"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "顺控"), false,
     "SEQCTRLTICKET SEQCTRLTICKETITEM SEQDEVSTATUS SEQDEVSTATUSGROUP"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "电压无功与自动发电"), false,
     "VQCACTCUSTOM VQCADJUSTOBJ VQCOTHER VQCSYS VQCXDL_BUS VQCXDL_FEED AGVCADJUSTOBJ "
     "CFGAGVCPARAM CFGAGVCUNIT CFGAGVCVIRTUAL"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "用户与权限"), false, "CFGSYSUSER CFGSYSUSERGROUP STDUSERGROUPAUTHORITY"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "系统参数与版本"), false,
     "SYSINFOTABLE DBMODIFYVERSION TABLEMODIFYTIME CFGMODIFYINDEXLOG CFGMODIFYLOG RTMODIFYONLINE"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "历史记录"), true,
     "HTAGVCFILE HTBREAKLIMITLOG HTCOSLOG HTDAYSTORE_DATA HTEQUIPCHECKLOG HTFAULTCURVELOG HTFAULTREMLOG "
     "HTMODIFYINFO HTOPERATIONLOG HTRLYSELFCHECKLOG HTRLYSETTINGCONSISTLOG HTRLYSETTINGLOG HTRLYSOELOG "
     "HTRLYWAVEANDLOGICLOG HTSOELOG HTUSERLOG HTVQCLOG HTLOCALID HISSIGNDATA"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "运行日志"), true,
     "SYSERRORINFO SERVEREXITLOG USERLOGINFO WFHISTORYTICKET"},
    {QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "报表归档"), true, "WEBREPORT WEBDATA"},
};

struct RawTitle {
    const char *table;
    const char *title;
};

/* 常用表的名称，与组态工具、数据库维护里已有的叫法一致。 */
const RawTitle kTitles[] = {
    {"CFGSITE", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "厂站")},
    {"CFGBAY", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "间隔")},
    {"CFGSECTION", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "屏柜")},
    {"CFGEQUIP", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "一次设备")},
    {"STDEQUIPTYPE", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "设备类型")},
    {"STDVOLTAGETYPE", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "电压等级")},
    {"RTUNITINFO", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "装置")},
    {"CFGUNITMODEL", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "装置模型")},
    {"RTANALOG", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "遥测")},
    {"RTDIGITAL", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "遥信")},
    {"RTCONTROL", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "遥控")},
    {"RTPOWER", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "遥脉")},
    {"ARPSET", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "遥设")},
    {"STDVALUNIT", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "量测单位")},
    {"SIGYXANDOR", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "虚遥信与或")},
    {"CFGSIGNMODEL", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "标志牌模型")},
    {"SIGNDATA", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "当前挂牌")},
    {"RTCALCULATION", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "计算量")},
    {"CFGCOMMPORT", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "通信端口")},
    {"CFGHOST", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "主机")},
    {"CFGDIAODU", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "调度转发通道")},
    {"CFGDIAODUSIG", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "调度转发信号")},
    {"PROTOCOLS", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "规约")},
    {"RTNODEINFO", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "节点")},
    {"PICFILEINFO", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "画面")},
    {"SYMBOLFILEINFO", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "图元")},
    {"SYMBOLGRPINFO", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "图元组")},
    {"FILECONF", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "文件内容")},
    {"HTDAYSTORE", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "历史存储登记")},
    {"SEQCTRLTICKET", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "顺控操作票")},
    {"SEQDEVSTATUSGROUP", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "设备状态组")},
    {"AGVCADJUSTOBJ", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "AGVC 调节对象")},
    {"CFGAGVCPARAM", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "AGVC 站级参数")},
    {"CFGAGVCUNIT", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "AGVC 可控机组")},
    {"CFGAGVCVIRTUAL", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "AGVC 虚装置映射")},
    {"CFGSYSUSER", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "用户")},
    {"CFGSYSUSERGROUP", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "用户组")},
    {"SYSINFOTABLE", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "系统参数")},
    {"DBMODIFYVERSION", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "改库版本")},
    {"HTCOSLOG", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "遥信变位记录")},
    {"HTSOELOG", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "事件顺序记录")},
    {"HTOPERATIONLOG", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "操作记录")},
    {"HTDAYSTORE_DATA", QT_TRANSLATE_NOOP("arp::dbmaint::TableTitles", "日存储数据")},
};

QString translated(const char *source) {
    return QCoreApplication::translate(kContext, source);
}

}  // namespace

QList<TableCategory> tableCategories() {
    QList<TableCategory> out;
    for (const RawCategory &raw : kCategories) {
        TableCategory category;
        category.title = translated(raw.title);
        category.history = raw.history;
        category.tables = QString::fromUtf8(raw.tables).split(QLatin1Char(' '));
        out.append(category);
    }
    return out;
}

QString tableTitle(const QString &table) {
    for (const RawTitle &raw : kTitles) {
        if (table == QLatin1String(raw.table)) {
            return translated(raw.title);
        }
    }
    for (const RawCategory &raw : kCategories) {
        if (QString::fromUtf8(raw.tables).split(QLatin1Char(' ')).contains(table)) {
            return translated(raw.title);
        }
    }
    return table;
}

QStringList titledConfigTables() {
    QStringList out;
    for (const RawCategory &raw : kCategories) {
        if (raw.history) {
            continue;
        }
        const QStringList tables = QString::fromUtf8(raw.tables).split(QLatin1Char(' '));
        for (const QString &table : tables) {
            for (const RawTitle &title : kTitles) {
                if (table == QLatin1String(title.table)) {
                    out.append(table);
                }
            }
        }
    }
    return out;
}

}  // namespace dbmaint
}  // namespace arp
