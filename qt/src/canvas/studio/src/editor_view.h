#ifndef ARP_CANVAS_EDITOR_VIEW_H
#define ARP_CANVAS_EDITOR_VIEW_H

#include "arp/canvas/studio_export.h"

#include <QByteArray>
#include <QGraphicsView>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QString>
#include <QWidget>

class QMimeData;

namespace arp {
namespace canvas {

class EditorScene;

/*
 * 画面编辑的视图：框选、Ctrl 加选、Ctrl+滚轮缩放、方向键移动 1 格（Shift 10 格，Ctrl 1 像素）、
 * Tab 依次切换、Esc 取消连线或取消选择、按住空格或中键拖动画布（用户 2026-11-17 要快捷键）。
 * 从导航树拖来的信号、设备、图元放下时发 dropped()，由编辑页决定生成图元还是关联到已有图元。
 */
class ARP_CANVAS_STUDIO_EXPORT EditorView : public QGraphicsView {
    Q_OBJECT
public:
    explicit EditorView(EditorScene *scene, QWidget *parent = nullptr);

    void zoomBy(qreal factor);
    void zoomTo(qreal scale);
    void fitToItems();
    qreal zoom() const;

signals:
    void dropped(const QString &mimeType, const QByteArray &data, const QPointF &scenePos,
                 const QString &targetElementId);
    void nudgeRequested(int cellsX, int cellsY);
    // Ctrl+方向键：不按网格，移动 1 个场景单位（像素）。
    void moveRequested(qreal dx, qreal dy);
    void zoomChanged(qreal zoom);
    void viewportMoved();

protected:
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    bool focusNextPrevChild(bool next) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dropEvent(QDropEvent *event) override;
    void scrollContentsBy(int dx, int dy) override;
    void resizeEvent(QResizeEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void frameOnce();
    void onRubberBandChanged(const QRect &band);
    QString acceptedMime(const QMimeData *mime) const;
    QString elementAt(const QPoint &viewPos) const;

    EditorScene *m_scene;
    bool m_framed;
    /* 上一次画的框选框（视口坐标），框变了或松开时连同它一起重画。 */
    QRect m_band;
    /* 拖动画布：按住空格时左键拖，或中键拖。 */
    bool m_spaceHeld;
    bool m_panning;
    QPoint m_panLast;
};

/* 标尺：按视图当前的缩放和滚动标出场景坐标。 */
class ARP_CANVAS_STUDIO_EXPORT RulerBar : public QWidget {
public:
    RulerBar(Qt::Orientation orientation, QGraphicsView *view, QWidget *parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Qt::Orientation m_orientation;
    QGraphicsView *m_view;
};

}  // namespace canvas
}  // namespace arp

#endif
