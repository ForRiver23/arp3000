#include "arp/realtime/column_spec.h"

#include <QObject>
#include <QtGlobal>

// 列名与 oracle_structure.sql 一致，一列不漏、不多。
// 界面顺序把实时值、状态、越限和 CALCID 放在前面，其余列仍按原表顺序接在后面。

namespace arp {
namespace realtime {

namespace {

const ColumnSpec kAnalogColumns[] = {
    {"YCSIGNALID", QT_TR_NOOP("遥测信号标识"), ColumnKind::Integer, 0},
    {"YCSIGNALNAME", QT_TR_NOOP("信号名称"), ColumnKind::Text, 0},
    {"REALVALUE", QT_TR_NOOP("实时值"), ColumnKind::Real, 0},
    {"STATUS", QT_TR_NOOP("品质"), ColumnKind::Integer, 0},
    {"BREAKLIMIT", QT_TR_NOOP("越限"), ColumnKind::Integer, 0},
    {"ALARMTOP", QT_TR_NOOP("告警上限"), ColumnKind::Real, 0},
    {"ALARMBOTTOM", QT_TR_NOOP("告警下限"), ColumnKind::Real, 0},
    {"ALARMHITOP", QT_TR_NOOP("上上限"), ColumnKind::Real, 0},
    {"ALARMLOWBOTTOM", QT_TR_NOOP("下下限"), ColumnKind::Real, 0},
    {"ALARMTOPDEATH", QT_TR_NOOP("上限死区"), ColumnKind::Real, 0},
    {"ALARMBOTTOMDEATH", QT_TR_NOOP("下限死区"), ColumnKind::Real, 0},
    {"ALARMHITOPDEATH", QT_TR_NOOP("上上限死区"), ColumnKind::Real, 0},
    {"ALARMLOWBOTTOMDEATH", QT_TR_NOOP("下下限死区"), ColumnKind::Real, 0},
    {"ALARMCHANGEVALUE", QT_TR_NOOP("变化告警门槛"), ColumnKind::Real, 0},
    {"CALCID", QT_TR_NOOP("计算公式标识"), ColumnKind::Integer, 0},
    {"VALUEOLD", QT_TR_NOOP("上次值"), ColumnKind::Real, 0},
    {"DVALUE", QT_TR_NOOP("差值"), ColumnKind::Real, 0},
    {"CURRENTTIMETAG", QT_TR_NOOP("时标"), ColumnKind::Time, 0},
    {"ABNORMALTIMES", QT_TR_NOOP("异常次数"), ColumnKind::Integer, 0},
    {"ALARMAVAILBLE", QT_TR_NOOP("告警允许"), ColumnKind::Integer, 0},
    {"ALARMGRADE", QT_TR_NOOP("告警等级"), ColumnKind::Integer, 0},
    {"ALARMFLASHFLAG", QT_TR_NOOP("告警闪烁标志"), ColumnKind::Integer, 0},
    {"ALARMDELAYTIMER", QT_TR_NOOP("告警延时"), ColumnKind::Integer, 0},
    {"ALARMPICID", QT_TR_NOOP("告警画面标识"), ColumnKind::Integer, 0},
    {"SITEID", QT_TR_NOOP("厂站标识"), ColumnKind::Integer, 0},
    {"BAYID", QT_TR_NOOP("间隔标识"), ColumnKind::Integer, 0},
    {"EQUIPID", QT_TR_NOOP("设备标识"), ColumnKind::Integer, 0},
    {"PROPERTY", QT_TR_NOOP("信号属性"), ColumnKind::Integer, 0},
    {"SIGNALGRADE", QT_TR_NOOP("信号等级"), ColumnKind::Integer, 0},
    {"TYPE", QT_TR_NOOP("信号类型"), ColumnKind::Integer, 0},
    {"NODEALIAID", QT_TR_NOOP("节点别名标识"), ColumnKind::Integer, 0},
    {"UNITID", QT_TR_NOOP("装置标识"), ColumnKind::Integer, 0},
    {"UNITMODELID", QT_TR_NOOP("装置模板标识"), ColumnKind::Integer, 0},
    {"POINTID", QT_TR_NOOP("点号"), ColumnKind::Integer, 0},
    {"PTORCT", QT_TR_NOOP("变比"), ColumnKind::Real, 0},
    {"TIMESPARA", QT_TR_NOOP("乘系数"), ColumnKind::Real, 0},
    {"ADDPARA", QT_TR_NOOP("加系数"), ColumnKind::Real, 0},
    {"SIGUNITNAMEID", QT_TR_NOOP("量纲标识"), ColumnKind::Integer, 0},
    {"SENSITY", QT_TR_NOOP("灵敏度"), ColumnKind::Real, 0},
    {"STOREMODE", QT_TR_NOOP("存储方式"), ColumnKind::Integer, 0},
    {"STOREPERIOD", QT_TR_NOOP("存储周期"), ColumnKind::Integer, 0},
    {"SEQINNODE", QT_TR_NOOP("节点内序号"), ColumnKind::Integer, 0},
    {"LINKCTRLID", QT_TR_NOOP("关联控制标识"), ColumnKind::Integer, 0},
    {"SCALE", QT_TR_NOOP("标度"), ColumnKind::Real, 0},
    {"SCOPE", QT_TR_NOOP("量程"), ColumnKind::Real, 0},
    {"YCMAXVALUE", QT_TR_NOOP("遥测最大值"), ColumnKind::Real, 0},
    {"YCPROPERTYNAME", QT_TR_NOOP("遥测属性名称"), ColumnKind::Text, 0},
    {"LOWVOLTRATING", QT_TR_NOOP("低电压额定值"), ColumnKind::Real, 0},
    {"CHANGELESSONFLAG", QT_TR_NOOP("不变监视投入标志"), ColumnKind::Integer, 0},
    {"MMSVARNAME", QT_TR_NOOP("MMS 变量名"), ColumnKind::Text, 0},
    {"UNITLOGICID", QT_TR_NOOP("逻辑装置标识"), ColumnKind::Integer, -1},
    {"FUN", QT_TR_NOOP("功能码"), ColumnKind::Integer, -1},
    {"INF", QT_TR_NOOP("信息序号"), ColumnKind::Integer, -1},
    {"YCSN", QT_TR_NOOP("遥测短名称"), ColumnKind::Text, 0},
    {"CPUADR", QT_TR_NOOP("CPU 地址"), ColumnKind::Integer, 0},
    {"LINKYSID", QT_TR_NOOP("关联遥设标识"), ColumnKind::Integer, -1},
    {"SHORTADDR61850", QT_TR_NOOP("IEC 61850 短地址"), ColumnKind::Text, 0},
};

const char *const kAnalogSqlOrder[] = {
    "YCSIGNALID",
    "YCSIGNALNAME",
    "SITEID",
    "BAYID",
    "EQUIPID",
    "PROPERTY",
    "SIGNALGRADE",
    "TYPE",
    "NODEALIAID",
    "UNITID",
    "UNITMODELID",
    "POINTID",
    "ALARMAVAILBLE",
    "ALARMTOP",
    "ALARMTOPDEATH",
    "ALARMBOTTOM",
    "ALARMBOTTOMDEATH",
    "ALARMGRADE",
    "ALARMHITOP",
    "ALARMHITOPDEATH",
    "ALARMLOWBOTTOM",
    "ALARMLOWBOTTOMDEATH",
    "ALARMCHANGEVALUE",
    "ALARMPICID",
    "ALARMFLASHFLAG",
    "PTORCT",
    "TIMESPARA",
    "ADDPARA",
    "SIGUNITNAMEID",
    "SENSITY",
    "CALCID",
    "STOREMODE",
    "STOREPERIOD",
    "SEQINNODE",
    "VALUEOLD",
    "REALVALUE",
    "DVALUE",
    "STATUS",
    "BREAKLIMIT",
    "ABNORMALTIMES",
    "CURRENTTIMETAG",
    "LINKCTRLID",
    "SCALE",
    "SCOPE",
    "YCMAXVALUE",
    "YCPROPERTYNAME",
    "ALARMDELAYTIMER",
    "LOWVOLTRATING",
    "CHANGELESSONFLAG",
    "MMSVARNAME",
    "UNITLOGICID",
    "FUN",
    "INF",
    "YCSN",
    "CPUADR",
    "LINKYSID",
    "SHORTADDR61850",
};

const ColumnSpec kDigitalColumns[] = {
    {"YXSIGNALID", QT_TR_NOOP("遥信信号标识"), ColumnKind::Integer, 0},
    {"YXSIGNALNAME", QT_TR_NOOP("信号名称"), ColumnKind::Text, 0},
    {"REALVALUE", QT_TR_NOOP("状态"), ColumnKind::Integer, 0},
    {"STATUS", QT_TR_NOOP("品质"), ColumnKind::Integer, 0},
    {"ALARMSIGNALTYPE", QT_TR_NOOP("告警级别"), ColumnKind::Integer, 0},
    {"CURRENTTIMETAG", QT_TR_NOOP("时标"), ColumnKind::Time, 0},
    {"BAYID", QT_TR_NOOP("间隔标识"), ColumnKind::Integer, 0},
    {"VALUEOLD", QT_TR_NOOP("上次值"), ColumnKind::Integer, 0},
    {"DVALUE", QT_TR_NOOP("变位值"), ColumnKind::Integer, 0},
    {"ABNORMALTIMES", QT_TR_NOOP("异常次数"), ColumnKind::Integer, 0},
    {"CALCID", QT_TR_NOOP("计算公式标识"), ColumnKind::Integer, 0},
    {"ALARMFLAGOPEN", QT_TR_NOOP("分告警标志"), ColumnKind::Integer, 0},
    {"ALARMFLAGCLOSE", QT_TR_NOOP("合告警标志"), ColumnKind::Integer, 0},
    {"ALARMOPENMSG", QT_TR_NOOP("分告警语句"), ColumnKind::Text, 0},
    {"ALARMCLOSEMSG", QT_TR_NOOP("合告警语句"), ColumnKind::Text, 0},
    {"ALARMCLOSECLOSEMSG", QT_TR_NOOP("合到合告警语句"), ColumnKind::Text, 0},
    {"ALARMOPENOPENMSG", QT_TR_NOOP("分到分告警语句"), ColumnKind::Text, 0},
    {"FILTERCOS", QT_TR_NOOP("过滤变位"), ColumnKind::Integer, 0},
    {"FILTERSOE", QT_TR_NOOP("过滤事件顺序记录"), ColumnKind::Integer, 0},
    {"LINKCTRLID", QT_TR_NOOP("关联控制标识"), ColumnKind::Integer, 0},
    {"SITEID", QT_TR_NOOP("厂站标识"), ColumnKind::Integer, 0},
    {"EQUIPID", QT_TR_NOOP("设备标识"), ColumnKind::Integer, 0},
    {"PROPERTY", QT_TR_NOOP("信号属性"), ColumnKind::Integer, 0},
    {"TYPE", QT_TR_NOOP("信号类型"), ColumnKind::Integer, 0},
    {"NODEALIAID", QT_TR_NOOP("节点别名标识"), ColumnKind::Integer, 0},
    {"UNITID", QT_TR_NOOP("装置标识"), ColumnKind::Integer, 0},
    {"UNITMODELID", QT_TR_NOOP("装置模板标识"), ColumnKind::Integer, 0},
    {"POINTTYPE", QT_TR_NOOP("点类型"), ColumnKind::Integer, 0},
    {"POINTID", QT_TR_NOOP("点号"), ColumnKind::Integer, 0},
    {"CLOSEPOINTID", QT_TR_NOOP("合位点号"), ColumnKind::Integer, 0},
    {"OPENPOINTID", QT_TR_NOOP("分位点号"), ColumnKind::Integer, 0},
    {"CTRLBYTE", QT_TR_NOOP("控制字"), ColumnKind::Integer, 0},
    {"ALARMOPENPICID", QT_TR_NOOP("分告警画面标识"), ColumnKind::Integer, 0},
    {"ALARMCLOSEPICID", QT_TR_NOOP("合告警画面标识"), ColumnKind::Integer, 0},
    {"SEQINNODE", QT_TR_NOOP("节点内序号"), ColumnKind::Integer, 0},
    {"CLOSESEQINNODE", QT_TR_NOOP("合位在节点内的序号"), ColumnKind::Integer, 0},
    {"OPENSEQINNODE", QT_TR_NOOP("分位在节点内的序号"), ColumnKind::Integer, 0},
    {"ALWAYSONOFF", QT_TR_NOOP("常开常闭属性"), ColumnKind::Integer, 0},
    {"OPENALWAYSONOFF", QT_TR_NOOP("分位常开常闭"), ColumnKind::Integer, 0},
    {"CLOSEALWAYSONOFF", QT_TR_NOOP("合位常开常闭"), ColumnKind::Integer, 0},
    {"REALARMFLAG", QT_TR_NOOP("重复告警标志"), ColumnKind::Integer, 0},
    {"SMSSENDFLAG", QT_TR_NOOP("短信发送标志"), ColumnKind::Integer, 0},
    {"KEEPFROMCLOSETOOTHER", QT_TR_NOOP("合位保持时间"), ColumnKind::Integer, 0},
    {"KEEPFROMOPENTOOTHER", QT_TR_NOOP("分位保持时间"), ColumnKind::Integer, 0},
    {"SETVALUE", QT_TR_NOOP("人工置数值"), ColumnKind::Integer, 0},
    {"WFSTATUS", QT_TR_NOOP("五防状态"), ColumnKind::Integer, 0},
    {"ALARMDELAYTIMER", QT_TR_NOOP("告警延时"), ColumnKind::Integer, 0},
    {"ALARMTRIGGER", QT_TR_NOOP("告警触发方式"), ColumnKind::Integer, 0},
    {"NOFILTERSETTINGCOUNT", QT_TR_NOOP("免过滤次数"), ColumnKind::Integer, 0},
    {"COUNTSHOWLINKYCID", QT_TR_NOOP("计数显示关联遥测标识"), ColumnKind::Integer, -1},
    {"DELAYALARMONFLAG", QT_TR_NOOP("延时告警投入"), ColumnKind::Integer, 0},
    {"FILTERALARMONFLAG", QT_TR_NOOP("过滤告警投入"), ColumnKind::Integer, 0},
    {"RELATIONFAULTYX", QT_TR_NOOP("关联事故遥信标识"), ColumnKind::Integer, -1},
    {"SPECCOMPSIGID", QT_TR_NOOP("指定合成信号标识"), ColumnKind::Integer, -1},
    {"MMSVARNAME", QT_TR_NOOP("MMS 变量名"), ColumnKind::Text, 0},
    {"UNITLOGICID", QT_TR_NOOP("逻辑装置标识"), ColumnKind::Integer, -1},
    {"FUN", QT_TR_NOOP("功能码"), ColumnKind::Integer, -1},
    {"INF", QT_TR_NOOP("信息序号"), ColumnKind::Integer, -1},
    {"CLOSEFUN", QT_TR_NOOP("合位功能码"), ColumnKind::Integer, -1},
    {"CLOSEINF", QT_TR_NOOP("合位信息序号"), ColumnKind::Integer, -1},
    {"OPENFUN", QT_TR_NOOP("分位功能码"), ColumnKind::Integer, -1},
    {"OPENINF", QT_TR_NOOP("分位信息序号"), ColumnKind::Integer, -1},
    {"CPUADR", QT_TR_NOOP("CPU 地址"), ColumnKind::Integer, 0},
    {"CLOSECPUADR", QT_TR_NOOP("合位 CPU 地址"), ColumnKind::Integer, 0},
    {"OPENCPUADR", QT_TR_NOOP("分位 CPU 地址"), ColumnKind::Integer, 0},
    {"SHORTADDR61850", QT_TR_NOOP("IEC 61850 短地址"), ColumnKind::Text, 0},
};

const char *const kDigitalSqlOrder[] = {
    "YXSIGNALID",
    "YXSIGNALNAME",
    "SITEID",
    "BAYID",
    "EQUIPID",
    "PROPERTY",
    "TYPE",
    "NODEALIAID",
    "UNITID",
    "UNITMODELID",
    "POINTTYPE",
    "POINTID",
    "CLOSEPOINTID",
    "OPENPOINTID",
    "CTRLBYTE",
    "ALARMFLAGOPEN",
    "ALARMFLAGCLOSE",
    "ALARMOPENPICID",
    "ALARMCLOSEPICID",
    "ALARMOPENMSG",
    "ALARMCLOSEMSG",
    "LINKCTRLID",
    "CALCID",
    "SEQINNODE",
    "CLOSESEQINNODE",
    "OPENSEQINNODE",
    "VALUEOLD",
    "REALVALUE",
    "DVALUE",
    "STATUS",
    "ABNORMALTIMES",
    "CURRENTTIMETAG",
    "ALWAYSONOFF",
    "OPENALWAYSONOFF",
    "CLOSEALWAYSONOFF",
    "ALARMCLOSECLOSEMSG",
    "ALARMOPENOPENMSG",
    "FILTERCOS",
    "FILTERSOE",
    "REALARMFLAG",
    "SMSSENDFLAG",
    "KEEPFROMCLOSETOOTHER",
    "KEEPFROMOPENTOOTHER",
    "SETVALUE",
    "WFSTATUS",
    "ALARMSIGNALTYPE",
    "ALARMDELAYTIMER",
    "ALARMTRIGGER",
    "NOFILTERSETTINGCOUNT",
    "COUNTSHOWLINKYCID",
    "DELAYALARMONFLAG",
    "FILTERALARMONFLAG",
    "RELATIONFAULTYX",
    "SPECCOMPSIGID",
    "MMSVARNAME",
    "UNITLOGICID",
    "FUN",
    "INF",
    "CLOSEFUN",
    "CLOSEINF",
    "OPENFUN",
    "OPENINF",
    "CPUADR",
    "CLOSECPUADR",
    "OPENCPUADR",
    "SHORTADDR61850",
};

const ColumnSpec kPowerColumns[] = {
    {"YMSIGNALID", QT_TR_NOOP("遥脉信号标识"), ColumnKind::Integer, 0},
    {"YMSIGNALNAME", QT_TR_NOOP("名称"), ColumnKind::Text, 0},
    {"REALVALUE", QT_TR_NOOP("值"), ColumnKind::Real, 0},
    {"CUMULATEVALUE", QT_TR_NOOP("累加值"), ColumnKind::Real, 0},
    {"STATUS", QT_TR_NOOP("品质"), ColumnKind::Integer, 0},
    {"VALUEOLD", QT_TR_NOOP("上次值"), ColumnKind::Real, 0},
    {"DVALUE", QT_TR_NOOP("差值"), ColumnKind::Real, 0},
    {"CURRENTTIMETAG", QT_TR_NOOP("时标"), ColumnKind::Time, 0},
    {"CALCID", QT_TR_NOOP("计算公式标识"), ColumnKind::Integer, 0},
    {"INITVALUE", QT_TR_NOOP("初值"), ColumnKind::Real, 0},
    {"MAXVALUE", QT_TR_NOOP("满码值"), ColumnKind::Real, 0},
    {"SITEID", QT_TR_NOOP("厂站标识"), ColumnKind::Integer, 0},
    {"BAYID", QT_TR_NOOP("间隔标识"), ColumnKind::Integer, 0},
    {"EQUIPID", QT_TR_NOOP("设备标识"), ColumnKind::Integer, 0},
    {"NODEALIAID", QT_TR_NOOP("节点别名标识"), ColumnKind::Integer, 0},
    {"UNITID", QT_TR_NOOP("装置标识"), ColumnKind::Integer, 0},
    {"UNITMODELID", QT_TR_NOOP("装置模板标识"), ColumnKind::Integer, 0},
    {"POINTID", QT_TR_NOOP("点号"), ColumnKind::Integer, 0},
    {"PROPERTY", QT_TR_NOOP("信号属性"), ColumnKind::Integer, 0},
    {"TYPE", QT_TR_NOOP("信号类型"), ColumnKind::Integer, 0},
    {"PTORCT", QT_TR_NOOP("变比"), ColumnKind::Real, 0},
    {"TIMESPARA", QT_TR_NOOP("乘系数"), ColumnKind::Real, 0},
    {"ADDPARA", QT_TR_NOOP("加系数"), ColumnKind::Real, 0},
    {"SIGUNITNAMEID", QT_TR_NOOP("量纲标识"), ColumnKind::Integer, 0},
    {"SENSITY", QT_TR_NOOP("灵敏度"), ColumnKind::Real, 0},
    {"STOREMODE", QT_TR_NOOP("存储方式"), ColumnKind::Integer, 0},
    {"STOREPERIOD", QT_TR_NOOP("存储周期"), ColumnKind::Integer, 0},
    {"SEQINNODE", QT_TR_NOOP("节点内序号"), ColumnKind::Integer, 0},
    {"SCALE", QT_TR_NOOP("标度"), ColumnKind::Real, 0},
    {"MMSVARNAME", QT_TR_NOOP("MMS 变量名"), ColumnKind::Text, 0},
    {"UNITLOGICID", QT_TR_NOOP("逻辑装置标识"), ColumnKind::Integer, -1},
    {"SHORTADDR61850", QT_TR_NOOP("IEC 61850 短地址"), ColumnKind::Text, 0},
};

const char *const kPowerSqlOrder[] = {
    "YMSIGNALID",
    "YMSIGNALNAME",
    "SITEID",
    "BAYID",
    "EQUIPID",
    "NODEALIAID",
    "UNITID",
    "UNITMODELID",
    "POINTID",
    "PROPERTY",
    "TYPE",
    "INITVALUE",
    "MAXVALUE",
    "PTORCT",
    "TIMESPARA",
    "ADDPARA",
    "SIGUNITNAMEID",
    "SENSITY",
    "CALCID",
    "STOREMODE",
    "STOREPERIOD",
    "SEQINNODE",
    "VALUEOLD",
    "REALVALUE",
    "DVALUE",
    "CUMULATEVALUE",
    "STATUS",
    "CURRENTTIMETAG",
    "SCALE",
    "MMSVARNAME",
    "UNITLOGICID",
    "SHORTADDR61850",
};

const ColumnSpec kControlColumns[] = {
    {"CTRLSIGNALID", QT_TR_NOOP("遥控信号标识"), ColumnKind::Integer, 0},
    {"CTRLSIGNALNAME", QT_TR_NOOP("遥控信号名称"), ColumnKind::Text, 0},
    {"CONTROLTYPE", QT_TR_NOOP("控制类型"), ColumnKind::Integer, 0},
    {"OPERTYPE", QT_TR_NOOP("操作类型"), ColumnKind::Integer, 0},
    {"CLOSEDESCRIPTION", QT_TR_NOOP("合闸描述"), ColumnKind::Text, 0},
    {"TRIPDESCRIPTION", QT_TR_NOOP("跳闸描述"), ColumnKind::Text, 0},
    {"SETTINGVALUE", QT_TR_NOOP("设定值"), ColumnKind::Real, 0},
    {"NEEDCHECKSTATE", QT_TR_NOOP("是否核对状态"), ColumnKind::Integer, 0},
    {"NEEDWFCHECK", QT_TR_NOOP("是否做五防校验"), ColumnKind::Integer, 0},
    {"YKALLOWSTOP", QT_TR_NOOP("是否允许急停"), ColumnKind::Integer, 0},
    {"CONDITIONEXPID", QT_TR_NOOP("闭锁条件标识"), ColumnKind::Integer, 0},
    {"CLOSEPOINTID", QT_TR_NOOP("合闸点号"), ColumnKind::Integer, 0},
    {"TRIPPOINTID", QT_TR_NOOP("跳闸点号"), ColumnKind::Integer, 0},
    {"STOPPOINTID", QT_TR_NOOP("急停点号"), ColumnKind::Integer, 0},
    {"SITEID", QT_TR_NOOP("厂站标识"), ColumnKind::Integer, 0},
    {"BAYID", QT_TR_NOOP("间隔标识"), ColumnKind::Integer, 0},
    {"EQUIPID", QT_TR_NOOP("设备标识"), ColumnKind::Integer, 0},
    {"NODEALIAID", QT_TR_NOOP("节点别名标识"), ColumnKind::Integer, 0},
    {"UNITID", QT_TR_NOOP("装置标识"), ColumnKind::Integer, 0},
    {"UNITMODELID", QT_TR_NOOP("装置模板标识"), ColumnKind::Integer, 0},
    {"CLOSESEQINNODE", QT_TR_NOOP("合闸在节点内的序号"), ColumnKind::Integer, 0},
    {"TRIPSEQINNODE", QT_TR_NOOP("跳闸在节点内的序号"), ColumnKind::Integer, 0},
    {"STOPSEQINNODE", QT_TR_NOOP("急停在节点内的序号"), ColumnKind::Integer, 0},
    {"WFINVALIDYK", QT_TR_NOOP("五防无效时是否仍允许遥控"), ColumnKind::Integer, 0},
    {"MMSVARNAME", QT_TR_NOOP("MMS 变量名"), ColumnKind::Text, 0},
    {"CHANNELTYPE", QT_TR_NOOP("通道类型"), ColumnKind::Integer, 0},
    {"UNITLOGICID", QT_TR_NOOP("逻辑装置标识"), ColumnKind::Integer, -1},
    {"CLOSEFUN", QT_TR_NOOP("合闸功能码"), ColumnKind::Integer, -1},
    {"CLOSEINF", QT_TR_NOOP("合闸信息序号"), ColumnKind::Integer, -1},
    {"TRIPFUN", QT_TR_NOOP("跳闸功能码"), ColumnKind::Integer, -1},
    {"TRIPINF", QT_TR_NOOP("跳闸信息序号"), ColumnKind::Integer, -1},
    {"STOPFUN", QT_TR_NOOP("急停功能码"), ColumnKind::Integer, -1},
    {"STOPINF", QT_TR_NOOP("急停信息序号"), ColumnKind::Integer, -1},
    {"CLOSECPUADR", QT_TR_NOOP("合闸 CPU 地址"), ColumnKind::Integer, 0},
    {"TRIPCPUADR", QT_TR_NOOP("跳闸 CPU 地址"), ColumnKind::Integer, 0},
    {"STOPCPUADR", QT_TR_NOOP("急停 CPU 地址"), ColumnKind::Integer, 0},
    {"SHORTADDR61850", QT_TR_NOOP("IEC 61850 短地址"), ColumnKind::Text, 0},
    {"CLOSERULEID", QT_TR_NOOP("合闸规则标识"), ColumnKind::Integer, -1},
    {"TRIPRULEID", QT_TR_NOOP("跳闸规则标识"), ColumnKind::Integer, -1},
    {"YTSTOPMMSVARNAME", QT_TR_NOOP("遥调急停变量名"), ColumnKind::Text, 0},
};

const char *const kControlSqlOrder[] = {
    "CTRLSIGNALID",
    "CTRLSIGNALNAME",
    "SITEID",
    "BAYID",
    "EQUIPID",
    "NODEALIAID",
    "UNITID",
    "UNITMODELID",
    "CLOSEPOINTID",
    "TRIPPOINTID",
    "STOPPOINTID",
    "CONTROLTYPE",
    "OPERTYPE",
    "CONDITIONEXPID",
    "CLOSEDESCRIPTION",
    "TRIPDESCRIPTION",
    "SETTINGVALUE",
    "CLOSESEQINNODE",
    "TRIPSEQINNODE",
    "STOPSEQINNODE",
    "NEEDCHECKSTATE",
    "NEEDWFCHECK",
    "YKALLOWSTOP",
    "WFINVALIDYK",
    "MMSVARNAME",
    "CHANNELTYPE",
    "UNITLOGICID",
    "CLOSEFUN",
    "CLOSEINF",
    "TRIPFUN",
    "TRIPINF",
    "STOPFUN",
    "STOPINF",
    "CLOSECPUADR",
    "TRIPCPUADR",
    "STOPCPUADR",
    "SHORTADDR61850",
    "CLOSERULEID",
    "TRIPRULEID",
    "YTSTOPMMSVARNAME",
};

const ColumnSpec kCalculationColumns[] = {
    {"CALCID", QT_TR_NOOP("计算公式标识"), ColumnKind::Integer, 0},
    {"SITEID", QT_TR_NOOP("厂站标识"), ColumnKind::Integer, 0},
    {"EQUIPID", QT_TR_NOOP("设备标识"), ColumnKind::Integer, 0},
    {"SIGNALTYPE", QT_TR_NOOP("参与计算的信号类型"), ColumnKind::Integer, 0},
    {"SIGNALID", QT_TR_NOOP("参与计算的信号标识"), ColumnKind::Integer, 0},
    {"EXPRESSION", QT_TR_NOOP("计算表达式"), ColumnKind::Blob, 0},
    {"MIDCODE", QT_TR_NOOP("中间码"), ColumnKind::Blob, 0},
    {"EXPSHARE", QT_TR_NOOP("共享表达式"), ColumnKind::Blob, 0},
    {"SHAREMIDCODEUNIT", QT_TR_NOOP("装置侧共享中间码"), ColumnKind::Blob, 0},
    {"EXPSPLIT", QT_TR_NOOP("分解表达式"), ColumnKind::Blob, 0},
    {"SPLITMIDCODE", QT_TR_NOOP("分解中间码"), ColumnKind::Blob, 0},
    {"SHAREMIDCODEHMI", QT_TR_NOOP("人机侧共享中间码"), ColumnKind::Blob, 0},
};

const char *const kCalculationSqlOrder[] = {
    "CALCID",
    "SITEID",
    "EQUIPID",
    "SIGNALTYPE",
    "SIGNALID",
    "EXPRESSION",
    "MIDCODE",
    "EXPSHARE",
    "SHAREMIDCODEUNIT",
    "EXPSPLIT",
    "SPLITMIDCODE",
    "SHAREMIDCODEHMI",
};

const ColumnSpec kBreakLimitColumns[] = {
    {"LOCALID", QT_TR_NOOP("本地序号"), ColumnKind::Integer, 0},
    {"SIGNALNAME", QT_TR_NOOP("信号名称"), ColumnKind::Text, 0},
    {"EVENTNAME", QT_TR_NOOP("事件名称"), ColumnKind::Text, 0},
    {"BREAKLIMITTYPE", QT_TR_NOOP("越限类型"), ColumnKind::Integer, 0},
    {"BREAKVALUE", QT_TR_NOOP("越限值"), ColumnKind::Real, 0},
    {"LIMITVALUE", QT_TR_NOOP("限值"), ColumnKind::Real, 0},
    {"RECOVERVALUE", QT_TR_NOOP("恢复值"), ColumnKind::Real, 0},
    {"RECOVERD", QT_TR_NOOP("是否已恢复"), ColumnKind::Integer, 0},
    {"FLAGACK", QT_TR_NOOP("确认标志"), ColumnKind::Integer, 0},
    {"STARTTIME", QT_TR_NOOP("起始时间"), ColumnKind::Time, 0},
    {"ENDTIME", QT_TR_NOOP("结束时间"), ColumnKind::Time, 0},
    {"SIGNALID", QT_TR_NOOP("信号标识"), ColumnKind::Integer, 0},
    {"REMOTEID", QT_TR_NOOP("远端序号"), ColumnKind::Integer, 0},
    {"SIGTYPE", QT_TR_NOOP("信号类型"), ColumnKind::Integer, 0},
    {"SITEID", QT_TR_NOOP("厂站标识"), ColumnKind::Integer, 0},
    {"BAYID", QT_TR_NOOP("间隔标识"), ColumnKind::Integer, 0},
    {"EQUIPID", QT_TR_NOOP("设备标识"), ColumnKind::Integer, 0},
    {"SITENAME", QT_TR_NOOP("厂站名称"), ColumnKind::Text, 0},
    {"BAYNAME", QT_TR_NOOP("间隔名称"), ColumnKind::Text, 0},
    {"EQUIPNAME", QT_TR_NOOP("设备名称"), ColumnKind::Text, 0},
    {"PICTUREPOP", QT_TR_NOOP("推画面名"), ColumnKind::Text, 0},
    {"ACKPERSON", QT_TR_NOOP("确认人"), ColumnKind::Text, 0},
};

const char *const kBreakLimitSqlOrder[] = {
    "LOCALID",
    "REMOTEID",
    "SITENAME",
    "BAYNAME",
    "EQUIPNAME",
    "SIGTYPE",
    "SIGNALID",
    "SIGNALNAME",
    "BREAKLIMITTYPE",
    "EVENTNAME",
    "STARTTIME",
    "ENDTIME",
    "LIMITVALUE",
    "BREAKVALUE",
    "RECOVERD",
    "FLAGACK",
    "SITEID",
    "BAYID",
    "EQUIPID",
    "PICTUREPOP",
    "RECOVERVALUE",
    "ACKPERSON",
};

const TableSpec kTables[] = {
    {TableKind::Analog, "RTANALOG", QT_TR_NOOP("遥测"), kAnalogColumns, int(sizeof(kAnalogColumns) / sizeof(kAnalogColumns[0]))},
    {TableKind::Digital, "RTDIGITAL", QT_TR_NOOP("遥信"), kDigitalColumns, int(sizeof(kDigitalColumns) / sizeof(kDigitalColumns[0]))},
    {TableKind::Power, "RTPOWER", QT_TR_NOOP("遥脉"), kPowerColumns, int(sizeof(kPowerColumns) / sizeof(kPowerColumns[0]))},
    {TableKind::Control, "RTCONTROL", QT_TR_NOOP("遥控"), kControlColumns, int(sizeof(kControlColumns) / sizeof(kControlColumns[0]))},
    {TableKind::Calculation, "RTCALCULATION", QT_TR_NOOP("计算量"),kCalculationColumns, int(sizeof(kCalculationColumns) / sizeof(kCalculationColumns[0]))},
    {TableKind::BreakLimit, "HTBREAKLIMITLOG", QT_TR_NOOP("越限告警"),kBreakLimitColumns, int(sizeof(kBreakLimitColumns) / sizeof(kBreakLimitColumns[0]))},
};

} // namespace

int tableCount()
{
    return int(sizeof(kTables) / sizeof(kTables[0]));
}

const TableSpec &tableSpecAt(int index)
{
    return kTables[index];
}

const TableSpec &tableSpec(TableKind kind)
{
    for (int i = 0; i < tableCount(); ++i) {
        if (kTables[i].kind == kind) {
            return kTables[i];
        }
    }
    return kTables[0];
}

int columnIndex(TableKind kind, const char *name)
{
    const TableSpec &spec = tableSpec(kind);
    for (int i = 0; i < spec.columnCount; ++i) {
        if (qstrcmp(spec.columns[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

int sqlColumnCount(TableKind kind)
{
    switch (kind) {
    case TableKind::Analog:
        return int(sizeof(kAnalogSqlOrder) / sizeof(kAnalogSqlOrder[0]));
    case TableKind::Digital:
        return int(sizeof(kDigitalSqlOrder) / sizeof(kDigitalSqlOrder[0]));
    case TableKind::Power:
        return int(sizeof(kPowerSqlOrder) / sizeof(kPowerSqlOrder[0]));
    case TableKind::Control:
        return int(sizeof(kControlSqlOrder) / sizeof(kControlSqlOrder[0]));
    case TableKind::Calculation:
        return int(sizeof(kCalculationSqlOrder) / sizeof(kCalculationSqlOrder[0]));
    case TableKind::BreakLimit:
        return int(sizeof(kBreakLimitSqlOrder) / sizeof(kBreakLimitSqlOrder[0]));
    }
    return 0;
}

const char *sqlColumnAt(TableKind kind, int index)
{
    switch (kind) {
    case TableKind::Analog:
        return kAnalogSqlOrder[index];
    case TableKind::Digital:
        return kDigitalSqlOrder[index];
    case TableKind::Power:
        return kPowerSqlOrder[index];
    case TableKind::Control:
        return kControlSqlOrder[index];
    case TableKind::Calculation:
        return kCalculationSqlOrder[index];
    case TableKind::BreakLimit:
        return kBreakLimitSqlOrder[index];
    }
    return 0;
}

namespace {

const char *const kAnalogMonitorColumns[] = {
    "YCSIGNALNAME", "REALVALUE", "STATUS", "BREAKLIMIT", "CURRENTTIMETAG",
    "BAYID",        "UNITID",    "PTORCT", "TIMESPARA",  "ADDPARA",
};

const char *const kDigitalMonitorColumns[] = {
    "YXSIGNALNAME", "REALVALUE", "STATUS", "ALARMSIGNALTYPE", "CURRENTTIMETAG", "BAYID", "UNITID",
};

const char *const kPowerMonitorColumns[] = {
    "YMSIGNALNAME", "REALVALUE", "STATUS",    "CURRENTTIMETAG", "BAYID",
    "UNITID",       "PTORCT",    "TIMESPARA", "ADDPARA",
};

const char *const kAnalogLimitColumns[] = {
    "ALARMTOP",         "ALARMTOPDEATH",  "ALARMHITOP",          "ALARMHITOPDEATH",  "ALARMBOTTOM",
    "ALARMBOTTOMDEATH", "ALARMLOWBOTTOM", "ALARMLOWBOTTOMDEATH", "ALARMCHANGEVALUE",
};

template <typename Array>
bool listed(const Array &names, const char *name)
{
    for (int i = 0; i < int(sizeof(names) / sizeof(names[0])); ++i) {
        if (qstrcmp(names[i], name) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

bool isMonitorTable(TableKind kind)
{
    return kind == TableKind::Analog || kind == TableKind::Digital || kind == TableKind::Power;
}

bool defaultVisibleColumn(TableKind kind, const char *name)
{
    switch (kind) {
    case TableKind::Analog:
        return listed(kAnalogMonitorColumns, name);
    case TableKind::Digital:
        return listed(kDigitalMonitorColumns, name);
    case TableKind::Power:
        return listed(kPowerMonitorColumns, name);
    default:
        return true;
    }
}

bool isLimitColumn(TableKind kind, const char *name)
{
    return kind == TableKind::Analog && listed(kAnalogLimitColumns, name);
}

} // namespace realtime
} // namespace arp
