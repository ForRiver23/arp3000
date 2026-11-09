#include "arp_canvas/wiring_canvas_view.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QWheelEvent>

namespace arp {
namespace canvas {

namespace {
const char kMimeKind[] = "application/x-arp-canvas-kind";
}

WiringCanvasView::WiringCanvasView(QWidget *parent)
    : QGraphicsView(parent), wiringScene_(0), framed_(false)
{
    setRenderHint(QPainter::Antialiasing, true);
    setDragMode(QGraphicsView::RubberBandDrag);
    setAcceptDrops(true);
    viewport()->setAcceptDrops(true);
    setAlignment(Qt::AlignLeft | Qt::AlignTop);
    setFrameShape(QFrame::NoFrame);
    setTransformationAnchor(QGraphicsView::AnchorViewCenter);
    setResizeAnchor(QGraphicsView::NoAnchor);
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

void WiringCanvasView::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    fitCanvasToView();
}

void WiringCanvasView::showEvent(QShowEvent *event)
{
    QGraphicsView::showEvent(event);
    fitCanvasToView();
}

void WiringCanvasView::fitCanvasToView()
{
    if (wiringScene_ == 0 || viewport() == 0 || viewport()->width() < 2 || viewport()->height() < 2) {
        return;
    }
    if (!framed_) {
        resetTransform();
        framed_ = true;
    }
    const QRectF items = wiringScene_->itemsBoundingRect();
    const bool hasItems = items.isValid() && items.width() > 0.0 && items.height() > 0.0;
    const qreal margin = 12.0;
    const bool identity = qAbs(transform().m11() - 1.0) < 0.01 && qAbs(transform().m22() - 1.0) < 0.01;
    qreal left = 0.0;
    qreal top = 0.0;
    if (!identity && wiringScene_->sceneRect().isValid()) {
        left = wiringScene_->sceneRect().left();
        top = wiringScene_->sceneRect().top();
    } else if (hasItems) {
        left = items.left() - margin;
        top = items.top() - margin;
    }
    const qreal scaleX = qAbs(transform().m11()) < 0.01 ? 1.0 : qAbs(transform().m11());
    const qreal scaleY = qAbs(transform().m22()) < 0.01 ? 1.0 : qAbs(transform().m22());
    qreal width = viewport()->width() / scaleX;
    qreal height = viewport()->height() / scaleY;
    if (hasItems) {
        width = qMax(width, items.right() + margin - left);
        height = qMax(height, items.bottom() + margin - top);
    }
    wiringScene_->setSceneRect(left, top, width, height);
    if (identity) {
        if (horizontalScrollBar() != 0) {
            horizontalScrollBar()->setValue(horizontalScrollBar()->minimum());
        }
        if (verticalScrollBar() != 0) {
            verticalScrollBar()->setValue(verticalScrollBar()->minimum());
        }
    }
}

} // namespace canvas
} // namespace arp
