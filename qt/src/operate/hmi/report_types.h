#ifndef ARP_OPERATE_HMI_REPORT_TYPES_H
#define ARP_OPERATE_HMI_REPORT_TYPES_H

// 报表定义和单元格。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。
// 下列报表文件表只保留表名，不展开列：
// REPORTFILEINFO、REPORTFILEINFOU、REPORTMODEL、
// RPTTIMECELL、RPTTIMECELLU、RULEINFO、RULEINFOU、WEBREPORT。
// FILECONF 只保留表名，不展开列。

#include <QtGlobal>
#include <QString>

namespace arp {

// 报表定义。导出未给出主键。
struct REPORTINFO {
    qint64 REPORTID = 0; // NUMBER，不可空
    QString REPORTNAME; // VARCHAR2(80)，可空
    qint64 REPORTTYPE = 0; // NUMBER，可空
    double BASEDATE = 0.0; // FLOAT(126)，可空
    qint64 OFFSETTIME = 0; // NUMBER，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 ROWDATA = 0; // NUMBER，可空
    qint64 COLDATA = 0; // NUMBER，可空
    qint64 ROWCAPTION = 0; // NUMBER，可空
    qint64 COLCAPTION = 0; // NUMBER，可空
    qint64 ROWQUERY = 0; // NUMBER，可空
    qint64 COLQUERY = 0; // NUMBER，可空
    qint64 ISQUERYSHOW = 0; // NUMBER，可空
    qint64 ISAUTOPRINT = 0; // NUMBER，可空
    double PRINTTIME = 0.0; // FLOAT(126)，可空
    qint64 PRINTCOPIES = 0; // NUMBER，可空
    qint64 REFRESHSEQCOL = 0; // NUMBER，可空
};

// 报表定义（另一套精度写法）。导出未给出主键。
struct REPORTINFO1 {
    qint64 REPORTID = 0; // NUMBER(*,0)，不可空
    QString REPORTNAME; // VARCHAR2(80)，可空
    qint64 REPORTTYPE = 0; // NUMBER(*,0)，可空
    double BASEDATE = 0.0; // FLOAT(126)，可空
    qint64 OFFSETTIME = 0; // NUMBER(*,0)，可空
    qint64 SITEID = 0; // NUMBER(*,0)，可空
    qint64 ROWDATA = 0; // NUMBER(*,0)，可空
    qint64 COLDATA = 0; // NUMBER(*,0)，可空
    qint64 ROWCAPTION = 0; // NUMBER(*,0)，可空
    qint64 COLCAPTION = 0; // NUMBER(*,0)，可空
    qint64 ROWQUERY = 0; // NUMBER(*,0)，可空
    qint64 COLQUERY = 0; // NUMBER(*,0)，可空
    qint64 ISQUERYSHOW = 0; // NUMBER(*,0)，可空
    qint64 ISAUTOPRINT = 0; // NUMBER(*,0)，可空
    double PRINTTIME = 0.0; // FLOAT(126)，可空
    qint64 PRINTCOPIES = 0; // NUMBER(*,0)，可空
    qint64 REFRESHSEQCOL = 0; // NUMBER(*,0)，可空
};

// 报表定义（加长名称）。导出未给出主键。
struct REPORTINFOU {
    qint64 REPORTID = 0; // NUMBER，不可空
    QString REPORTNAME; // VARCHAR2(480)，可空
    qint64 REPORTTYPE = 0; // NUMBER，可空
    qint64 BASEDATE = 0; // NUMBER，可空
    qint64 OFFSETTIME = 0; // NUMBER，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 ROWDATA = 0; // NUMBER，可空
    qint64 COLDATA = 0; // NUMBER，可空
    qint64 ROWCAPTION = 0; // NUMBER，可空
    qint64 COLCAPTION = 0; // NUMBER，可空
    qint64 ROWQUERY = 0; // NUMBER，可空
    qint64 COLQUERY = 0; // NUMBER，可空
    qint64 ISQUERYSHOW = 0; // NUMBER，可空
    qint64 ISAUTOPRINT = 0; // NUMBER，可空
    double PRINTTIME = 0.0; // FLOAT(126)，可空
    qint64 PRINTCOPIES = 0; // NUMBER，可空
    qint64 REFRESHSEQCOL = 0; // NUMBER，可空
};

// 报表单元格。导出未给出主键。
struct CELLINFO {
    qint64 CELLID = 0; // NUMBER，不可空
    qint64 REPORTID = 0; // NUMBER，可空
    qint64 COL = 0; // NUMBER，可空
    qint64 ROW1 = 0; // NUMBER，可空
    qint64 LINKID = 0; // NUMBER，可空
    qint64 CELLTYPE = 0; // NUMBER，可空
    qint64 OFFSETTIME = 0; // NUMBER，可空
    qint64 CELLVALUE = 0; // NUMBER，可空
    qint64 VALUETYPE = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 EQUIPID = 0; // NUMBER，可空
    qint64 SIGNALID = 0; // NUMBER，可空
    qint64 SIGTYPE = 0; // NUMBER，可空
    QString BAYNAME; // NVARCHAR2(80)，可空
    QString EQUIPNAME; // NVARCHAR2(80)，可空
    QString SIGNALNAME; // NVARCHAR2(80)，可空
    QString COMMENT1; // NVARCHAR2(50)，可空
    qint64 UP = 0; // NUMBER，可空
    qint64 LOW = 0; // NUMBER，可空
    qint64 ADDID = 0; // NUMBER(32, 0)，可空
};

// 报表单元格（含小数位）。导出未给出主键。
struct CELLINFOU {
    qint64 CELLID = 0; // NUMBER，不可空
    qint64 REPORTID = 0; // NUMBER，可空
    qint64 COL = 0; // NUMBER，可空
    qint64 ROW1 = 0; // NUMBER，可空
    qint64 LINKID = 0; // NUMBER，可空
    qint64 CELLTYPE = 0; // NUMBER，可空
    qint64 OFFSETTIME = 0; // NUMBER，可空
    qint64 CELLVALUE = 0; // NUMBER，可空
    qint64 VALUETYPE = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 EQUIPID = 0; // NUMBER，可空
    qint64 SIGNALID = 0; // NUMBER，可空
    qint64 SIGTYPE = 0; // NUMBER，可空
    QString BAYNAME; // NVARCHAR2(80)，可空
    QString EQUIPNAME; // NVARCHAR2(80)，可空
    QString SIGNALNAME; // NVARCHAR2(80)，可空
    QString COMMENT1; // NVARCHAR2(50)，可空
    qint64 UP = 0; // NUMBER，可空
    qint64 LOW = 0; // NUMBER，可空
    qint64 ADDID = 0; // NUMBER(32, 0)，可空
    qint64 XIAOSHUWEI = 0; // NUMBER，可空，默认 1
};

} // namespace arp

#endif
