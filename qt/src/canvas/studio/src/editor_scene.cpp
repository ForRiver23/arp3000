#include "editor_scene.h"

#include "arp/canvas/document.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/line_attach.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/scene_edit.h"
#include "arp/canvas/scene_editor.h"
#include "arp/canvas/shape_item.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/symbol_colors.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsEllipseItem>
#include <QGraphicsRectItem>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QHash>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QSet>
#include <QStyleOptionGraphicsItem>
#include <QTimer>
#include <QTransform>

#include <cmath>

namespace arp {
namespace canvas {

namespace {

const qreal kHandleSize = 8.0;
const qreal kMinSize = 4.0;
const qreal kLayerZSpan = 100000.0;
// 端点离端子不超过这么远（场景单位）就吸上去。
const qreal kAttachRadius = 10.0;

QString trScene(const char *text) {
    return QCoreApplication::translate("arp::canvas::EditorScene", text);
}

}  // namespace

/* 缩放控制点：八个，大小不随缩放变化。 */
class ResizeHandle : public QGraphicsRectItem {
public:
    ResizeHandle(EditorScene *scene, int index)
        : QGraphicsRectItem(-kHandleSize / 2.0, -kHandleSize / 2.0, kHandleSize, kHandleSize),
          m_scene(scene),
          m_index(index) {
        setFlag(ItemIgnoresTransformations, true);
        setBrush(QColor(255, 255, 255));
        setPen(QPen(arp::ui::Palette::highlight(), 1.0));
        setZValue(kLayerZSpan * 100.0);
        const Qt::CursorShape cursors[] = {Qt::SizeFDiagCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor,
                                           Qt::SizeHorCursor,   Qt::SizeFDiagCursor, Qt::SizeVerCursor,
                                           Qt::SizeBDiagCursor, Qt::SizeHorCursor};
        setCursor(cursors[index]);
    }

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override {
        m_scene->beginResize(m_index);
        event->accept();
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override { m_scene->dragResize(event->scenePos()); }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override {
        Q_UNUSED(event);
        m_scene->endResize();
    }

private:
    EditorScene *m_scene;
    int m_index;
};

/* 直线、折线的端点：圆点，大小不随缩放变化；拖到图元端子附近就吸上去。 */
class EndpointHandle : public QGraphicsEllipseItem {
public:
    EndpointHandle(EditorScene *scene, int end)
        : QGraphicsEllipseItem(-kHandleSize / 2.0 - 1.0, -kHandleSize / 2.0 - 1.0,
                               kHandleSize + 2.0, kHandleSize + 2.0),
          m_scene(scene),
          m_end(end) {
        setFlag(ItemIgnoresTransformations, true);
        setBrush(arp::ui::Palette::highlight());
        setPen(QPen(QColor(255, 255, 255), 1.0));
        setZValue(kLayerZSpan * 100.0 + 1.0);
        setCursor(Qt::CrossCursor);
    }

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override {
        m_scene->beginEndpointDrag(m_end);
        event->accept();
    }
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override {
        m_scene->dragEndpoint(event->scenePos());
    }
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override {
        Q_UNUSED(event);
        m_scene->endEndpointDrag();
    }

private:
    EditorScene *m_scene;
    int m_end;
};

EditorScene::EditorScene(Document *document, SceneEditor *editor, QObject *parent)
    : WiringScene(parent),
      m_document(document),
      m_editor(editor),
      m_editable(false),
      m_grid(true),
      m_snap(true),
      m_dragging(false),
      m_resizeHandle(-1),
      m_resizeBand(nullptr),
      m_endpointEnd(-1),
      m_followPending(false),
      m_rebuilding(false) {
    setEditShapes(true);
    m_grid = document->sceneData().props().gridVisible;
    m_snap = document->sceneData().props().snapToGrid;
    setDarkCanvas(true);
    setDocument(document);
    connect(this, &QGraphicsScene::selectionChanged, this, &EditorScene::onSelectionChanged);
    // 拖动中图元每动一步都会改数据；控制点不是图元的子项，要跟着挪，否则留在原处像拖影。
    connect(this, &WiringScene::sceneMutated, this, [this]() {
        if (m_dragging) {
            placeHandles();
            // 一次拖动里每个图元每动一步都会来一次，合成一次再让吸附的线跟上。
            if (!m_followPending) {
                m_followPending = true;
                QTimer::singleShot(0, this, [this]() { followAttachedLines(); });
            }
        }
    });
    decorate();
}

/* QGraphicsScene 的析构逐个删图元，删到选中的图元会发 selectionChanged；那时本场景已经拆到
 * QGraphicsScene 一层（控制点表已销毁），连接要到 QObject 一层才自动断开。先断开自己连自己的槽。 */
EditorScene::~EditorScene() { disconnect(this, nullptr, this, nullptr); }

void EditorScene::rebuild() {
    // 连线的选中也留着：格式工具栏改完线宽接着改线型，对象还在（用户 2026-11-19「线条没有实际应用」）。
    const QStringList selected = selectedIds();
    const QStringList wires = selectedWireIds();
    m_rebuilding = true;
    m_handles.clear();
    m_endHandles.clear();
    m_resizeBand = nullptr;

    const QList<QGraphicsView *> viewList = views();
    QList<bool> viewUpdates;
    viewUpdates.reserve(viewList.size());
    for (int i = 0; i < viewList.size(); ++i) {
        viewUpdates.append(viewList.at(i)->updatesEnabled());
        viewList.at(i)->setUpdatesEnabled(false);
    }
    const ItemIndexMethod prevIndex = itemIndexMethod();
    setItemIndexMethod(QGraphicsScene::NoIndex);
    const bool prevBlocked = blockSignals(true);

    rebuildItems();
    decorate();

    blockSignals(prevBlocked);
    setItemIndexMethod(prevIndex);
    m_rebuilding = false;
    selectIds(selected, wires);
    for (int i = 0; i < viewList.size(); ++i) {
        viewList.at(i)->setUpdatesEnabled(viewUpdates.at(i));
        if (viewUpdates.at(i)) {
            viewList.at(i)->viewport()->update();
        }
    }
}

void EditorScene::decorate() {
    const SceneData &data = m_document->sceneData();
    QHash<QString, const Layer *> layers;
    layers.reserve(data.layers().size());
    for (int i = 0; i < data.layers().size(); ++i) {
        layers.insert(data.layers().at(i).id, &data.layers().at(i));
    }
    const QList<Element> &elements = data.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const Element &element = elements.at(i);
        QGraphicsItem *shown = findNode(element.id);
        if (shown == nullptr) {
            shown = shapeItem(element.id);
        }
        if (shown == nullptr) {
            continue;
        }
        const Layer *layer = layers.value(element.layerId, nullptr);
        const bool visible = layer == nullptr || layer->visible;
        const bool movable = m_editable && !element.locked && (layer == nullptr || !layer->locked);
        const qreal z = (layer == nullptr ? 0 : layer->zOrder) * kLayerZSpan + i;
        if (shown->isVisible() != visible) {
            shown->setVisible(visible);
        }
        shown->setZValue(z);
        if (((shown->flags() & QGraphicsItem::ItemIsMovable) != 0) != movable) {
            shown->setFlag(QGraphicsItem::ItemIsMovable, movable);
        }
        if (((shown->flags() & QGraphicsItem::ItemIsSelectable) != 0) != visible) {
            shown->setFlag(QGraphicsItem::ItemIsSelectable, visible);
        }
    }
    refreshWires();
    /* 场景范围跟着图元走，再留一圈空白放新图元；画面属性给了尺寸时至少包住画面。 */
    QRectF box = itemsBoundingRect();
    const PictureProps &props = data.props();
    if (props.width > 0.0 && props.height > 0.0) {
        box = box.united(QRectF(0.0, 0.0, props.width, props.height));
    }
    if (box.isEmpty()) {
        box = QRectF(0.0, 0.0, 1600.0, 900.0);
    }
    setSceneRect(box.adjusted(-400.0, -400.0, 400.0, 400.0));
}

void EditorScene::setEditable(bool editable) {
    m_editable = editable;
    rebuild();
}

bool EditorScene::isEditable() const {
    return m_editable;
}

QStringList EditorScene::selectedIds() const {
    QStringList ids;
    const QList<QGraphicsItem *> selected = selectedItems();
    ids.reserve(selected.size());
    for (int i = 0; i < selected.size(); ++i) {
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(selected.at(i))) {
            ids.append(node->elementId());
        } else if (ShapeItem *shape = dynamic_cast<ShapeItem *>(selected.at(i))) {
            ids.append(shape->elementId());
        }
    }
    return ids;
}

bool EditorScene::hasSelectedElements() const {
    const QList<QGraphicsItem *> selected = selectedItems();
    for (int i = 0; i < selected.size(); ++i) {
        if (dynamic_cast<NodeGraphicsItem *>(selected.at(i)) != nullptr ||
            dynamic_cast<ShapeItem *>(selected.at(i)) != nullptr) {
            return true;
        }
    }
    return false;
}

int EditorScene::selectedElementCount() const {
    int count = 0;
    const QList<QGraphicsItem *> selected = selectedItems();
    for (int i = 0; i < selected.size(); ++i) {
        if (dynamic_cast<NodeGraphicsItem *>(selected.at(i)) != nullptr ||
            dynamic_cast<ShapeItem *>(selected.at(i)) != nullptr) {
            ++count;
        }
    }
    return count;
}

QString EditorScene::firstSelectedId() const {
    const QList<QGraphicsItem *> selected = selectedItems();
    for (int i = 0; i < selected.size(); ++i) {
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(selected.at(i))) {
            return node->elementId();
        }
        if (ShapeItem *shape = dynamic_cast<ShapeItem *>(selected.at(i))) {
            return shape->elementId();
        }
    }
    return QString();
}

