#ifndef ARP_STUDIO_SAMPLE_DATA_H
#define ARP_STUDIO_SAMPLE_DATA_H

#include <QString>

namespace arp {
namespace studio {

class StudioStore;

bool fillSampleData(StudioStore* store, QString* error);


}  // namespace studio
}  // namespace arp

#endif
