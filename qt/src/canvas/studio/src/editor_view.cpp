#include "editor_view.h"

#include "arp/canvas/wiring_scene.h"
#include "arp/studio/drag_mime.h"
#include "editor_scene.h"

#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QRegion>
#include <QScrollBar>
#include <QStyle>
#include <QWheelEvent>

#include <cmath>

namespace arp {
namespace canvas {

namespace {

const qreal kMinZoom = 0.1;
const qreal kMaxZoom = 8.0;

}  // namespace

EditorView::EditorView(EditorScene *scene, QWidget *parent)
    : QGraphicsView(scene, parent),
      m_scene(scene),
      m_framed(false),
      m_spaceHeld(false),
      m_panning(false) {
    setObjectName(QStringLiteral("picture.view"));
    setRenderHint(QPainter::Antialiasing, true);
    setRenderHint(QPainter::TextAntialiasing, true);
    setDragMode(QGraphicsView::RubberBandDrag);
    setRubberBandSelectionMode(Qt::IntersectsItemShape);
    setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
    // 局部重画（Qt 缺省的 MinimalViewportUpdate）：大画面上拖动只重画变了的几块。小数缩放下重画区
    // 边上的残线由场景铺底解决（WiringScene::drawBackground），框选框的边由 onRubberBandChanged
    // 补画； 自检 canvas_repaint_* 逐像素比较局部重画与整幅重画。
    setViewportUpdateMode(QGraphicsView::MinimalViewportUpdate);
    setAcceptDrops(true);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    connect(
        this, &QGraphicsView::rubberBandChanged, this,
        [this](const QRect &band, const QPointF &, const QPointF &) { onRubberBandChanged(band); });
}

/* 框选框由 QGraphicsView 自己画，它按逻辑像素算重画区；系统缩放是小数时，框边落到重画区外面的
 * 那半个设备像素没有重画，框缩小或松开后留下一道残边。旧框和新框各向外扩两个像素再补画一次。 */
void EditorView::onRubberBandChanged(const QRect &band) {
    QRegion dirty;
    if (!m_band.isNull()) {
        dirty += m_band.adjusted(-2, -2, 2, 2);
    }
    if (!band.isNull()) {
        dirty += band.adjusted(-2, -2, 2, 2);
    }
    m_band = band;
    if (!dirty.isEmpty()) {
        viewport()->update(dirty);
    }
}

qreal EditorView::zoom() const {
    return transform().m11();
}

void EditorView::zoomTo(qreal scale) {
    m_framed = true;
    const qreal clamped = qBound(kMinZoom, scale, kMaxZoom);
    QTransform t;
    t.scale(clamped, clamped);
    setTransform(t);
    emit zoomChanged(clamped);
}

void EditorView::zoomBy(qreal factor) {
    m_framed = true;
    zoomTo(zoom() * factor);
}

/* 不用 fitInView：它按当前可视区算，滚动条一出一没可视区就变，又触发重新适合窗口，
 * 两者来回触发停不下来。这里按「两条滚动条都在」的可视区算比例，滚动条怎么变比例都一样。 */
void EditorView::fitToItems() {
    QRectF box = scene()->itemsBoundingRect();
    if (box.isEmpty()) {
        box = QRectF(0.0, 0.0, 1600.0, 900.0);
    }
    box.adjust(-20.0, -20.0, 20.0, 20.0);
    const int bar = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this);
    const QSize area = maximumViewportSize() - QSize(bar, bar);
    if (area.width() <= 0 || area.height() <= 0) {
        return;
    }
    const qreal scale = qBound(kMinZoom, qMin(area.width() / box.width(), area.height() / box.height()),
                               kMaxZoom);
    if (!qFuzzyCompare(scale, zoom())) {
        setTransform(QTransform::fromScale(scale, scale));
    }
    centerOn(box.center());
    emit zoomChanged(zoom());
}

void EditorView::wheelEvent(QWheelEvent *event) {
    if (event->modifiers() & Qt::ControlModifier) {
        zoomBy(event->angleDelta().y() > 0 ? 1.15 : 1.0 / 1.15);
        event->accept();
        return;
    }
    QGraphicsView::wheelEvent(event);
}

bool EditorView::focusNextPrevChild(bool next) {
    Q_UNUSED(next);
    return false;
}

void EditorView::keyPressEvent(QKeyEvent *event) {
    const int cells = (event->modifiers() & Qt::ShiftModifier) ? 10 : 1;
    const bool fine = (event->modifiers() & Qt::ControlModifier) != 0;
    switch (event->key()) {
    case Qt::Key_Left:
    case Qt::Key_Right:
    case Qt::Key_Up:
    case Qt::Key_Down: {
        const int sx = event->key() == Qt::Key_Left ? -1 : (event->key() == Qt::Key_Right ? 1 : 0);
        const int sy = event->key() == Qt::Key_Up ? -1 : (event->key() == Qt::Key_Down ? 1 : 0);
        if (fine) {
            emit moveRequested(sx, sy);
        } else {
            emit nudgeRequested(sx * cells, sy * cells);
        }
        return;
    }
    case Qt::Key_Escape:
        // 先取消正在拉的连线，没有连线时取消选择。
        if (m_scene->wiringInProgress()) {
            m_scene->cancelWire();
        } else {
            m_scene->clearSelection();
        }
        return;
    case Qt::Key_Space:
        if (!event->isAutoRepeat()) {
            m_spaceHeld = true;
            viewport()->setCursor(Qt::OpenHandCursor);
        }
        return;
    case Qt::Key_Tab:
        m_scene->selectNext(false);
        return;
    case Qt::Key_Backtab:
        m_scene->selectNext(true);
        return;
    default:
        break;
    }
    QGraphicsView::keyPressEvent(event);
}

void EditorView::keyReleaseEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        m_spaceHeld = false;
        if (!m_panning) {
            viewport()->unsetCursor();
        }
        return;
    }
    QGraphicsView::keyReleaseEvent(event);
}

