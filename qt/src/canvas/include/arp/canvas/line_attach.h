#ifndef ARP_CANVAS_LINE_ATTACH_H
#define ARP_CANVAS_LINE_ATTACH_H

#include "arp/canvas/export.h"

#include <QPointF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace canvas {

class CanvasSceneData;
struct CanvasElement;

/*
 * 直线、折线吸附在图元端子上（用户 2026-11-19「工具栏创建的线条…像连线一样跟元件走」）：
 * 线的首、末端点拖到端子附近就吸上去，记下图元和端子号（CanvasElement 的 startElementId、
 * startPort、endElementId、endPort，画面内容第 21 版）；以后图元挪动、旋转、翻转、缩放，
 * 每次修改后 followLineAttachments 把吸附的端点挪回端子上。运行画面照存下来的顶点画，不用管吸附。
 */

/* 能吸附的图形：直线、折线。 */
ARP_CANVAS_EXPORT bool isAttachableLine(const CanvasElement &element);
/* 直线、折线顶点的画面坐标（按图形自己的位置、旋转、翻转）。 */
ARP_CANVAS_EXPORT QVector<QPointF> lineVertices(const CanvasElement &line);
/* 按画面坐标的顶点重写直线、折线：不旋转、不翻转，(x, y) 是顶点外框左上角，points 相对它。 */
ARP_CANVAS_EXPORT void setLineVertices(CanvasElement *line, const QVector<QPointF> &vertices);
/* 离 pos 不超过 radius 的最近端子（只看带端子的图元，跳过 exceptId）；找不到返回 false。 */
ARP_CANVAS_EXPORT bool nearestTerminal(const CanvasSceneData &data, const QPointF &pos, qreal radius,
                     const QString &exceptId, QString *elementId, int *port);
/* 吸附的端点挪到端子上；图元不在了或端子号不对的去掉这一端的吸附。skip 里的线不动（编辑时
 * 正被拖着的线）。返回改动了的线。 */
ARP_CANVAS_EXPORT QStringList followLineAttachments(CanvasSceneData &data,
                                  const QSet<QString> &skip = QSet<QString>());

}  // namespace canvas
}  // namespace arp

#endif
