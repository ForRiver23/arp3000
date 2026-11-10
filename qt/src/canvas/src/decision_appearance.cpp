#include "arp/canvas/decision_appearance.h"

#include "arp/canvas/symbol_canvas_display_link.h"

namespace arp {
namespace canvas {

DecisionPreviewStyle decisionPreviewStyle(const QList<SymbolGrpPolicyInfoRow> &policies,
                                          qint64 grpId,
                                          int previewState,
                                          qint64 fileIdOff,
                                          qint64 fileIdOn)
{
    DecisionPreviewStyle style;
    const bool active = previewState != 0;
    for (int i = 0; i < policies.size(); ++i) {
        const SymbolGrpPolicyInfoRow &row = policies.at(i);
        if (row.GRPID != grpId) {
            continue;
        }
        if (row.POLID == arp::symbols::SymbolCanvasDisplay::colorPolicyPolId()) {
            style.usedColor = true;
        } else if (row.POLID == arp::symbols::SymbolCanvasDisplay::flashPolicyPolId()) {
            style.usedFlash = true;
        } else if (row.POLID == arp::symbols::SymbolCanvasDisplay::visibilityPolicyPolId()) {
            style.usedVisibility = true;
        } else if (row.POLID == arp::symbols::SymbolCanvasDisplay::multistatePolicyPolId()) {
            style.usedMultistate = true;
        }
    }

    if (style.usedColor) {
        style.fillColor = active ? QColor(0, 204, 0) : QColor(128, 128, 128);
        style.lampOn = active;
    }
    if (style.usedFlash) {
        style.blink = active;
    }
    if (style.usedVisibility) {
        style.visible = active;
    }
    if (style.usedMultistate) {
        style.morphFileId = active ? fileIdOn : fileIdOff;
    }
    return style;
}

} // namespace canvas
} // namespace arp
