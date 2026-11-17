#include "editor_scene.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/scene_edit.h"
#include "arp/canvas/scene_editor.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/symbol_colors.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsRectItem>
#include <QGraphicsSceneContextMenuEvent>
#include <QGraphicsSceneMouseEvent>
#include <QGraphicsView>
#include <QHash>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QStyleOptionGraphicsItem>
#include <QTransform>

#include <cmath>

namespace arp {
namespace canvas {

namespace {

const qreal kHandleSize = 8.0;
const qreal kMinSize = 4.0;
const qreal kLayerZSpan = 100000.0;

QString trScene(const char *text) {
    return QCoreApplication::translate("arp::canvas::EditorScene", text);
}

const CanvasElement *findElement(const CanvasSceneData &data, const QString &id) {
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements().at(i);
        }
    }
    return nullptr;
}

CanvasElement *findElement(CanvasSceneData &data, const QString &id) {
    for (int i = 0; i < data.elements().size(); ++i) {
        if (data.elements().at(i).id == id) {
            return &data.elements()[i];
        }
    }
    return nullptr;
}

/* 基本图形没给宽高时的缺省尺寸（场景单位）。 */
QSizeF defaultShapeSize(const QString &shape) {
    if (shape == QLatin1String("text")) {
        return QSizeF(100.0, 24.0);
    }
    if (shape == QLatin1String("button")) {
        return QSizeF(96.0, 28.0);
    }
    if (shape == QLatin1String("analog")) {
        return QSizeF(96.0, 24.0);
    }
    if (shape == QLatin1String("ellipse") || shape == QLatin1String("arc")) {
        return QSizeF(60.0, 60.0);
    }
    if (shape == QLatin1String("line")) {
        return QSizeF(80.0, 0.0);
    }
    return QSizeF(80.0, 50.0);
}

bool usesPoints(const QString &shape) {
    return shape == QLatin1String("line") || shape == QLatin1String("polyline") ||
           shape == QLatin1String("polygon");
}

/* 折线类图形的顶点：没存顶点时按缺省尺寸给一组。 */
QVector<QPointF> shapePoints(const CanvasElement &element, const QString &shape) {
    if (!element.points.isEmpty()) {
        return element.points;
    }
    const QSizeF size = defaultShapeSize(shape);
    QVector<QPointF> points;
    if (shape == QLatin1String("line")) {
        points << QPointF(0.0, 0.0) << QPointF(size.width(), 0.0);
    } else if (shape == QLatin1String("polyline")) {
        points << QPointF(0.0, size.height()) << QPointF(size.width() / 2.0, 0.0)
               << QPointF(size.width(), size.height());
    } else {
        points << QPointF(size.width() / 2.0, 0.0) << QPointF(size.width(), size.height())
               << QPointF(0.0, size.height());
    }
    return points;
}

QSizeF shapeSize(const CanvasElement &element, const QString &shape) {
    if (usesPoints(shape)) {
        QRectF box;
        const QVector<QPointF> points = shapePoints(element, shape);
        for (int i = 0; i < points.size(); ++i) {
            box = box.united(QRectF(points.at(i), QSizeF(0.001, 0.001)));
        }
        return box.size();
    }
    const QSizeF fallback = defaultShapeSize(shape);
    return QSizeF(element.width > 0.0 ? element.width : fallback.width(),
                  element.height > 0.0 ? element.height : fallback.height());
}

/* 绕 rect 中心的旋转与翻转，再按 scale 缩放。 */
QTransform orientation(const QRectF &rect, int rotation, bool flipX, bool flipY, qreal sx, qreal sy) {
    const QPointF c = rect.center();
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(rotation);
    t.scale((flipX ? -1.0 : 1.0) * sx, (flipY ? -1.0 : 1.0) * sy);
    t.translate(-c.x(), -c.y());
    return t;
}

}  // namespace

/* 基本图形：直线、折线、矩形、圆角矩形、椭圆、圆弧、多边形、文字、图片、按钮、遥测数值框。 */
class ShapeItem : public QGraphicsItem {
public:
    explicit ShapeItem(const CanvasElement &element)
        : m_element(element), m_shape(shapeKindOf(element)) {
        setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
        setPos(element.x, element.y);
        // 图元改了就整个重建，字的范围在这里量一次（boundingRect 调用极频繁）。
        m_textBounds = measureText();
    }

    QString elementId() const { return m_element.id; }

    /* 图元占的范围：存的外框；文字比外框大时连字一起算，选中框、控制点、鼠标命中都按它，
     * 看得见的字都点得中，拖动时也不会把出框的字留在原处。 */
    QRectF body() const {
        return m_textBounds.isEmpty() ? frame() : frame().united(m_textBounds);
    }

