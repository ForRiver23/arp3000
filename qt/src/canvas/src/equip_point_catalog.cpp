#include "arp/canvas/equip_point_catalog.h"

namespace arp {
namespace canvas {

EquipPointCatalog::~EquipPointCatalog() {}

bool EquipPointCatalog::hasBindingOnEquipPoint(qint64 equipId, PointTableKind kind, qint64 pointId) const
{
    (void)equipId;
    (void)kind;
    (void)pointId;
    return false;
}

} // namespace canvas
} // namespace arp
