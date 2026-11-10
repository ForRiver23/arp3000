#ifndef ARP_MODEL_SIGNAL_CALC_H
#define ARP_MODEL_SIGNAL_CALC_H

#include "arp/model/record.h"

#include <QString>
#include <QDateTime>
#include <QByteArray>
#include <QtGlobal>

// 四遥与计算：遥测、遥信、遥控、遥脉、遥设、计算量、脚本、函数、合成信号、虚遥信与或。
// 字段名、顺序与 db/ghlxagc-scada/source/oracle_structure.sql 的建表语句一致。
// 可空列在库中可以为空。数值默认取 0，或取该列在结构脚本里写出的默认值。
// 文本默认空串，时间默认无效，二进制默认空。不另加空值标志，也不建表间引用。

namespace arp
{

// 遥测。表 RTANALOG。
struct RTANALOG
{
    static TableId tableId()
    {
        return TableId::RTANALOG;
    }

    static const char *tableName()
    {
        return "RTANALOG";
    }

    static int columnCount()
    {
        return 57;
    }

    qint64 YCSIGNALID = 0; // NUMBER，不可空，主键。遥测信号标识。
    QString YCSIGNALNAME; // VARCHAR2(128)，不可空。遥测信号名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 BAYID = 0; // NUMBER，不可空。间隔标识。
    qint64 EQUIPID = 0; // NUMBER，可空。设备标识。
    qint64 PROPERTY = 0; // NUMBER，不可空。信号属性。
    qint64 SIGNALGRADE = 0; // NUMBER，不可空。信号等级。
    qint64 TYPE = 0; // NUMBER，不可空。信号类型。
    qint64 NODEALIAID = 0; // NUMBER，不可空。节点别名标识。
    qint64 UNITID = 0; // NUMBER，不可空。装置标识。
    qint64 UNITMODELID = 0; // NUMBER，不可空。装置模板标识。
    qint64 POINTID = 0; // NUMBER，不可空。点号。
    qint64 ALARMAVAILBLE = 0; // NUMBER，不可空。告警允许。列名保持库中原文。
    double ALARMTOP = 0.0; // NUMBER，不可空。告警上限。连续量，用 double。
    double ALARMTOPDEATH = 0.0; // NUMBER，不可空。上限死区。连续量，用 double。
    double ALARMBOTTOM = 0.0; // NUMBER，不可空。告警下限。连续量，用 double。
    double ALARMBOTTOMDEATH = 0.0; // NUMBER，不可空。下限死区。连续量，用 double。
    qint64 ALARMGRADE = 0; // NUMBER，不可空。告警等级。
    double ALARMHITOP = 0.0; // NUMBER，不可空。上上限。连续量，用 double。
    double ALARMHITOPDEATH = 0.0; // NUMBER，不可空。上上限死区。连续量，用 double。
    double ALARMLOWBOTTOM = 0.0; // NUMBER，不可空。下下限。连续量，用 double。
    double ALARMLOWBOTTOMDEATH = 0.0; // NUMBER，不可空。下下限死区。连续量，用 double。
    double ALARMCHANGEVALUE = 0.0; // NUMBER，不可空。变化告警门槛。连续量，用 double。
    qint64 ALARMPICID = 0; // NUMBER，可空。告警画面标识。
    qint64 ALARMFLASHFLAG = 0; // NUMBER，可空。告警闪烁标志。
    double PTORCT = 0.0; // NUMBER，不可空。变比。连续量，用 double。
    double TIMESPARA = 0.0; // NUMBER，不可空。乘系数。连续量，用 double。
    double ADDPARA = 0.0; // NUMBER，不可空。加系数。连续量，用 double。
    qint64 SIGUNITNAMEID = 0; // NUMBER，不可空。量纲标识。
    double SENSITY = 0.0; // NUMBER，不可空。灵敏度。连续量，用 double。
    qint64 CALCID = 0; // NUMBER，不可空。计算公式标识。
    qint64 STOREMODE = 0; // NUMBER，不可空。存储方式。
    qint64 STOREPERIOD = 0; // NUMBER，可空。存储周期。
    qint64 SEQINNODE = 0; // NUMBER，可空。节点内序号。
    double VALUEOLD = 0.0; // NUMBER，可空。上次值。连续量，用 double。
    double REALVALUE = 0.0; // NUMBER，可空。实时值。连续量，用 double。
    double DVALUE = 0.0; // NUMBER，可空。差值。连续量，用 double。
    qint64 STATUS = 0; // NUMBER，可空。质量状态。
    qint64 BREAKLIMIT = 0; // NUMBER，可空。越限标志。
    qint64 ABNORMALTIMES = 0; // NUMBER，可空。异常次数。
    QDateTime CURRENTTIMETAG; // DATE，可空。当前时标。
    qint64 LINKCTRLID = 0; // NUMBER，不可空。关联控制标识。
    double SCALE = 0.0; // NUMBER，不可空。标度。连续量，用 double。
    double SCOPE = 0.0; // NUMBER，不可空。量程。连续量，用 double。
    double YCMAXVALUE = 0.0; // NUMBER，不可空。遥测最大值。连续量，用 double。
    QString YCPROPERTYNAME; // VARCHAR2(80)，可空。遥测属性名称。
    qint64 ALARMDELAYTIMER = 0; // NUMBER，可空。告警延时。
    double LOWVOLTRATING = 0.0; // NUMBER，可空。低电压额定值。连续量，用 double。
    qint64 CHANGELESSONFLAG = 0; // NUMBER，可空，默认 0。不变监视投入标志。
    QString MMSVARNAME; // VARCHAR2(80)，可空。MMS 变量名。
    qint64 UNITLOGICID = -1; // NUMBER，不可空，默认 -1。逻辑装置标识。
    qint64 FUN = -1; // NUMBER，不可空，默认 -1。功能码。
    qint64 INF = -1; // NUMBER，不可空，默认 -1。信息序号。
    QString YCSN; // VARCHAR2(128)，可空。遥测短名称。
    qint64 CPUADR = 0; // NUMBER，不可空，默认 0。CPU 地址。
    qint64 LINKYSID = -1; // NUMBER，不可空，默认 -1。关联遥设标识。
    QString SHORTADDR61850; // VARCHAR2(80)，可空。IEC 61850 短地址。
};

// 遥信。表 RTDIGITAL。
struct RTDIGITAL
{
    static TableId tableId()
    {
        return TableId::RTDIGITAL;
    }