    QRectF boundingRect() const override {
        const qreal pad = qMax<qreal>(m_element.style.lineWidth, 1.0) + 4.0;
        return body().adjusted(-pad, -pad, pad, pad);
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override {
        Q_UNUSED(option);
        Q_UNUSED(widget);
        const ShapeStyle &style = m_element.style;
        const QColor ink = style.lineColor.isValid() ? style.lineColor : arp::ui::SymbolColors::ink(true);
        QPen pen(ink, style.lineWidth, static_cast<Qt::PenStyle>(qBound(1, style.lineStyle, 5)));
        pen.setCosmetic(style.lineWidth <= 1.0);
        painter->setPen(pen);
        painter->setBrush(style.filled && style.fillColor.isValid() ? QBrush(style.fillColor) : QBrush());
        const QRectF r = frame();
        if (m_shape == QLatin1String("rect")) {
            painter->drawRect(r);
        } else if (m_shape == QLatin1String("roundrect")) {
            painter->drawRoundedRect(r, 6.0, 6.0);
        } else if (m_shape == QLatin1String("ellipse")) {
            painter->drawEllipse(r);
        } else if (m_shape == QLatin1String("arc")) {
            painter->drawArc(r, qRound(style.startAngle * 16.0), qRound(style.spanAngle * 16.0));
        } else if (m_shape == QLatin1String("line") || m_shape == QLatin1String("polyline")) {
            painter->drawPolyline(shapePoints(m_element, m_shape));
        } else if (m_shape == QLatin1String("polygon")) {
            painter->drawPolygon(shapePoints(m_element, m_shape));
        } else if (m_shape == QLatin1String("image")) {
            const QPixmap pixmap(style.imagePath);
            if (!pixmap.isNull()) {
                painter->drawPixmap(r.toRect(), pixmap);
            } else {
                painter->drawRect(r);
                painter->drawLine(r.topLeft(), r.bottomRight());
                painter->drawLine(r.topRight(), r.bottomLeft());
            }
        } else if (m_shape == QLatin1String("button")) {
            painter->setBrush(style.filled && style.fillColor.isValid() ? QBrush(style.fillColor)
                                                                        : QBrush(QColor(48, 48, 48)));
            painter->drawRoundedRect(r, 4.0, 4.0);
        } else if (m_shape == QLatin1String("analog")) {
            painter->drawRect(r);
        }
        QRectF textRect;
        int align = 0;
        const QString text = textLayout(&textRect, &align);
        if (!text.isEmpty()) {
            painter->setFont(textFont());
            painter->setPen(style.textColor.isValid() ? style.textColor : ink);
            painter->drawText(textRect, align, text);
        }
        if (isSelected()) {
            painter->setPen(QPen(arp::ui::Palette::highlight().lighter(150), 1.0, Qt::DashLine));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(body().adjusted(-3.0, -3.0, 3.0, 3.0));
        }
    }

protected:
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override {
        if (change == ItemPositionHasChanged) {
            WiringScene *ws = qobject_cast<WiringScene *>(scene());
            if (ws != nullptr) {
                ws->syncElementPosition(m_element.id, pos().x(), pos().y());
            }
        }
        return QGraphicsItem::itemChange(change, value);
    }

private:
    /* 存的外框（直线类取顶点范围）。 */
    QRectF frame() const {
        if (usesPoints(m_shape)) {
            QRectF box;
            const QVector<QPointF> points = shapePoints(m_element, m_shape);
            for (int i = 0; i < points.size(); ++i) {
                box = box.united(QRectF(points.at(i), QSizeF(0.001, 0.001)));
            }
            return box;
        }
        return QRectF(QPointF(0.0, 0.0), shapeSize(m_element, m_shape));
    }

    /* 字号按场景单位给（磅数按 96 DPI 折成像素），量出来的范围和画出来的一致，不随屏幕 DPI 变。 */
    QFont textFont() const {
        const ShapeStyle &style = m_element.style;
        QFont font(style.fontFamily.isEmpty() ? arp::ui::Metrics::fontFamily() : style.fontFamily);
        const int points = style.fontPointSize > 0 ? style.fontPointSize : 12;
        font.setPixelSize(qMax(1, qRound(points * 96.0 / 72.0)));
        font.setBold(style.bold);
        font.setItalic(style.italic);
        font.setUnderline(style.underline);
        return font;
    }

    /* 要画的字、画在哪个框里、怎么对齐；不画字的图形返回空串。 */
    QString textLayout(QRectF *rect, int *align) const {
        const QRectF r = frame();
        if (m_shape == QLatin1String("text")) {
            *rect = r;
            *align = m_element.style.textAlign;
            return m_element.label;
        }
        if (m_shape == QLatin1String("button")) {
            *rect = r;
            *align = Qt::AlignCenter;
            return m_element.label;
        }
        if (m_shape == QLatin1String("analog")) {
            // 编辑时显示格式本身，带上前后缀，对齐按属性窗里选的。
            const ShapeStyle &style = m_element.style;
            *rect = r.adjusted(4.0, 0.0, -4.0, 0.0);
            *align =
                style.textAlign != 0 ? style.textAlign : int(Qt::AlignRight | Qt::AlignVCenter);
            const QString format =
                style.valueFormat.isEmpty() ? QStringLiteral("##.###") : style.valueFormat;
            return style.prefix + (style.showValue ? format : QString()) + style.suffix;
        }
        return QString();
    }

    QRectF measureText() const {
        QRectF rect;
        int align = 0;
        const QString text = textLayout(&rect, &align);
        if (text.isEmpty()) {
            return QRectF();
        }
        return QFontMetricsF(textFont()).boundingRect(rect, align, text);
    }

    CanvasElement m_element;
    QString m_shape;
    QRectF m_textBounds;
};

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

EditorScene::EditorScene(CanvasDocument *document, SceneEditor *editor, QObject *parent)
    : WiringScene(parent),
      m_document(document),
      m_editor(editor),
      m_editable(false),
      m_grid(true),
      m_snap(true),
      m_dragging(false),
      m_resizeHandle(-1),
      m_resizeBand(nullptr),
      m_rebuilding(false) {
    m_grid = document->sceneData().props().gridVisible;
    m_snap = document->sceneData().props().snapToGrid;
    setDocument(document);
    setDarkCanvas(true);
    connect(this, &QGraphicsScene::selectionChanged, this, &EditorScene::onSelectionChanged);
    // 拖动中图元每动一步都会改数据；控制点不是图元的子项，要跟着挪，否则留在原处像拖影。
    connect(this, &WiringScene::sceneMutated, this, [this]() {
        if (m_dragging) {
            placeHandles();
        }
    });
    decorate();
}

/* QGraphicsScene 的析构逐个删图元，删到选中的图元会发 selectionChanged；那时本场景已经拆到
 * QGraphicsScene 一层（控制点表已销毁），连接要到 QObject 一层才自动断开。先断开自己连自己的槽。 */
EditorScene::~EditorScene() { disconnect(this, nullptr, this, nullptr); }

void EditorScene::rebuild() {
    const QStringList selected = selectedIds();
    m_rebuilding = true;
    m_handles.clear();
    m_resizeBand = nullptr;
    rebuildFromDocument();
    decorate();
    m_rebuilding = false;
    selectIds(selected);
    updateHandles();
}

void EditorScene::decorate() {
    const CanvasSceneData &data = m_document->sceneData();
    QHash<QString, const CanvasLayer *> layers;
    for (int i = 0; i < data.layers().size(); ++i) {
        layers.insert(data.layers().at(i).id, &data.layers().at(i));
    }
    QHash<QString, int> order;
    for (int i = 0; i < data.elements().size(); ++i) {
        order.insert(data.elements().at(i).id, i);
    }
    const QList<QGraphicsItem *> all = items();
    for (int i = 0; i < all.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(all.at(i));
        if (node == nullptr) {
            continue;
        }
        const CanvasElement *element = findElement(data, node->elementId());
        if (element == nullptr) {
            continue;
        }
        const CanvasLayer *layer = layers.value(element->layerId, nullptr);
        const bool visible = layer == nullptr || layer->visible;
        const bool movable = m_editable && !element->locked && (layer == nullptr || !layer->locked);
        const qreal z = (layer == nullptr ? 0 : layer->zOrder) * kLayerZSpan + order.value(element->id);
        QGraphicsItem *shown = node;
        if (!shapeKindOf(*element).isEmpty()) {
            ShapeItem *shape = new ShapeItem(*element);
            const QRectF r = shape->body();
            shape->setTransform(orientation(r, element->rotation, element->flipX, element->flipY, 1.0, 1.0));
            removeItem(node);
            delete node;
            addItem(shape);
            shown = shape;
        } else {
            const QRectF r = node->symbolRect();
            const qreal sx = element->width > 0.0 && r.width() > 0.0 ? element->width / r.width() : 1.0;
            const qreal sy = element->height > 0.0 && r.height() > 0.0 ? element->height / r.height() : 1.0;
            node->setTransform(orientation(r, element->rotation, element->flipX, element->flipY, sx, sy));
        }
        shown->setVisible(visible);
        shown->setOpacity(qBound(0, element->opacity, 100) / 100.0);
        shown->setZValue(z);
        shown->setFlag(QGraphicsItem::ItemIsMovable, movable);
        shown->setFlag(QGraphicsItem::ItemIsSelectable, visible);
    }
    refreshWires();
    /* 场景范围跟着图元走，再留一圈空白放新图元；画面属性给了尺寸时至少包住画面。 */
    QRectF box = itemsBoundingRect();
    const CanvasPictureProps &props = data.props();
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
    for (int i = 0; i < selected.size(); ++i) {
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(selected.at(i))) {
            ids.append(node->elementId());
        } else if (ShapeItem *shape = dynamic_cast<ShapeItem *>(selected.at(i))) {
            ids.append(shape->elementId());
        }
    }
    return ids;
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

void EditorScene::selectIds(const QStringList &ids) {
    const bool blocked = blockSignals(true);
    clearSelection();
    const QList<QGraphicsItem *> all = items();
    for (int i = 0; i < all.size(); ++i) {
        QString id;
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(all.at(i))) {
            id = node->elementId();
        } else if (ShapeItem *shape = dynamic_cast<ShapeItem *>(all.at(i))) {
            id = shape->elementId();
        }
        if (!id.isEmpty() && ids.contains(id) && (all.at(i)->flags() & QGraphicsItem::ItemIsSelectable)) {
            all.at(i)->setSelected(true);
        }
    }
    blockSignals(blocked);
    onSelectionChanged();
}