QStringList EditorScene::selectedWireIds() const {
    QStringList ids;
    const QList<QGraphicsItem *> selected = selectedItems();
    for (int i = 0; i < selected.size(); ++i) {
        const QString id = WiringScene::wireIdOf(selected.at(i));
        if (!id.isEmpty()) {
            ids.append(id);
        }
    }
    return ids;
}

void EditorScene::selectIds(const QStringList &ids, const QStringList &wireIds) {
    const bool blocked = blockSignals(true);
    clearSelection();
    for (int i = 0; i < ids.size(); ++i) {
        QGraphicsItem *item = findNode(ids.at(i));
        if (item == nullptr) {
            item = shapeItem(ids.at(i));
        }
        if (item != nullptr && (item->flags() & QGraphicsItem::ItemIsSelectable)) {
            item->setSelected(true);
        }
    }
    for (int i = 0; i < wireIds.size(); ++i) {
        QGraphicsItem *wire = findWireItem(wireIds.at(i));
        if (wire != nullptr && (wire->flags() & QGraphicsItem::ItemIsSelectable)) {
            wire->setSelected(true);
        }
    }
    blockSignals(blocked);
    onSelectionChanged();
}

void EditorScene::selectNext(bool backwards) {
    const QList<Element> &elements = m_document->sceneData().elements();
    if (elements.isEmpty()) {
        return;
    }
    const QStringList selected = selectedIds();
    int index = -1;
    for (int i = 0; i < elements.size(); ++i) {
        if (!selected.isEmpty() && elements.at(i).id == selected.last()) {
            index = i;
        }
    }
    const int count = elements.size();
    index = backwards ? (index <= 0 ? count - 1 : index - 1) : (index + 1) % count;
    selectIds(QStringList() << elements.at(index).id);
}