    static const char *tableName()
    {
        return "RTDIGITAL";
    }

    static int columnCount()
    {
        return 66;
    }

    qint64 YXSIGNALID = 0; // NUMBER，不可空，主键。遥信信号标识。
    QString YXSIGNALNAME; // VARCHAR2(128)，不可空。遥信信号名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 BAYID = 0; // NUMBER，不可空。间隔标识。
    qint64 EQUIPID = 0; // NUMBER，不可空。设备标识。
    qint64 PROPERTY = 0; // NUMBER，不可空。信号属性。
    qint64 TYPE = 0; // NUMBER，不可空。信号类型。
    qint64 NODEALIAID = 0; // NUMBER，不可空。节点别名标识。
    qint64 UNITID = 0; // NUMBER，不可空。装置标识。
    qint64 UNITMODELID = 0; // NUMBER，不可空。装置模板标识。
    qint64 POINTTYPE = 0; // NUMBER，不可空。点类型。
    qint64 POINTID = 0; // NUMBER，不可空。点号。
    qint64 CLOSEPOINTID = 0; // NUMBER，可空。合位点号。
    qint64 OPENPOINTID = 0; // NUMBER，可空。分位点号。
    qint64 CTRLBYTE = 0; // NUMBER，可空。控制字。
    qint64 ALARMFLAGOPEN = 0; // NUMBER，不可空。分告警标志。
    qint64 ALARMFLAGCLOSE = 0; // NUMBER，不可空。合告警标志。
    qint64 ALARMOPENPICID = 0; // NUMBER，可空。分告警画面标识。
    qint64 ALARMCLOSEPICID = 0; // NUMBER，可空。合告警画面标识。
    QString ALARMOPENMSG; // VARCHAR2(80)，可空。分告警语句。
    QString ALARMCLOSEMSG; // VARCHAR2(80)，可空。合告警语句。
    qint64 LINKCTRLID = 0; // NUMBER，可空。关联控制标识。
    qint64 CALCID = 0; // NUMBER，不可空。计算公式标识。
    qint64 SEQINNODE = 0; // NUMBER，可空。节点内序号。
    qint64 CLOSESEQINNODE = 0; // NUMBER，可空。合位在节点内的序号。
    qint64 OPENSEQINNODE = 0; // NUMBER，可空。分位在节点内的序号。
    qint64 VALUEOLD = 0; // NUMBER，可空。上次值。
    qint64 REALVALUE = 0; // NUMBER，可空。实时值。
    qint64 DVALUE = 0; // NUMBER，可空。变位值。
    qint64 STATUS = 0; // NUMBER，可空。质量状态。
    qint64 ABNORMALTIMES = 0; // NUMBER，可空。异常次数。
    QDateTime CURRENTTIMETAG; // DATE，可空。当前时标。
    qint64 ALWAYSONOFF = 0; // NUMBER，不可空。常开常闭属性。
    qint64 OPENALWAYSONOFF = 0; // NUMBER，不可空。分位常开常闭。
    qint64 CLOSEALWAYSONOFF = 0; // NUMBER，不可空。合位常开常闭。
    QString ALARMCLOSECLOSEMSG; // VARCHAR2(80)，可空。合到合告警语句。
    QString ALARMOPENOPENMSG; // VARCHAR2(80)，可空。分到分告警语句。
    qint64 FILTERCOS = 0; // NUMBER，可空。过滤变位。
    qint64 FILTERSOE = 0; // NUMBER，可空。过滤事件顺序记录。
    qint64 REALARMFLAG = 0; // NUMBER，可空。重复告警标志。
    qint64 SMSSENDFLAG = 0; // NUMBER，可空。短信发送标志。
    qint64 KEEPFROMCLOSETOOTHER = 0; // NUMBER，可空。合位保持时间。
    qint64 KEEPFROMOPENTOOTHER = 0; // NUMBER，可空。分位保持时间。
    qint64 SETVALUE = 0; // NUMBER，可空。人工置数值。
    qint64 WFSTATUS = 0; // NUMBER，可空。五防状态。
    qint64 ALARMSIGNALTYPE = 0; // NUMBER，可空。告警信号类型。
    qint64 ALARMDELAYTIMER = 0; // NUMBER，可空。告警延时。
    qint64 ALARMTRIGGER = 0; // NUMBER，可空。告警触发方式。
    qint64 NOFILTERSETTINGCOUNT = 0; // NUMBER，可空，默认 0。免过滤次数。
    qint64 COUNTSHOWLINKYCID = -1; // NUMBER，可空，默认 -1。计数显示关联遥测标识。
    qint64 DELAYALARMONFLAG = 0; // NUMBER，可空，默认 0。延时告警投入。
    qint64 FILTERALARMONFLAG = 0; // NUMBER，可空，默认 0。过滤告警投入。
    qint64 RELATIONFAULTYX = -1; // NUMBER，可空，默认 -1。关联事故遥信标识。
    qint64 SPECCOMPSIGID = -1; // NUMBER，不可空，默认 -1。指定合成信号标识。
    QString MMSVARNAME; // VARCHAR2(80)，可空。MMS 变量名。
    qint64 UNITLOGICID = -1; // NUMBER，不可空，默认 -1。逻辑装置标识。
    qint64 FUN = -1; // NUMBER，不可空，默认 -1。功能码。
    qint64 INF = -1; // NUMBER，不可空，默认 -1。信息序号。
    qint64 CLOSEFUN = -1; // NUMBER，不可空，默认 -1。合位功能码。
    qint64 CLOSEINF = -1; // NUMBER，不可空，默认 -1。合位信息序号。
    qint64 OPENFUN = -1; // NUMBER，不可空，默认 -1。分位功能码。
    qint64 OPENINF = -1; // NUMBER，不可空，默认 -1。分位信息序号。
    qint64 CPUADR = 0; // NUMBER，不可空，默认 0。CPU 地址。
    qint64 CLOSECPUADR = 0; // NUMBER，不可空，默认 0。合位 CPU 地址。
    qint64 OPENCPUADR = 0; // NUMBER，不可空，默认 0。分位 CPU 地址。
    QString SHORTADDR61850; // VARCHAR2(80)，可空。IEC 61850 短地址。
};

// 遥控。表 RTCONTROL。
struct RTCONTROL
{
    static TableId tableId()
    {
        return TableId::RTCONTROL;
    }

