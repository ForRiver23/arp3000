#include "arp_canvas/wiring_canvas_view.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPainter>
#include <QWheelEvent>

namespace arp {
namespace canvas {

namespace {
const char kMimeKind[] = "application/x-arp-canvas-kind";
}

WiringCanvasView::WiringCanvasView(QWidget *parent) : QGraphicsView(parent), wiringScene_(0)
{
    setRenderHint(QPainter::Antialiasing, true);
    setDragMode(QGraphicsView::RubberBandDrag);
    setAcceptDrops(true);
}

void WiringCanvasView::setWiringScene(WiringScene *scene)
{
    wiringScene_ = scene;
    setScene(scene);
}

void WiringCanvasView::dragEnterEvent(QDragEnterEvent *event)
{
    if (event->mimeData()->hasFormat(kMimeKind)) {
        event->acceptProposedAction();
    }
}

void WiringCanvasView::dragMoveEvent(QDragMoveEvent *event)
{
    if (event->mimeData()->hasFormat(kMimeKind)) {
        event->acceptProposedAction();
    }
}

void WiringCanvasView::dropEvent(QDropEvent *event)
{
    if (wiringScene_ == 0 || !event->mimeData()->hasFormat(kMimeKind)) {
        return;
    }
    const QString kind = QString::fromUtf8(event->mimeData()->data(kMimeKind));
    const QPointF scenePos = mapToScene(event->pos());
    wiringScene_->addElementFromPalette(kind, scenePos);
    event->acceptProposedAction();
}

void WiringCanvasView::wheelEvent(QWheelEvent *event)
{
    if (event->angleDelta().y() > 0) {
        scale(1.1, 1.1);
    } else if (event->angleDelta().y() < 0) {
        scale(1.0 / 1.1, 1.0 / 1.1);
    }
    event->accept();
}

} // namespace canvas
} // namespace arp
