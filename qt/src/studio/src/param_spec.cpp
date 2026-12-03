#include "arp/studio/param_spec.h"

#include "column_labels.h"
#include "field_rules.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_store.h"
#include "studio_ui.h"

#include <QStringList>

namespace arp {
namespace studio {

namespace {

ParamSpec text(const char *column, const QString &label, const QString &note = QString()) {
    ParamSpec spec;
    spec.column = QLatin1String(column);
    spec.label = label;
    spec.kind = ParamKind::Text;
    spec.note = note;
    return spec;
}

ParamSpec number(const char *column, const QString &label, const QString &unit = QString()) {
    ParamSpec spec = text(column, label);
    spec.kind = ParamKind::Number;
    spec.unit = unit;
    return spec;
}

ParamSpec integer(const char *column, const QString &label, const QString &unit = QString()) {
    ParamSpec spec = text(column, label);
    spec.kind = ParamKind::Integer;
    spec.unit = unit;
    return spec;
}

ParamSpec ranged(const char *column, const QString &label, const QString &unit, qlonglong low,
                 qlonglong high) {
    ParamSpec spec = integer(column, label, unit);
    spec.hasRange = true;
    spec.minimum = low;
    spec.maximum = high;
    return spec;
}

/* 下拉框的取值按 NS3000 下拉框里的顺序取 0、1、2……，见 README「推断」。 */
ParamSpec listed(const char *column, const QString &label, const QStringList &texts) {
    ParamSpec spec = text(column, label);
    spec.kind = ParamKind::Choice;
    for (int i = 0; i < texts.size(); ++i) {
        ParamChoice choice;
        choice.value = QString::number(i);
        choice.text = texts.at(i);
        spec.choices.append(choice);
    }
    return spec;
}

/* 复选框：0 不选，1 选中。 */
ParamSpec flag(const char *column, const QString &label) {
    return listed(column, label, QStringList() << StudioUi::tr("否") << StudioUi::tr("是"));
}

ParamSpec onOff(const char *column, const QString &label) {
    return listed(column, label, QStringList() << StudioUi::tr("退出") << StudioUi::tr("投入"));
}

ParamSpec sourced(const char *column, const QString &label, ParamSource source) {
    ParamSpec spec = text(column, label);
    spec.kind = ParamKind::Choice;
    spec.source = source;
    return spec;
}

/* 关联遥信：-1 表示未配置（与 SYSINFOTABLE、CFGBAY 里这类列的缺省值一致）。 */
ParamSpec digital(const char *column, const QString &label) {
    ParamSpec spec = sourced(column, label, ParamSource::Digital);
    ParamChoice none;
    none.value = QStringLiteral("-1");
    none.text = StudioUi::tr("未配置");
    spec.choices.append(none);
    return spec;
}

ParamSpec address(const char *column, const QString &label) {
    ParamSpec spec = text(column, label, StudioUi::tr("IPv4 地址"));
    spec.ipAddress = true;
    return spec;
}

QVector<ParamSpec> systemSpecs() {
    QVector<ParamSpec> specs;
    specs << text("PROJECTNAME", StudioUi::tr("工程名称"));
    specs << integer("NORMALDAYS", StudioUi::tr("安全运行天数"), StudioUi::tr("天"));
    specs << number("VERSION", StudioUi::tr("监控系统版本"));
    specs.last().note = StudioUi::tr("非负数");
    specs << digital("EVENTSIGNALID", StudioUi::tr("事故总信号"));
    specs << digital("REMOTELOCALYXID", StudioUi::tr("后台遥控远方/就地状态信号"));
    specs << digital("DUALCTRLID", StudioUi::tr("双机遥控投退虚信号"));
    specs << onOff("ISCVTEXIST", StudioUi::tr("CVT 功能投退"));
    specs << onOff("VQCON", StudioUi::tr("VQC 功能投退"));
    specs << onOff("AGVCON", StudioUi::tr("AGVC 功能投退"));
    return specs;
}

QVector<ParamSpec> serverSpecs() {
    QVector<ParamSpec> specs;
    specs << listed("NETMODE", StudioUi::tr("网络属性"),
                    QStringList() << StudioUi::tr("单网") << StudioUi::tr("双网"));
    // 对齐 NS3000 的服务器运行参数：主备服务器、主备前置是「否 /
    // 是」，默认主服务器只列服务器类节点，后台校时设置是「不接受校时」或某个前置逻辑节点。
    specs << listed(
        "SERVERMODE", StudioUi::tr("主备服务器模式"),
        QStringList() << StudioUi::tr("否（单服务器）") << StudioUi::tr("是（主备双服务器）"));
    specs << listed(
        "FRONTERMODE", StudioUi::tr("主备前置机模式"),
        QStringList() << StudioUi::tr("否（单前置）") << StudioUi::tr("是（主备双前置）"));
    ParamSpec mainServer =
        sourced("DEFAULTMAINSERVER", StudioUi::tr("默认主服务器"), ParamSource::NodeName);
    mainServer.filterColumn = QStringLiteral("NODETYPE");
    mainServer.filterValue = QStringLiteral("2");
    specs << mainServer;
    ParamSpec checkTime =
        sourced("CHECKTIMEALIAFRONTER", StudioUi::tr("后台校时设置"), ParamSource::FrontAlias);
    // 0 为不接受校时（前置逻辑号从 1 编起；取值待现场确认）。
    checkTime.choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("不接受校时")});
    specs << checkTime;
    specs << listed("STATIONZF", StudioUi::tr("后台转发功能"),
                    QStringList() << StudioUi::tr("不使用") << StudioUi::tr("使用"));
    specs << text("FAULTREMCFG", StudioUi::tr("事故追忆配置"),
                  StudioUi::tr("加载,采样间隔(1～60),事故前点(1～1200),事故后点(1～1200)"));
    specs << ranged("HISTORYDATASTOREYEAR", StudioUi::tr("历史数据存储时限"), StudioUi::tr("年"),
                    1, 15);
    specs << text("VALLEY", StudioUi::tr("电量谷时段"), StudioUi::tr("起止时间 HH:mm，逗号分隔"));
    specs << text("PEAK", StudioUi::tr("电量峰时段"), StudioUi::tr("起止时间 HH:mm，逗号分隔"));
    specs << integer("SOECOSDELAY", StudioUi::tr("通讯机上送双点中间态延时判断"));
    return specs;
}

void addAutoAck(QVector<ParamSpec> *specs, const char *numColumn, const char *timeColumn,
                const QString &name) {
    *specs << ranged(numColumn, StudioUi::tr("%1自动确认数目").arg(name), StudioUi::tr("条"), 0,
                     2000);
    if (timeColumn != nullptr) {
        *specs << ranged(timeColumn, StudioUi::tr("%1自动确认定时").arg(name),
                         StudioUi::tr("分钟"), 0, 200);
        specs->last().note = StudioUi::tr("0 表示不定时确认");
    }
}

QVector<ParamSpec> clientSpecs() {
    QVector<ParamSpec> specs;
    specs << flag("YKOPERCHECK", StudioUi::tr("遥控操作验证"));
    specs << flag("YKMON", StudioUi::tr("遥控监护"));
    specs << flag("YTOPERCHECK", StudioUi::tr("遥调操作验证"));
    specs << flag("YTMON", StudioUi::tr("遥调监护"));
    specs << flag("YSOPERCHECK", StudioUi::tr("遥设操作验证"));
    specs << flag("YSMON", StudioUi::tr("遥设监护"));
    specs << flag("RLYSETOPERCHECK", StudioUi::tr("修改定值操作验证"));
    specs << flag("RLYSETMON", StudioUi::tr("修改定值监护"));
    specs << flag("RLYRESETOPERCHECK", StudioUi::tr("装置复归操作验证"));
    specs << flag("RLYRESETMON", StudioUi::tr("装置复归监护"));
    specs << flag("GOONYT", StudioUi::tr("遥调结束后继续进行升降操作"));
    specs << flag("ACKALARMNEEDUSERCHECK", StudioUi::tr("客户端操作需要操作人登录"));
    specs << integer("OPERTIMEOUT", StudioUi::tr("操作命令超时时间"));
    specs << listed("CONTROLSTATE", StudioUi::tr("控件多态设定"),
                    QStringList() << StudioUi::tr("三态") << StudioUi::tr("四态"));
    specs << integer("CHECKCHANGELESS", StudioUi::tr("遥测长时间不刷新置无效时间"),
                     StudioUi::tr("秒"));
    specs << flag("CLEARDRAWOBJANDALARMVOICE", StudioUi::tr("信号告警恢复自动清除相关控件闪烁"));
    specs << ranged("ALALMAGAINDELAYTIME", StudioUi::tr("再告警时间间隔"), StudioUi::tr("秒"), 0,
                    3600);
    specs << ranged("TIMEOFFAULTYXCOSKEEPALIVE", StudioUi::tr("事故信号产生后判事故跳闸有效时间"),
                    StudioUi::tr("秒"), 1, 15);
    specs << ranged("COUNTSTATISTICSCALE", StudioUi::tr("信号动作次数统计单位"),
                    StudioUi::tr("小时"), 1, 24);
    specs << ranged("COUNTSTATISTICDAYSTARTTIME", StudioUi::tr("信号动作次数统计开始时间"),
                    StudioUi::tr("时"), 0, 23);
    addAutoAck(&specs, "AUTOACKCOSNUM", "AUTOACKCOSTIME", StudioUi::tr("遥信变位"));
    addAutoAck(&specs, "AUTOACKSOENUM", "AUTOACKSOETIME", StudioUi::tr("SOE 事件"));
    addAutoAck(&specs, "AUTOACKRLYEVENTNUM", "AUTOACKRLYEVENTTIME", StudioUi::tr("保护事件"));
    addAutoAck(&specs, "AUTOACKOVERLIMITNUM", "AUTOACKOVERLIMITTIME", StudioUi::tr("越限告警"));
    addAutoAck(&specs, "AUTOACKSELFCHECKNUM", "AUTOACKSELFCHECKTIME", StudioUi::tr("装置自检"));
    addAutoAck(&specs, "AUTOACKSYSTEMERRORNUM", "AUTOACKSYSTEMERRORTIME",
               StudioUi::tr("系统信息"));
    addAutoAck(&specs, "AUTOACKVQCNUM", "AUTOACKVQCTIME", StudioUi::tr("VQC 事件"));
    addAutoAck(&specs, "AUTOACKOPERATIONNUM", nullptr, StudioUi::tr("操作记录"));
    specs << flag("YTYKOPERPERSONCHECK", StudioUi::tr("遥控遥调操作员验证"));
    specs << flag("YTYKMONPERSONCHECK", StudioUi::tr("遥控遥调监护员验证"));
    specs << flag("FORCEOPENORCLOSECHECK", StudioUi::tr("强投或强分验证"));
    return specs;
}

QVector<ParamSpec> relaySpecs() {
    QVector<ParamSpec> specs;
    specs << flag("RELAYINFOUSECNET", StudioUi::tr("保护工程师站使用 C 网"));
    specs << flag("WAVEUSENETDISK", StudioUi::tr("保护工程师站从网络硬盘取录波"));
    specs << address("NETDISKIP", StudioUi::tr("网络硬盘 IP 地址"));
    specs << text("WAVENETDISKROOTDIR", StudioUi::tr("网络硬盘录波文件目录"));
    return specs;
}

QVector<ParamSpec> wfSpecs() {
    QVector<ParamSpec> specs;
    specs << listed("WFTYPE", StudioUi::tr("五防类型"),
                    QStringList() << StudioUi::tr("一体化五防") << StudioUi::tr("外厂家五防"));
    specs << digital("WFLOCKYXID", StudioUi::tr("五防闭锁遥信"));
    return specs;
}

QVector<ParamSpec> wfCommSpecs() {
    QVector<ParamSpec> specs;
    specs << flag("ISWFHOSTEXIST", StudioUi::tr("使用五防主机"));
    specs << listed("PROTOCOLTYPE", StudioUi::tr("通讯规约"),
                    QStringList() << StudioUi::tr("珠海优特 CDT 规约（五防主机主动请求遥控版本）")
                                  << StudioUi::tr("珠海共创 CDT 规约（五防主机主动请求遥控版本）")
                                  << StudioUi::tr("东方电子五防规约（五防主机主动请求遥控版本）")
                                  << StudioUi::tr("四方五防规约（监控主机主动请求遥控版本）")
                                  << StudioUi::tr("XT9712 五防规约（五防主机主动请求遥控版本）")
                                  << StudioUi::tr("XTNew 五防规约（监控主机主动请求遥控版本）"));
    specs << sourced("RELATEDWFUNITID", StudioUi::tr("五防虚装置"), ParamSource::Unit);
    specs << listed("COMMTYPE", StudioUi::tr("通讯方式"),
                    QStringList() << StudioUi::tr("网络 UDP") << StudioUi::tr("网络 TCP（监控作服务器）")
                                  << StudioUi::tr("网络 TCP（监控作客户端）")
                                  << StudioUi::tr("串口 232"));
    specs << address("IP_A", StudioUi::tr("A 网 IP 地址"));
    specs << address("IP_B", StudioUi::tr("B 网 IP 地址"));
    specs << ranged("LOCALPORT", StudioUi::tr("本机端口"), QString(), 0, 65535);
    specs << ranged("WFHOSTPORT", StudioUi::tr("五防主机端口"), QString(), 0, 65535);
    specs << integer("COMNO", StudioUi::tr("串口号"));
    specs << integer("BAUDRATE", StudioUi::tr("波特率"));
    specs << integer("DATABITS", StudioUi::tr("数据位"));
    specs << integer("STOPBITS", StudioUi::tr("停止位"));
    specs << integer("PARITY", StudioUi::tr("校验位"));
    return specs;
}

/* 点分十进制的 IPv4：四段，每段 0～255。 */
bool isIpv4(const QString &text) {
    const QStringList parts = text.split(QLatin1Char('.'));
    if (parts.size() != 4) {
        return false;
    }
    for (int i = 0; i < parts.size(); ++i) {
        bool ok = false;
        const int value = parts.at(i).toInt(&ok);
        if (!ok || parts.at(i).isEmpty() || parts.at(i).size() > 3 || value < 0 || value > 255) {
            return false;
        }
    }
    return true;
}

QString choiceText(const QVector<ParamChoice> &choices, const QString &value) {
    for (int i = 0; i < choices.size(); ++i) {
        if (sameKey(choices.at(i).value, value)) {
            return choices.at(i).text;
        }
    }
    return QString();
}

void appendRows(QVector<ParamChoice> *choices, const StudioStore *store, const char *table,
                const char *keyColumn, const char *nameColumn, bool nameIsValue,
                const ParamSpec *spec = nullptr) {
    const QString tableName = QLatin1String(table);
    const int rows = store->rowCount(tableName);
    const bool filtered = spec != nullptr && !spec->filterColumn.isEmpty();
    for (int r = 0; r < rows; ++r) {
        if (filtered && store->cell(tableName, r, spec->filterColumn).trimmed() !=
                            spec->filterValue.trimmed()) {
            continue;
        }
        const QString key = store->cell(tableName, r, QLatin1String(keyColumn));
        const QString name = store->cell(tableName, r, QLatin1String(nameColumn));
        ParamChoice choice;
        choice.value = nameIsValue ? name : key;
        choice.text = nameIsValue ? name : key + QStringLiteral("  ") + name;
        choices->append(choice);
    }
}

}  // namespace

