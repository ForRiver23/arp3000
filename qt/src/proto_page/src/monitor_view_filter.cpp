#include "arp/proto_page/monitor_view_filter.h"

namespace arp {
namespace proto_page {
namespace {

bool matchIntFilter(int expected, int actual) {
    if (expected == kViewFilterAny) {
        return true;
    }
    return expected == actual;
}

bool matchStatusFilter(qint64 expected, qint64 actual) {
    if (expected == kViewFilterAny) {
        return true;
    }
    if (expected == kViewFilterNotReported) {
        return actual < 0;
    }
    return expected == actual;
}

}  // namespace

MonitorViewFilter::MonitorViewFilter() {
    clear();
}

void MonitorViewFilter::clear() {
    direction = kViewFilterAny;
    module = kViewFilterAny;
    portId = kViewFilterAny;
    boundNet = kViewFilterAny;
    card1Status = kViewFilterAny;
    card2Status = kViewFilterAny;
    doubleNet = kViewFilterAny;
}

bool MonitorViewFilter::accept(const MonitorRecord& record) const {
    if (!matchIntFilter(direction, static_cast<int>(record.direction))) {
        return false;
    }
    if (!matchIntFilter(module, static_cast<int>(record.module))) {
        return false;
    }
    if (portId != kViewFilterAny && portId != record.endpoint.portId) {
        return false;
    }
    if (!matchStatusFilter(boundNet, record.dualNet.boundNet)) {
        return false;
    }
    if (!matchStatusFilter(card1Status, record.dualNet.card1Status)) {
        return false;
    }
    if (!matchStatusFilter(card2Status, record.dualNet.card2Status)) {
        return false;
    }
    if (!matchStatusFilter(doubleNet, record.dualNet.bDoubleNet)) {
        return false;
    }
    return true;
}

MonitorRecordList filterRecords(const MonitorRecordList& source, const MonitorViewFilter& filter) {
    MonitorRecordList rows;
    rows.reserve(source.size());
    for (int i = 0; i < source.size(); ++i) {
        if (filter.accept(source.at(i))) {
            rows.append(source.at(i));
        }
    }
    return rows;
}

}  // namespace proto_page
}  // namespace arp