void EditorScene::setGridVisible(bool visible) {
    m_grid = visible;
    update();
}

bool EditorScene::gridVisible() const {
    return m_grid;
}

void EditorScene::setSnapEnabled(bool enabled) {
    m_snap = enabled;
}

bool EditorScene::snapEnabled() const {
    return m_snap;
}

qreal EditorScene::gridStep() const {
    return m_editor->gridStep();
}

QPointF EditorScene::snap(const QPointF &point) const {
    return m_snap ? snapToGrid(point, gridStep()) : point;
}

QRectF EditorScene::elementRect(const QString &id) const {
    if (NodeGraphicsItem *node = findNode(id)) {
        return node->mapRectToScene(node->symbolRect());
    }
    if (ShapeItem *shape = shapeItem(id)) {
        return shape->mapRectToScene(shape->body());
    }
    return QRectF();
}

void EditorScene::setCurrentLayer(const QString &layerId) {
    m_currentLayer = layerId;
}

QString EditorScene::currentLayer() const {
    const QList<Layer> &layers = m_document->sceneData().layers();
    for (int i = 0; i < layers.size(); ++i) {
        if (layers.at(i).id == m_currentLayer && !layers.at(i).locked) {
            return m_currentLayer;
        }
    }
    for (int i = 0; i < layers.size(); ++i) {
        if (!layers.at(i).locked) {
            return layers.at(i).id;
        }
    }
    return layers.isEmpty() ? QString() : layers.first().id;
}