QVector<SysParamPage> sysParamPages() {
    QVector<SysParamPage> pages;
    const struct {
        const char *which;
        QString title;
        const char *table;
    } items[] = {
        {"system", StudioUi::tr("系统参数"), "SYSINFOTABLE"},
        {"server", StudioUi::tr("后台服务器运行参数"), "SYSINFOTABLE"},
        {"client", StudioUi::tr("后台客户端运行参数"), "SYSINFOTABLE"},
        {"relay", StudioUi::tr("保护工程师站运行参数"), "SYSINFOTABLE"},
        {"wf", StudioUi::tr("五防系统参数"), "SYSINFOTABLE"},
        {"wfcomm", StudioUi::tr("五防通讯配置"), "WFHOSTCFG"},
    };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
        SysParamPage page;
        page.which = QLatin1String(items[i].which);
        page.title = items[i].title;
        page.table = QLatin1String(items[i].table);
        pages.append(page);
    }
    return pages;
}

QVector<ParamSpec> sysParamSpecs(const QString &which) {
    if (which == QLatin1String("system")) {
        return systemSpecs();
    }
    if (which == QLatin1String("server")) {
        return serverSpecs();
    }
    if (which == QLatin1String("client")) {
        return clientSpecs();
    }
    if (which == QLatin1String("relay")) {
        return relaySpecs();
    }
    if (which == QLatin1String("wf")) {
        return wfSpecs();
    }
    if (which == QLatin1String("wfcomm")) {
        return wfCommSpecs();
    }
    return QVector<ParamSpec>();
}

