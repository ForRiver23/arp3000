#ifndef ARP_PROTO_PAGE_MONITOR_VIEW_FILTER_H
#define ARP_PROTO_PAGE_MONITOR_VIEW_FILTER_H

#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

// Matches proto_debug negative “any” convention (kMatchAny).
const int kViewFilterAny = -1;
// UI-only: show rows where the field was not reported (< 0).
const int kViewFilterNotReported = -2;

struct MonitorViewFilter {
    int direction;
    int module;
    qint64 portId;  // CFGCOMMPORT.PORTID
    qint64 boundNet;
    qint64 card1Status;
    qint64 card2Status;
    qint64 doubleNet;

    MonitorViewFilter();
    void clear();

    bool accept(const MonitorRecord& record) const;
};

MonitorRecordList filterRecords(const MonitorRecordList& source, const MonitorViewFilter& filter);

}  // namespace proto_page
}  // namespace arp

#endif
