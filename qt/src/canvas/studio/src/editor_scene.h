#ifndef ARP_CANVAS_EDITOR_SCENE_H
#define ARP_CANVAS_EDITOR_SCENE_H

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/wiring_scene.h"

#include <QList>
#include <QPointF>
#include <QRectF>
#include <QStringList>

class QGraphicsRectItem;

namespace arp {
namespace canvas {

class CanvasDocument;
class SceneEditor;
class ResizeHandle;

/*
 * 组态工具的画面编辑场景。图元的绘制沿用 WiringScene（黑底，docs/ui/studio-frame.md），
 * 在此之上：按 CanvasElement 的旋转、翻转、宽高摆图元；按图层显示、锁定；画基本图形（@shape:）；
 * 网格与吸附；选中一个图元时显示八个控制点缩放。所有修改经 SceneEditor 入撤销栈：
 * 拖动和连线过程中直接改数据（连线跟手），松开时把拖动前后的整份画面作为一条命令。
 */
class EditorScene : public WiringScene {
    Q_OBJECT
public:
    EditorScene(CanvasDocument *document, SceneEditor *editor, QObject *parent = nullptr);
    ~EditorScene() override;

    /* 从数据重建全部图元，保住选中（图元和连线）。 */
    void rebuild();
    void setEditable(bool editable);
    bool isEditable() const;

    QStringList selectedIds() const;
    /* 选中这些图元（和 wireIds 里的连线），其余取消选中。 */
    void selectIds(const QStringList &ids, const QStringList &wireIds = QStringList());
    /* Tab：按图元次序选下一个（backwards 为真时上一个）。 */
    void selectNext(bool backwards);

    void setGridVisible(bool visible);
    bool gridVisible() const;
    void setSnapEnabled(bool enabled);
    bool snapEnabled() const;
    qreal gridStep() const;
    QPointF snap(const QPointF &point) const;

    /* 图元在场景里的外框（含旋转）。不存在时返回空矩形。 */
    QRectF elementRect(const QString &id) const;
    /* 新图元放在哪一层：当前层不可编辑时退回第一个可编辑的层。 */
    /* 选中的连线（格式工具栏设线宽、线型、颜色用）。图元的选中仍走 selectedIds。 */
    QStringList selectedWireIds() const;
    void setCurrentLayer(const QString &layerId);
    QString currentLayer() const;

    /* 控制点拖动（由 ResizeHandle 调用）。 */
    void beginResize(int handle);
    void dragResize(const QPointF &scenePos);
    void endResize();

    /* scenePos 处最上面的图元，没有图元时为空。 */
    QString elementIdAt(const QPointF &scenePos) const;
    /* scenePos 处最上面的是名称标注时，返回它所属的图元；否则为空。 */
    QString nameLabelAt(const QPointF &scenePos) const;

signals:
    void selectionIdsChanged();
    void cursorMoved(const QPointF &scenePos);
    /* 左键双击图元：图元已选中，画面页据此弹出图元属性窗。 */
    void elementDoubleClicked(const QString &elementId);
    /* 左键双击画面空白处：画面页据此弹出画面属性窗。 */
    void backgroundDoubleClicked();
    /* 左键双击图元的名称标注：画面页据此弹出文字属性窗。 */
    void nameLabelDoubleClicked(const QString &elementId);
    /* 右键（不在端子上、不在连线中）：画面页弹出右键菜单。elementId 是点中的图元，空白处为空。 */
    void contextMenuRequested(const QPoint &screenPos, const QString &elementId);

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void contextMenuEvent(QGraphicsSceneContextMenuEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) override;
    void drawBackground(QPainter *painter, const QRectF &rect) override;

private slots:
    void onSelectionChanged();

private:
    void decorate();
    void updateHandles();
    void placeHandles();
    QRectF resizeTarget(const QPointF &scenePos) const;

    CanvasDocument *m_document;
    SceneEditor *m_editor;
    bool m_editable;
    bool m_grid;
    bool m_snap;
    QString m_currentLayer;
    bool m_dragging;
    CanvasSceneData m_before;
    QList<ResizeHandle *> m_handles;
    QString m_resizeId;
    int m_resizeHandle;
    QRectF m_resizeStart;
    QGraphicsRectItem *m_resizeBand;
    bool m_rebuilding;
};

}  // namespace canvas
}  // namespace arp

#endif
