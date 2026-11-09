#ifndef ARP_OPERATE_CONTROL_AGC_TYPES_H
#define ARP_OPERATE_CONTROL_AGC_TYPES_H

// AGC/AVC 调节对象和历史文件。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。

#include <QtGlobal>
#include <QString>
#include <QDateTime>
#include <QByteArray>

namespace arp {

// AGC/AVC 调节对象。主键：AGVCADJUSTOBJID。
struct AGVCADJUSTOBJ {
    qint64 AGVCADJUSTOBJID = 0; // NUMBER，不可空，主键
    QString AGVCADJUSTOBJNAME; // VARCHAR2(128)，可空
    qint64 AGVCADJUSTOBJTYPE = 0; // NUMBER，可空
    qint64 FILECFGINFOID = 0; // NUMBER，可空
    qint64 FILERUNSTATEID = 0; // NUMBER，可空
    qint64 FILERUNDATAID = 0; // NUMBER，可空
    qint64 AGCISON = 0; // NUMBER，可空
    qint64 AVCISON = 0; // NUMBER，可空
    qint64 AGVCISDEBUG = 0; // NUMBER，可空
    qint64 AGVCSITEID = 0; // NUMBER，不可空，默认 -1
};

// AGC/AVC 历史文件。主键：AGVCADJUSTOBJID、HTAGVCFILEDATE、HTAGVCFILETYPE。
struct HTAGVCFILE {
    qint64 AGVCADJUSTOBJID = 0; // NUMBER，列定义未写 NOT NULL，主键
    QDateTime HTAGVCFILEDATE; // DATE，列定义未写 NOT NULL，主键
    qint64 HTAGVCFILETYPE = 0; // NUMBER，列定义未写 NOT NULL，主键
    QString HTAGVCFILENAME; // VARCHAR2(128)，可空
    QByteArray HTAGVCFILECONTENT; // BLOB，可空
    qint64 ID = 0; // NUMBER，可空
};

} // namespace arp

#endif
