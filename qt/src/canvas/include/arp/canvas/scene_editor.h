#ifndef ARP_CANVAS_SCENE_EDITOR_H
#define ARP_CANVAS_SCENE_EDITOR_H

#include "arp/canvas/export.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/element_decision.h"
#include "arp/canvas/scene_edit.h"

#include <QObject>
#include <QSizeF>
#include <QStringList>

#include <functional>

class QUndoStack;

namespace arp {
namespace canvas {

/* 画布编辑器：所有修改都经过这里，每次修改入一条撤销记录。
 * 修改没有改动任何内容时（锁定的图元、重复的设置）不入栈，撤销栈保持原样。 */
class ARP_CANVAS_EXPORT SceneEditor : public QObject {
    Q_OBJECT

public:
    explicit SceneEditor(CanvasSceneData *data, QObject *parent = 0);

    CanvasSceneData *data() const;
    QUndoStack *undoStack() const;
    qreal gridStep() const;
    void setGridStep(qreal step);

    bool move(const QStringList &ids, qreal dx, qreal dy);
    /* 方向键每次 1 格，Shift 加方向键 10 格，由调用方给出格数。 */
    bool nudge(const QStringList &ids, int cellsX, int cellsY);
    bool rotate90(const QStringList &ids);
    bool flip(const QStringList &ids, bool horizontal);
    bool scale(const QString &id, const QSizeF &size);
    bool stretchBus(const QString &id, qreal length);
    bool setStyle(const QString &id, const ElementStyle &style);
    /* 返回新图元的 id，失败返回空串。 */
    QString addElement(const CanvasElement &element);
    bool deleteElements(const QStringList &ids);
    SceneClip copy(const QStringList &ids) const;
    /* 剪切：复制到 clip 后删除。 */
    bool cut(const QStringList &ids, SceneClip *clip);
    /* 粘贴：整体偏移一格。 */
    bool paste(const SceneClip &clip);

    bool align(const QStringList &ids, AlignMode mode);
    bool distribute(const QStringList &ids, bool horizontal);
    bool equalSize(const QStringList &ids, bool width);
    bool restack(const QStringList &ids, RestackMode mode);
    bool group(const QStringList &ids);
    bool ungroup(const QStringList &ids);
    bool setLocked(const QStringList &ids, bool locked);

    /* 返回新图层的 id，失败返回空串。 */
    QString addLayer(const QString &name);
    bool renameLayer(const QString &layerId, const QString &name);
    bool removeLayer(const QString &layerId);
    bool setLayerVisible(const QString &layerId, bool visible);
    bool setLayerLocked(const QString &layerId, bool locked);
    bool moveToLayer(const QStringList &ids, const QString &layerId);

    /* 通用修改：change 返回改动的数量，0 表示没有改动（不入栈）。图形样式、顶点、画面属性等由编辑页经它修改。 */
    bool edit(const QString &text, const std::function<int(CanvasSceneData &)> &change);
    /* 拖动已经直接改了 data（为了连线跟手），结束时把拖动前的状态和现在的状态作为一条命令入栈。 */
    void commitLiveEdit(const QString &text, const CanvasSceneData &before);
    /* 每次修改之后、入撤销栈之前对整幅画面做的整理，与修改同在一条撤销记录里（组态工具用它按接线
     * 识别电压等级）。tidy 返回改动的数量；没有修改时不调用。 */
    void setAfterEdit(const std::function<int(CanvasSceneData &)> &tidy);

    /* 拖放关联：先做类型检查，不合适则返回假并把原因写到 reason。 */
    bool bindPoint(const QString &elementId, const PointBinding &binding, QString *reason);
    bool clearBinding(const QString &elementId);
    bool setDecisionSignal(const QString &elementId, const ElementDecisionConfig &decision, const PointBinding &binding);

signals:
    /* 数据改动、撤销或重做后发出，画布据此重建图元。 */
    void changed();

private:
    bool runEdit(const QString &text, const std::function<int(CanvasSceneData &)> &edit);

    CanvasSceneData *m_data;
    QUndoStack *m_stack;
    qreal m_gridStep;
    std::function<int(CanvasSceneData &)> m_afterEdit;
};

} // namespace canvas
} // namespace arp

#endif
