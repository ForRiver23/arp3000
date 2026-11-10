#ifndef ARP_ACQUIRE_HISTORY_TABLES_H
#define ARP_ACQUIRE_HISTORY_TABLES_H

#include <QtGlobal>
#include <QByteArray>
#include <QDateTime>
#include <QString>

namespace arp {
namespace acquire {

// 告警与历史。成员名与 oracle_structure.sql 的列名一致。
// 主键列按约束视为非空。空文本、无效时间和空二进制表示可空列的缺省状态。
// 导出中没有 ALARMSCHEME、ALARMEVENTMUSTER、ALARMGROUP，这里不建对应类型。

// 遥信变位历史。
struct HTCOSLOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 YXID = 0; // 遥信标识，可空
    QString YXNAME; // 遥信名称，可空
    qint64 OLDVALUE = 0; // 旧值，可空
    qint64 NEWVALUE = 0; // 新值，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 BAYID = 0; // 间隔标识，可空
    qint64 EQUIPID = 0; // 设备标识，可空
    qint64 MSEC = 0; // 毫秒，非空
    qint64 SITEID = 0; // 厂站标识，非空
    qint64 FLAGACK = 0; // 确认标志，非空
    QString ACKPERSON; // 确认人，可空
};

// 事件顺序记录历史。
struct HTSOELOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 YXID = 0; // 遥信标识，可空
    QString YXNAME; // 遥信名称，可空
    qint64 VALUETYPE = 0; // 取值类型，可空
    QString EVENTNAME; // 事件名称，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 STARTMS = 0; // 起始毫秒，可空
    qint64 FLAGACK = 0; // 确认标志，可空
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 BAYID = 0; // 间隔标识，可空
    qint64 EQUIPID = 0; // 设备标识，可空
    QString PICTUREPOP; // 推画面名，可空
    QDateTime TIMEIN; // 入库时间，可空
    QString ACKPERSON; // 确认人，可空
};

// 越限历史。
struct HTBREAKLIMITLOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 SIGTYPE = 0; // 信号类型，可空
    qint64 SIGNALID = 0; // 信号标识，可空
    QString SIGNALNAME; // 信号名称，可空
    qint64 BREAKLIMITTYPE = 0; // 越限类型，可空
    QString EVENTNAME; // 事件名称，可空
    QDateTime STARTTIME; // 起始时间，可空
    QDateTime ENDTIME; // 结束时间，可空
    double LIMITVALUE = 0.0; // 限值，可空
    double BREAKVALUE = 0.0; // 越限值，可空
    qint64 RECOVERD = 0; // 是否已恢复，可空
    qint64 FLAGACK = 0; // 确认标志，可空
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 BAYID = 0; // 间隔标识，可空
    qint64 EQUIPID = 0; // 设备标识，可空
    QString PICTUREPOP; // 推画面名，可空
    double RECOVERVALUE = 0.0; // 恢复值，可空
    QString ACKPERSON; // 确认人，可空
};

// 保护事件历史。
struct HTRLYSOELOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 UNITID = 0; // 装置标识，可空
    QString UNITNAME; // 装置名称，可空
    qint64 UNITMODELID = 0; // 装置型号标识，可空
    QString UNITMODELNAME; // 装置型号名称，可空
    qint64 EVENTPOINTID = 0; // 事件点标识，可空
    QString EVENTNAME; // 事件名称，可空
    qint64 FAULTID = 0; // 故障量标识，可空
    QString FAULTNAME; // 故障量名称，可空
    double FAULTVALUE = 0.0; // 故障量值，可空
    QString MEASURE; // 测量描述，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 STARTMS = 0; // 起始毫秒，可空
    qint64 DOSUM = 0; // 动作次数，可空
    qint64 FLAGACK = 0; // 确认标志，可空
    qint64 FRONTERALIAID = 0; // 前置别名标识，可空
    qint64 EVENTSEQID = 0; // 事件顺序号，可空
    qint64 EVENTKIND = 0; // 事件类别，可空
    qint64 FAN = 0; // 故障序号，可空
    qint64 RETTIME = 0; // 相对时间，可空
    QString ACKPERSON; // 确认人，可空
};

// 保护自检历史。
struct HTRLYSELFCHECKLOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 EVENTPOINTSID = 0; // 事件点标识，可空
    qint64 UNITID = 0; // 装置标识，可空
    QString UNITNAME; // 装置名称，可空
    qint64 UNITMODELID = 0; // 装置型号标识，可空
    QString UNITMODELNAME; // 装置型号名称，可空
    qint64 CHECKPOINTID = 0; // 自检点标识，可空
    QString CHECKNAME; // 自检名称，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 STARTMS = 0; // 起始毫秒，可空
    qint64 FLAGACK = 0; // 确认标志，可空
    qint64 FRONTERALIAID = 0; // 前置别名标识，可空
    QString ACKPERSON; // 确认人，可空
};