void EditorView::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && m_spaceHeld)) {
        m_panning = true;
        m_panLast = event->pos();
        viewport()->setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

void EditorView::mouseMoveEvent(QMouseEvent *event) {
    if (m_panning) {
        const QPoint delta = event->pos() - m_panLast;
        m_panLast = event->pos();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        event->accept();
        return;
    }
    QGraphicsView::mouseMoveEvent(event);
}

void EditorView::mouseReleaseEvent(QMouseEvent *event) {
    if (m_panning && (event->button() == Qt::MiddleButton || event->button() == Qt::LeftButton)) {
        m_panning = false;
        if (m_spaceHeld) {
            viewport()->setCursor(Qt::OpenHandCursor);
        } else {
            viewport()->unsetCursor();
        }
        event->accept();
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}

/* 失去焦点时松开空格的键盘事件收不到：拖动画布的状态一起清掉，免得光标一直是手形。 */
void EditorView::focusOutEvent(QFocusEvent *event) {
    m_spaceHeld = false;
    m_panning = false;
    viewport()->unsetCursor();
    QGraphicsView::focusOutEvent(event);
}

QString EditorView::acceptedMime(const QMimeData *mime) const {
    const char *types[] = {arp::studio::kSignalMimeType, arp::studio::kEquipMimeType,
                           arp::studio::kSymbolMimeType, arp::studio::kTemplateMimeType};
    for (size_t i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        if (mime->hasFormat(QLatin1String(types[i]))) {
            return QLatin1String(types[i]);
        }
    }
    return QString();
}

QString EditorView::elementAt(const QPoint &viewPos) const {
    const QList<QGraphicsItem *> hits = items(viewPos);
    for (int i = 0; i < hits.size(); ++i) {
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(hits.at(i))) {
            return node->elementId();
        }
    }
    const QPointF scenePos = mapToScene(viewPos);
    const QList<CanvasElement> &elements = m_scene->document()->sceneData().elements();
    for (int i = elements.size() - 1; i >= 0; --i) {
        if (m_scene->elementRect(elements.at(i).id).contains(scenePos)) {
            return elements.at(i).id;
        }
    }
    return QString();
}

void EditorView::dragEnterEvent(QDragEnterEvent *event) {
    if (m_scene->isEditable() && !acceptedMime(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void EditorView::dragMoveEvent(QDragMoveEvent *event) {
    if (m_scene->isEditable() && !acceptedMime(event->mimeData()).isEmpty()) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void EditorView::dropEvent(QDropEvent *event) {
    const QString type = acceptedMime(event->mimeData());
    if (!m_scene->isEditable() || type.isEmpty()) {
        event->ignore();
        return;
    }
    event->acceptProposedAction();
    emit dropped(type, event->mimeData()->data(type), mapToScene(event->pos()), elementAt(event->pos()));
}

void EditorView::resizeEvent(QResizeEvent *event) {
    QGraphicsView::resizeEvent(event);
    frameOnce();
}

void EditorView::showEvent(QShowEvent *event) {
    QGraphicsView::showEvent(event);
    frameOnce();
}

void EditorView::frameOnce() {
    /* 用户自己缩放之前，视图尺寸一变就重新适合窗口（停靠窗摆好前尺寸会变几次）。 */
    if (!m_framed && isVisible() && viewport()->width() > 100 && viewport()->height() > 100) {
        fitToItems();
    }
}

void EditorView::scrollContentsBy(int dx, int dy) {
    QGraphicsView::scrollContentsBy(dx, dy);
    emit viewportMoved();
}

RulerBar::RulerBar(Qt::Orientation orientation, QGraphicsView *view, QWidget *parent)
    : QWidget(parent), m_orientation(orientation), m_view(view) {
    setAutoFillBackground(true);
    setSizePolicy(orientation == Qt::Horizontal ? QSizePolicy::Expanding : QSizePolicy::Fixed,
                  orientation == Qt::Horizontal ? QSizePolicy::Fixed : QSizePolicy::Expanding);
}

QSize RulerBar::sizeHint() const {
    const int thickness = fontMetrics().height() + 4;
    return m_orientation == Qt::Horizontal ? QSize(100, thickness) : QSize(thickness, 100);
}

void RulerBar::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setPen(palette().color(QPalette::WindowText));
    const qreal zoom = m_view->transform().m11();
    if (zoom <= 0.0) {
        return;
    }
    /* 刻度间距取 10 的整数次方乘 1、2、5，使屏幕上的间距不小于 50 像素。 */
    const qreal minor = 50.0 / zoom;
    qreal step = std::pow(10.0, std::floor(std::log10(minor)));
    if (step * 2.0 >= minor) {
        step *= 2.0;
    } else if (step * 5.0 >= minor) {
        step *= 5.0;
    } else {
        step *= 10.0;
    }
    const bool horizontal = m_orientation == Qt::Horizontal;
    const int length = horizontal ? width() : height();
    const int offset = horizontal ? m_view->viewport()->x() : m_view->viewport()->y();
    const QPointF origin = m_view->mapToScene(QPoint(0, 0));
    const QPointF far = m_view->mapToScene(m_view->viewport()->rect().bottomRight());
    const qreal from = horizontal ? origin.x() : origin.y();
    const qreal to = horizontal ? far.x() : far.y();
    const int thickness = horizontal ? height() : width();
    for (qreal value = std::floor(from / step) * step; value <= to; value += step) {
        const QPoint view = m_view->mapFromScene(horizontal ? QPointF(value, 0.0) : QPointF(0.0, value));
        const int at = (horizontal ? view.x() : view.y()) + offset;
        if (at < 0 || at > length) {
            continue;
        }
        if (horizontal) {
            painter.drawLine(at, thickness - 6, at, thickness);
            painter.drawText(at + 2, thickness - 6, QString::number(value, 'f', 0));
        } else {
            painter.drawLine(thickness - 6, at, thickness, at);
            painter.save();
            painter.translate(thickness - 6, at - 2);
            painter.rotate(-90);
            painter.drawText(0, 0, QString::number(value, 'f', 0));
            painter.restore();
        }
    }
}

}  // namespace canvas
}  // namespace arp
