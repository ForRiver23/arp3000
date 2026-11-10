#ifndef ARP_CANVAS_DECISION_APPEARANCE_H
#define ARP_CANVAS_DECISION_APPEARANCE_H

#include "symbol_policy_records.h"

#include <QColor>
#include <QList>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct DecisionPreviewStyle {
    bool visible = true;
    QColor fillColor;
    bool blink = false;
    bool lampOn = false;
    qint64 morphFileId = 0;
    bool usedColor = false;
    bool usedFlash = false;
    bool usedVisibility = false;
    bool usedMultistate = false;
};

DecisionPreviewStyle decisionPreviewStyle(const QList<SymbolGrpPolicyInfoRow> &policies,
                                          qint64 grpId,
                                          int previewState,
                                          qint64 fileIdOff,
                                          qint64 fileIdOn);

} // namespace canvas
} // namespace arp

#endif
