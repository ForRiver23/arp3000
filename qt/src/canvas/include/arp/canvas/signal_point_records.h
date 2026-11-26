#ifndef ARP_CANVAS_SIGNAL_POINT_RECORDS_H
#define ARP_CANVAS_SIGNAL_POINT_RECORDS_H

#include "arp/canvas/export.h"

// 绑点可选点表：RTANALOG、RTDIGITAL、RTCONTROL、RTPOWER、ARPSET。
// 运行状态图元另读已有的 SYSINFOTABLE、RTNODEINFO、RTUNITINFO 列，不新增表。
// 字段子集用于点选与写回，列名与 oracle_structure.sql 一致。

#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct PointBinding;

enum class PointTableKind {
    RtAnalog = 0,
    RtDigital = 1,
    RtControl = 2,
    RtPower = 3,
    ArpSet = 4,
    NodeStatus = 5,
    UnitStatus = 6,
    SysInfo = 7
};

// 闭锁绑点的内部列码，对应已有 SYSINFOTABLE.REMOTELOCALLOCK。界面不显示列名。
const qint64 kRemoteLocalLockCode = 2;

ARP_CANVAS_EXPORT const char *pointTableName(PointTableKind kind);
ARP_CANVAS_EXPORT QString pointTableTitle(PointTableKind kind);

ARP_CANVAS_EXPORT qint64 remapPointKeyForBinding(const PointBinding &binding, qint64 fallbackPointId = 0);

struct RtAnalogRow {
    qint64 YCSIGNALID = 0;
    QString YCSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 POINTID = 0;
    qint64 STOREMODE = 0;
    qint64 STOREPERIOD = 0;
    double REALVALUE = 0.0;
    qint64 SIGUNITNAMEID = 0;
    qint64 STATUS = 0;
    QString valueUnitName;
};

struct RtDigitalRow {
    qint64 YXSIGNALID = 0;
    QString YXSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 POINTID = 0;
    qint64 REALVALUE = 0;
    qint64 STATUS = 0;
};

struct RtControlRow {
    qint64 CTRLSIGNALID = 0;
    QString CTRLSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 CLOSEPOINTID = 0;
    QString CLOSEDESCRIPTION;
    QString TRIPDESCRIPTION;
    double SETTINGVALUE = 0.0;
    bool hasSettingValue = false;
};

// 节点或装置上已有的状态列。columnCode 只用来区分列，界面用 itemTitle。
struct StatusColumnRow {
    PointTableKind tableKind = PointTableKind::NodeStatus;
    qint64 ownerId = 0;
    QString ownerName;
    qint64 columnCode = 0;
    QString itemTitle;
    qint64 statusValue = 0;
};

// SYSINFOTABLE 与 CFGSYSUSER 里已有的远方就地、遥控和遥调权限标志。
struct SysInfoBindSnapshot {
    qint64 remoteLocalYxId = 0;
    qint64 remoteLocalLock = 0;
    bool ykOperCheck = false;
    bool ykMon = false;
    bool ytOperCheck = false;
    bool ysOperCheck = false;
    bool ytMon = false;
    bool ysMon = false;
    bool allowOper = false;
    bool allowMon = false;
};

struct RtPowerRow {
    qint64 YMSIGNALID = 0;
    QString YMSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 POINTID = 0;
};

struct ArpSetRow {
    qint64 YSSIGNALID = 0;
    QString YSSIGNALNAME;
    qint64 SITEID = 0;
    qint64 BAYID = 0;
    qint64 EQUIPID = 0;
    qint64 UNITID = 0;
    qint64 UNITMODELID = 0;
    qint64 POINTID = 0;
};

ARP_CANVAS_EXPORT qint64 primaryKeyForKind(PointTableKind kind,
                         const RtAnalogRow &row,
                         const RtDigitalRow &yx,
                         const RtControlRow &yk,
                         const RtPowerRow &ym,
                         const ArpSetRow &ys);

} // namespace canvas
} // namespace arp

#endif
