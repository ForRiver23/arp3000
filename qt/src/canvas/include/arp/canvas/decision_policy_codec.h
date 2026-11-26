#ifndef ARP_CANVAS_DECISION_POLICY_CODEC_H
#define ARP_CANVAS_DECISION_POLICY_CODEC_H

#include "arp/canvas/export.h"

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
    // 图形颜色（颜色决策）。编码里是「s=rrggbb」，只在设了时写出，旧的读法不认它也不出错。
    QColor strokeColor;
};

class ARP_CANVAS_EXPORT DecisionPolicyCodec {
public:
    static QString encodeRemark(const DecisionStateEffect &state0, const DecisionStateEffect &state1);
    static bool decodeRemark(const QString &remark, int state, DecisionStateEffect *out);
    /* 版本 2：「v2;0|…;1|…;2|…;3|…」，状态 0、1、2（不定）、3（品质无效）。states 必须是四项。 */
    static QString encodeRemarkV2(const QList<DecisionStateEffect> &states);
    /* 读取版本 1 或版本 2 的 REMARK，总是返回四项。版本 1 缺的状态按规则补齐：2 闪烁，3 灰色。 */
    static QList<DecisionStateEffect> decodeRemarkV2(const QString &remark);
    static QString sqlEscapeRemark(const QString &remark);
};

} // namespace canvas
} // namespace arp

#endif
