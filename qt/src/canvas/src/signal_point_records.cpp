#include "arp/canvas/signal_point_records.h"

#include "arp/canvas/canvas_i18n.h"
#include "arp/canvas/point_binding.h"

namespace arp {
namespace canvas {

qint64 remapPointKeyForBinding(const PointBinding &binding, qint64 fallbackPointId)
{
    if (binding.pointId > 0) {
        return binding.pointId;
    }
    if (fallbackPointId > 0) {
        return fallbackPointId;
    }
    if (binding.tableKind == PointTableKind::RtControl) {
        return binding.signalId;
    }
    return binding.pointId;
}

const char *pointTableName(PointTableKind kind)
{
    switch (kind) {
    case PointTableKind::RtAnalog:
        return "RTANALOG";
    case PointTableKind::RtDigital:
        return "RTDIGITAL";
    case PointTableKind::RtControl:
        return "RTCONTROL";
    case PointTableKind::RtPower:
        return "RTPOWER";
    case PointTableKind::ArpSet:
        return "ARPSET";
    case PointTableKind::NodeStatus:
        return "RTNODEINFO";
    case PointTableKind::UnitStatus:
        return "RTUNITINFO";
    case PointTableKind::SysInfo:
        return "SYSINFOTABLE";
    }
    return "";
}

QString pointTableTitle(PointTableKind kind)
{
    switch (kind) {
    case PointTableKind::RtAnalog:
        return canvasTr("遥测");
    case PointTableKind::RtDigital:
        return canvasTr("遥信");
    case PointTableKind::RtControl:
        return canvasTr("遥控");
    case PointTableKind::RtPower:
        return canvasTr("遥脉");
    case PointTableKind::ArpSet:
        return canvasTr("遥设");
    case PointTableKind::NodeStatus:
        return canvasTr("节点状态");
    case PointTableKind::UnitStatus:
        return canvasTr("装置状态");
    case PointTableKind::SysInfo:
        return canvasTr("系统信息");
    }
    return QString();
}

qint64 primaryKeyForKind(PointTableKind kind,
                         const RtAnalogRow &row,
                         const RtDigitalRow &yx,
                         const RtControlRow &yk,
                         const RtPowerRow &ym,
                         const ArpSetRow &ys)
{
    switch (kind) {
    case PointTableKind::RtAnalog:
        return row.YCSIGNALID;
    case PointTableKind::RtDigital:
        return yx.YXSIGNALID;
    case PointTableKind::RtControl:
        return yk.CTRLSIGNALID;
    case PointTableKind::RtPower:
        return ym.YMSIGNALID;
    case PointTableKind::ArpSet:
        return ys.YSSIGNALID;
    case PointTableKind::NodeStatus:
    case PointTableKind::UnitStatus:
    case PointTableKind::SysInfo:
        return 0;
    }
    return 0;
}

} // namespace canvas
} // namespace arp
