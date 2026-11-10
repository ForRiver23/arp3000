#ifndef ARP_STUDIO_SELECTION_H
#define ARP_STUDIO_SELECTION_H

#include <QString>
#include <QStringList>

namespace arp {
namespace studio {

enum FilterMode {
    FilterNone = 0,
    FilterPrimary = 1,
    FilterPoints = 2,
    FilterSite = 3
};

enum AssetKind {
    AssetNone = 0,
    AssetSite = 1,
    AssetBay = 2,
    AssetEquip = 3,
    AssetUnit = 4
};

struct AssetSelection {
    AssetSelection()
        : hasSite(false),
          hasBay(false),
          hasEquip(false),
          hasUnit(false) {}

    bool hasSite;
    bool hasBay;
    bool hasEquip;
    bool hasUnit;
    QString siteId;
    QString bayId;
    QString equipId;
    QString unitId;
};

struct UnitScope {
    UnitScope() : all(true) {}

    bool all;
    QStringList unitIds;
};


}  // namespace studio
}  // namespace arp

#endif
