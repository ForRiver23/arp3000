#include "dbmaint_schema.h"
#include "dbmaint_text.h"

#include <QObject>

namespace arp {
namespace dbmaint {

namespace {

static const ColumnSpec kCols_CFGSITE[] = {
    {"SITEID", "厂站编号", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"SITETYPE", "厂站类型", ColumnNumber},
    {"SITEPARA", "厂站参数", ColumnNumber},
    {"GDJNAME", "供电局名称", ColumnText},
};

static const ColumnSpec kCols_CFGBAY[] = {
    {"BAYID", "间隔编号", ColumnNumber},
    {"BAYNAME", "间隔名称", ColumnText},
    {"SITEID", "厂站编号", ColumnNumber},
    {"ABNORMALFLASHFLAG", "异常闪烁", ColumnNumber},
    {"PT", "电压变比", ColumnNumber},
    {"CT", "电流变比", ColumnNumber},
    {"BREAKEROPENALARMMSG", "开关跳闸告警报文", ColumnText},
    {"BAYWFLOCKYXID", "间隔五防闭锁遥信", ColumnNumber},
};

static const ColumnSpec kCols_CFGEQUIP[] = {
    {"EQUIPID", "设备编号", ColumnNumber},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"BAYID", "间隔编号", ColumnNumber},
    {"SEQINBAY", "间隔内序号", ColumnNumber},
    {"EQUIPTYPE", "设备类型", ColumnNumber},
    {"EQUIPMONLABEL", "监盘标签", ColumnText},
    {"EQUIPDISPLABEL", "显示标签", ColumnText},
    {"CLOSETOTALSUM", "合闸总次数", ColumnNumber},
    {"TRIPTOTALSUM", "分闸总次数", ColumnNumber},
    {"FAULTTRIPTOTALSUM", "事故跳闸总次数", ColumnNumber},
    {"CHECKSUM", "检修次数", ColumnNumber},
    {"USINGSTARTTIME", "投运时间", ColumnDate},
    {"PRODUCER", "制造厂", ColumnText},
    {"MODEL", "型号", ColumnText},
    {"SN", "出厂编号", ColumnNumber},
    {"FACTORYDATE", "出厂日期", ColumnDate},
    {"CLOSESUM", "合闸次数", ColumnNumber},
    {"TRIPSUM", "分闸次数", ColumnNumber},
    {"FAULTTRIPSUM", "事故跳闸次数", ColumnNumber},
    {"LASTCHECKTIME", "上次检修时间", ColumnDate},
    {"ABNORMALFLASHFLAG", "异常闪烁", ColumnNumber},
    {"VOLTID", "电压等级", ColumnNumber},
    {"PROPERTY", "属性", ColumnNumber},
    {"WFEQUIPSN", "五防设备编号", ColumnText},
    {"STATEYXID", "状态遥信", ColumnNumber},
    {"SHOWRUNTIMELINKYCID", "运行时间关联遥测", ColumnNumber},
    {"REALTIMEINSPECTONFLAG", "实时巡检", ColumnNumber},
    {"EQUIPRUNWARNTIME", "运行告警时限", ColumnNumber},
    {"EQUIPRUNWARNLINKYXID", "运行告警遥信", ColumnNumber},
    {"ACCUMULATERUNTIME", "累计运行时间", ColumnNumber},
    {"LASTSTATISTICTIME", "上次统计时间", ColumnDate},
    {"LASTSTATISTICEQUIPSTATE", "上次统计状态", ColumnNumber},
    {"APPENDINFO1", "附加信息一", ColumnText},
    {"APPENDINFO2", "附加信息二", ColumnText},
    {"SPECIALDXEQUIPID", "特殊地线设备", ColumnNumber},
    {"RELATEDDKEQUIPID", "关联地刀设备", ColumnNumber},
    {"MAINEQUIPFLAG", "主设备标志", ColumnNumber},
    {"PATROLEQUIPFLAG", "巡视设备标志", ColumnNumber},
    {"LINKUNITID", "关联装置", ColumnNumber},
};

static const ColumnSpec kCols_CFGSECTION[] = {
    {"SECTID", "屏柜编号", ColumnNumber},
    {"SECTALIAID", "屏柜别名编号", ColumnNumber},
    {"SECTMODELID", "屏柜型号", ColumnNumber},
    {"SECTNAME", "屏柜名称", ColumnText},
    {"SECTALIANAME", "屏柜别名", ColumnText},
    {"SITEID", "厂站编号", ColumnNumber},
    {"NODEALIAID", "节点别名编号", ColumnNumber},
    {"SEQINNODE", "节点内序号", ColumnNumber},
    {"SECTTYPE", "屏柜类型", ColumnNumber},
    {"SECTPARA", "屏柜参数", ColumnNumber},
    {"STRIPA1", "A屏端子一", ColumnText},
    {"STRIPA2", "A屏端子二", ColumnText},
    {"STRIPA3", "A屏端子三", ColumnText},
    {"STRIPA4", "A屏端子四", ColumnText},
    {"STRIPB1", "B屏端子一", ColumnText},
    {"STRIPB2", "B屏端子二", ColumnText},
    {"STRIPB3", "B屏端子三", ColumnText},
    {"STRIPB4", "B屏端子四", ColumnText},
    {"STRIPINF", "端子说明", ColumnText},
};

static const ColumnSpec kCols_CFGHOST[] = {
    {"ID", "编号", ColumnNumber},
    {"SITEID", "厂站编号", ColumnNumber},
    {"NODEALIAID", "节点别名编号", ColumnNumber},
    {"HOSTNO", "主机号", ColumnNumber},
    {"ISUSED", "是否使用", ColumnNumber},
    {"PROTOCOLID", "规约编号", ColumnNumber},
    {"MASTERSTATIONID", "主站编号", ColumnNumber},
    {"SLAVESTATIONID", "从站编号", ColumnNumber},
    {"DDNO", "调度号", ColumnNumber},
    {"MASTERPORTINSECTID", "主端口所在屏位", ColumnNumber},
    {"SLAVEPORTINSECTID", "从端口所在屏位", ColumnNumber},
    {"RES", "备用", ColumnText},
    {"NETPORTPARAM", "网口参数", ColumnText},
    {"FULLSCALE", "满量程", ColumnNumber},
    {"FILTERYXSTATE", "遥信过滤状态", ColumnNumber},
    {"FILTERYX", "过滤遥信", ColumnText},
    {"CHECKYKLOCK", "遥控闭锁检查", ColumnNumber},
    {"NEWRES", "新备用", ColumnText},
    {"SECTID", "屏柜编号", ColumnNumber},
    {"RESINFO", "备用信息", ColumnText},
    {"HOSTPORTDESCRIPTION", "主机端口描述", ColumnText},
    {"HOSTUPTYPE", "上送类型", ColumnNumber},
    {"HOSTUPSUBTYPE", "上送子类型", ColumnNumber},
    {"UNITFORWARDINFOFILEID", "装置转发信息文件", ColumnNumber},
};

static const ColumnSpec kCols_CFGMODIFYINDEXLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"INDEXID", "索引编号", ColumnNumber},
    {"MODIFYTIME", "修改时间", ColumnDate},
    {"MODIFYCONTENT", "修改内容", ColumnText},
    {"SAVEHISTORY", "保存历史", ColumnNumber},
    {"MODIFYUSER", "修改人", ColumnText},
    {"SAVEUSER", "保存人", ColumnText},
    {"INDEXTYPE", "索引类型", ColumnNumber},
};

