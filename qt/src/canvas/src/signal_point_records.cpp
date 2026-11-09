#include "arp_canvas/signal_point_records.h"

#include "arp_canvas/point_binding.h"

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
    }
    return "";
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
    }
    return 0;
}

} // namespace canvas
} // namespace arp
