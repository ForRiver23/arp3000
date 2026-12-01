#include "arp/proto_page/monitor_view_filter.h"

#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"

namespace arp {
namespace proto_page {
namespace {

bool matchIntFilter(int expected, int actual) {
    return expected == kViewFilterAny || expected == actual;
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

bool matchTree(const MonitorViewFilter &filter, const MonitorRecord &record) {
    if (filter.portIds.isEmpty() && filter.treeModules.isEmpty()) {
        return true;
    }
    if (hasPort(record.endpoint.portId) && filter.portIds.contains(record.endpoint.portId)) {
        return true;
    }
    return filter.treeModules.contains(static_cast<int>(record.module));
}

}  // namespace

MonitorViewFilter::MonitorViewFilter() {
    clear();
}

void MonitorViewFilter::clear() {
    direction = kViewFilterAny;
    module = kViewFilterAny;
    categories = allCategories();
    onlyErrors = false;
    boundNet = kViewFilterAny;
    card1Status = kViewFilterAny;
    card2Status = kViewFilterAny;
    doubleNet = kViewFilterAny;
    abFlag = kViewFilterAny;
    ifOpened = kViewFilterAny;
    portIds.clear();
    treeModules.clear();
}

quint32 MonitorViewFilter::allCategories() { return (1u << proto_debug::kCatCount) - 1u; }

bool MonitorViewFilter::accept(const MonitorRecord &record) const {
    const int category = static_cast<int>(record.category);
    if (category < 0 || category >= proto_debug::kCatCount ||
        (categories & (1u << category)) == 0) {
        return false;
    }
    if (onlyErrors && !ProtoPageUi::parseFailed(record)) {
        return false;
    }
    return matchIntFilter(direction, static_cast<int>(record.direction)) &&
           matchIntFilter(module, static_cast<int>(record.module)) &&
           matchStatusFilter(boundNet, record.dualNet.boundNet) &&
           matchStatusFilter(card1Status, record.dualNet.card1Status) &&
           matchStatusFilter(card2Status, record.dualNet.card2Status) &&
           matchStatusFilter(doubleNet, record.dualNet.bDoubleNet) &&
           matchStatusFilter(abFlag, record.dualNet.abFlag) &&
           matchStatusFilter(ifOpened, record.dualNet.ifOpened) && matchTree(*this, record);
}

MonitorRecordList filterRecords(const MonitorRecordList &source, const MonitorViewFilter &filter) {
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