// 保护定值修改历史。
struct HTRLYSETTINGLOG
{
    qint64 ID = 0; // 记录标识，非空
    QString SITENAME; // 厂站名称，可空
    qint64 BAYID = 0; // 间隔标识，可空
    QString BAYNAME; // 间隔名称，可空
    qint64 UNITID = 0; // 装置标识，可空
    QString UNITNAME; // 装置名称，可空
    qint64 UNITMODELID = 0; // 装置型号标识，可空
    QString UNITMODELNAME; // 装置型号名称，可空
    qint64 DEFGROUP = 0; // 定值组号，可空
    qint64 DEFID = 0; // 定值标识，可空
    QString DEFNAME; // 定值名称，可空
    QString DEFTYPENAME; // 定值类型名称，可空
    QString DEFDETAILNAME; // 定值条目名称，可空
    qint64 DEFDETAILPOSITION = 0; // 定值条目位置，可空
    qint64 DEFTYPEID = 0; // 定值类型标识，可空
    QString SETTINGDEFVALUE; // 当前定值，可空
    QString OLDDEFVALUE; // 原定值，可空
    QString OPERATORNAME; // 操作人，可空
    QString SUPERVISORNAME; // 监护人，可空
    QDateTime STARTTIME; // 起始时间，可空
};

// 保护定值一致性历史。
struct HTRLYSETTINGCONSISTLOG
{
    qint64 ID = 0; // 记录标识，非空
    QString SITENAME; // 厂站名称，可空
    qint64 BAYID = 0; // 间隔标识，可空
    QString BAYNAME; // 间隔名称，可空
    qint64 UNITID = 0; // 装置标识，可空
    QString UNITNAME; // 装置名称，可空
    qint64 UNITMODELID = 0; // 装置型号标识，可空
    QString UNITMODELNAME; // 装置型号名称，可空
    qint64 DEFGROUP = 0; // 定值组号，可空
    qint64 DEFID = 0; // 定值标识，可空
    QString DEFNAME; // 定值名称，可空
    QString DEFDETAILNAME; // 定值条目名称，可空
    qint64 DEFDETAILPOSITION = 0; // 定值条目位置，可空
    qint64 DEFTYPEID = 0; // 定值类型标识，可空
    QString DEFTYPENAME; // 定值类型名称，可空
    QString SETTINGDEFVALUE; // 当前定值，可空
    QString OLDDEFVALUE; // 原定值，可空
    QString OPERATORNAME; // 操作人，可空
    QString SUPERVISORNAME; // 监护人，可空
    QDateTime STARTTIME; // 起始时间，可空
};

// 保护录波与逻辑文件历史。
struct HTRLYWAVEANDLOGICLOG
{
    qint64 ID = 0; // 记录标识，非空
    qint64 SITEID = 0; // 厂站标识，非空
    QString SITENAME; // 厂站名称，非空
    qint64 BAYID = 0; // 间隔标识，非空
    QString BAYNAME; // 间隔名称，非空
    qint64 UNITID = 0; // 装置标识，非空
    QString UNITNAME; // 装置名称，非空
    qint64 FAN = 0; // 故障序号，非空
    QString EVENTNAME; // 事件名称，可空
    QDateTime RECORDTIME; // 记录时间，非空
    qint64 RECORDMILLSECOND = 0; // 记录毫秒，可空
    QString WAVEFILENAME; // 录波文件名，可空
    QString LOGICFILENAME; // 逻辑文件名，可空
    QByteArray WAVEHDRFILE; // 录波头，可空
    QByteArray WAVECFGFILE; // 录波配置，可空
    QByteArray WAVEDATAFILE; // 录波数据，可空
    QByteArray LOGICDATAFILE; // 逻辑数据，可空
    QByteArray BZGDATAFILE; // BZG 数据，可空
};

// 故障曲线历史。
struct HTFAULTCURVELOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 UNITID = 0; // 装置标识，可空
    QString UNITNAME; // 装置名称，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 STARTMS = 0; // 起始毫秒，可空
    qint64 PERIOD = 0; // 采样周期，可空
    QString FAULTMSG; // 故障简述，可空
    QByteArray DATA; // 曲线数据，可空
};

// 故障录波历史。
struct HTFAULTREMLOG
{
    qint64 ID = 0; // 记录标识，非空
    QString NAME; // 名称，可空
    qint64 SITEID = 0; // 厂站标识，可空
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QDateTime STARTTIME; // 起始时间，可空
    qint64 FORE_POINTS = 0; // 故障前点数，可空
    qint64 BACK_POINTS = 0; // 故障后点数，可空
    qint64 INTERVALS = 0; // 点间隔，可空
    qint64 COUNTYCSIGS = 0; // 遥测路数，可空
    qint64 COUNTYXSIGS = 0; // 遥信路数，可空
    QByteArray ANALOG; // 模拟量数据，可空
    QByteArray DIGITAL; // 状态量数据，可空
    QByteArray HEADFILE; // 头文件数据，可空
    QByteArray CFGFILE; // 配置文件数据，可空
    QByteArray DATAFILE; // 数据文件数据，可空
};

