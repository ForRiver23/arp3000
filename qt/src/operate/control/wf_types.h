#ifndef ARP_OPERATE_CONTROL_WF_TYPES_H
#define ARP_OPERATE_CONTROL_WF_TYPES_H

// 五防配置、术语、锁和操作票。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。
// 导出中 WFKEYVIEW 以建表语句出现，实际列只有 BASTX2LINE7、BASTX2LINE8、BASTX2LINE9。

#include <QtGlobal>
#include <QString>
#include <QDateTime>

namespace arp {

// 五防系统参数。主键：ID。
struct CFGWFSYSPARAM {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 ISWFFORCEDINTO = 0; // NUMBER，可空
    qint64 ISHAVEMONITORMODE = 0; // NUMBER，可空
    qint64 WFINITIALSTATE = 0; // NUMBER，可空
    qint64 ISNEEDINPUTTICKETINFO = 0; // NUMBER，可空
    qint64 ISUSEDXKMANAGE = 0; // NUMBER，可空
    qint64 ISPICINTEGRATIVE = 0; // NUMBER，可空
    qint64 WFLAYER = 0; // NUMBER，可空
    qint64 MONITORLAYER = 0; // NUMBER，可空
    QString INFOONENTERTICKET; // VARCHAR2(255)，可空
    QString INFOONENDTICKET; // VARCHAR2(255)，可空
    qint64 ISSENDTIPINFO = 0; // NUMBER，可空
    qint64 ISUSEALARMVOICE = 0; // NUMBER，可空
    qint64 VOICETYPE = 0; // NUMBER，可空
    qint64 ISNEEDREHEARSEBEFOREEXE = 0; // NUMBER，可空
    qint64 ISNEEDCHECKAFTERTICKET = 0; // NUMBER，可空
    QString TICKETNAMEPATTERN; // VARCHAR2(255)，可空
    qint64 ISTIPINFOAUTOCOFIRM = 0; // NUMBER，可空
    qint64 ISPOPUPCOFIRMDLG = 0; // NUMBER，可空
};

// 五防规则。主键：ID。
struct CFGWFRULE {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 RULEID = 0; // NUMBER，可空
    qint64 SITEID = 0; // NUMBER，可空
    QString WFEQUIPSN; // VARCHAR2(31)，可空
    qint64 RULETYPE = 0; // NUMBER，可空
    QString WFEXP; // VARCHAR2(511)，可空
    qint64 WFRULEMIDCODEFILEID = 0; // NUMBER，可空
    qint64 VALID = 0; // NUMBER，可空
    QDateTime LASTMODIFYTIME; // DATE，可空
};

// 五防规则告警类型。主键：ID。
struct CFGWFRULEWARNINGTYPE {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 WARNINGTYPEID = 0; // NUMBER，可空
    qint64 WARNINGCODE = 0; // NUMBER，可空
    QString WARNINGINFO; // VARCHAR2(255)，可空
};

// 五防默认操作术语配置。主键：ID。
struct CFGWFDEFAULTOPERTERM {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 OPERTERMID = 0; // NUMBER，可空
    qint64 EQUIPTYPEID = 0; // NUMBER，可空
    qint64 OPERTYPE = 0; // NUMBER，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 VOLTAGEID = 0; // NUMBER，可空
    qint64 OPERTERMTYPE = 0; // NUMBER，可空
    qint64 STATUSBEFOREOPER = 0; // NUMBER，可空
    qint64 STATUSAFTEROPER = 0; // NUMBER，可空
    QString STATUSDESCBEFOREOPER; // VARCHAR2(31)，可空
    QString STATUSDESCAFTEROPER; // VARCHAR2(31)，可空
    QString OPERATEDESC; // VARCHAR2(31)，可空
    QString OPERTERM; // VARCHAR2(255)，可空
    QString INFOBEFOREOPER; // VARCHAR2(255)，可空
    QString INFOAFTEROPER; // VARCHAR2(255)，可空
    QString SELECTINFOBEFOREANDAFTEROPER; // VARCHAR2(255)，可空
    QString OTHERTIPINFO; // VARCHAR2(255)，可空
};

// 五防设备操作术语配置。主键：ID。
struct CFGWFEQUIPOPERTERM {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 EQUIPOPERTERMID = 0; // NUMBER，可空
    qint64 EQUIPID = 0; // NUMBER，可空
    qint64 OPERTERMID = 0; // NUMBER，可空
    QString EQUIPOPERTERM; // VARCHAR2(255)，可空
    QString INFOBEFOREOPER; // VARCHAR2(255)，可空
    QString INFOAFTEROPER; // VARCHAR2(255)，可空
    QString SELECTINFOBEFOREANDAFTEROPER; // VARCHAR2(255)，可空
    QString OTHERTIPINFO; // VARCHAR2(255)，可空
};

// 五防设备锁配置。主键：ID。
struct CFGWFEQUIPLOCK {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 EQUIPLOCKID = 0; // NUMBER，可空
    qint64 EQUIPID = 0; // NUMBER，可空
    qint64 OPERTYPE = 0; // NUMBER，可空
    qint64 WFLOCKTYPEID = 0; // NUMBER，可空
    qint64 LOCKCODE = 0; // NUMBER，可空
    qint64 LOCKYKID = 0; // NUMBER，可空
    QString RFIDCODE; // VARCHAR2(255)，可空
    qint64 REPEATOPERCONTROLTIMES = 0; // NUMBER，可空
    QString TAGINFO; // VARCHAR2(255)，可空
};

// 五防钥匙通讯参数。主键：ID。
struct CFGWFKEYCOMMPARAM {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 KEYID = 0; // NUMBER，可空
    QString HOSTNAME; // VARCHAR2(31)，可空
    qint64 KEYTYPEID = 0; // NUMBER，可空
    QString SERIALPORTNAME; // VARCHAR2(31)，可空
    qint64 BAUDRATE = 0; // NUMBER，可空
    qint64 STOPBIT = 0; // NUMBER，可空
    qint64 DATABIT = 0; // NUMBER，可空
    qint64 CHECKBIT = 0; // NUMBER，可空
};

// 五防联动定义。主键：ID。
struct CFGWFLINKDEFINE {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 EQUIPID = 0; // NUMBER，可空
    qint64 OPERTERMID = 0; // NUMBER，可空
    QString OPERINSERTBEFORE; // VARCHAR2(255)，可空
    QString OPERINSERTAFTER; // VARCHAR2(255)，可空
};

// 五防操作票模板参数配置。主键：ID。
struct CFGWFTICKETTEMPLATEPARA {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 TICKETNO = 0; // NUMBER，可空
    qint64 TICKETNOLENGTH = 0; // NUMBER，可空
    QString PREFIXOFTICKETNO; // VARCHAR2(63)，可空
    qint64 TICKETNOGROWMODE = 0; // NUMBER，可空
    qint64 TASKNAMESHOW = 0; // NUMBER，可空
    qint64 UPFOLLOWPROP = 0; // NUMBER，可空
    QString UPFOLLOWDESC; // VARCHAR2(31)，可空
    qint64 DOWNFOLLOWPROP = 0; // NUMBER，可空
    QString DOWNFOLLOWDESC; // VARCHAR2(31)，可空
    qint64 TICKETPRINTFILEID = 0; // NUMBER，可空
};

// 五防锁类型标准。主键：ID。
struct STDWFLOCKTYPE {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 WFLOCKTYPEID = 0; // NUMBER，可空
    QString WFLOCKTYPENAME; // VARCHAR2(80)，可空
    QString SHORTOFLOCKTYPE; // VARCHAR2(31)，可空
    qint64 WFLOCKTYPEVALUE = 0; // NUMBER，可空
    QString TAGINFO; // VARCHAR2(255)，可空
};

// 五防运行方式标准。主键：ID。
struct STDWFRUNMODE {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 RUNMODEID = 0; // NUMBER，可空
    QString RUNMODENAME; // VARCHAR2(80)，可空
    QString RUNMODEINFO; // VARCHAR2(255)，可空
};

// 五防系统信息。导出未给出主键。
struct WFSYSINFO {
    qint64 TEMPLATID = 0; // NUMBER，不可空，默认 -1
    qint64 WFKEYCOMNO = 0; // NUMBER，不可空
    qint64 ALARMVOICE = 0; // NUMBER，不可空，默认 0
    qint64 VOICEMALE = 0; // NUMBER，不可空，默认 0
};

// 五防主机配置。主键：ID。
struct WFHOSTCFG {
    qint64 ISWFHOSTEXIST = 0; // NUMBER(10, 0)，不可空
    qint64 PROTOCOLTYPE = 0; // NUMBER(10, 0)，不可空
    qint64 COMMTYPE = 0; // NUMBER(10, 0)，不可空
    qint64 COMNO = 0; // NUMBER(10, 0)，不可空
    qint64 BAUDRATE = 0; // NUMBER(10, 0)，不可空
    qint64 DATABITS = 0; // NUMBER(10, 0)，不可空
    qint64 STOPBITS = 0; // NUMBER(10, 0)，不可空
    qint64 PARITY = 0; // NUMBER(10, 0)，不可空
    QString IP_A; // VARCHAR2(20)，不可空
    QString IP_B; // VARCHAR2(20)，不可空
    qint64 LOCALPORT = 0; // NUMBER(10, 0)，不可空
    qint64 WFHOSTPORT = 0; // NUMBER(10, 0)，不可空
    qint64 RELATEDWFUNITID = 0; // NUMBER(10, 0)，不可空
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键，默认 1
    QString COMNAME; // VARCHAR2(32)，可空
};

// 五防信号映射。主键：WFKEY。
struct WFSIGMAP {
    qint64 WFKEY = 0; // NUMBER，列定义未写 NOT NULL，主键
    qint64 SEQNUM = 0; // NUMBER，可空
    qint64 UNITID = 0; // NUMBER，可空
    qint64 CHANNELID = 0; // NUMBER，可空
    QString MMSVARNAME; // VARCHAR2(256)，可空
    qint64 POINTTYPE = 0; // NUMBER，可空，默认 0
    qint64 UNITLOGICID = 0; // NUMBER，不可空，默认 -1
};

// 五防默认操作术语。主键：ID。
struct WFDEFAULTOPERTERM {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 EQUIPTYPEID = 0; // NUMBER，不可空
    qint64 OPERTYPE = 0; // NUMBER，不可空
    QString OPERTERM; // VARCHAR2(80)，可空
    QString INSERTBEFORE; // VARCHAR2(80)，可空
    QString INSERTAFTER; // VARCHAR2(80)，可空
    QString YD; // VARCHAR2(80)，可空
};

// 五防设备操作术语。主键：ID。
struct WFEQUIPOPERTERM {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 EQUIPID = 0; // NUMBER，不可空
    qint64 OPERTYPE = 0; // NUMBER，不可空
    QString OPERTERM; // VARCHAR2(80)，可空
    QString INSERTBEFORE; // VARCHAR2(80)，可空
    QString INSERTAFTER; // VARCHAR2(80)，可空
    QString YD; // VARCHAR2(80)，可空
};

// 五防设备锁。主键：ID。
struct WFEQUIPLOCK {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 EQUIPID = 0; // NUMBER，不可空
    qint64 OPERTYPE = 0; // NUMBER，不可空
    qint64 LOCKTYPE = 0; // NUMBER，不可空
    qint64 LOCKCODE = 0; // NUMBER，不可空
};

// 五防操作票。主键：ID。
struct WFTICKET {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 DIRID = 0; // NUMBER，不可空
    qint64 NODETYPE = 0; // NUMBER，不可空
    qint64 TICKETTYPE = 0; // NUMBER，不可空
    QString NAME; // VARCHAR2(50)，不可空
    QDateTime CREATETIME; // DATE，可空
    QDateTime OPERTIME; // DATE，可空
    qint64 OPERRESULT = 0; // NUMBER，可空
};

// 五防操作票项。主键：ID。
struct WFTICKETITEM {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键，默认 -1
    qint64 TICKETID = 0; // NUMBER，可空
    qint64 ITEMINDEX = 0; // NUMBER，可空
    QString OPERTERM; // VARCHAR2(50)，可空
    qint64 YXID = 0; // NUMBER，可空
    qint64 OPERTYPE = 0; // NUMBER，可空
    qint64 OPERRESULT = 0; // NUMBER，可空
    qint64 EXECUTETYPE = 0; // NUMBER，可空
    QDateTime OPERTIME; // DATE，可空
};

// 五防操作票模板参数。主键：ID。
struct WFTICKETTEMPLATEPARA {
    qint64 ID = 0; // NUMBER，不可空，主键，默认 -1
    QString TEMPLATENAME; // VARCHAR2(200)，不可空
    QString TEMPLATEDIR; // VARCHAR2(200)，可空
    qint64 PAGENOBEGINX = 0; // NUMBER(10, 0)，不可空
    qint64 PAGENOBEGINY = 0; // NUMBER，不可空
    qint64 ITEMNOBEGINX = 0; // NUMBER，不可空
    qint64 ITEMNOBEGINY = 0; // NUMBER，不可空
    qint64 PAGEROWS = 0; // NUMBER，不可空
    qint64 PAGECOLS = 0; // NUMBER(10, 0)，不可空
    qint64 TASKNAMEBEGINX = 0; // NUMBER(10, 0)，不可空
    qint64 TASKNAMEBEGINY = 0; // NUMBER(10, 0)，不可空
    qint64 TASKNAMEROWS = 0; // NUMBER(10, 0)，不可空
    qint64 TASKNAMECOLS = 0; // NUMBER(10, 0)，不可空
    qint64 ITEMBEGINX = 0; // NUMBER(10, 0)，不可空
    qint64 ITEMBEGINY = 0; // NUMBER(10, 0)，不可空
    qint64 ITEMROWS = 0; // NUMBER(10, 0)，不可空
    qint64 ITEMCOLS = 0; // NUMBER(10, 0)，不可空
    qint64 REMARKBEGINX = 0; // NUMBER(10, 0)，不可空
    qint64 REMARKBEGINY = 0; // NUMBER(10, 0)，不可空
    qint64 REMARKROWS = 0; // NUMBER(10, 0)，不可空
    qint64 REMARKCOLS = 0; // NUMBER(10, 0)，不可空
    qint64 TASKNAMEPARA = 0; // NUMBER(10, 0)，不可空
    qint64 PAGENOBEGIN = 0; // NUMBER(10, 0)，不可空
    qint64 PAGENOADDPARA = 0; // NUMBER(10, 0)，不可空
    QString PAGENOPREFIX; // VARCHAR2(200)，可空
    qint64 PAGENODIGIT = 0; // NUMBER(10, 0)，不可空
    QString UPFOLLOW; // VARCHAR2(200)，可空
    qint64 UPFOLLOWPOSPARA = 0; // NUMBER(10, 0)，不可空
    QString DOWNFOLLOW; // VARCHAR2(200)，可空
    qint64 DOWNFOLLOWPOSPARA = 0; // NUMBER(10, 0)，不可空
};

// 五防执行票。主键：ID。
struct WFEXECUTETICKET {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QString WFEXECUTETICKETNAME; // VARCHAR2(128)，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 VOLTAGEID = 0; // NUMBER，可空
    qint64 RUNMODEID = 0; // NUMBER，可空
    QString RUNMODE; // VARCHAR2(256)，可空
    QString OPERATOR; // VARCHAR2(64)，可空
    QString SUPERVISOR; // VARCHAR2(64)，可空
    QString WATCH; // VARCHAR2(64)，可空
    QDateTime STARTTIME; // DATE，可空
    QDateTime ENDTIME; // DATE，可空
    qint64 CREATETICKETMODE = 0; // NUMBER，可空
    qint64 TICKETITEMFILEID = 0; // NUMBER，可空
    qint64 CLIENTNODEID = 0; // NUMBER，可空
    qint64 TICKETNO = 0; // NUMBER，可空
    qint64 CURRENTEXEITEMNO = 0; // NUMBER，可空
    qint64 EXECUTEMODE = 0; // NUMBER，可空
    qint64 EXECUTERESULT = 0; // NUMBER，可空
    QString GUID; // VARCHAR2(32)，可空
};

// 五防历史票。主键：ID。
struct WFHISTORYTICKET {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QString WFHISTORYTICKETNAME; // VARCHAR2(128)，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 VOLTAGEID = 0; // NUMBER，可空
    qint64 RUNMODEID = 0; // NUMBER，可空
    QString RUNMODE; // VARCHAR2(256)，可空
    QString OPERATOR; // VARCHAR2(64)，可空
    QString SUPERVISOR; // VARCHAR2(64)，可空
    QString WATCH; // VARCHAR2(64)，可空
    QDateTime STARTTIME; // DATE，可空
    QDateTime ENDTIME; // DATE，可空
    qint64 CREATETICKETMODE = 0; // NUMBER，可空
    qint64 TICKETITEMFILEID = 0; // NUMBER，可空
    qint64 CLIENTNODEID = 0; // NUMBER，可空
    qint64 TICKETNO = 0; // NUMBER，可空
    qint64 EXECUTEMODE = 0; // NUMBER，可空
    qint64 EXECUTERESULT = 0; // NUMBER，可空
};

// 五防预存票。主键：ID。
struct WFPRESAVEDTICKET {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QString WFPRESAVEDTICKETNAME; // VARCHAR2(128)，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 VOLTAGEID = 0; // NUMBER，可空
    qint64 RUNMODEID = 0; // NUMBER，可空
    QString RUNMODE; // VARCHAR2(256)，可空
    QString OPERATOR; // VARCHAR2(64)，可空
    QString SUPERVISOR; // VARCHAR2(64)，可空
    QString WATCH; // VARCHAR2(64)，可空
    QDateTime CREATETIME; // DATE，可空
    qint64 CREATETICKETMODE = 0; // NUMBER，可空
    qint64 TICKETITEMFILEID = 0; // NUMBER，可空
    qint64 CLIENTNODEID = 0; // NUMBER，可空
    qint64 NODETYPE = 0; // NUMBER，可空
    qint64 PARENTID = 0; // NUMBER，可空
};

// 五防暂存票。主键：ID。
struct WFTEMPSAVEDTICKET {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QString WFTEMPSAVEDTICKETNAME; // VARCHAR2(128)，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 VOLTAGEID = 0; // NUMBER，可空
    qint64 RUNMODEID = 0; // NUMBER，可空
    QString RUNMODE; // VARCHAR2(256)，可空
    QString OPERATOR; // VARCHAR2(64)，可空
    QString SUPERVISOR; // VARCHAR2(64)，可空
    QString WATCH; // VARCHAR2(64)，可空
    QDateTime CREATETIME; // DATE，可空
    qint64 TICKETITEMFILEID = 0; // NUMBER，可空
    qint64 CLIENTNODEID = 0; // NUMBER，可空
};

// 五防典型票。主键：ID。
struct WFTYPICALTICKET {
    qint64 ID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QString WFTYPICALTICKETNAME; // VARCHAR2(128)，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 VOLTAGEID = 0; // NUMBER，可空
    qint64 RUNMODEID = 0; // NUMBER，可空
    QString RUNMODE; // VARCHAR2(256)，可空
    QString OPERATOR; // VARCHAR2(64)，可空
    QString SUPERVISOR; // VARCHAR2(64)，可空
    QString WATCH; // VARCHAR2(64)，可空
    QDateTime CREATETIME; // DATE，可空
    qint64 CREATETICKETMODE = 0; // NUMBER，可空
    qint64 TICKETITEMFILEID = 0; // NUMBER，可空
    qint64 CLIENTNODEID = 0; // NUMBER，可空
};

// 五防钥匙列。导出里该对象只有下面三列，这里不补充其他列。主键：BASTX2LINE7。
struct WFKEYVIEW {
    QString BASTX2LINE7; // VARCHAR2(80)，不可空，主键
    QString BASTX2LINE8; // VARCHAR2(80)，可空
    QString BASTX2LINE9; // VARCHAR2(80)，可空
};

} // namespace arp

#endif
