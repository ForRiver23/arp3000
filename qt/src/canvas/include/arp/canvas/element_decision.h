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
    // 图元属性窗里编辑的策略（SYMBOLGRPPOLICYINFO.REMARK 第 2 版编码），格式版本 11
    // 起随画面内容保存， 保存画面时写回 SYMBOLGRPPOLICYINFO 的 policyRowId
    // 那一行。空串表示没在画面里改过，运行时用库里的。
    QString remark;
};

} // namespace canvas
} // namespace arp

#endif