void EditorScene::onSelectionChanged() {
    if (m_rebuilding) {
        return;
    }
    updateHandles();
    emit selectionIdsChanged();
}

void EditorScene::updateHandles() {
    for (int i = 0; i < m_handles.size(); ++i) {
        removeItem(m_handles.at(i));
        delete m_handles.at(i);
    }
    m_handles.clear();
    for (int i = 0; i < m_endHandles.size(); ++i) {
        removeItem(m_endHandles.at(i));
        delete m_endHandles.at(i);
    }
    m_endHandles.clear();
    const QStringList ids = selectedIds();
    if (!m_editable || ids.size() != 1) {
        return;
    }
    const Element *element = m_document->sceneData().findElement(ids.first());
    if (element == nullptr || !arp::canvas::isEditable(m_document->sceneData(), *element)) {
        return;
    }
    // 直线只拖两个端点；折线另有八个控制点整体缩放。
    if (shapeKindOf(*element) != QLatin1String("line")) {
        for (int i = 0; i < 8; ++i) {
            ResizeHandle *handle = new ResizeHandle(this, i);
            addItem(handle);
            m_handles.append(handle);
        }
    }
    if (isAttachableLine(*element)) {
        for (int end = 0; end < 2; ++end) {
            EndpointHandle *handle = new EndpointHandle(this, end);
            addItem(handle);
            m_endHandles.append(handle);
        }
    }
    placeHandles();
}

void EditorScene::placeHandles() {
    const QStringList ids = selectedIds();
    if (ids.size() != 1) {
        return;
    }
    if (m_endHandles.size() == 2) {
        const Element *line = m_document->sceneData().findElement(ids.first());
        const QVector<QPointF> vertices =
            line == nullptr ? QVector<QPointF>() : lineVertices(*line);
        if (vertices.size() >= 2) {
            m_endHandles.at(0)->setPos(vertices.first());
            m_endHandles.at(1)->setPos(vertices.last());
        }
    }
    if (m_handles.size() != 8) {
        return;
    }
    const QRectF r = elementRect(ids.first());
    const QPointF points[] = {r.topLeft(),     QPointF(r.center().x(), r.top()), r.topRight(),
                              QPointF(r.right(), r.center().y()), r.bottomRight(),
                              QPointF(r.center().x(), r.bottom()), r.bottomLeft(),
                              QPointF(r.left(), r.center().y())};
    for (int i = 0; i < 8; ++i) {
        m_handles.at(i)->setPos(points[i]);
    }
}

void EditorScene::beginResize(int handle) {
    const QStringList ids = selectedIds();
    if (ids.size() != 1) {
        return;
    }
    m_resizeId = ids.first();
    m_resizeHandle = handle;
    m_resizeStart = elementRect(m_resizeId);
    m_resizeBand = addRect(m_resizeStart, QPen(arp::ui::Palette::highlight().lighter(150), 1.0, Qt::DashLine));
    m_resizeBand->setZValue(kLayerZSpan * 99.0);
}