bool isCommNodeType(int nodeType) {
    return nodeType == 1 || nodeType == 9 || nodeType == 11 || nodeType == 12 || nodeType == 13 ||
           nodeType == 14;
}

bool isCommNodeType(const QString &raw) {
    bool ok = false;
    const int value = raw.trimmed().toInt(&ok);
    return ok && isCommNodeType(value);
}

QVector<ParamSpec> nodeParamSpecs(bool commOnly) {
    QVector<ParamSpec> specs;
    specs << text("NODENAME", StudioUi::tr("节点名称"));
    specs << text("NODEALIANAME", StudioUi::tr("节点别名"));
    specs << integer("NODEALIAID", StudioUi::tr("节点逻辑号"));
    specs << sourced("SITEID", StudioUi::tr("隶属厂站"), ParamSource::Site);
    specs << listed("NODETYPE", StudioUi::tr("服务器类型"),
                    QStringList() << StudioUi::tr("未配置") << StudioUi::tr("前置机")
                                  << StudioUi::tr("服务器") << StudioUi::tr("客户端")
                                  << StudioUi::tr("配置客户端") << StudioUi::tr("网关")
                                  << StudioUi::tr("浏览客户端") << StudioUi::tr("保护工程师站")
                                  << StudioUi::tr("WEB 服务器") << StudioUi::tr("远动工作站")
                                  << StudioUi::tr("五防客户端") << StudioUi::tr("总控")
                                  << StudioUi::tr("规约转换器") << StudioUi::tr("保护管理机")
                                  << StudioUi::tr("保信子站"));
    specs << address("NODEIP1", StudioUi::tr("A 网地址"));
    specs << address("NODEIP2", StudioUi::tr("B 网地址"));
    specs << address("NODEIP3", StudioUi::tr("C 网地址"));
    specs << digital("CARD1YXID", StudioUi::tr("A 网网卡状态信号"));
    specs << digital("CARD2YXID", StudioUi::tr("B 网网卡状态信号"));
    specs << digital("CARD3YXID", StudioUi::tr("C 网网卡状态信号"));
    ParamSpec role = text("HOSTSLAVEPROP", StudioUi::tr("主备属性"));
    role.kind = ParamKind::Choice;
    role.choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("备机")});
    role.choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("主机")});
    specs << role;
    specs << listed("BDOUBLENET", StudioUi::tr("双网"),
                    QStringList() << StudioUi::tr("单网") << StudioUi::tr("双网"));
    if (commOnly) {
        specs << flag("SERVERLINKYD", StudioUi::tr("后台 SCADA 主动连接该通讯节点"));
        specs << flag("DOUBLEMAINORMAINSLAVE",
                      StudioUi::tr("远动工作站/总控/保信子站双主运行模式"));
    }
    return specs;
}

