#ifndef ARP_OPERATE_HMI_PICTURE_TYPES_H
#define ARP_OPERATE_HMI_PICTURE_TYPES_H

// 画面文件和画面控件。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。
// 下列图元表只保留表名，不展开列：
// SYMBOLFILEINFO、SYMBOLGRPINFO、SYMBOLGRPPOLICYINFO。

#include <QtGlobal>
#include <QString>
#include <QDateTime>
#include <QByteArray>

namespace arp {

// 画面文件。主键：PICID。
struct PICFILEINFO {
    qint64 PICID = 0; // NUMBER，不可空，主键
    QString PICFILENAME; // VARCHAR2(80)，可空
    QString PICVERSIONINFO; // VARCHAR2(80)，可空
    QDateTime LASTSAVETIME; // DATE，不可空
    QByteArray PICCONTENT; // BLOB，可空
    qint64 SITEID = 0; // NUMBER，可空
    qint64 PICTYPE = 0; // NUMBER，可空
    QByteArray QTCONTENT; // BLOB，可空
};

// 画面控件图库。主键：NID。
struct PICCONTROLINFO {
    qint64 NID = 0; // NUMBER，不可空，主键
    QByteArray SWITCHLIB; // BLOB，可空
    QByteArray SWITCHIMG; // BLOB，可空
    QByteArray EXTSWITCHLIB; // BLOB，可空
    QByteArray EXTSWITCHIMG; // BLOB，可空
    QByteArray ELEMENTLIB; // BLOB，可空
    QByteArray ELEMENTIMG; // BLOB，可空
    QByteArray SWITCHQT; // BLOB，可空
    QByteArray EXTSWITCHQT; // BLOB，可空
    QByteArray ELEMENTQT; // BLOB，可空
};

// 画面工程信息。主键：PICID。
struct PICENGINEERINFO {
    qint64 PICID = 0; // NUMBER，不可空，主键
    QString PICFILENAME; // VARCHAR2(80)，可空
    QString PICVERSIONINFO; // VARCHAR2(80)，可空
    QString LASTSAVETIME; // VARCHAR2(80)，可空
    QByteArray PICCONTENT; // BLOB，可空
};

} // namespace arp

#endif
