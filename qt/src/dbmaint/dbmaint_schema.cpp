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

static const ColumnSpec kCols_HTDAYSTORE[] = {
    {"ID", "编号", ColumnNumber},
    {"SIGTYPE", "信号类型", ColumnNumber},
    {"SIGID", "信号标识", ColumnNumber},
    {"SIGNAME", "信号名称", ColumnText},
    {"STOREMODE", "存储方式", ColumnNumber},
    {"STOREPERIOD", "存储周期", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
};

static const ColumnSpec kCols_HTDAYSTORE_DATA[] = {
    {"ID", "编号", ColumnNumber},
    {"LINKID", "关联标识", ColumnNumber},
    {"YMD", "年月日", ColumnDate},
    {"MAXVALUE", "最大值", ColumnNumber},
    {"MINVALUE", "最小值", ColumnNumber},
    {"MAXTIME", "最大值时间", ColumnDate},
    {"MINTIME", "最小值时间", ColumnDate},
    {"AVGVALUE", "平均值", ColumnNumber},
    {"SUMVALUE", "合计值", ColumnNumber},
    {"PEAKVALUE", "峰值", ColumnNumber},
    {"VALLEYVALUE", "谷值", ColumnNumber},
    {"CLOCKVALUE", "时钟值", ColumnText},
    {"CLOCKMETER", "时钟表计", ColumnText},
    {"CURVEVALUE", "曲线值", ColumnText},
};

static const ColumnSpec kCols_HISSIGNDATA[] = {
    {"ID", "编号", ColumnNumber},
    {"MODELID", "型号标识", ColumnNumber},
    {"EQUIPID", "设备标识", ColumnNumber},
    {"POINTX", "横坐标", ColumnNumber},
    {"POINTY", "纵坐标", ColumnNumber},
    {"SIZEX", "宽度", ColumnNumber},
    {"SIZEY", "高度", ColumnNumber},
    {"CREATEPERSON", "创建人", ColumnText},
    {"CREATETIME", "创建时间", ColumnDate},
    {"OVERPERSON", "结束人", ColumnText},
    {"OVERTIME", "结束时间", ColumnDate},
    {"SIGNONLINE", "标志牌在线", ColumnNumber},
};

static const ColumnSpec kCols_HTBREAKLIMITLOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"SIGTYPE", "信号类型", ColumnNumber},
    {"SIGNALID", "信号标识", ColumnNumber},
    {"SIGNALNAME", "信号名称", ColumnText},
    {"BREAKLIMITTYPE", "越限类型", ColumnNumber},
    {"EVENTNAME", "事件名称", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"ENDTIME", "结束时间", ColumnDate},
    {"LIMITVALUE", "限值", ColumnNumber},
    {"BREAKVALUE", "越限值", ColumnNumber},
    {"RECOVERD", "已复归", ColumnNumber},
    {"FLAGACK", "确认标志", ColumnNumber},
    {"SITEID", "厂站标识", ColumnNumber},
    {"BAYID", "间隔标识", ColumnNumber},
    {"EQUIPID", "设备标识", ColumnNumber},
    {"PICTUREPOP", "画面弹出", ColumnText},
    {"RECOVERVALUE", "复归值", ColumnNumber},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_HTCOSLOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"YXID", "遥信标识", ColumnNumber},
    {"YXNAME", "遥信名称", ColumnText},
    {"OLDVALUE", "原值", ColumnNumber},
    {"NEWVALUE", "新值", ColumnNumber},
    {"STARTTIME", "开始时间", ColumnDate},
    {"BAYID", "间隔标识", ColumnNumber},
    {"EQUIPID", "设备标识", ColumnNumber},
    {"MSEC", "毫秒", ColumnNumber},
    {"SITEID", "厂站标识", ColumnNumber},
    {"FLAGACK", "确认标志", ColumnNumber},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_HTSOELOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"YXID", "遥信标识", ColumnNumber},
    {"YXNAME", "遥信名称", ColumnText},
    {"VALUETYPE", "值类型", ColumnNumber},
    {"EVENTNAME", "事件名称", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"STARTMS", "起始毫秒", ColumnNumber},
    {"FLAGACK", "确认标志", ColumnNumber},
    {"SITEID", "厂站标识", ColumnNumber},
    {"BAYID", "间隔标识", ColumnNumber},
    {"EQUIPID", "设备标识", ColumnNumber},
    {"PICTUREPOP", "画面弹出", ColumnText},
    {"TIMEIN", "投入时间", ColumnDate},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_HTEQUIPCHECKLOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"CHECKCONTENT", "检修内容", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"ENDTIME", "结束时间", ColumnDate},
    {"PERSONNAME", "人员名称", ColumnText},
    {"CHECKEND", "检修结束", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
};

