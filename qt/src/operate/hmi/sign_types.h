#ifndef ARP_OPERATE_HMI_SIGN_TYPES_H
#define ARP_OPERATE_HMI_SIGN_TYPES_H

// 挂牌模板、当前牌和历史牌。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。

#include <QtGlobal>
#include <QString>
#include <QDateTime>
#include <QByteArray>

namespace arp {

// 挂牌模板。导出未给出主键。
struct CFGSIGNMODEL {
    qint64 SIGNID = 0; // NUMBER，不可空
    QString SIGNNAME; // VARCHAR2(80)，不可空
    qint64 BANOBJECT = 0; // NUMBER，不可空
    qint64 BANTYPE = 0; // NUMBER，不可空
    qint64 ORGSIZEX = 0; // NUMBER，不可空
    qint64 ORGSIZEY = 0; // NUMBER，不可空
    qint64 SHOWTYPE = 0; // NUMBER，不可空
    QByteArray BMPIMAGE; // BLOB，可空
    QString SIGNDES; // VARCHAR2(80)，可空
    qint64 COLOR = 0; // NUMBER，可空
    qint64 BACKCOLOR = 0; // NUMBER，可空
    qint64 TEXTPOS = 0; // NUMBER，可空
    qint64 FONTPOINTSIZE = 0; // NUMBER，可空
    qint64 FONTWEIGHT = 0; // NUMBER，可空
    qint64 FONTORIENTATION = 0; // NUMBER，可空
    qint64 FONTITALIC = 0; // NUMBER，可空
    qint64 FONTUNDERLINE = 0; // NUMBER，可空
    QString FONTFACENAME; // VARCHAR2(80)，可空
};

// 当前挂牌。主键：LOCALID。
struct SIGNDATA {
    qint64 LOCALID = 0; // NUMBER，不可空，主键
    qint64 REMOTEID = 0; // NUMBER，可空
    qint64 SIGNINDEX = 0; // NUMBER，可空
    QString PICNAME; // VARCHAR2(80)，可空
    qint64 SIGNTYPE = 0; // NUMBER，可空
    qint64 POINTX = 0; // NUMBER，可空
    qint64 POINTY = 0; // NUMBER，可空
    qint64 TEXTCOLOR = 0; // NUMBER，可空
    qint64 BACKCOLOR = 0; // NUMBER，可空
    QString TEXTNAME; // VARCHAR2(80)，可空
    qint64 SHOWTEXT = 0; // NUMBER，可空
    qint64 NOACTIVE = 0; // NUMBER，不可空
};

// 历史挂牌。导出未给出主键。
struct HISSIGNDATA {
    qint64 ID = 0; // NUMBER，不可空
    qint64 MODELID = 0; // NUMBER，不可空
    qint64 EQUIPID = 0; // NUMBER，不可空
    qint64 POINTX = 0; // NUMBER，不可空
    qint64 POINTY = 0; // NUMBER，不可空
    qint64 SIZEX = 0; // NUMBER，不可空
    qint64 SIZEY = 0; // NUMBER，不可空
    QString CREATEPERSON; // VARCHAR2(80)，可空
    QDateTime CREATETIME; // DATE，可空
    QString OVERPERSON; // VARCHAR2(80)，可空
    QDateTime OVERTIME; // DATE，可空
    qint64 SIGNONLINE = 0; // NUMBER，不可空
};

} // namespace arp

#endif