static const ColumnSpec kCols_CFGMODIFYLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"INDEXID", "索引编号", ColumnNumber},
    {"TABLETYPE", "表类型", ColumnNumber},
    {"RECORDID", "记录编号", ColumnNumber},
    {"CONTENTBEFORE", "修改前内容", ColumnText},
    {"CONTENTAFTER", "修改后内容", ColumnText},
    {"RES", "备用", ColumnText},
};

static const ColumnSpec kCols_HTMODIFYINFO[] = {
    {"TABLEID", "表编号", ColumnNumber},
    {"RECORDID", "记录编号", ColumnNumber},
    {"ISACK", "已确认", ColumnNumber},
};

static const ColumnSpec kCols_TABLEMODIFYTIME[] = {
    {"TABLEID", "表编号", ColumnNumber},
    {"TABLENAME", "表名", ColumnText},
    {"MODIFYTIME", "修改时间", ColumnDate},
};

static const ColumnSpec kCols_HTUSERLOG[] = {
    {"LOCALID", "本地编号", ColumnNumber},
    {"REMOTEID", "远方编号", ColumnNumber},
    {"USERNAME", "用户名", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"LOGTYPE", "日志类型", ColumnNumber},
    {"LOGTYPENAME", "类型名称", ColumnText},
};

static const ColumnSpec kCols_HTOPERATIONLOG[] = {
    {"LOCALID", "本地编号", ColumnNumber},
    {"REMOTEID", "远方编号", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"CTRLSIGID", "控制信号编号", ColumnNumber},
    {"CTRLSIGNAME", "控制信号名称", ColumnText},
    {"ORIGSTATION", "操作来源", ColumnText},
    {"CTRLTYPE", "控制类型", ColumnNumber},
    {"OPERTYPE", "操作类型", ColumnNumber},
    {"OPERVALUE", "操作值", ColumnNumber},
    {"STARTTIME", "开始时间", ColumnDate},
    {"OPERATORNAME", "操作人", ColumnText},
    {"SUPERVISORNAME", "监护人", ColumnText},
    {"OPERATIONMSG", "操作信息", ColumnText},
    {"OPERATIONRESULT", "操作结果", ColumnText},
    {"FLAGACK", "已确认", ColumnNumber},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_USERLOGINFO[] = {
    {"LOGID", "日志编号", ColumnNumber},
    {"USERID", "用户编号", ColumnNumber},
    {"USERNAME", "用户名", ColumnText},
    {"LOGTIME", "登录时间", ColumnDate},
    {"LOGSTATUS", "登录状态", ColumnNumber},
};

static const ColumnSpec kCols_SERVEREXITLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"EXITDATE", "退出时间", ColumnDate},
};

