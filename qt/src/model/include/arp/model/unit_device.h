#ifndef ARP_MODEL_UNIT_DEVICE_H
#define ARP_MODEL_UNIT_DEVICE_H

#include "arp/model/record.h"

#include <QString>
#include <QDateTime>
#include <QByteArray>
#include <QtGlobal>

// 装置：型号模板与运行信息。
// 字段名、顺序与 db/ghlxagc-scada/source/oracle_structure.sql 的建表语句一致。
// 可空列在库中可以为空。数值默认取 0，或取该列在结构脚本里写出的默认值。
// 文本默认空串，时间默认无效，二进制默认空。不另加空值标志，也不建表间引用。

namespace arp
{

// 装置型号模板。表 CFGUNITMODEL。
// 另有五张中文装置模板表，与型号配套，列很多且彼此同形。
// 这里只记下表名，不把宽表的列展开成成员：
// 后台AGVC_1、升压站数据、通讯机虚装置模板、虚装置模版、远景风机scada数据。
struct CFGUNITMODEL
{
    static TableId tableId()
    {
        return TableId::CFGUNITMODEL;
    }

    static const char *tableName()
    {
        return "CFGUNITMODEL";
    }

    static int columnCount()
    {
        return 23;
    }

    qint64 UNITMODELID = 0; // NUMBER，不可空，主键。模板标识。
    QString UNITMODELNAME; // VARCHAR2(80)，不可空。模板名称。
    qint64 BHEVENTTERMINALSTART = 0; // NUMBER，不可空。保护事件起始序号。
    qint64 BHSELFTERMINALSTART = 0; // NUMBER，不可空。保护自检起始序号。
    qint64 UNITTYPE = 0; // NUMBER，不可空。装置类型。
    qint64 SUPPORTOPERPROP = 0; // NUMBER，不可空。支持的操作属性。
    qint64 VIRTUALFLAG = 0; // NUMBER，不可空。虚装置标志。
    QString COMPANYNAME; // VARCHAR2(80)，不可空。厂家名称。
    qint64 INFSIZE = 0; // NUMBER，可空。信息字长度。
    qint64 SELFCHECKOFFSET = 0; // NUMBER，可空。自检偏移。
    qint64 IFPOLLINGTIME = 0; // NUMBER，可空。是否轮询对时。
    qint64 RETURNTYPE = 0; // NUMBER，可空。复归方式。
    qint64 RES1 = 0; // NUMBER，可空。预留一。
    qint64 RES2 = 0; // NUMBER，可空。预留二。
    qint64 RES3 = 0; // NUMBER，可空。预留三。
    qint64 RES4 = 0; // NUMBER，可空。预留四。
    qint64 RES5 = 0; // NUMBER，可空。预留五。
    QString COMPENSATE; // VARCHAR2(200)，可空。补偿量。
    QString RES; // VARCHAR2(800)，可空。预留。
    QString SERVERNAME61850; // VARCHAR2(80)，可空。IEC 61850 服务器名。
    QByteArray ICDFILE; // BLOB，可空。ICD 文件内容。
    qint64 ID = 0; // NUMBER，可空。记录标识。
    QString RESINFO; // VARCHAR2(480)，可空。预留信息。
};

// 装置运行信息。表 RTUNITINFO。
struct RTUNITINFO
{
    static TableId tableId()
    {
        return TableId::RTUNITINFO;
    }

    static const char *tableName()
    {
        return "RTUNITINFO";
    }

    static int columnCount()
    {
        return 55;
    }