QVector<ParamSpec> tableParamSpecs(const QString &table, const QStringList &skip) {
    QVector<ParamSpec> specs;
    const TableDef *def = findTable(table);
    for (int i = 0; def != nullptr && i < def->columns.size(); ++i) {
        const ColumnDef &column = def->columns.at(i);
        if (column.kind == ColumnKind::Blob || skip.contains(column.name)) {
            continue;
        }
        ParamSpec spec;
        spec.column = column.name;
        spec.label = columnLabel(column.name);
        spec.kind = column.kind == ColumnKind::Number ? ParamKind::Number : ParamKind::Text;
        if (column.name == def->primaryKey) {
            spec.kind = ParamKind::ReadOnly;
        } else if (column.name == QLatin1String("SITEID")) {
            spec.kind = ParamKind::Choice;
            spec.source = ParamSource::Site;
        } else if (column.name == QLatin1String("BAYID")) {
            spec.kind = ParamKind::Choice;
            spec.source = ParamSource::Bay;
        } else if (column.name == QLatin1String("UNITMODELID")) {
            spec.kind = ParamKind::Choice;
            spec.source = ParamSource::UnitModel;
        } else if (column.kind == ColumnKind::Date) {
            spec.note = QStringLiteral("yyyy-MM-dd HH:mm:ss");
        }
        specs.append(spec);
    }
    return specs;
}