static const ColumnSpec kCols_SYSINFOTABLE[] = {
    {"ID", "编号", ColumnNumber},
    {"SERVERMODE", "服务器模式", ColumnNumber},
    {"CONTROLSTATE", "控制状态", ColumnNumber},
    {"CFGVERSION", "配置版本", ColumnNumber},
    {"UPDATETIME", "更新时间", ColumnDate},
    {"VERSION", "版本号", ColumnNumber},
    {"HISTORYDATASTOREYEAR", "历史数据保存年数", ColumnNumber},
};

static const ColumnSpec kCols_DBMODIFYVERSION[] = {
    {"ID", "编号", ColumnNumber},
    {"MODIFYFLAG", "修改标志", ColumnNumber},
    {"DBVERSION", "库版本时间", ColumnDate},
    {"MODIFYRESULT", "修改结果", ColumnNumber},
};

static const ColumnSpec kCols_ISA300BAK[] = {
    {"PROCESS_ORDER", "处理顺序", ColumnNumber},
    {"DUPLICATE", "重复标志", ColumnNumber},
    {"JOB_MODE", "作业模式", ColumnText},
    {"OPERATION", "操作", ColumnText},
    {"STATE", "状态", ColumnText},
    {"OBJECT_SCHEMA", "对象模式", ColumnText},
    {"OBJECT_NAME", "对象名称", ColumnText},
    {"OBJECT_TYPE", "对象类型", ColumnText},
    {"START_TIME", "开始时间", ColumnDate},
    {"COMPLETION_TIME", "完成时间", ColumnDate},
    {"COMPLETED_ROWS", "完成行数", ColumnNumber},
    {"ERROR_COUNT", "错误数", ColumnNumber},
    {"USER_FILE_NAME", "用户文件名", ColumnText},
    {"DUMP_FILEID", "转储文件编号", ColumnNumber},
};

static const TableSpec kTables[] = {
    {"CFGSITE", "厂站", kCols_CFGSITE, 5, "SITEID", TableRoleConfig},
    {"CFGBAY", "间隔", kCols_CFGBAY, 8, "BAYID", TableRoleConfig},
    {"CFGEQUIP", "一次设备", kCols_CFGEQUIP, 39, "EQUIPID", TableRoleConfig},
    {"CFGSECTION", "屏柜", kCols_CFGSECTION, 19, "SECTID", TableRoleConfig},
    {"CFGHOST", "主机", kCols_CFGHOST, 24, "ID", TableRoleConfig},
    {"CFGMODIFYINDEXLOG", "修改索引", kCols_CFGMODIFYINDEXLOG, 8, 0, TableRoleHistory},
    {"CFGMODIFYLOG", "修改明细", kCols_CFGMODIFYLOG, 7, 0, TableRoleHistory},
    {"HTMODIFYINFO", "在线修改信息", kCols_HTMODIFYINFO, 3, 0, TableRoleHistory},
    {"TABLEMODIFYTIME", "表修改时间", kCols_TABLEMODIFYTIME, 3, 0, TableRoleHistory},
    {"HTUSERLOG", "用户日志", kCols_HTUSERLOG, 6, 0, TableRoleHistory},
    {"HTOPERATIONLOG", "操作记录", kCols_HTOPERATIONLOG, 18, 0, TableRoleHistory},
    {"USERLOGINFO", "登录记录", kCols_USERLOGINFO, 5, 0, TableRoleHistory},
    {"SERVEREXITLOG", "服务退出记录", kCols_SERVEREXITLOG, 2, 0, TableRoleHistory},
    {"SYSINFOTABLE", "系统信息", kCols_SYSINFOTABLE, 7, 0, TableRoleUpgrade},
    {"DBMODIFYVERSION", "改库版本", kCols_DBMODIFYVERSION, 4, 0, TableRoleUpgrade},
    {"ISA300BAK", "数据泵作业", kCols_ISA300BAK, 14, 0, TableRoleBackup},
};