    static const char *tableName()
    {
        return "RTCONTROL";
    }

    static int columnCount()
    {
        return 40;
    }

    qint64 CTRLSIGNALID = 0; // NUMBER，不可空，主键。遥控信号标识。
    QString CTRLSIGNALNAME; // VARCHAR2(128)，不可空。遥控信号名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 BAYID = 0; // NUMBER，不可空。间隔标识。
    qint64 EQUIPID = 0; // NUMBER，不可空。设备标识。
    qint64 NODEALIAID = 0; // NUMBER，不可空。节点别名标识。
    qint64 UNITID = 0; // NUMBER，不可空。装置标识。
    qint64 UNITMODELID = 0; // NUMBER，不可空。装置模板标识。
    qint64 CLOSEPOINTID = 0; // NUMBER，不可空。合闸点号。
    qint64 TRIPPOINTID = 0; // NUMBER，不可空。跳闸点号。
    qint64 STOPPOINTID = 0; // NUMBER，不可空。急停点号。
    qint64 CONTROLTYPE = 0; // NUMBER，不可空。控制类型。
    qint64 OPERTYPE = 0; // NUMBER，可空。操作类型。
    qint64 CONDITIONEXPID = 0; // NUMBER，不可空。闭锁条件标识。
    QString CLOSEDESCRIPTION; // VARCHAR2(50)，可空。合闸描述。
    QString TRIPDESCRIPTION; // VARCHAR2(50)，可空。跳闸描述。
    double SETTINGVALUE = 0.0; // NUMBER，可空。设定值。连续量，用 double。
    qint64 CLOSESEQINNODE = 0; // NUMBER，不可空。合闸在节点内的序号。
    qint64 TRIPSEQINNODE = 0; // NUMBER，不可空。跳闸在节点内的序号。
    qint64 STOPSEQINNODE = 0; // NUMBER，可空。急停在节点内的序号。
    qint64 NEEDCHECKSTATE = 0; // NUMBER，不可空。是否核对状态。
    qint64 NEEDWFCHECK = 0; // NUMBER，不可空。是否做五防校验。
    qint64 YKALLOWSTOP = 0; // NUMBER，不可空。是否允许急停。
    qint64 WFINVALIDYK = 0; // NUMBER，可空，默认 0。五防无效时是否仍允许遥控。
    QString MMSVARNAME; // VARCHAR2(80)，可空。MMS 变量名。
    qint64 CHANNELTYPE = 0; // NUMBER，不可空，默认 0。通道类型。
    qint64 UNITLOGICID = -1; // NUMBER，不可空，默认 -1。逻辑装置标识。
    qint64 CLOSEFUN = -1; // NUMBER，不可空，默认 -1。合闸功能码。
    qint64 CLOSEINF = -1; // NUMBER，不可空，默认 -1。合闸信息序号。
    qint64 TRIPFUN = -1; // NUMBER，不可空，默认 -1。跳闸功能码。
    qint64 TRIPINF = -1; // NUMBER，不可空，默认 -1。跳闸信息序号。
    qint64 STOPFUN = -1; // NUMBER，不可空，默认 -1。急停功能码。
    qint64 STOPINF = -1; // NUMBER，不可空，默认 -1。急停信息序号。
    qint64 CLOSECPUADR = 0; // NUMBER，不可空，默认 0。合闸 CPU 地址。
    qint64 TRIPCPUADR = 0; // NUMBER，不可空，默认 0。跳闸 CPU 地址。
    qint64 STOPCPUADR = 0; // NUMBER，不可空，默认 0。急停 CPU 地址。
    QString SHORTADDR61850; // VARCHAR2(80)，可空。IEC 61850 短地址。
    qint64 CLOSERULEID = -1; // NUMBER，不可空，默认 -1。合闸规则标识。
    qint64 TRIPRULEID = -1; // NUMBER，不可空，默认 -1。跳闸规则标识。
    QString YTSTOPMMSVARNAME; // VARCHAR2(80)，可空。遥调急停变量名。
};

// 遥脉。表 RTPOWER。
struct RTPOWER
{
    static TableId tableId()
    {
        return TableId::RTPOWER;
    }

