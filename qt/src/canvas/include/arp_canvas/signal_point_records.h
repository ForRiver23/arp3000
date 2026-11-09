#ifndef ARP_CANVAS_SIGNAL_POINT_RECORDS_H
#define ARP_CANVAS_SIGNAL_POINT_RECORDS_H

// 绑点可选点表：RTANALOG、RTDIGITAL、RTCONTROL、RTPOWER、ARPSET。
// 字段子集用于点选与写回，列名与 oracle_structure.sql 一致。

#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

class PointBinding;

enum class PointTableKind {
    RtAnalog = 0,
    RtDigital = 1,
    RtControl = 2,
    RtPower = 3,
    ArpSet = 4
};

const char *pointTableName(PointTableKind kind);
QString pointTableTitle(PointTableKind kind);

qint64 remapPointKeyForBinding(const PointBinding &binding, qint64 fallbackPointId = 0);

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

qint64 primaryKeyForKind(PointTableKind kind,
                         const RtAnalogRow &row,
                         const RtDigitalRow &yx,
                         const RtControlRow &yk,
                         const RtPowerRow &ym,
                         const ArpSetRow &ys);

} // namespace canvas
} // namespace arp

#endif
