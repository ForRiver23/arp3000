#ifndef ARP_OPERATE_HMI_SYSINFO_TYPES_H
#define ARP_OPERATE_HMI_SYSINFO_TYPES_H

// 人机使用的系统运行参数。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。

#include <QtGlobal>
#include <QString>
#include <QDateTime>
#include <QByteArray>

namespace arp {

// 系统运行参数。主键：ID。
struct SYSINFOTABLE {
    qint64 SERVERMODE = 0; // NUMBER，不可空
    qint64 FRONTERMODE = 0; // NUMBER，可空
    qint64 NETMODE = 0; // NUMBER，可空
    QString DEFAULTMAINSERVER; // VARCHAR2(50)，可空
    QString VALLEY; // VARCHAR2(100)，可空
    QString PEAK; // VARCHAR2(100)，可空
    qint64 REMOTELOCALYXID = 0; // NUMBER，可空
    qint64 REMOTELOCALLOCK = 0; // NUMBER，可空
    qint64 WFLOCKYXID = 0; // NUMBER，可空
    qint64 WFLOCK = 0; // NUMBER，可空
    qint64 NORMALDAYS = 0; // NUMBER，可空
    qint64 FREQUENCEID = 0; // NUMBER，可空
    qint64 EVENTSIGNALID = 0; // NUMBER，可空
    QString PROJECTNAME; // VARCHAR2(50)，可空
    qint64 CFGVERSION = 0; // NUMBER，可空
    QDateTime UPDATETIME; // DATE，可空
    QDateTime SAFETIMESTART; // DATE，可空
    QByteArray CURRENTGROUNDCFG; // BLOB，可空
    QString FAULTREMCFG; // VARCHAR2(80)，可空
    qint64 CHECKTIMEALIAFRONTER = 0; // NUMBER，可空
    qint64 ANETYXID = 0; // NUMBER，可空
    qint64 BNETYXID = 0; // NUMBER，可空
    qint64 CONTROLSTATE = 0; // NUMBER，不可空
    qint64 GOONYT = 0; // NUMBER，可空
    qint64 SOECOSDELAY = 0; // NUMBER，可空
    qint64 AUTOACKCOSNUM = 0; // NUMBER，可空
    qint64 AUTOACKCOSTIME = 0; // NUMBER，可空
    qint64 AUTOACKSOENUM = 0; // NUMBER，可空
    qint64 AUTOACKSOETIME = 0; // NUMBER，可空
    qint64 AUTOACKRLYEVENTNUM = 0; // NUMBER，可空
    qint64 AUTOACKRLYEVENTTIME = 0; // NUMBER，可空
    qint64 AUTOACKOVERLIMITNUM = 0; // NUMBER，可空
    qint64 AUTOACKOVERLIMITTIME = 0; // NUMBER，可空
    qint64 AUTOACKSELFCHECKNUM = 0; // NUMBER，可空
    qint64 AUTOACKSELFCHECKTIME = 0; // NUMBER，可空
    qint64 AUTOACKSYSTEMERRORNUM = 0; // NUMBER，可空
    qint64 AUTOACKSYSTEMERRORTIME = 0; // NUMBER，可空
    qint64 AUTOACKVQCNUM = 0; // NUMBER，可空
    qint64 AUTOACKVQCTIME = 0; // NUMBER，可空
    qint64 AUTOACKOPERATIONNUM = 0; // NUMBER，可空
    qint64 STATIONZF = 0; // NUMBER，可空
    qint64 MAINUNITDATAVER = 0; // NUMBER(10, 0)，可空，默认 270
    qint64 YCIDPANEL1 = 0; // NUMBER，可空，默认 -1
    qint64 YCIDPANEL2 = 0; // NUMBER，可空，默认 -1
    qint64 WFTYPE = 0; // NUMBER，可空，默认 0
    qint64 WFCOMMNO = 0; // NUMBER，可空，默认 1
    qint64 WFBAUDRATE = 0; // NUMBER，可空，默认 9600
    qint64 WFDATABIT = 0; // NUMBER，可空，默认 8
    qint64 WFSTOPBIT = 0; // NUMBER，可空，默认 1
    qint64 WFPARITYBIT = 0; // NUMBER，可空，默认 0
    qint64 YKMON = 0; // NUMBER，可空，默认 0
    qint64 YTMON = 0; // NUMBER，可空，默认 0
    qint64 RLYSETMON = 0; // NUMBER，可空，默认 0
    qint64 RLYRESETMON = 0; // NUMBER，可空，默认 0
    qint64 DBCFGMON = 0; // NUMBER，可空，默认 0
    qint64 VQCON = 0; // NUMBER，可空，默认 0
    qint64 VQCDEBUG = 0; // NUMBER，可空，默认 0
    qint64 OPERTIMEOUT = 0; // NUMBER，可空，默认 15
    qint64 RELAYINFOUSECNET = 0; // NUMBER，可空，默认 0
    qint64 RUNWFORDERBYBAY = 0; // NUMBER(10, 0)，可空
    qint64 BAYWFAUTORUNDELAY = 0; // NUMBER(10, 0)，可空
    qint64 PROTOCOLTYPE = 0; // NUMBER(10, 0)，可空
    qint64 PTCZFBNO = 0; // NUMBER(10, 0)，可空
    qint64 PTCCOMMNO = 0; // NUMBER(10, 0)，可空
    qint64 PTCDATABITS = 0; // NUMBER(10, 0)，可空
    qint64 PTCBAUD = 0; // NUMBER(10, 0)，可空
    qint64 PTCSTOPBITS = 0; // NUMBER(10, 0)，可空
    qint64 PTCPARITY = 0; // NUMBER(10, 0)，可空
    qint64 CVTHIGHTV = 0; // NUMBER(10, 0)，可空
    qint64 CVTLOWV = 0; // NUMBER(10, 0)，可空
    qint64 SYNREGULATECFG = 0; // NUMBER(10, 0)，可空
    qint64 ALALMAGAINDELAYTIME = 0; // NUMBER(10, 0)，可空
    qint64 CLEARDRAWOBJANDALARMVOICE = 0; // NUMBER(10, 0)，可空
    qint64 ALALMTABLESET = 0; // NUMBER(10, 0)，可空
    qint64 ACKALARMNEEDUSERCHECK = 0; // NUMBER(10, 0)，可空
    QString NETDISKIP; // VARCHAR2(80)，可空
    QString WAVENETDISKROOTDIR; // VARCHAR2(200)，可空
    qint64 WAVEUSENETDISK = 0; // NUMBER，可空
    qint64 COUNTSTATISTICSCALE = 0; // NUMBER，可空，默认 1
    qint64 COUNTSTATISTICDAYSTARTTIME = 0; // NUMBER，可空，默认 0
    qint64 CLASSIFICATIONONFLAG = 0; // NUMBER，可空，默认 0
    qint64 SOECLASSIFICATIONON = 0; // NUMBER，可空，默认 0
    qint64 COSCLASSIFICATIONON = 0; // NUMBER，可空，默认 0
    qint64 OVERLIMITCLASSIFICATIONON = 0; // NUMBER，可空，默认 0
    qint64 FAULTSOECOSCHANGEON = 0; // NUMBER，可空，默认 0
    qint64 ADJCOMBAUD = 0; // NUMBER，可空，默认 0
    qint64 ADJCOMCHECKBIT = 0; // NUMBER，可空，默认 0
    qint64 ADJCOMDATABIT = 0; // NUMBER，可空，默认 0
    qint64 ADJCOMCOMNO = 0; // NUMBER，可空，默认 0
    qint64 ADJCOMSTOPBIT = 0; // NUMBER，可空，默认 0
    qint64 CHECKCHANGELESS = 0; // NUMBER，可空，默认 0
    qint64 MAINUNITTYPEINFOFILEDOWNITEMS = 0; // NUMBER，可空，默认 31
    qint64 FRONTERVER = 0; // NUMBER，可空，默认 204
    qint64 DUALCTRLID = 0; // NUMBER，可空，默认 -1
    qint64 TIMEOFFAULTYXCOSKEEPALIVE = 0; // NUMBER，可空，默认 5
    qint64 RULECHECKYXID = 0; // NUMBER，可空，默认 -1
    qint64 YTYKOPERPERSONCHECK = 0; // NUMBER，可空，默认 1
    qint64 YTYKMONPERSONCHECK = 0; // NUMBER，可空，默认 1
    qint64 FORCEOPENORCLOSECHECK = 0; // NUMBER，可空，默认 1
    qint64 HISTORYDATASTOREYEAR = 0; // NUMBER，可空，默认 3
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键，默认 1
    qint64 VERSION = 0; // NUMBER，可空，默认 100
    qint64 ISCVTEXIST = 0; // NUMBER，可空
    qint64 ISWFEXIST = 0; // NUMBER，可空
    qint64 YKOPERCHECK = 0; // NUMBER(10, 0)，可空
    qint64 YTOPERCHECK = 0; // NUMBER(10, 0)，可空
    qint64 YSOPERCHECK = 0; // NUMBER(10, 0)，可空
    qint64 RLYSETOPERCHECK = 0; // NUMBER(10, 0)，可空
    qint64 RLYRESETOPERCHECK = 0; // NUMBER(10, 0)，可空
    qint64 YSMON = 0; // NUMBER(10, 0)，可空
    qint64 AGVCON = 0; // NUMBER，可空，默认 0
};

} // namespace arp

#endif