QString rangeText(const ParamSpec &spec, const ColumnDef *column) {
    QStringList parts;
    if (spec.hasRange) {
        parts.append(StudioUi::tr("%1～%2").arg(spec.minimum).arg(spec.maximum));
    } else if (spec.kind == ParamKind::Choice && spec.source == ParamSource::None) {
        QStringList texts;
        for (int i = 0; i < spec.choices.size(); ++i) {
            texts.append(spec.choices.at(i).text);
        }
        parts.append(texts.join(QStringLiteral(" / ")));
    } else if (spec.source == ParamSource::Digital) {
        parts.append(StudioUi::tr("遥信点"));
    } else if (spec.source == ParamSource::Analog) {
        parts.append(StudioUi::tr("遥测点"));
    } else if (spec.source == ParamSource::Control) {
        parts.append(StudioUi::tr("遥控点"));
    } else if (spec.source == ParamSource::ArpSet) {
        parts.append(StudioUi::tr("遥设点"));
    } else if (spec.source == ParamSource::Equip) {
        parts.append(StudioUi::tr("一次设备"));
    } else if (spec.kind == ParamKind::Integer) {
        parts.append(StudioUi::tr("整数"));
    } else if (column != nullptr && column->kind == ColumnKind::Text && column->length > 0 &&
               spec.kind != ParamKind::Choice) {
        parts.append(StudioUi::tr("最长 %1 字").arg(column->length));
    }
    if (!spec.note.isEmpty()) {
        parts.append(spec.note);
    }
    return parts.join(QStringLiteral("；"));
}

