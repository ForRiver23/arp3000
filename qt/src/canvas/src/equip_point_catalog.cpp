#include "arp_canvas/equip_point_catalog.h"

namespace arp {
namespace canvas {

IEquipPointCatalog::~IEquipPointCatalog() {}

bool IEquipPointCatalog::hasBindingOnEquipPoint(qint64 equipId, PointTableKind kind, qint64 pointId) const
{
    (void)equipId;
    (void)kind;
    (void)pointId;
    return false;
}

} // namespace canvas
} // namespace arp