static const CleanupSpec kCleanup[] = {
    {"HTDAYSTORE_DATA", "YMD", CleanupOlderThan, "日存储数据", "日曲线值。早于保存年限的行可以删除。"},
    {"HISSIGNDATA", "OVERTIME", CleanupClosedOlderThan, "挂牌历史", "只删除已结束且早于保存年限的挂牌。未结束的保留。"},
    {"CFGMODIFYINDEXLOG", "MODIFYTIME", CleanupUnsavedOlderThan, "修改索引", "只删除保存历史为 0、且早于保存年限的行。"},
    {"HTBREAKLIMITLOG", "STARTTIME", CleanupOlderThan, "越限记录", "早于保存年限的越限记录可以删除。"},
    {"HTCOSLOG", "STARTTIME", CleanupOlderThan, "遥信变位记录", "早于保存年限的变位记录可以删除。"},
    {"HTSOELOG", "STARTTIME", CleanupOlderThan, "事件顺序记录", "早于保存年限的事件记录可以删除。"},
    {"HTEQUIPCHECKLOG", "STARTTIME", CleanupOlderThan, "设备检修记录", "早于保存年限的检修记录可以删除。"},
    {"HTFAULTCURVELOG", "STARTTIME", CleanupOlderThan, "故障曲线记录", "早于保存年限的故障曲线记录可以删除。"},
    {"HTFAULTREMLOG", "STARTTIME", CleanupOlderThan, "事故追忆记录", "早于保存年限的事故追忆记录可以删除。"},
    {"HTOPERATIONLOG", "STARTTIME", CleanupOlderThan, "操作记录", "早于保存年限的操作记录可以删除。"},
    {"HTRLYSELFCHECKLOG", "STARTTIME", CleanupOlderThan, "保护自检记录", "早于保存年限的保护自检记录可以删除。"},
    {"HTRLYSETTINGCONSISTLOG", "STARTTIME", CleanupOlderThan, "定值一致性记录", "早于保存年限的定值一致性记录可以删除。"},
    {"HTRLYSETTINGLOG", "STARTTIME", CleanupOlderThan, "定值记录", "早于保存年限的定值记录可以删除。"},
    {"HTRLYSOELOG", "STARTTIME", CleanupOlderThan, "保护事件记录", "早于保存年限的保护事件记录可以删除。"},
    {"HTRLYWAVEANDLOGICLOG", "RECORDTIME", CleanupOlderThan, "录波与逻辑记录", "早于保存年限的录波记录可以删除。"},
    {"HTUSERLOG", "STARTTIME", CleanupOlderThan, "用户日志", "早于保存年限的用户日志可以删除。"},
    {"HTVQCLOG", "ACTTIME", CleanupOlderThan, "电压无功记录", "早于保存年限的电压无功记录可以删除。"},
    {"HTAGVCFILE", "HTAGVCFILEDATE", CleanupOlderThan, "自动发电电压文件", "早于保存年限的文件记录可以删除。"},
    {"SERVEREXITLOG", "EXITDATE", CleanupOlderThan, "服务退出记录", "早于保存年限的退出记录可以删除。"},
    {"USERLOGINFO", "LOGTIME", CleanupOlderThan, "登录记录", "早于保存年限的登录记录可以删除。"},
    {"WFHISTORYTICKET", "STARTTIME", CleanupOlderThan, "历史操作票", "早于保存年限的历史操作票可以删除。"},
    {"HTDAYSTORE", "", CleanupCatalogOnly, "日存储定义", "这是存储定义，没有时间列，只预览，不删除。"},
};

static const char *const kExtraTables[] = {
    "HTDAYSTORE_DATA",
    "HISSIGNDATA",
    "HTBREAKLIMITLOG",
    "HTCOSLOG",
    "HTSOELOG",
    "HTEQUIPCHECKLOG",
    "HTFAULTCURVELOG",
    "HTFAULTREMLOG",
    "HTRLYSELFCHECKLOG",
    "HTRLYSETTINGCONSISTLOG",
    "HTRLYSETTINGLOG",
    "HTRLYSOELOG",
    "HTRLYWAVEANDLOGICLOG",
    "HTVQCLOG",
    "HTAGVCFILE",
    "WFHISTORYTICKET",
    "HTDAYSTORE",
};

} // namespace