// 操作历史。
struct HTOPERATIONLOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    qint64 CTRLSIGID = 0; // 控制信号标识，可空
    QString CTRLSIGNAME; // 控制信号名称，可空
    QString ORIGSTATION; // 发令来源，可空
    qint64 CTRLTYPE = 0; // 控制类型，可空
    qint64 OPERTYPE = 0; // 操作类型，可空
    double OPERVALUE = 0.0; // 操作值，可空
    QDateTime STARTTIME; // 起始时间，可空
    QString OPERATORNAME; // 操作人，可空
    QString SUPERVISORNAME; // 监护人，可空
    QString OPERATIONMSG; // 操作信息，可空
    QString OPERATIONRESULT; // 操作结果，可空
    qint64 FLAGACK = 0; // 确认标志，可空
    QString ACKPERSON; // 确认人，可空
};

// 设备检修历史。
struct HTEQUIPCHECKLOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
    QString CHECKCONTENT; // 检修内容，可空
    QDateTime STARTTIME; // 起始时间，可空
    QDateTime ENDTIME; // 结束时间，可空
    QString PERSONNAME; // 人员姓名，可空
    qint64 CHECKEND = 0; // 检修是否结束，可空
    QString UNITNAME; // 装置名称，可空
};

// 用户日志。
struct HTUSERLOG
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString USERNAME; // 用户名，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 LOGTYPE = 0; // 日志类型，可空
    QString LOGTYPENAME; // 日志类型名称，可空
};

// 系统错误。
struct SYSERRORINFO
{
    qint64 LOCALID = 0; // 本地序号，非空，主键
    qint64 REMOTEID = 0; // 远端序号，非空，主键
    QString SITENAME; // 厂站名称，可空
    QString SOURCENAME; // 来源名称，可空
    QString ERRORINFO; // 错误信息，可空
    QDateTime STARTTIME; // 起始时间，可空
    qint64 FLAGACK = 0; // 确认标志，可空
    qint64 ERROBJID = 0; // 错误对象标识，可空
    qint64 ERRSTATE = 0; // 错误状态，可空
    qint64 ERRTYPE = 0; // 错误类型，可空
    QString ACKPERSON; // 确认人，可空
};

// 服务退出记录。
struct SERVEREXITLOG
{
    qint64 ID = 0; // 记录标识，非空
    QDateTime EXITDATE; // 退出时间，可空
};

// 各类历史的本地序号。
struct HTLOCALID
{
    qint64 FAULTCURVEID = 0; // 故障曲线序号，非空
    qint64 OVERLIMITID = 0; // 越限序号，可空
    qint64 SOEID = 0; // 事件序号，可空
    qint64 RELAYSOEID = 0; // 保护事件序号，可空
    qint64 SELFCHECKID = 0; // 自检序号，可空
    qint64 OPERATIONID = 0; // 操作序号，可空
    qint64 RELAYSETTINGID = 0; // 定值序号，可空
    qint64 EQUIPCHECKID = 0; // 检修序号，可空
    qint64 SYSERRORID = 0; // 系统错误序号，可空
    qint64 FAULTREMID = 0; // 录波序号，可空
    qint64 COSID = 0; // 变位序号，可空
    qint64 VQCID = 0; // 电压无功序号，非空
    qint64 SIGNID = 0; // 挂牌序号，可空
};

// 历史修改确认。
struct HTMODIFYINFO
{
    qint64 TABLEID = 0; // 表标识，可空
    qint64 RECORDID = 0; // 记录标识，非空
    qint64 ISACK = 0; // 是否确认，可空，缺省 0
};

// 日存储定义。
struct HTDAYSTORE
{
    qint64 ID = 0; // 记录标识，非空，主键
    qint64 SIGTYPE = 0; // 信号类型，可空
    qint64 SIGID = 0; // 信号标识，可空
    QString SIGNAME; // 信号名称，可空
    qint64 STOREMODE = 0; // 存储方式，可空
    qint64 STOREPERIOD = 0; // 存储周期，可空
    QString SITENAME; // 厂站名称，可空
    QString BAYNAME; // 间隔名称，可空
    QString EQUIPNAME; // 设备名称，可空
};

// 日存储统计。
struct HTDAYSTORE_DATA
{
    qint64 ID = 0; // 记录标识，可空，缺省 0
    qint64 LINKID = 0; // 日数据关联标识，非空，主键
    QDateTime YMD; // 统计日，非空，主键
    double MAXVALUE = 0.0; // 最大值，可空
    double MINVALUE = 0.0; // 最小值，可空
    QDateTime MAXTIME; // 最大值时间，可空
    QDateTime MINTIME; // 最小值时间，可空
    double AVGVALUE = 0.0; // 平均值，可空
    double SUMVALUE = 0.0; // 累计值，可空
    double PEAKVALUE = 0.0; // 峰值，可空
    double VALLEYVALUE = 0.0; // 谷值，可空
    QByteArray CLOCKVALUE; // 整点值数据，可空
    QByteArray CLOCKMETER; // 整点表底数据，可空
    QByteArray CURVEVALUE; // 曲线数据，可空
};

} // namespace acquire
} // namespace arp

#endif