    static const char *tableName()
    {
        return "RTPOWER";
    }

    static int columnCount()
    {
        return 32;
    }

    qint64 YMSIGNALID = 0; // NUMBER，不可空，主键。遥脉信号标识。
    QString YMSIGNALNAME; // VARCHAR2(128)，不可空。遥脉信号名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 BAYID = 0; // NUMBER，不可空。间隔标识。
    qint64 EQUIPID = 0; // NUMBER，不可空。设备标识。
    qint64 NODEALIAID = 0; // NUMBER，不可空。节点别名标识。
    qint64 UNITID = 0; // NUMBER，不可空。装置标识。
    qint64 UNITMODELID = 0; // NUMBER，不可空。装置模板标识。
    qint64 POINTID = 0; // NUMBER，不可空。点号。
    qint64 PROPERTY = 0; // NUMBER，不可空。信号属性。
    qint64 TYPE = 0; // NUMBER，不可空。信号类型。
    double INITVALUE = 0.0; // NUMBER，不可空。初值。连续量，用 double。
    double MAXVALUE = 0.0; // NUMBER，不可空。满码值。连续量，用 double。
    double PTORCT = 0.0; // NUMBER，不可空。变比。连续量，用 double。
    double TIMESPARA = 0.0; // NUMBER，不可空。乘系数。连续量，用 double。
    double ADDPARA = 0.0; // NUMBER，不可空。加系数。连续量，用 double。
    qint64 SIGUNITNAMEID = 0; // NUMBER，不可空。量纲标识。
    double SENSITY = 0.0; // NUMBER，不可空。灵敏度。连续量，用 double。
    qint64 CALCID = 0; // NUMBER，可空。计算公式标识。
    qint64 STOREMODE = 0; // NUMBER，不可空。存储方式。
    qint64 STOREPERIOD = 0; // NUMBER，可空。存储周期。
    qint64 SEQINNODE = 0; // NUMBER，可空。节点内序号。
    double VALUEOLD = 0.0; // NUMBER，可空。上次值。连续量，用 double。
    double REALVALUE = 0.0; // NUMBER，可空。实时值。连续量，用 double。
    double DVALUE = 0.0; // NUMBER，可空。差值。连续量，用 double。
    double CUMULATEVALUE = 0.0; // NUMBER，可空。累加值。连续量，用 double。
    qint64 STATUS = 0; // NUMBER，可空。质量状态。
    QDateTime CURRENTTIMETAG; // DATE，可空。当前时标。
    double SCALE = 0.0; // NUMBER，不可空。标度。连续量，用 double。
    QString MMSVARNAME; // VARCHAR2(80)，可空。MMS 变量名。
    qint64 UNITLOGICID = -1; // NUMBER，不可空，默认 -1。逻辑装置标识。
    QString SHORTADDR61850; // VARCHAR2(80)，可空。IEC 61850 短地址。
};

// 遥设。表 ARPSET。
struct ARPSET
{
    static TableId tableId()
    {
        return TableId::ARPSET;
    }