const TableSpec *allTables(int *count)
{
    if (count) {
        *count = int(sizeof(kTables) / sizeof(kTables[0]));
    }
    return kTables;
}

const TableSpec *findTable(const QString &sqlName)
{
    const QString key = sqlName.trimmed().toUpper();
    const int count = int(sizeof(kTables) / sizeof(kTables[0]));
    for (int i = 0; i < count; ++i) {
        if (key == QLatin1String(kTables[i].sqlName)) {
            return &kTables[i];
        }
    }
    return 0;
}

QVector<const TableSpec *> tablesWithRole(int role)
{
    QVector<const TableSpec *> found;
    const int count = int(sizeof(kTables) / sizeof(kTables[0]));
    for (int i = 0; i < count; ++i) {
        if ((kTables[i].role & role) != 0) {
            found.append(&kTables[i]);
        }
    }
    return found;
}

bool isKnownTable(const QString &sqlName)
{
    if (findTable(sqlName) != 0) {
        return true;
    }
    const QString key = sqlName.trimmed().toUpper();
    const int extraCount = int(sizeof(kExtraTables) / sizeof(kExtraTables[0]));
    for (int i = 0; i < extraCount; ++i) {
        if (key == QLatin1String(kExtraTables[i])) {
            return true;
        }
    }
    const int cleanCount = int(sizeof(kCleanup) / sizeof(kCleanup[0]));
    for (int i = 0; i < cleanCount; ++i) {
        if (key == QLatin1String(kCleanup[i].table)) {
            return true;
        }
    }
    return false;
}

QStringList knownTableNames()
{
    QStringList names;
    const int count = int(sizeof(kTables) / sizeof(kTables[0]));
    for (int i = 0; i < count; ++i) {
        names.append(QString::fromLatin1(kTables[i].sqlName));
    }
    const int extraCount = int(sizeof(kExtraTables) / sizeof(kExtraTables[0]));
    for (int i = 0; i < extraCount; ++i) {
        const QString name = QString::fromLatin1(kExtraTables[i]);
        if (!names.contains(name)) {
            names.append(name);
        }
    }
    return names;
}

const CleanupSpec *cleanupSpecs(int *count)
{
    if (count) {
        *count = int(sizeof(kCleanup) / sizeof(kCleanup[0]));
    }
    return kCleanup;
}

QString columnHeader(const ColumnSpec &column)
{
    return trLine(column.header);
}

QString tableTitle(const TableSpec &table)
{
    return trLine(table.title);
}

QString cleanupTitle(const CleanupSpec &spec)
{
    return trLine(spec.title);
}

QString cleanupNote(const CleanupSpec &spec)
{
    return trLine(spec.note);
}

QString timeColumnHeader(const QString &sqlName)
{
    if (sqlName == QLatin1String("YMD")) {
        return trLine("年月日");
    }
    if (sqlName == QLatin1String("OVERTIME")) {
        return trLine("结束时间");
    }
    if (sqlName == QLatin1String("MODIFYTIME")) {
        return trLine("修改时间");
    }
    if (sqlName == QLatin1String("STARTTIME")) {
        return trLine("开始时间");
    }
    if (sqlName == QLatin1String("RECORDTIME")) {
        return trLine("录波时间");
    }
    if (sqlName == QLatin1String("ACTTIME")) {
        return trLine("动作时间");
    }
    if (sqlName == QLatin1String("HTAGVCFILEDATE")) {
        return trLine("文件日期");
    }
    if (sqlName == QLatin1String("EXITDATE")) {
        return trLine("退出时间");
    }
    if (sqlName == QLatin1String("LOGTIME")) {
        return trLine("登录时间");
    }
    return QString();
}

bool isSafeIdent(const QString &name)
{
    if (name.isEmpty()) {
        return false;
    }
    const ushort first = name.at(0).unicode();
    if (!((first >= 'A' && first <= 'Z') || first == '_')) {
        return false;
    }
    for (int i = 1; i < name.size(); ++i) {
        const ushort ch = name.at(i).unicode();
        const bool ok = (ch >= 'A' && ch <= 'Z')
            || (ch >= '0' && ch <= '9')
            || ch == '_';
        if (!ok) {
            return false;
        }
    }
    return true;
}

const ColumnSpec *findColumn(const TableSpec &table, const QString &sqlName)
{
    const QString key = sqlName.trimmed().toUpper();
    for (int i = 0; i < table.columnCount; ++i) {
        if (key == QLatin1String(table.columns[i].sqlName)) {
            return &table.columns[i];
        }
    }
    return 0;
}

} // namespace dbmaint
} // namespace arp