QRectF EditorScene::resizeTarget(const QPointF &scenePos) const {
    QRectF r = m_resizeStart;
    const QPointF p = snap(scenePos);
    switch (m_resizeHandle) {
    case 0: r.setTopLeft(p); break;
    case 1: r.setTop(p.y()); break;
    case 2: r.setTopRight(p); break;
    case 3: r.setRight(p.x()); break;
    case 4: r.setBottomRight(p); break;
    case 5: r.setBottom(p.y()); break;
    case 6: r.setBottomLeft(p); break;
    case 7: r.setLeft(p.x()); break;
    default: break;
    }
    r = r.normalized();
    if (r.width() < kMinSize) {
        r.setWidth(kMinSize);
    }
    /* 直线的高度可以是 0；本来有高度的图元不缩到看不见。 */
    if (r.height() < kMinSize && m_resizeStart.height() >= kMinSize) {
        r.setHeight(kMinSize);
    }
    return r;
}

void EditorScene::dragResize(const QPointF &scenePos) {
    if (m_resizeBand != nullptr) {
        m_resizeBand->setRect(resizeTarget(scenePos));
    }
}

void EditorScene::endResize() {
    if (m_resizeBand == nullptr) {
        return;
    }
    const QRectF target = m_resizeBand->rect();
    removeItem(m_resizeBand);
    delete m_resizeBand;
    m_resizeBand = nullptr;
    const QString id = m_resizeId;
    const QRectF start = m_resizeStart;
    QSizeF base;
    if (NodeGraphicsItem *node = findNode(id)) {
        base = node->symbolRect().size();
    }
    m_editor->edit(trScene("缩放"), [id, target, start, base](SceneData &d) -> int {
        Element *e = d.findElement(id);
        if (e == nullptr || target == start) {
            return 0;
        }
        const bool turned = (e->rotation / 90) % 2 != 0;
        const qreal w = turned ? target.height() : target.width();
        const qreal h = turned ? target.width() : target.height();
        const QString shape = shapeKindOf(*e);
        const QPointF c = target.center();
        if (!shape.isEmpty()) {
            if (shapeUsesPoints(shape)) {
                const QSizeF old = shapeSize(*e, shape);
                QVector<QPointF> points = shapePoints(*e, shape);
                for (int p = 0; p < points.size(); ++p) {
                    points[p] = QPointF(old.width() > 0 ? points.at(p).x() * w / old.width() : points.at(p).x(),
                                        old.height() > 0 ? points.at(p).y() * h / old.height() : points.at(p).y());
                }
                e->points = points;
            }
            e->width = w;
            e->height = h;
            e->x = c.x() - w / 2.0;
            e->y = c.y() - h / 2.0;
            return 1;
        }
        /* 横向拉长的图元（母线）改长度，其余按宽高缩放；位置让外框中心落在新外框中心。 */
        const bool bus = base.width() >= 2.0 * base.height() && base.height() > 0.0;
        QSizeF next = base;
        if (bus) {
            e->length = w;
            next.setWidth(w);
            e->height = std::fabs(h - base.height()) > 0.5 ? h : 0.0;
        } else {
            e->width = w;
            e->height = h;
        }
        e->x = c.x() - next.width() / 2.0;
        e->y = c.y() - next.height() / 2.0;
        return 1;
    });
    m_resizeHandle = -1;
}

void EditorScene::beginEndpointDrag(int end) {
    const QStringList ids = selectedIds();
    if (!m_editable || ids.size() != 1) {
        return;
    }
    m_endpointId = ids.first();
    m_endpointEnd = end;
    m_before = m_document->sceneData();
}

void EditorScene::dragEndpoint(const QPointF &scenePos) {
    SceneData &data = m_document->sceneData();
    Element *line = m_endpointEnd < 0 ? nullptr : data.findElement(m_endpointId);
    if (line == nullptr) {
        return;
    }
    // 端子附近吸到端子上，不然按网格吸附。
    QString target;
    int port = 0;
    QPointF at = snap(scenePos);
    if (nearestTerminal(data, scenePos, kAttachRadius, m_endpointId, &target, &port)) {
        at = elementTerminals(*data.findElement(target)).at(port);
    } else {
        target.clear();
        port = 0;
    }
    QVector<QPointF> vertices = lineVertices(*line);
    if (vertices.size() < 2) {
        return;
    }
    (m_endpointEnd == 0 ? vertices.first() : vertices.last()) = at;
    setLineVertices(line, vertices);
    (m_endpointEnd == 0 ? line->startElementId : line->endElementId) = target;
    (m_endpointEnd == 0 ? line->startPort : line->endPort) = port;
    ShapeItem *item = shapeItemOf(m_endpointId);
    if (item != nullptr) {
        item->setElement(*line);
        item->setTransform(elementTransform(*line, item->body(), false));
    }
    placeHandles();
}