    static const char *tableName()
    {
        return "ARPSET";
    }

    static int columnCount()
    {
        return 16;
    }

    qint64 YSSIGNALID = 0; // NUMBER，不可空，主键。遥设信号标识。
    QString YSSIGNALNAME; // VARCHAR2(128)，可空。遥设信号名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 BAYID = 0; // NUMBER，不可空。间隔标识。
    qint64 EQUIPID = 0; // NUMBER，不可空。设备标识。
    qint64 CHANNELTYPE = 0; // NUMBER，不可空。通道类型。
    qint64 NODEALIAID = 0; // NUMBER，不可空。节点别名标识。
    qint64 UNITLOGICID = 0; // NUMBER，不可空。逻辑装置标识。
    qint64 UNITID = 0; // NUMBER，不可空。装置标识。
    qint64 UNITMODELID = 0; // NUMBER，不可空。装置模板标识。
    qint64 CPUADR = 0; // NUMBER，不可空。CPU 地址。
    QString MMSVARNAME; // VARCHAR2(480)，可空。MMS 变量名。
    qint64 SEQINNODE = 0; // NUMBER，不可空。节点内序号。
    qint64 POINTID = 0; // NUMBER，不可空。点号。
    QString SHORTADDR61850; // VARCHAR2(80)，可空。IEC 61850 短地址。
    qint64 NEEDCHECKVALUE = 0; // NUMBER(10, 0)，可空。是否核对返回值。
};

// 计算量。表 RTCALCULATION。
struct RTCALCULATION
{
    static TableId tableId()
    {
        return TableId::RTCALCULATION;
    }

