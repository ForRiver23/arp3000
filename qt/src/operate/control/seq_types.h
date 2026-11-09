#ifndef ARP_OPERATE_CONTROL_SEQ_TYPES_H
#define ARP_OPERATE_CONTROL_SEQ_TYPES_H

// 顺控设备态和顺控票。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。

#include <QtGlobal>
#include <QString>

namespace arp {

// 顺控设备态组。主键：DEVSTATUSGROUPID。
struct SEQDEVSTATUSGROUP {
    qint64 DEVSTATUSGROUPID = 0; // NUMBER，不可空，主键
    QString DEVSTATUSGROUPNAME; // VARCHAR2(480)，不可空
    qint64 LINKUNITID = 0; // NUMBER，不可空
    qint64 SITEID = 0; // NUMBER，不可空
    qint64 LINKYSID = 0; // NUMBER，可空
    qint64 FILECRCCODE = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 LINKVIRTUALSEQUNITID = 0; // NUMBER，可空
    qint64 LINKVIRTUALSEQYSID = 0; // NUMBER，可空
    qint64 DEVSTATUSGROUPTYPE = 0; // NUMBER，可空
};

// 顺控设备态。主键：DEVSTATUSID。
struct SEQDEVSTATUS {
    qint64 DEVSTATUSID = 0; // NUMBER，不可空，主键
    QString DEVSTATUSNAME; // VARCHAR2(480)，不可空
    qint64 DEVSTATUSGROUPID = 0; // NUMBER，不可空
    qint64 DEVSTATUSINGROUPNO = 0; // NUMBER，不可空
    qint64 DEVSTATUSFORMULAID = 0; // NUMBER，可空
};

// 顺控操作票。主键：SEQCTRLTICKETID。
struct SEQCTRLTICKET {
    qint64 SEQCTRLTICKETID = 0; // NUMBER，不可空，主键
    QString SEQCTRLTICKETNAME; // VARCHAR2(480)，不可空
    qint64 DEVSTATUSGROUPID = 0; // NUMBER，不可空
    qint64 SOURCEDEVSTATEID = 0; // NUMBER，不可空
    qint64 TARGETDEVSTATEID = 0; // NUMBER，不可空
    qint64 ERROREXPID = 0; // NUMBER，可空
    qint64 DEALERRORTYPE = 0; // NUMBER，可空
    qint64 TICKETTYPE = 0; // NUMBER，不可空
    qint64 OVERTIME = 0; // NUMBER，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 BAYID = 0; // NUMBER，可空
    qint64 LINKSEQYKID = 0; // NUMBER，可空
    qint64 MULTISRCTICKETPROPERTY = 0; // NUMBER，可空
    qint64 TICKETUSERPROPERTY = 0; // NUMBER，可空
};

// 顺控操作票项。主键：SEQCTRLTICKETITEMID。
struct SEQCTRLTICKETITEM {
    qint64 SEQCTRLTICKETITEMID = 0; // NUMBER，不可空，主键
    QString SEQCTRLTICKETITEMDESC; // VARCHAR2(480)，不可空
    qint64 SEQCTRLTICKETID = 0; // NUMBER，不可空
    qint64 SEQCTRLTICKETITEMNO = 0; // NUMBER，不可空
    qint64 EXECUTECONDITIONID = 0; // NUMBER，可空
    qint64 CONFIRMCONDITIONID = 0; // NUMBER，可空
    qint64 DELAYTIME = 0; // NUMBER，可空
    qint64 DEALERRORTYPE = 0; // NUMBER，可空
    qint64 DEVICEID = 0; // NUMBER，可空
    qint64 OPERTYPE = 0; // NUMBER，可空
    qint64 STATUSBEFOREOPER = 0; // NUMBER，可空
    qint64 STATUSAFTEROPER = 0; // NUMBER，可空
    QString ADDITIONALINFO; // VARCHAR2(300)，可空
    qint64 ADDITIONALTYPE = 0; // NUMBER，可空
    qint64 AFFIRMTIME = 0; // NUMBER，可空
    QString ORIGNOPERTERM; // VARCHAR2(255)，可空
};

} // namespace arp

#endif
