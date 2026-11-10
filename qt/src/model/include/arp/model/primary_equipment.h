#ifndef ARP_MODEL_PRIMARY_EQUIPMENT_H
#define ARP_MODEL_PRIMARY_EQUIPMENT_H

#include "arp/model/record.h"

#include <QString>
#include <QDateTime>
#include <QtGlobal>

// 一次设备：厂站、间隔、设备、电压等级、设备类型、量纲、CVT。
// 字段名、顺序与 db/ghlxagc-scada/source/oracle_structure.sql 的建表语句一致。
// 可空列在库中可以为空。数值默认取 0，或取该列在结构脚本里写出的默认值。
// 文本默认空串，时间默认无效，二进制默认空。不另加空值标志，也不建表间引用。

namespace arp
{

// 厂站。表 CFGSITE。
struct CFGSITE
{
    static TableId tableId()
    {
        return TableId::CFGSITE;
    }

    static const char *tableName()
    {
        return "CFGSITE";
    }

    static int columnCount()
    {
        return 5;
    }

    qint64 SITEID = 0; // NUMBER，不可空，主键。厂站标识。
    QString SITENAME; // VARCHAR2(80)，不可空。厂站名称。
    qint64 SITETYPE = 0; // NUMBER，不可空。厂站类型。
    qint64 SITEPARA = 0; // NUMBER，可空。厂站参数。
    QString GDJNAME; // VARCHAR2(80)，可空。供电局名称。
};

// 间隔。表 CFGBAY。
struct CFGBAY
{
    static TableId tableId()
    {
        return TableId::CFGBAY;
    }

    static const char *tableName()
    {
        return "CFGBAY";
    }

    static int columnCount()
    {
        return 8;
    }

    qint64 BAYID = 0; // NUMBER，不可空，主键。间隔标识。
    QString BAYNAME; // VARCHAR2(80)，可空。间隔名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 ABNORMALFLASHFLAG = 0; // NUMBER，不可空。异常闪烁标志。
    double PT = 0.0; // NUMBER，可空。电压变比。连续量，用 double。
    double CT = 0.0; // NUMBER，可空。电流变比。连续量，用 double。
    QString BREAKEROPENALARMMSG; // VARCHAR2(80)，可空。开关分闸告警语句。
    qint64 BAYWFLOCKYXID = -1; // NUMBER，可空，默认 -1。间隔五防闭锁遥信标识。
};

// 一次设备。表 CFGEQUIP。
struct CFGEQUIP
{
    static TableId tableId()
    {
        return TableId::CFGEQUIP;
    }

    static const char *tableName()
    {
        return "CFGEQUIP";
    }

    static int columnCount()
    {
        return 39;
    }

    qint64 EQUIPID = 0; // NUMBER，不可空，主键。设备标识。
    QString EQUIPNAME; // VARCHAR2(80)，可空。设备名称。
    qint64 BAYID = 0; // NUMBER，可空。间隔标识。
    qint64 SEQINBAY = 0; // NUMBER，可空。间隔内序号。
    qint64 EQUIPTYPE = 0; // NUMBER，可空。设备类型。
    QString EQUIPMONLABEL; // VARCHAR2(50)，可空。监控标号。
    QString EQUIPDISPLABEL; // VARCHAR2(50)，可空。调度标号。
    qint64 CLOSETOTALSUM = 0; // NUMBER，可空。合闸累计次数。
    qint64 TRIPTOTALSUM = 0; // NUMBER，可空。分闸累计次数。
    qint64 FAULTTRIPTOTALSUM = 0; // NUMBER，可空。事故跳闸累计次数。
    qint64 CHECKSUM = 0; // NUMBER，可空。检修次数。
    QDateTime USINGSTARTTIME; // DATE，可空。投运时间。
    QString PRODUCER; // VARCHAR2(80)，可空。制造厂家。
    QString MODEL; // VARCHAR2(80)，可空。型号。
    qint64 SN = 0; // NUMBER，可空。出厂序号。
    QDateTime FACTORYDATE; // DATE，可空。出厂日期。
    qint64 CLOSESUM = 0; // NUMBER，可空。合闸次数。
    qint64 TRIPSUM = 0; // NUMBER，可空。分闸次数。
    qint64 FAULTTRIPSUM = 0; // NUMBER，可空。事故跳闸次数。
    QDateTime LASTCHECKTIME; // DATE，可空。最近检修时间。
    qint64 ABNORMALFLASHFLAG = 0; // NUMBER，可空。异常闪烁标志。
    qint64 VOLTID = 0; // NUMBER，可空。电压等级标识。
    qint64 PROPERTY = 0; // NUMBER，可空。设备属性。
    QString WFEQUIPSN; // VARCHAR2(80)，可空。五防设备编号。
    qint64 STATEYXID = -1; // NUMBER，可空，默认 -1。状态遥信标识。
    qint64 SHOWRUNTIMELINKYCID = -1; // NUMBER，可空，默认 -1。运行时间关联遥测标识。
    qint64 REALTIMEINSPECTONFLAG = 0; // NUMBER，可空，默认 0。实时巡检投入标志。
    qint64 EQUIPRUNWARNTIME = 360000; // NUMBER，可空，默认 360000。运行预警时长。
    qint64 EQUIPRUNWARNLINKYXID = -1; // NUMBER，可空，默认 -1。运行预警关联遥信标识。
    qint64 ACCUMULATERUNTIME = 0; // NUMBER，可空，默认 0。累计运行时间。
    QDateTime LASTSTATISTICTIME; // DATE，可空。最近统计时间。
    qint64 LASTSTATISTICEQUIPSTATE = 0; // NUMBER，可空，默认 0。最近统计时的设备状态。
    QString APPENDINFO1; // VARCHAR2(255)，可空。附加信息一。
    QString APPENDINFO2; // VARCHAR2(255)，可空。附加信息二。
    qint64 SPECIALDXEQUIPID = 0; // NUMBER，可空。特殊地线设备标识。
    qint64 RELATEDDKEQUIPID = 0; // NUMBER，可空。关联地刀设备标识。
    qint64 MAINEQUIPFLAG = 0; // NUMBER，可空。主设备标志。
    qint64 PATROLEQUIPFLAG = 0; // NUMBER，可空。巡检设备标志。
    qint64 LINKUNITID = 0; // NUMBER，可空。关联装置标识。
};

// 标准电压等级。表 STDVOLTAGETYPE。
struct STDVOLTAGETYPE
{
    static TableId tableId()
    {
        return TableId::STDVOLTAGETYPE;
    }

