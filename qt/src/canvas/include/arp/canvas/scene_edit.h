#ifndef ARP_CANVAS_SCENE_EDIT_H
#define ARP_CANVAS_SCENE_EDIT_H

#include "arp/canvas/export.h"

#include "arp/canvas/canvas_scene_data.h"

#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QStringList>

namespace arp {
namespace canvas {

/* 网格缺省间距（场景单位）。画面属性里改了网格时，由编辑器的 gridStep 覆盖。 */
const qreal kDefaultGridStep = 10.0;
/* 图元既没有宽高、也不是母线时用的缺省尺寸。 */
const qreal kDefaultElementSize = 40.0;

enum class AlignMode { Left, Right, Top, Bottom, HorizontalCenter, VerticalCenter };
enum class RestackMode { ToFront, ToBack, Up, Down };

/* 图元的外框语义：(x, y) 为未旋转时外框的左上角；宽取 width，其次母线 length，最后缺省值；
 * 旋转 90 度或 270 度时宽高互换。 */
ARP_CANVAS_EXPORT QSizeF elementSize(const CanvasElement &element);
ARP_CANVAS_EXPORT QPointF snapToGrid(const QPointF &point, qreal step);

/* 图元可编辑：图元未锁，且所在图层未锁。 */
ARP_CANVAS_EXPORT bool isEditable(const CanvasSceneData &data, const CanvasElement &element);

/* 以下修改函数只动 ids 中存在且可编辑的图元。返回实际改动的数量（或 bool 表示是否改动）。 */
ARP_CANVAS_EXPORT int moveElements(CanvasSceneData &data, const QStringList &ids, qreal dx, qreal dy);
ARP_CANVAS_EXPORT int rotateElements90(CanvasSceneData &data, const QStringList &ids);
ARP_CANVAS_EXPORT int flipElements(CanvasSceneData &data, const QStringList &ids, bool horizontal);
ARP_CANVAS_EXPORT bool scaleElement(CanvasSceneData &data, const QString &id, const QSizeF &size);
ARP_CANVAS_EXPORT bool stretchBusElement(CanvasSceneData &data, const QString &id, qreal length);

/* 样式：只含模型里已有的显示属性（标签、电压等级、低压侧电压、手车）。线色、线型等字段加入模型后再扩。 */
struct ElementStyle {
    QString label;
    double voltageKv = 0.0;
    double lowVoltageKv = 0.0;
    bool handcart = false;
};
ARP_CANVAS_EXPORT bool setElementStyle(CanvasSceneData &data, const QString &id, const ElementStyle &style);

ARP_CANVAS_EXPORT int alignElements(CanvasSceneData &data, const QStringList &ids, AlignMode mode);
ARP_CANVAS_EXPORT int distributeElements(CanvasSceneData &data, const QStringList &ids, bool horizontal);
ARP_CANVAS_EXPORT int equalSizeElements(CanvasSceneData &data, const QStringList &ids, bool width);
ARP_CANVAS_EXPORT int restackElements(CanvasSceneData &data, const QStringList &ids, RestackMode mode);
ARP_CANVAS_EXPORT int groupElements(CanvasSceneData &data, const QStringList &ids, const QString &groupId);
/* 取消组合：清掉所选图元所在组的全部成员的组号。 */
ARP_CANVAS_EXPORT int ungroupElements(CanvasSceneData &data, const QStringList &ids);
ARP_CANVAS_EXPORT int setElementsLocked(CanvasSceneData &data, const QStringList &ids, bool locked);
/* 删除可编辑的图元，同时删去它们的连线和绑点。 */
ARP_CANVAS_EXPORT int removeElements(CanvasSceneData &data, const QStringList &ids);
/* 加入图元。id 为空时生成新 id；layerId 不存在时放入第一层。返回图元 id，失败返回空串。 */
ARP_CANVAS_EXPORT QString insertElement(CanvasSceneData &data, const CanvasElement &element);

/* 图层。图层 id 在编辑器内唯一；删除图层时其上的图元和连线并入第一层，最后一层不能删。 */
ARP_CANVAS_EXPORT QString insertLayer(CanvasSceneData &data, const QString &name);
ARP_CANVAS_EXPORT bool renameLayerById(CanvasSceneData &data, const QString &layerId, const QString &name);
ARP_CANVAS_EXPORT bool removeLayerById(CanvasSceneData &data, const QString &layerId);
ARP_CANVAS_EXPORT bool setLayerVisibility(CanvasSceneData &data, const QString &layerId, bool visible);
ARP_CANVAS_EXPORT bool setLayerLock(CanvasSceneData &data, const QString &layerId, bool locked);
ARP_CANVAS_EXPORT int moveElementsToLayer(CanvasSceneData &data, const QStringList &ids, const QString &layerId);

/* 新 id：按前缀取现有最大序号加一。 */
ARP_CANVAS_EXPORT QString freshElementId(const CanvasSceneData &data);
ARP_CANVAS_EXPORT QString freshGroupId(const CanvasSceneData &data);

/* 剪贴板：自带图元、连线和绑点，可以粘贴到另一个画面，绑点随之带过去。 */
struct SceneClip {
    QList<CanvasElement> elements;
    QList<CanvasWire> wires;
    QList<PointBinding> bindings;
};

ARP_CANVAS_EXPORT SceneClip copyElements(const CanvasSceneData &data, const QStringList &ids);
/* 粘贴：图元、连线、组都换新 id，连线端点和绑点跟着改；图元整体偏移 (dx, dy)。返回新图元 id。 */
ARP_CANVAS_EXPORT QStringList pasteClip(CanvasSceneData &data, const SceneClip &clip, qreal dx, qreal dy);

/* 查找：名称按标签或绑定点名称包含匹配（不区分大小写）；按点查找返回绑了该点的图元。 */
ARP_CANVAS_EXPORT QStringList findElementsByName(const CanvasSceneData &data, const QString &text);
ARP_CANVAS_EXPORT QStringList findElementsByPoint(const CanvasSceneData &data, PointTableKind kind, qint64 signalId);

} // namespace canvas
} // namespace arp

#endif
