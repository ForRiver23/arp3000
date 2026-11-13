#ifndef ARP_REPORT_REPORT_SCHEMA_H
#define ARP_REPORT_REPORT_SCHEMA_H

#include <QtGlobal>
#include <QString>

#if defined(__has_include)
#  if __has_include("report_types.h")
#    include "report_types.h"
#  endif
#endif

namespace arp {

#ifndef ARP_OPERATE_HMI_REPORT_TYPES_H

struct REPORTINFO {
    qint64 REPORTID;
    QString REPORTNAME;
    qint64 REPORTTYPE;
    double BASEDATE;
    qint64 OFFSETTIME;
    qint64 SITEID;
    qint64 ROWDATA;
    qint64 COLDATA;
    qint64 ROWCAPTION;
    qint64 COLCAPTION;
    qint64 ROWQUERY;
    qint64 COLQUERY;
    qint64 ISQUERYSHOW;
    qint64 ISAUTOPRINT;
    double PRINTTIME;
    qint64 PRINTCOPIES;
    qint64 REFRESHSEQCOL;

    REPORTINFO()
        : REPORTID(0)
        , REPORTTYPE(0)
        , BASEDATE(0.0)
        , OFFSETTIME(0)
        , SITEID(0)
        , ROWDATA(0)
        , COLDATA(0)
        , ROWCAPTION(0)
        , COLCAPTION(0)
        , ROWQUERY(0)
        , COLQUERY(0)
        , ISQUERYSHOW(0)
        , ISAUTOPRINT(0)
        , PRINTTIME(0.0)
        , PRINTCOPIES(0)
        , REFRESHSEQCOL(0)
    {
    }
};

struct REPORTINFOU {
    qint64 REPORTID;
    QString REPORTNAME;
    qint64 REPORTTYPE;
    qint64 BASEDATE;
    qint64 OFFSETTIME;
    qint64 SITEID;
    qint64 ROWDATA;
    qint64 COLDATA;
    qint64 ROWCAPTION;
    qint64 COLCAPTION;
    qint64 ROWQUERY;
    qint64 COLQUERY;
    qint64 ISQUERYSHOW;
    qint64 ISAUTOPRINT;
    double PRINTTIME;
    qint64 PRINTCOPIES;
    qint64 REFRESHSEQCOL;

    REPORTINFOU()
        : REPORTID(0)
        , REPORTTYPE(0)
        , BASEDATE(0)
        , OFFSETTIME(0)
        , SITEID(0)
        , ROWDATA(0)
        , COLDATA(0)
        , ROWCAPTION(0)
        , COLCAPTION(0)
        , ROWQUERY(0)
        , COLQUERY(0)
        , ISQUERYSHOW(0)
        , ISAUTOPRINT(0)
        , PRINTTIME(0.0)
        , PRINTCOPIES(0)
        , REFRESHSEQCOL(0)
    {
    }
};

struct CELLINFO {
    qint64 CELLID;
    qint64 REPORTID;
    qint64 COL;
    qint64 ROW1;
    qint64 LINKID;
    qint64 CELLTYPE;
    qint64 OFFSETTIME;
    qint64 CELLVALUE;
    qint64 VALUETYPE;
    qint64 BAYID;
    qint64 EQUIPID;
    qint64 SIGNALID;
    qint64 SIGTYPE;
    QString BAYNAME;
    QString EQUIPNAME;
    QString SIGNALNAME;
    QString COMMENT1;
    qint64 UP;
    qint64 LOW;
    qint64 ADDID;

    CELLINFO()
        : CELLID(0)
        , REPORTID(0)
        , COL(0)
        , ROW1(0)
        , LINKID(0)
        , CELLTYPE(0)
        , OFFSETTIME(0)
        , CELLVALUE(0)
        , VALUETYPE(0)
        , BAYID(0)
        , EQUIPID(0)
        , SIGNALID(0)
        , SIGTYPE(0)
        , UP(0)
        , LOW(0)
        , ADDID(0)
    {
    }
};

struct CELLINFOU {
    qint64 CELLID;
    qint64 REPORTID;
    qint64 COL;
    qint64 ROW1;
    qint64 LINKID;
    qint64 CELLTYPE;
    qint64 OFFSETTIME;
    qint64 CELLVALUE;
    qint64 VALUETYPE;
    qint64 BAYID;
    qint64 EQUIPID;
    qint64 SIGNALID;
    qint64 SIGTYPE;
    QString BAYNAME;
    QString EQUIPNAME;
    QString SIGNALNAME;
    QString COMMENT1;
    qint64 UP;
    qint64 LOW;
    qint64 ADDID;
    qint64 XIAOSHUWEI;

    CELLINFOU()
        : CELLID(0)
        , REPORTID(0)
        , COL(0)
        , ROW1(0)
        , LINKID(0)
        , CELLTYPE(0)
        , OFFSETTIME(0)
        , CELLVALUE(0)
        , VALUETYPE(0)
        , BAYID(0)
        , EQUIPID(0)
        , SIGNALID(0)
        , SIGTYPE(0)
        , UP(0)
        , LOW(0)
        , ADDID(0)
        , XIAOSHUWEI(1)
    {
    }
};

#endif

struct RPTTIMECELLU {
    qint64 TIMECELLID;
    qint64 REPORTID;
    qint64 CELLROW;
    qint64 CELLCOL;
    qint64 OFFSETTIME;

    RPTTIMECELLU()
        : TIMECELLID(0)
        , REPORTID(0)
        , CELLROW(0)
        , CELLCOL(0)
        , OFFSETTIME(0)
    {
    }
};

} // namespace arp

#endif