    static const char *tableName()
    {
        return "RTCALCULATION";
    }

    static int columnCount()
    {
        return 12;
    }

    qint64 CALCID = 0; // NUMBER，可空。计算公式标识。
    qint64 SITEID = 0; // NUMBER，可空。厂站标识。
    qint64 EQUIPID = 0; // NUMBER，可空。设备标识。
    qint64 SIGNALTYPE = 0; // NUMBER，可空。参与计算的信号类型。
    qint64 SIGNALID = 0; // NUMBER，可空。参与计算的信号标识。
    QByteArray EXPRESSION; // BLOB，可空。计算表达式。
    QByteArray MIDCODE; // BLOB，可空。中间码。
    QByteArray EXPSHARE; // BLOB，可空。共享表达式。
    QByteArray SHAREMIDCODEUNIT; // BLOB，可空。装置侧共享中间码。
    QByteArray EXPSPLIT; // BLOB，可空。分解表达式。
    QByteArray SPLITMIDCODE; // BLOB，可空。分解中间码。
    QByteArray SHAREMIDCODEHMI; // BLOB，可空。人机侧共享中间码。
};

// 脚本表达式。表 RTSCRIPTEXPRESSINFO。
struct RTSCRIPTEXPRESSINFO
{
    static TableId tableId()
    {
        return TableId::RTSCRIPTEXPRESSINFO;
    }

    static const char *tableName()
    {
        return "RTSCRIPTEXPRESSINFO";
    }

    static int columnCount()
    {
        return 4;
    }

    qint64 SCRIPTID = 0; // NUMBER，不可空，主键。脚本标识。
    qint64 SCRIPTTYPE = 0; // NUMBER，可空。脚本类型。
    QString SCRIPTEXP; // VARCHAR2(2048)，可空。脚本原文。
    QByteArray SCRIPTMIDCODE; // BLOB，可空。脚本中间码。
};

// 自定义函数。表 FUNCTABLE。
struct FUNCTABLE
{
    static TableId tableId()
    {
        return TableId::FUNCTABLE;
    }

    static const char *tableName()
    {
        return "FUNCTABLE";
    }

    static int columnCount()
    {
        return 7;
    }

    qint64 FUNCID = 0; // NUMBER，不可空，主键。函数标识。
    QString NAME; // VARCHAR2(100)，可空。函数名称。
    QString EXPLAIN; // VARCHAR2(500)，可空。函数说明。
    QString VARTYPE; // VARCHAR2(300)，可空。变量类型描述。
    qint64 DATATYPE = 0; // NUMBER，可空。返回值类型。
    QByteArray MIDCODE; // BLOB，可空。中间码。
    QByteArray EXPRESSION; // BLOB，可空。表达式。
};

// 合成信号。表 RTCOMPOSITESIGNAL。
struct RTCOMPOSITESIGNAL
{
    static TableId tableId()
    {
        return TableId::RTCOMPOSITESIGNAL;
    }

    static const char *tableName()
    {
        return "RTCOMPOSITESIGNAL";
    }

    static int columnCount()
    {
        return 13;
    }

    qint64 ID = -1; // NUMBER，不可空，默认 -1。记录标识。
    qint64 YXLINKID = 0; // NUMBER，不可空。结果遥信标识。
    qint64 DELAYRETURNON = 0; // NUMBER，不可空，默认 0。延时返回投入。
    qint64 DELAYTIMESETTING = 0; // NUMBER，不可空，默认 0。延时定值。
    qint64 COMPISITETYPE = 0; // NUMBER，不可空，默认 0。合成方式。
    QString COSSIGORCOMPOSITEIDSTR; // VARCHAR2(1024)，可空。参与合成的信号串。
    qint64 FAULTLOCKCOMPOSITEID = -1; // NUMBER，可空，默认 -1。事故总闭锁标识。
    qint64 FAULTLOCKVALUE = 1; // NUMBER，可空，默认 1。事故总闭锁值。
    qint64 SWTICHHW = -1; // NUMBER，可空，默认 -1。开关合位。列名保持库中原文。
    qint64 SWTICHTW = -1; // NUMBER，可空，默认 -1。开关跳位。列名保持库中原文。
    qint64 SWTICHHH = -1; // NUMBER，可空，默认 -1。开关合后。列名保持库中原文。
    QString PROTECTCOMPOSITEIDSTR; // VARCHAR2(1024)，可空。保护信号串。
    qint64 SWITCHFAULTYXID = -1; // NUMBER，可空，默认 -1。开关事故遥信标识。
};

// 虚遥信与或。表 SIGYXANDOR。
struct SIGYXANDOR
{
    static TableId tableId()
    {
        return TableId::SIGYXANDOR;
    }

