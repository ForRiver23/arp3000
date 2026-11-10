#ifndef ARP_OPERATE_CONTROL_VQC_TYPES_H
#define ARP_OPERATE_CONTROL_VQC_TYPES_H

// VQC 参数和小电流。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。

#include <QtGlobal>
#include <QString>
#include <QDateTime>
#include <QByteArray>

namespace arp {

// VQC 系统参数。主键：ID。
struct VQCSYS {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 DIAODUID = 0; // NUMBER，可空
    QString IP; // VARCHAR2(50)，可空
    QByteArray BASIC; // BLOB，可空
    QByteArray LOCKYX; // BLOB，可空
    QByteArray SPECIAL; // BLOB，可空
    QByteArray CTRL; // BLOB，可空
    QByteArray XDL; // BLOB，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 RELATEDUNITID = 0; // NUMBER，可空
};

// VQC 调节对象。主键：ID。
struct VQCADJUSTOBJ {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 SITEID = 0; // NUMBER，可空
    qint64 FILECFGINFOID = 0; // NUMBER，可空
    qint64 FILERUNSTATEID = 0; // NUMBER，可空
    qint64 FILERUNDATAID = 0; // NUMBER，可空
    qint64 ISON = 0; // NUMBER，可空
    qint64 ISDEBUG = 0; // NUMBER，可空
};

// VQC 动作定制。导出未给出主键。
struct VQCACTCUSTOM {
    qint64 ID = 0; // NUMBER(10, 0)，不可空
    qint64 ZONETYPE = 0; // NUMBER(10, 0)，不可空
    qint64 ZONENUMBER = 0; // NUMBER(10, 0)，不可空
    qint64 ACTION1 = 0; // NUMBER(10, 0)，不可空
    qint64 ACTION2 = 0; // NUMBER(10, 0)，不可空
};

// VQC 其他参数。主键：ID。
struct VQCOTHER {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 VQCID = 0; // NUMBER，可空
    qint64 TYPE = 0; // NUMBER，可空
    QByteArray BASIC; // BLOB，可空
    QByteArray LOCKYX; // BLOB，可空
    qint64 SEQID = 0; // NUMBER，可空
};

// VQC 小电流母线。主键：ID。
struct VQCXDL_BUS {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 VQCID = 0; // NUMBER，可空
    qint64 BUSTYPE = 0; // NUMBER，可空
    qint64 SEQID = 0; // NUMBER，可空
    qint64 YCSIG3UO = 0; // NUMBER，可空
    QByteArray SIG3UO; // BLOB，可空
};

// VQC 小电流馈线。主键：ID。
struct VQCXDL_FEED {
    qint64 ID = 0; // NUMBER，不可空，主键
    qint64 XDLBUSID = 0; // NUMBER，可空
    qint64 SEQID = 0; // NUMBER，可空
    qint64 YCSIG3IO = 0; // NUMBER，可空
    QByteArray SIG3IO; // BLOB，可空
};

// VQC 动作历史。主键：LOCALID、REMOTEID。
struct HTVQCLOG {
    qint64 LOCALID = 0; // NUMBER，不可空，主键
    qint64 REMOTEID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QDateTime ACTTIME; // DATE，可空
    qint64 SITEID = 0; // NUMBER，可空
    QString SITENAME; // VARCHAR2(80)，可空
    qint64 ACTDEVICEID = 0; // NUMBER，可空
    QString ACTDEVICENAME; // VARCHAR2(80)，可空
    QString TFUNITNAME; // VARCHAR2(80)，可空
    qint64 ADJUSTSITE = 0; // NUMBER，可空
    qint64 RECTYPE = 0; // NUMBER，可空
    qint64 ACTTACTIC = 0; // NUMBER，可空
    QString ACTRESULT; // VARCHAR2(80)，可空
    QString ACTSET; // VARCHAR2(512)，可空
    QString ACTINFOBEFORE; // VARCHAR2(512)，可空
    QString ACTINFOAFTER; // VARCHAR2(512)，可空
    QString ORIGSTATION; // VARCHAR2(80)，可空
    QString OPERATORNAME; // VARCHAR2(80)，可空
    QString SUPERVISORNAME; // VARCHAR2(80)，可空
    qint64 FLAGACK = 0; // NUMBER，可空
    QString ACKPERSON; // VARCHAR2(80)，可空
};

} // namespace arp

#endif