QVector<ParamChoice> choicesOf(const ParamSpec &spec, const StudioStore *store) {
    QVector<ParamChoice> choices = spec.choices;
    if (store == nullptr) {
        return choices;
    }
    switch (spec.source) {
    case ParamSource::Digital:
        appendRows(&choices, store, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME", false, &spec);
        break;
    case ParamSource::Analog:
        appendRows(&choices, store, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME", false, &spec);
        break;
    case ParamSource::Control:
        appendRows(&choices, store, "RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME", false, &spec);
        break;
    case ParamSource::ArpSet:
        appendRows(&choices, store, "ARPSET", "YSSIGNALID", "YSSIGNALNAME", false, &spec);
        break;
    case ParamSource::Site:
        appendRows(&choices, store, "CFGSITE", "SITEID", "SITENAME", false);
        break;
    case ParamSource::Bay:
        appendRows(&choices, store, "CFGBAY", "BAYID", "BAYNAME", false, &spec);
        break;
    case ParamSource::Equip:
        appendRows(&choices, store, "CFGEQUIP", "EQUIPID", "EQUIPNAME", false, &spec);
        break;
    case ParamSource::Unit:
        appendRows(&choices, store, "RTUNITINFO", "UNITID", "UNITNAME", false);
        break;
    case ParamSource::UnitModel:
        appendRows(&choices, store, "CFGUNITMODEL", "UNITMODELID", "UNITMODELNAME", false);
        break;
    case ParamSource::NodeName:
        appendRows(&choices, store, "RTNODEINFO", "NODEID", "NODENAME", true, &spec);
        break;
    case ParamSource::FrontAlias: {
        const QString nodes = QStringLiteral("RTNODEINFO");
        QStringList seen;
        for (int r = 0; r < store->rowCount(nodes); ++r) {
            const QString alias = store->cell(nodes, r, QStringLiteral("NODEALIAID")).trimmed();
            if (alias.isEmpty() || seen.contains(alias) ||
                !isCommNodeType(store->cell(nodes, r, QStringLiteral("NODETYPE")))) {
                continue;
            }
            seen.append(alias);
            const QString name = store->cell(nodes, r, QStringLiteral("NODEALIANAME")).trimmed();
            choices.append(
                ParamChoice{alias, name.isEmpty() ? alias : alias + QStringLiteral("  ") + name});
        }
        break;
    }
    case ParamSource::None:
        break;
    }
    return choices;
}

QString displayText(const ParamSpec &spec, const StudioStore *store, const QString &value) {
    if (spec.kind != ParamKind::Choice) {
        return value;
    }
    const QString known = choiceText(choicesOf(spec, store), value);
    if (!known.isEmpty()) {
        return known;
    }
    return value.isEmpty() ? QString() : StudioUi::tr("%1（不在选项中）").arg(value);
}

QString checkParam(const ParamSpec &spec, const QString &table, const QString &value) {
    const TableDef *def = findTable(table);
    const int index = def == nullptr ? -1 : def->indexOf(spec.column);
    if (index < 0) {
        return StudioUi::tr("%1 没有列 %2").arg(table, spec.column);
    }
    const ColumnDef &column = def->columns.at(index);
    const auto withHint = [&spec, &column](const QString &base) {
        QStringList hints;
        if (!spec.unit.isEmpty()) {
            hints.append(StudioUi::tr("单位：%1").arg(spec.unit));
        }
        const QString range = rangeText(spec, &column);
        if (!range.isEmpty()) {
            hints.append(StudioUi::tr("取值范围：%1").arg(range));
        }
        return hints.isEmpty() ? base : StudioUi::tr("%1（%2）").arg(base, hints.join(QStringLiteral("；")));
    };
    QString error;
    QString normalized;
    if (!checkField(table, column, column.name == def->primaryKey, value, &normalized, &error)) {
        return withHint(error);
    }
    if (spec.kind == ParamKind::Integer && !normalized.isEmpty()) {
        bool ok = false;
        canonicalInteger(normalized, &ok);
        if (!ok) {
            return withHint(StudioUi::tr("%1 应为整数").arg(spec.label));
        }
    }
    if (spec.hasRange && !normalized.isEmpty()) {
        const qlonglong number = normalized.toLongLong();
        if (number < spec.minimum || number > spec.maximum) {
            if (!spec.unit.isEmpty()) {
                return StudioUi::tr("%1 应在 %2～%3 %4 之间")
                    .arg(spec.label)
                    .arg(spec.minimum)
                    .arg(spec.maximum)
                    .arg(spec.unit);
            }
            return StudioUi::tr("%1 应在 %2～%3 之间").arg(spec.label).arg(spec.minimum).arg(
                spec.maximum);
        }
    }
    if (spec.ipAddress && !normalized.isEmpty() && !isIpv4(normalized)) {
        return StudioUi::tr("%1 不是 IPv4 地址").arg(spec.label);
    }
    return QString();
}

}  // namespace studio
}  // namespace arp