void EditorScene::endEndpointDrag() {
    if (m_endpointEnd < 0) {
        return;
    }
    m_endpointEnd = -1;
    m_editor->commitLiveEdit(trScene("移动端点"), m_before);
}

ShapeItem *EditorScene::shapeItemOf(const QString &id) const {
    return shapeItem(id);
}

void EditorScene::followAttachedLines() {
    m_followPending = false;
    // 正被拖着的线自己不跟（整根线拖开时松手再去掉吸附）。
    const QStringList selected = selectedIds();
    QSet<QString> skip;
    for (int i = 0; i < selected.size(); ++i) {
        skip.insert(selected.at(i));
    }
    SceneData &data = m_document->sceneData();
    const QStringList changed = followLineAttachments(data, skip);
    for (int i = 0; i < changed.size(); ++i) {
        const Element *line = data.findElement(changed.at(i));
        ShapeItem *item = shapeItemOf(changed.at(i));
        if (line != nullptr && item != nullptr) {
            item->setElement(*line);
            item->setTransform(elementTransform(*line, item->body(), false));
        }
    }
}

void EditorScene::detachMovedLines() {
    const QStringList ids = selectedIds();
    QSet<QString> moved;
    for (int i = 0; i < ids.size(); ++i) {
        moved.insert(ids.at(i));
    }
    SceneData &data = m_document->sceneData();
    for (int i = 0; i < ids.size(); ++i) {
        Element *line = data.findElement(ids.at(i));
        const Element *before = m_before.findElement(ids.at(i));
        if (line == nullptr || before == nullptr || !isAttachableLine(*line) ||
            lineVertices(*line) == lineVertices(*before)) {
            continue;
        }
        if (!line->startElementId.isEmpty() && !moved.contains(line->startElementId)) {
            line->startElementId.clear();
            line->startPort = 0;
        }
        if (!line->endElementId.isEmpty() && !moved.contains(line->endElementId)) {
            line->endElementId.clear();
            line->endPort = 0;
        }
    }
}

void EditorScene::mousePressEvent(QGraphicsSceneMouseEvent *event) {
    // 控制点不随缩放变大变小，命中要按视图的变换算；用单位变换时放大后控制点周围一大圈都算点中。
    const QGraphicsView *view =
        event->widget() == nullptr ? nullptr : qobject_cast<QGraphicsView *>(event->widget()->parentWidget());
    QGraphicsItem *hit = itemAt(event->scenePos(), view == nullptr ? QTransform() : view->transform());
    if (dynamic_cast<ResizeHandle *>(hit) != nullptr ||
        dynamic_cast<EndpointHandle *>(hit) != nullptr) {
        QGraphicsScene::mousePressEvent(event);
        return;
    }
    m_before = m_document->sceneData();
    m_dragging = m_editable && event->button() == Qt::LeftButton && hit != nullptr;
    const int wires = m_document->sceneData().wires().size();
    if (!m_editable && event->button() == Qt::RightButton) {
        QGraphicsScene::mousePressEvent(event);
        return;
    }
    WiringScene::mousePressEvent(event);
    if (m_editable && m_document->sceneData().wires().size() != wires) {
        m_editor->commitLiveEdit(trScene("连线"), m_before);
    }
}

void EditorScene::contextMenuEvent(QGraphicsSceneContextMenuEvent *event) {
    // 右键在端子上是连线（起点或终点），连线进行中也不弹菜单。
    const QList<QGraphicsItem *> hits = items(event->scenePos());
    for (int i = 0; i < hits.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(hits.at(i));
        if (node != nullptr && node->portAt(event->scenePos()) >= 0) {
            return;
        }
    }
    if (wiringInProgress() || !m_editable) {
        return;
    }
    emit contextMenuRequested(event->screenPos(), elementIdAt(event->scenePos()));
    event->accept();
}