    qint64 UNITID = 0; // NUMBER，不可空，主键。装置标识。
    QString UNITNAME; // VARCHAR2(80)，不可空。装置名称。
    qint64 SITEID = 0; // NUMBER，不可空。厂站标识。
    qint64 BAYID = 0; // NUMBER，可空。间隔标识。
    qint64 NODEALIAID = 0; // NUMBER，可空。节点别名标识。
    qint64 PORTLOGICID = 0; // NUMBER，可空。端口逻辑标识。
    qint64 MAINPORTINSECTID = 0; // NUMBER，可空。主端口在板卡内的序号。
    qint64 SLAVEPORTINSECTID = 0; // NUMBER，可空。从端口在板卡内的序号。
    qint64 COMMADDR = 0; // NUMBER，可空。通讯地址。
    qint64 UNITINNODESEQID = 0; // NUMBER，可空。装置在节点内的序号。
    qint64 UNITPARA = 0; // NUMBER，可空。装置参数。
    qint64 UNITMODELID = 0; // NUMBER，不可空。装置模板标识。
    qint64 UNITOPERPROP = 0; // NUMBER，不可空。运行操作属性。
    qint64 RETURNTYPE = 0; // NUMBER，不可空。复归方式。
    qint64 ONLINESTATUS = 0; // NUMBER，可空。在线状态。
    QDateTime ONLINESTARTTIME; // DATE，可空。本次在线开始时间。
    qint64 OFFLINETIMES = 0; // NUMBER，可空。离线次数。
    qint64 AYXID = 0; // NUMBER，可空。A 网状态遥信标识。
    qint64 BYXID = 0; // NUMBER，可空。B 网状态遥信标识。
    qint64 AYXSTATUS = 0; // NUMBER，可空。A 网遥信状态。
    qint64 BYXSTAUTS = 0; // NUMBER，可空。B 网遥信状态。列名保持库中原文。
    qint64 POWERON = 0; // NUMBER，可空。投入标志。
    qint64 FILTERYX = 0; // NUMBER，可空。过滤遥信。
    qint64 DOUBLENET = 0; // NUMBER，可空。双网标志。
    QString IPA; // VARCHAR2(80)，可空。A 网地址。
    QString IPB; // VARCHAR2(80)，可空。B 网地址。
    qint64 PORTA = 0; // NUMBER，可空。A 网端口。
    qint64 PORTB = 0; // NUMBER，可空。B 网端口。
    qint64 TCPORUDP = 0; // NUMBER，可空。传输方式，TCP 或 UDP。
    qint64 PROTOCOL = 0; // NUMBER，可空。规约号。
    qint64 ACHANNELUSINGYXID = 0; // NUMBER，可空。A 通道占用遥信标识。
    qint64 BCHANNELUSINGYXID = 0; // NUMBER，可空。B 通道占用遥信标识。
    QString RES; // VARCHAR2(80)，可空。预留。
    QString STRFILTERYX; // VARCHAR2(80)，可空。过滤遥信串。
    qint64 CYXID = 0; // NUMBER，可空。C 网状态遥信标识。
    QString IPC; // VARCHAR2(80)，可空。C 网地址。
    qint64 CYXSTATUS = 0; // NUMBER，可空。C 网遥信状态。
    qint64 PORTC = 0; // NUMBER，可空。C 网端口。
    qint64 CCHANNELUSINGYXID = 0; // NUMBER，可空。C 通道占用遥信标识。
    QByteArray YCYXCHANNELLINKEDINFO; // BLOB，可空。遥测遥信通道关联信息。
    qint64 SECTID = 0; // NUMBER，可空，默认 0。板卡标识。
    qint64 LAYERTYPE = 0; // NUMBER，可空。层级类型。
    QString WAVEDIR; // VARCHAR2(256)，可空。录波目录。
    qint64 UNITLOGICID = -1; // NUMBER，不可空，默认 -1。逻辑装置标识。
    QString UNITLOGICNAME; // VARCHAR2(480)，可空。逻辑装置名称。
    QString UNITMAINORSLAVESIGNALINFO; // VARCHAR2(480)，可空。主从信号信息。
    qint64 GETWAVEWAY = -1; // NUMBER，不可空，默认 -1。录波获取方式。
    QString IEDNAME; // VARCHAR2(20)，可空。IED 名称。
    qint64 CRCLCK = 0; // NUMBER，可空。CRC 闭锁。
    qint64 CRCIDX = 0; // NUMBER，可空。CRC 序号。
    qint64 CFGCHECKRESULT = 1; // NUMBER，不可空，默认 1。配置校验结果。
    QString RESINFO; // VARCHAR2(480)，可空。预留信息。
    qint64 PARALLELCONTROLSET = 0; // NUMBER，不可空，默认 0。并行控制设置。
    qint64 PARALLELCONTROLNUM = 1; // NUMBER，不可空，默认 1。并行控制数量。
    qint64 PARALLELSETNUM = 1; // NUMBER，不可空，默认 1。并行定值数量。
};

// 装置转发节点。表 RTUNITINFO1。
struct RTUNITINFO1
{
    static TableId tableId()
    {
        return TableId::RTUNITINFO1;
    }

    static const char *tableName()
    {
        return "RTUNITINFO1";
    }

    static int columnCount()
    {
        return 13;
    }

    qint64 SITEID = 0; // NUMBER，可空。厂站标识。
    qint64 UNITNODEID = 0; // NUMBER，不可空。装置节点标识。
    qint64 NODEALIAID = 0; // NUMBER，可空。节点别名标识。
    qint64 MAINPORTINSECTID = 0; // NUMBER，可空。主端口在板卡内的序号。
    qint64 SLAVEPORTINSECTID = 0; // NUMBER，可空。从端口在板卡内的序号。
    qint64 COMMADDR = 0; // NUMBER，可空。通讯地址。
    qint64 UNITINNODESEQID = 0; // NUMBER，可空。装置在节点内的序号。
    qint64 POWERON = 0; // NUMBER，可空。投入标志。
    qint64 ZFBINDEX = 0; // NUMBER，可空。转发板序号。
    QString RES; // VARCHAR2(80)，可空。预留。
    QString STRFILTERYX; // VARCHAR2(80)，可空。过滤遥信串。
    qint64 ID = 0; // NUMBER，可空。记录标识。
    qint64 SECTID = 0; // NUMBER，可空，默认 0。板卡标识。
};
} // namespace arp

#endif
