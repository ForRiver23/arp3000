#ifndef ARP_CANVAS_POINT_BINDING_H
#define ARP_CANVAS_POINT_BINDING_H

#include "signal_point_records.h"

#include <QString>

namespace arp {
namespace canvas {

// 图元与实时点表的绑定点（存于 QTCONTENT，写库时一并保存）。
struct PointBinding {
    QString elementId;
    PointTableKind tableKind = PointTableKind::RtAnalog;
    qint64 signalId = 0;
    QString signalName;
    qint64 pointId = 0;
    qint64 equipId = 0;
    qint64 unitId = 0;
    qint64 unitModelId = 0;
};

} // namespace canvas
} // namespace arp

#endif
