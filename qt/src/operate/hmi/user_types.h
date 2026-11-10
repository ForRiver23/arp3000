#ifndef ARP_OPERATE_HMI_USER_TYPES_H
#define ARP_OPERATE_HMI_USER_TYPES_H

// 用户、用户组和登录日志。
// 列来自 db/ghlxagc-scada/source/oracle_structure.sql。
// 一张表一个结构体，字段名与列名一致。
// 数值成员的 0 只是 C++ 初值，不是库默认值；库默认值写在字段注释中。
// 不写外键。源码不填写节点地址或站名。
// CFGSYSUSER.PASSWORD 只保留字段。原系统按明文保存并直接比对（见 operate/users/README.md），源码不写任何口令值。

#include <QtGlobal>
#include <QString>
#include <QDateTime>

namespace arp {

// 系统用户。主键：PERSONID。
struct CFGSYSUSER {
    qint64 PERSONID = 0; // NUMBER，不可空，主键
    QString PERSONNAME; // VARCHAR2(80)，不可空
    qint64 USERGROUPID = 0; // NUMBER，不可空
    qint64 USERAUTHORITY = 0; // NUMBER，不可空
    QString PASSWORD; // VARCHAR2(80)，可空，原系统按明文保存，源码不写口令值
    QString EMPLOYEE; // VARCHAR2(80)，可空
    qint64 USERROLEID = 0; // NUMBER，可空，默认 0
    qint64 WFAUTHORITY = 0; // NUMBER，可空，默认 0
    qint64 ALLOWOPER = 0; // NUMBER，可空，默认 1
    qint64 ALLOWMON = 0; // NUMBER，可空，默认 1
    qint64 MONITORAUTHORITYBASE = 0; // NUMBER，不可空，默认 -1
    qint64 WFAUTHORITYBASE = 0; // NUMBER，不可空，默认 -1
    qint64 WFAUTHORITYEXPAND = 0; // NUMBER，不可空，默认 -1
    qint64 MONITORAUTHORITYEXPAND = 0; // NUMBER，不可空，默认 -1
};

// 系统用户组。主键：ID。
struct CFGSYSUSERGROUP {
    qint64 ID = 0; // NUMBER，不可空，主键
    QString USERGROUPNAME; // VARCHAR2(200)，可空
    qint64 USERGROUPAUTHORITY = 0; // NUMBER，可空，默认 0
    qint64 SAMEAUTHORITY = 0; // NUMBER，可空，默认 0
    qint64 SUPERUSERGROUP = 0; // NUMBER，可空，默认 0
    qint64 USERROLEID = 0; // NUMBER，可空，默认 0
    qint64 WFAUTHORITY = 0; // NUMBER，可空，默认 0
    qint64 ALLOWOPER = 0; // NUMBER，可空，默认 1
    qint64 ALLOWMON = 0; // NUMBER，可空，默认 1
    qint64 MONITORAUTHORITYBASE = 0; // NUMBER，不可空，默认 -1
    qint64 WFAUTHORITYBASE = 0; // NUMBER，不可空，默认 -1
    qint64 WFAUTHORITYEXPAND = 0; // NUMBER，不可空，默认 -1
    qint64 MONITORAUTHORITYEXPAND = 0; // NUMBER，不可空，默认 -1
};

// 用户组权限标准。主键：USERGROUPID。
struct STDUSERGROUPAUTHORITY {
    qint64 USERGROUPID = 0; // NUMBER，不可空，主键
    QString USERGROUPNAME; // VARCHAR2(80)，不可空
    qint64 GROUPAUTHORITY = 0; // NUMBER，可空
};

// 用户登录日志。导出未给出主键。
struct USERLOGINFO {
    qint64 LOGID = 0; // NUMBER，不可空
    qint64 USERID = 0; // NUMBER，不可空
    QString USERNAME; // VARCHAR2(50)，可空
    QDateTime LOGTIME; // DATE，不可空
    qint64 LOGSTATUS = 0; // NUMBER，不可空
};

} // namespace arp

#endif