QString EditorScene::elementIdAt(const QPointF &scenePos) const {
    const QList<QGraphicsItem *> hits = items(scenePos);
    for (int i = 0; i < hits.size(); ++i) {
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(hits.at(i))) {
            return node->elementId();
        }
        if (ShapeItem *shape = dynamic_cast<ShapeItem *>(hits.at(i))) {
            return shape->elementId();
        }
    }
    return QString();
}

QString EditorScene::nameLabelAt(const QPointF &scenePos) const {
    const QList<QGraphicsItem *> hits = items(scenePos);
    if (hits.isEmpty()) {
        return QString();
    }
    const NameLabelItem *label = dynamic_cast<NameLabelItem *>(hits.first());
    return label != nullptr ? label->elementId() : QString();
}

void EditorScene::mouseDoubleClickEvent(QGraphicsSceneMouseEvent *event) {
    const QString labelOf =
        event->button() == Qt::LeftButton ? nameLabelAt(event->scenePos()) : QString();
    if (!labelOf.isEmpty()) {
        emit nameLabelDoubleClicked(labelOf);
        return;
    }
    const QString id =
        event->button() == Qt::LeftButton ? elementIdAt(event->scenePos()) : QString();
    if (id.isEmpty()) {
        WiringScene::mouseDoubleClickEvent(event);
        if (event->button() == Qt::LeftButton) {
            emit backgroundDoubleClicked();
        }
        return;
    }
    selectIds(QStringList() << id);
    emit elementDoubleClicked(id);
}

void EditorScene::mouseMoveEvent(QGraphicsSceneMouseEvent *event) {
    WiringScene::mouseMoveEvent(event);
    emit cursorMoved(event->scenePos());
}

void EditorScene::mouseReleaseEvent(QGraphicsSceneMouseEvent *event) {
    WiringScene::mouseReleaseEvent(event);
    if (!m_dragging) {
        return;
    }
    m_dragging = false;
    if (m_snap) {
        QSet<QString> lockedLayers;
        const QList<Layer> &layers = m_document->sceneData().layers();
        for (int i = 0; i < layers.size(); ++i) {
            if (layers.at(i).locked) {
                lockedLayers.insert(layers.at(i).id);
            }
        }
        const QStringList ids = selectedIds();
        for (int i = 0; i < ids.size(); ++i) {
            Element *e = m_document->sceneData().findElement(ids.at(i));
            if (e != nullptr && !e->locked && !lockedLayers.contains(e->layerId)) {
                const QPointF p = snapToGrid(QPointF(e->x, e->y), gridStep());
                e->x = p.x();
                e->y = p.y();
            }
        }
    }
    detachMovedLines();
    m_editor->commitLiveEdit(trScene("移动"), m_before);
}

void EditorScene::drawBackground(QPainter *painter, const QRectF &rect) {
    WiringScene::drawBackground(painter, rect);
    qreal step = gridStep();
    const qreal scale = qAbs(painter->worldTransform().m11());
    if (!m_grid || step <= 0.0 || scale <= 0.0) {
        return;
    }
    // 缩小到格点挤在一起时按 5 倍格距稀疏地画，网格不整片消失。
    while (step * scale < 8.0) {
        step *= 5.0;
    }
    // 格点：深底白点（用户 2026-11-17「网格应该为白色」），浅底深灰点；1 个像素，原来深底上是深灰点，
    // 几乎看不见。点只占 1 个像素，局部重画和整幅重画画出来一样。
    const QColor back = backgroundBrush().style() == Qt::NoBrush ? QColor(0, 0, 0) : backgroundBrush().color();
    QPen pen(arp::ui::SymbolColors::gridDot(back.lightness() < 128), 0.0);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setPen(pen);
    const qreal left = std::floor(rect.left() / step) * step - step;
    const qreal top = std::floor(rect.top() / step) * step - step;
    QVector<QPointF> dots;
    for (qreal x = left; x <= rect.right() + step; x += step) {
        for (qreal y = top; y <= rect.bottom() + step; y += step) {
            dots.append(QPointF(x, y));
        }
    }
    painter->drawPoints(dots.constData(), dots.size());
    painter->restore();
}

}  // namespace canvas
}  // namespace arp