    static const char *tableName()
    {
        return "STDVOLTAGETYPE";
    }

    static int columnCount()
    {
        return 3;
    }

    qint64 VOLTAGEID = 0; // NUMBER，不可空，主键。电压等级标识。
    QString VOLTAGENAME; // VARCHAR2(80)，不可空。电压等级名称。
    QString TAGINFO; // VARCHAR2(80)，可空。标签。
};

// 标准设备类型。表 STDEQUIPTYPE。
struct STDEQUIPTYPE
{
    static TableId tableId()
    {
        return TableId::STDEQUIPTYPE;
    }

    static const char *tableName()
    {
        return "STDEQUIPTYPE";
    }

    static int columnCount()
    {
        return 7;
    }

    qint64 EQUIPTYPEID = 0; // NUMBER，不可空，主键。设备类型标识。
    QString EQUIPTYPENAME; // VARCHAR2(80)，不可空。设备类型名称。
    QString TAGINFO; // VARCHAR2(80)，可空。标签。
    qint64 ISPRINT = 0; // NUMBER，可空。是否打印。
    qint64 ISDOWNTOKEY = 0; // NUMBER，可空。是否下装到钥匙。
    qint64 ISGENBAYLAYERRULE = 0; // NUMBER，可空。是否生成间隔层规则。
    QString SHORTOFEQUIPTYPECONTRON; // VARCHAR2(31)，可空。设备类型简称。列名保持库中原文。
};

// 标准量纲。表 STDVALUNIT。
struct STDVALUNIT
{
    static TableId tableId()
    {
        return TableId::STDVALUNIT;
    }

    static const char *tableName()
    {
        return "STDVALUNIT";
    }

    static int columnCount()
    {
        return 3;
    }

    qint64 VALUNITID = 0; // NUMBER，不可空，主键。量纲标识。
    QString VALUNITNAME; // VARCHAR2(80)，不可空。量纲名称。
    QString TAGINFO; // VARCHAR2(80)，可空。标签。
};

// CVT 监测配置。表 CFGCVT。
struct CFGCVT
{
    static TableId tableId()
    {
        return TableId::CFGCVT;
    }

    static const char *tableName()
    {
        return "CFGCVT";
    }

    static int columnCount()
    {
        return 23;
    }

    qint64 UNITID = 0; // NUMBER，不可空。装置标识。
    QString UAID; // VARCHAR2(256)，可空。A 相电压标识串。
    QString UBID; // VARCHAR2(256)，可空。B 相电压标识串。
    QString UCID; // VARCHAR2(256)，可空。C 相电压标识串。
    QString U0ID; // VARCHAR2(256)，可空。零序电压标识串。
    QString UMID; // VARCHAR2(256)，可空。UM 电压标识串。
    QString U1ID; // VARCHAR2(256)，可空。U1 电压标识串。
    QString SWID; // VARCHAR2(256)，可空。开关位置标识串。
    double USET1 = 0.0; // NUMBER，可空。电压定值一。连续量，用 double。
    double USET2 = 0.0; // NUMBER，可空。电压定值二。连续量，用 double。
    double KL = 0.0; // NUMBER，可空。低值系数。连续量，用 double。
    double KH = 0.0; // NUMBER，可空。高值系数。连续量，用 double。
    double PU1 = 0.0; // NUMBER，可空。标幺值一。连续量，用 double。
    double PU2 = 0.0; // NUMBER，可空。标幺值二。连续量，用 double。
    double T1 = 0.0; // NUMBER，可空。延时一。连续量，用 double。
    double T2 = 0.0; // NUMBER，可空。延时二。连续量，用 double。
    double T3 = 0.0; // NUMBER，可空。延时三。连续量，用 double。
    double T4 = 0.0; // NUMBER，可空。延时四。连续量，用 double。
    qint64 TT_ALL = 0; // NUMBER，可空。总投退。
    qint64 TT_3U0 = 0; // NUMBER，可空。零序电压投退。
    qint64 TT_PH = 0; // NUMBER，可空。相电压投退。
    qint64 TT_YX = 0; // NUMBER，可空。遥信投退。
    qint64 CVTTYPE = 0; // NUMBER，可空。CVT 类型。
};
} // namespace arp

#endif
