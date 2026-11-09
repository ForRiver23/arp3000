#ifndef ARP_CANVAS_DECISION_POLICY_CODEC_H
#define ARP_CANVAS_DECISION_POLICY_CODEC_H

// 状态→效果编码在 SYMBOLGRPPOLICYINFO.REMARK（VARCHAR2），不另建 JSON。

#include <QColor>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct DecisionStateEffect {
    bool visible = true;
    QColor fillColor;
    bool blink = false;
    bool lampOn = false;
    qint64 morphFileId = 0;
};

class DecisionPolicyCodec {
public:
    static QString encodeRemark(const DecisionStateEffect &state0, const DecisionStateEffect &state1);
    static bool decodeRemark(const QString &remark, int state, DecisionStateEffect *out);
    static QString sqlEscapeRemark(const QString &remark);
};

} // namespace canvas
} // namespace arp

#endif