static const ColumnSpec kCols_HTFAULTCURVELOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"UNITID", "装置标识", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"STARTMS", "起始毫秒", ColumnNumber},
    {"PERIOD", "周期", ColumnNumber},
    {"FAULTMSG", "故障信息", ColumnText},
    {"DATA", "数据", ColumnText},
};

static const ColumnSpec kCols_HTFAULTREMLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"NAME", "名称", ColumnText},
    {"SITEID", "厂站标识", ColumnNumber},
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"STARTTIME", "开始时间", ColumnDate},
    {"FORE_POINTS", "前置点数", ColumnNumber},
    {"BACK_POINTS", "背景点数", ColumnNumber},
    {"INTERVALS", "间隔数", ColumnNumber},
    {"COUNTYCSIGS", "遥测信号计数", ColumnNumber},
    {"COUNTYXSIGS", "遥信信号计数", ColumnNumber},
    {"ANALOG", "模拟量", ColumnText},
    {"DIGITAL", "数字量", ColumnText},
    {"HEADFILE", "头文件", ColumnText},
    {"CFGFILE", "配置文件", ColumnText},
    {"DATAFILE", "数据文件", ColumnText},
};

static const ColumnSpec kCols_HTRLYSELFCHECKLOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"EVENTPOINTSID", "事件点集合标识", ColumnNumber},
    {"UNITID", "装置标识", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
    {"UNITMODELID", "装置型号标识", ColumnNumber},
    {"UNITMODELNAME", "装置型号名称", ColumnText},
    {"CHECKPOINTID", "检修点标识", ColumnNumber},
    {"CHECKNAME", "校验名称", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"STARTMS", "起始毫秒", ColumnNumber},
    {"FLAGACK", "确认标志", ColumnNumber},
    {"FRONTERALIAID", "前置机别名标识", ColumnNumber},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_HTRLYSETTINGCONSISTLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYID", "间隔标识", ColumnNumber},
    {"BAYNAME", "间隔名称", ColumnText},
    {"UNITID", "装置标识", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
    {"UNITMODELID", "装置型号标识", ColumnNumber},
    {"UNITMODELNAME", "装置型号名称", ColumnText},
    {"DEFGROUP", "定义分组", ColumnNumber},
    {"DEFID", "定义标识", ColumnNumber},
    {"DEFNAME", "定义名称", ColumnText},
    {"DEFDETAILNAME", "定义明细名称", ColumnText},
    {"DEFDETAILPOSITION", "定义明细位置", ColumnNumber},
    {"DEFTYPEID", "定义类型标识", ColumnNumber},
    {"DEFTYPENAME", "定义类型名称", ColumnText},
    {"SETTINGDEFVALUE", "定值默认值", ColumnText},
    {"OLDDEFVALUE", "原默认值", ColumnText},
    {"OPERATORNAME", "操作人名称", ColumnText},
    {"SUPERVISORNAME", "监护人名称", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
};

static const ColumnSpec kCols_HTRLYSETTINGLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYID", "间隔标识", ColumnNumber},
    {"BAYNAME", "间隔名称", ColumnText},
    {"UNITID", "装置标识", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
    {"UNITMODELID", "装置型号标识", ColumnNumber},
    {"UNITMODELNAME", "装置型号名称", ColumnText},
    {"DEFGROUP", "定义分组", ColumnNumber},
    {"DEFID", "定义标识", ColumnNumber},
    {"DEFNAME", "定义名称", ColumnText},
    {"DEFTYPENAME", "定义类型名称", ColumnText},
    {"DEFDETAILNAME", "定义明细名称", ColumnText},
    {"DEFDETAILPOSITION", "定义明细位置", ColumnNumber},
    {"DEFTYPEID", "定义类型标识", ColumnNumber},
    {"SETTINGDEFVALUE", "定值默认值", ColumnText},
    {"OLDDEFVALUE", "原默认值", ColumnText},
    {"OPERATORNAME", "操作人名称", ColumnText},
    {"SUPERVISORNAME", "监护人名称", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
};

static const ColumnSpec kCols_HTRLYSOELOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYNAME", "间隔名称", ColumnText},
    {"EQUIPNAME", "设备名称", ColumnText},
    {"UNITID", "装置标识", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
    {"UNITMODELID", "装置型号标识", ColumnNumber},
    {"UNITMODELNAME", "装置型号名称", ColumnText},
    {"EVENTPOINTID", "事件点标识", ColumnNumber},
    {"EVENTNAME", "事件名称", ColumnText},
    {"FAULTID", "故障标识", ColumnNumber},
    {"FAULTNAME", "故障名称", ColumnText},
    {"FAULTVALUE", "故障值", ColumnNumber},
    {"MEASURE", "测量", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"STARTMS", "起始毫秒", ColumnNumber},
    {"DOSUM", "动作次数合计", ColumnNumber},
    {"FLAGACK", "确认标志", ColumnNumber},
    {"FRONTERALIAID", "前置机别名标识", ColumnNumber},
    {"EVENTSEQID", "事件序号", ColumnNumber},
    {"EVENTKIND", "事件种类", ColumnNumber},
    {"FAN", "故障序号", ColumnNumber},
    {"RETTIME", "返回时间", ColumnNumber},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_HTRLYWAVEANDLOGICLOG[] = {
    {"ID", "编号", ColumnNumber},
    {"SITEID", "厂站标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"BAYID", "间隔标识", ColumnNumber},
    {"BAYNAME", "间隔名称", ColumnText},
    {"UNITID", "装置标识", ColumnNumber},
    {"UNITNAME", "装置名称", ColumnText},
    {"FAN", "故障序号", ColumnNumber},
    {"EVENTNAME", "事件名称", ColumnText},
    {"RECORDTIME", "录波时间", ColumnDate},
    {"RECORDMILLSECOND", "记录毫秒", ColumnNumber},
    {"WAVEFILENAME", "录波文件名", ColumnText},
    {"LOGICFILENAME", "逻辑文件名", ColumnText},
    {"WAVEHDRFILE", "录波头文件", ColumnText},
    {"WAVECFGFILE", "录波配置文件", ColumnText},
    {"WAVEDATAFILE", "录波数据文件", ColumnText},
    {"LOGICDATAFILE", "逻辑数据文件", ColumnText},
    {"BZGDATAFILE", "标准数据文件", ColumnText},
};

static const ColumnSpec kCols_HTVQCLOG[] = {
    {"LOCALID", "本地标识", ColumnNumber},
    {"REMOTEID", "远方标识", ColumnNumber},
    {"ACTTIME", "动作时间", ColumnDate},
    {"SITEID", "厂站标识", ColumnNumber},
    {"SITENAME", "厂站名称", ColumnText},
    {"ACTDEVICEID", "动作装置标识", ColumnNumber},
    {"ACTDEVICENAME", "动作装置名称", ColumnText},
    {"TFUNITNAME", "主变装置名称", ColumnText},
    {"ADJUSTSITE", "调节厂站", ColumnNumber},
    {"RECTYPE", "记录类型", ColumnNumber},
    {"ACTTACTIC", "动作策略", ColumnNumber},
    {"ACTRESULT", "动作结果", ColumnText},
    {"ACTSET", "动作定值", ColumnText},
    {"ACTINFOBEFORE", "动作前信息", ColumnText},
    {"ACTINFOAFTER", "动作后信息", ColumnText},
    {"ORIGSTATION", "原始站", ColumnText},
    {"OPERATORNAME", "操作人名称", ColumnText},
    {"SUPERVISORNAME", "监护人名称", ColumnText},
    {"FLAGACK", "确认标志", ColumnNumber},
    {"ACKPERSON", "确认人", ColumnText},
};

static const ColumnSpec kCols_HTAGVCFILE[] = {
    {"AGVCADJUSTOBJID", "调节对象标识", ColumnNumber},
    {"HTAGVCFILEDATE", "历史调节文件日期", ColumnDate},
    {"HTAGVCFILETYPE", "历史调节文件类型", ColumnNumber},
    {"HTAGVCFILENAME", "历史调节文件名", ColumnText},
    {"HTAGVCFILECONTENT", "历史调节文件内容", ColumnText},
    {"ID", "编号", ColumnNumber},
};

static const ColumnSpec kCols_WFHISTORYTICKET[] = {
    {"ID", "编号", ColumnNumber},
    {"WFHISTORYTICKETNAME", "五防历史票名称", ColumnText},
    {"SITEID", "厂站标识", ColumnNumber},
    {"BAYID", "间隔标识", ColumnNumber},
    {"VOLTAGEID", "电压等级标识", ColumnNumber},
    {"RUNMODEID", "运行方式标识", ColumnNumber},
    {"RUNMODE", "运行方式", ColumnText},
    {"OPERATOR", "操作人", ColumnText},
    {"SUPERVISOR", "监护人", ColumnText},
    {"WATCH", "监视", ColumnText},
    {"STARTTIME", "开始时间", ColumnDate},
    {"ENDTIME", "结束时间", ColumnDate},
    {"CREATETICKETMODE", "开票方式", ColumnNumber},
    {"TICKETITEMFILEID", "操作票项文件标识", ColumnNumber},
    {"CLIENTNODEID", "客户端节点标识", ColumnNumber},
    {"TICKETNO", "操作票号", ColumnNumber},
    {"EXECUTEMODE", "执行方式", ColumnNumber},
    {"EXECUTERESULT", "执行结果", ColumnNumber},
};

static const ColumnSpec kCols_RTMODIFYONLINE[] = {
    {"ID", "编号", ColumnNumber},
    {"TABLETYPE", "表类型", ColumnNumber},
    {"TABLENAME", "表名称", ColumnText},
    {"RECORDID", "记录标识", ColumnNumber},
    {"MODIFYTIME", "修改时间", ColumnDate},
    {"UPDATEDBVERSION", "更新数据库版本", ColumnNumber},
    {"MODIFYTYPE", "修改类型", ColumnNumber},
    {"DBTYPE", "数据库类型", ColumnNumber},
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
    {"HTDAYSTORE", "日存储定义", kCols_HTDAYSTORE, 9, 0, TableRoleHistory},
    {"HTDAYSTORE_DATA", "日存储数据", kCols_HTDAYSTORE_DATA, 14, 0, TableRoleHistory},
    {"HISSIGNDATA", "挂牌历史", kCols_HISSIGNDATA, 12, 0, TableRoleHistory},
    {"HTBREAKLIMITLOG", "越限记录", kCols_HTBREAKLIMITLOG, 22, 0, TableRoleHistory},
    {"HTCOSLOG", "遥信变位记录", kCols_HTCOSLOG, 16, 0, TableRoleHistory},
    {"HTSOELOG", "事件顺序记录", kCols_HTSOELOG, 18, 0, TableRoleHistory},
    {"HTEQUIPCHECKLOG", "设备检修记录", kCols_HTEQUIPCHECKLOG, 11, 0, TableRoleHistory},
    {"HTFAULTCURVELOG", "故障曲线记录", kCols_HTFAULTCURVELOG, 12, 0, TableRoleHistory},
    {"HTFAULTREMLOG", "事故追忆记录", kCols_HTFAULTREMLOG, 16, 0, TableRoleHistory},
    {"HTRLYSELFCHECKLOG", "保护自检记录", kCols_HTRLYSELFCHECKLOG, 17, 0, TableRoleHistory},
    {"HTRLYSETTINGCONSISTLOG", "定值一致性记录", kCols_HTRLYSETTINGCONSISTLOG, 20, 0, TableRoleHistory},
    {"HTRLYSETTINGLOG", "定值记录", kCols_HTRLYSETTINGLOG, 20, 0, TableRoleHistory},
    {"HTRLYSOELOG", "保护事件记录", kCols_HTRLYSOELOG, 25, 0, TableRoleHistory},
    {"HTRLYWAVEANDLOGICLOG", "录波与逻辑记录", kCols_HTRLYWAVEANDLOGICLOG, 18, 0, TableRoleHistory},
    {"HTVQCLOG", "电压无功记录", kCols_HTVQCLOG, 20, 0, TableRoleHistory},
    {"HTAGVCFILE", "自动发电电压文件", kCols_HTAGVCFILE, 6, 0, TableRoleHistory},
    {"WFHISTORYTICKET", "历史操作票", kCols_WFHISTORYTICKET, 18, 0, TableRoleHistory},
    {"RTMODIFYONLINE", "在线改库记录", kCols_RTMODIFYONLINE, 8, 0, TableRoleHistory},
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