    static const char *tableName()
    {
        return "SIGYXANDOR";
    }

    static int columnCount()
    {
        return 17;
    }

    qint64 ID = 0; // NUMBER，不可空，主键。记录标识。
    QString SIGNAME; // VARCHAR2(50)，可空。虚信号名称。
    qint64 SITEID = 0; // NUMBER，可空。厂站标识。
    qint64 NODEALIAID = 0; // NUMBER，可空。节点别名标识。
    qint64 UNITID = 0; // NUMBER，可空。装置标识。
    qint64 CHANNELID = 0; // NUMBER，可空。通道号。
    QString CHANNELNAME; // VARCHAR2(80)，可空。通道名称。
    qint64 SIGTYPE = 0; // NUMBER，可空。信号类型。
    qint64 DELAYCLOSE = 0; // NUMBER，可空。合闸延时。
    qint64 DELAYOPEN = 0; // NUMBER，可空。分闸延时。
    QString MMSVARNAME; // VARCHAR2(80)，可空。MMS 变量名。
    qint64 VYXFUN = 0; // NUMBER，可空，默认 0。虚遥信功能码。
    qint64 VYXINF = 0; // NUMBER，可空，默认 0。虚遥信信息序号。
    qint64 RES = 0; // NUMBER，可空，默认 0。预留。
    qint64 CPUADR = 0; // NUMBER，可空。CPU 地址。
    qint64 UNITLOGICID = 0; // NUMBER，可空。逻辑装置标识。
    qint64 CALSIGTYPE = 0; // NUMBER，可空。计算信号类型。
};

// 虚遥信与或分量。表 SIGYXANDOR_CONTENT。
struct SIGYXANDOR_CONTENT
{
    static TableId tableId()
    {
        return TableId::SIGYXANDOR_CONTENT;
    }

    static const char *tableName()
    {
        return "SIGYXANDOR_CONTENT";
    }

    static int columnCount()
    {
        return 17;
    }

    qint64 ID = 0; // NUMBER，不可空，主键。记录标识。
    qint64 SIGYXANDORID = 0; // NUMBER，可空。所属虚遥信标识。
    qint64 SEQID = 0; // NUMBER，可空。分量序号。
    qint64 HTSEQID = 0; // NUMBER，可空。后台序号。
    qint64 UNITID = 0; // NUMBER，可空。装置标识。
    qint64 CHANNELID = 0; // NUMBER，可空。通道号。
    QString UNITNAME; // VARCHAR2(80)，可空。装置名称。
    QString CHANNELNAME; // VARCHAR2(80)，可空。通道名称。
    qint64 VALIDFLAG = 0; // NUMBER，可空。有效标志。
    qint64 SIGTYPE = 0; // NUMBER，可空。信号类型。
    QString MMSVARNAME; // VARCHAR2(80)，可空。MMS 变量名。
    qint64 VYXFUN = 0; // NUMBER，可空，默认 0。虚遥信功能码。
    qint64 VYXINF = 0; // NUMBER，可空，默认 0。虚遥信信息序号。
    qint64 UNITLOGICID = 0; // NUMBER，可空。逻辑装置标识。
    qint64 CPUADR = 0; // NUMBER，可空。CPU 地址。
    qint64 SIGSUBTYPE = 0; // NUMBER，可空。信号子类型。
    double YCMULTIPLIER = 0.0; // NUMBER，可空。遥测系数。连续量，用 double。
};
} // namespace arp

#endif