void EditorScene::selectNext(bool backwards) {
    const QList<CanvasElement> &elements = m_document->sceneData().elements();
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
    const QList<QGraphicsItem *> all = items();
    for (int i = 0; i < all.size(); ++i) {
        if (NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(all.at(i))) {
            if (node->elementId() == id) {
                return node->mapRectToScene(node->symbolRect());
            }
        } else if (ShapeItem *shape = dynamic_cast<ShapeItem *>(all.at(i))) {
            if (shape->elementId() == id) {
                return shape->mapRectToScene(shape->body());
            }
        }
    }
    return QRectF();
}

void EditorScene::setCurrentLayer(const QString &layerId) {
    m_currentLayer = layerId;
}

QString EditorScene::currentLayer() const {
    const QList<CanvasLayer> &layers = m_document->sceneData().layers();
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
    const QStringList ids = selectedIds();
    if (!m_editable || ids.size() != 1) {
        return;
    }
    const CanvasElement *element = findElement(m_document->sceneData(), ids.first());
    if (element == nullptr || !arp::canvas::isEditable(m_document->sceneData(), *element)) {
        return;
    }
    for (int i = 0; i < 8; ++i) {
        ResizeHandle *handle = new ResizeHandle(this, i);
        addItem(handle);
        m_handles.append(handle);
    }
    placeHandles();
}

