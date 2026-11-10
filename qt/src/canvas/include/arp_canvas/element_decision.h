#ifndef ARP_CANVAS_ELEMENT_DECISION_H
#define ARP_CANVAS_ELEMENT_DECISION_H

#include "signal_point_records.h"

#include <QtGlobal>

namespace arp {
namespace canvas {

// 图元决策关联写入 PICFILEINFO.QTCONTENT；效果规则在 SYMBOLGRPPOLICYINFO.REMARK。
struct ElementDecisionConfig {
    PointTableKind signalKind = PointTableKind::RtDigital;
    qint64 signalId = 0;
    qint64 GRPID = 0;
    qint64 policyRowId = 0;
    qint64 POLID = 0;
    qint64 symbolFileId = 0;
};

} // namespace canvas
} // namespace arp

#endif