void EditorScene::placeHandles() {
    const QStringList ids = selectedIds();
    if (m_handles.size() != 8 || ids.size() != 1) {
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
    const QList<QGraphicsItem *> all = items();
    for (int i = 0; i < all.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(all.at(i));
        if (node != nullptr && node->elementId() == id) {
            base = node->symbolRect().size();
        }
    }
    m_editor->edit(trScene("缩放"), [id, target, start, base](CanvasSceneData &d) -> int {
        CanvasElement *e = findElement(d, id);
        if (e == nullptr || target == start) {
            return 0;
        }
        const bool turned = (e->rotation / 90) % 2 != 0;
        const qreal w = turned ? target.height() : target.width();
        const qreal h = turned ? target.width() : target.height();
        const QString shape = shapeKindOf(*e);
        const QPointF c = target.center();
        if (!shape.isEmpty()) {
            if (usesPoints(shape)) {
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

void EditorScene::mousePressEvent(QGraphicsSceneMouseEvent *event) {
    // 控制点不随缩放变大变小，命中要按视图的变换算；用单位变换时放大后控制点周围一大圈都算点中。
    const QGraphicsView *view =
        event->widget() == nullptr ? nullptr : qobject_cast<QGraphicsView *>(event->widget()->parentWidget());
    QGraphicsItem *hit = itemAt(event->scenePos(), view == nullptr ? QTransform() : view->transform());
    if (dynamic_cast<ResizeHandle *>(hit) != nullptr) {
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
        const QStringList ids = selectedIds();
        for (int i = 0; i < ids.size(); ++i) {
            CanvasElement *e = findElement(m_document->sceneData(), ids.at(i));
            if (e != nullptr) {
                const QPointF p = snapToGrid(QPointF(e->x, e->y), gridStep());
                e->x = p.x();
                e->y = p.y();
            }
        }
    }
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
