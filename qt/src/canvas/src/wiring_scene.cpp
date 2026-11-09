#include "arp_canvas/wiring_scene.h"

#include "arp_canvas/signal_point_records.h"

#include <QBrush>
#include <QGraphicsLineItem>
#include <QGraphicsSceneMouseEvent>
#include <QPen>
#include <QPainter>
#include <QUuid>

namespace arp {
namespace canvas {

namespace {

const qreal kNodeWidth = 96.0;
const qreal kNodeHeight = 48.0;

QGraphicsLineItem *createWireItem(WiringScene *scene,
                                  const QPointF &from,
                                  const QPointF &to)
{
    QGraphicsLineItem *line = new QGraphicsLineItem(QLineF(from, to));
    line->setPen(QPen(Qt::darkGreen, 2.0));
    scene->addItem(line);
    return line;
}

} // namespace

NodeGraphicsItem::NodeGraphicsItem(const QString &elementId, const QString &label, QGraphicsItem *parent)
    : QGraphicsRectItem(0.0, 0.0, kNodeWidth, kNodeHeight, parent), elementId_(elementId), label_(label)
{
    setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);
    setBrush(QBrush(QColor(230, 240, 255)));
    setPen(QPen(Qt::darkBlue, 1.5));
}

QPointF NodeGraphicsItem::portScenePos(int portIndex) const
{
    const QRectF r = rect();
    if (portIndex == 0) {
        return mapToScene(QPointF(r.left(), r.center().y()));
    }
    if (portIndex == 1) {
        return mapToScene(QPointF(r.right(), r.center().y()));
    }
    if (portIndex == 2) {
        return mapToScene(QPointF(r.center().x(), r.top()));
    }
    return mapToScene(QPointF(r.center().x(), r.bottom()));
}

int NodeGraphicsItem::portAt(const QPointF &scenePos) const
{
    const QPointF local = mapFromScene(scenePos);
    const QRectF r = rect();
    if (QLineF(local, QPointF(r.left(), r.center().y())).length() < 12.0) {
        return 0;
    }
    if (QLineF(local, QPointF(r.right(), r.center().y())).length() < 12.0) {
        return 1;
    }
    if (QLineF(local, QPointF(r.center().x(), r.top())).length() < 12.0) {
        return 2;
    }
    if (QLineF(local, QPointF(r.center().x(), r.bottom())).length() < 12.0) {
        return 3;
    }
    return -1;
}

void NodeGraphicsItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    QGraphicsRectItem::paint(painter, option, widget);
    painter->drawText(rect(), Qt::AlignCenter, label_);
    const QRectF r = rect();
    painter->setBrush(Qt::red);
    painter->drawEllipse(QPointF(r.left(), r.center().y()), 4.0, 4.0);
    painter->drawEllipse(QPointF(r.right(), r.center().y()), 4.0, 4.0);
    painter->drawEllipse(QPointF(r.center().x(), r.top()), 4.0, 4.0);
    painter->drawEllipse(QPointF(r.center().x(), r.bottom()), 4.0, 4.0);
}

QVariant NodeGraphicsItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemPositionHasChanged) {
        WiringScene *ws = qobject_cast<WiringScene *>(scene());
        if (ws != 0) {
            ws->syncElementPosition(elementId_, pos().x(), pos().y());
        }
    }
    return QGraphicsRectItem::itemChange(change, value);
}

WiringScene::WiringScene(QObject *parent)
    : QGraphicsScene(parent),
      document_(0),
      wireStartNode_(0),
      wireStartPort_(-1),
      wireRubberBand_(0),
      idCounter_(1)
{
    setSceneRect(-400.0, -300.0, 800.0, 600.0);
}

void WiringScene::setDocument(CanvasDocument *document)
{
    document_ = document;
    rebuildFromDocument();
}

void WiringScene::clearSceneItems()
{
    clear();
    wireRubberBand_ = 0;
    wireStartNode_ = 0;
    wireStartPort_ = -1;
    selectedElementId_.clear();
}

void WiringScene::rebuildFromDocument()
{
    clearSceneItems();
    if (document_ == 0) {
        return;
    }
    const QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        NodeGraphicsItem *node = new NodeGraphicsItem(element.id, element.label);
        node->setPos(element.x, element.y);
        addItem(node);
        const PointBinding *binding = document_->sceneData().bindingForElement(element.id);
        if (binding != 0 && binding->signalId > 0) {
            node->setToolTip(tr("Binding %1:%2").arg(pointTableName(binding->tableKind)).arg(binding->signalId));
        }
    }
    const QList<CanvasWire> &wires = document_->sceneData().wires();
    for (int i = 0; i < wires.size(); ++i) {
        const CanvasWire &wire = wires.at(i);
        NodeGraphicsItem *fromNode = findNode(wire.fromElementId);
        NodeGraphicsItem *toNode = findNode(wire.toElementId);
        if (fromNode == 0 || toNode == 0) {
            continue;
        }
        createWireItem(this, fromNode->portScenePos(wire.fromPort), toNode->portScenePos(wire.toPort));
    }
}

NodeGraphicsItem *WiringScene::findNode(const QString &elementId) const
{
    const QList<QGraphicsItem *> items = this->items();
    for (int i = 0; i < items.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(items.at(i));
        if (node != 0 && node->elementId() == elementId) {
            return node;
        }
    }
    return 0;
}

void WiringScene::syncElementPosition(const QString &elementId, qreal x, qreal y)
{
    if (document_ == 0) {
        return;
    }
    QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id == elementId) {
            elements[i].x = x;
            elements[i].y = y;
            emit sceneMutated();
            return;
        }
    }
}

QString WiringScene::nextElementId()
{
    return QString::fromLatin1("el-%1").arg(idCounter_++);
}

QString WiringScene::nextWireId()
{
    return QString::fromLatin1("wire-%1").arg(idCounter_++);
}

QString WiringScene::layerIdForNewItems() const
{
    if (document_ == 0) {
        return QString::fromLatin1("layer-default");
    }
    document_->sceneData().ensureDefaultLayers();
    return document_->sceneData().layers().first().id;
}

void WiringScene::addElementFromPalette(const QString &kind, const QPointF &scenePos)
{
    if (document_ == 0) {
        return;
    }
    CanvasElement element;
    element.id = nextElementId();
    element.layerId = layerIdForNewItems();
    element.kind = kind;
    element.label = kind;
    element.x = scenePos.x();
    element.y = scenePos.y();
    document_->sceneData().elements().append(element);
    NodeGraphicsItem *node = new NodeGraphicsItem(element.id, element.label);
    node->setPos(scenePos);
    addItem(node);
    emit sceneMutated();
}

void WiringScene::startWireFrom(NodeGraphicsItem *node, int portIndex)
{
    wireStartNode_ = node;
    wireStartPort_ = portIndex;
    if (wireRubberBand_ != 0) {
        removeItem(wireRubberBand_);
        delete wireRubberBand_;
        wireRubberBand_ = 0;
    }
    wireRubberBand_ = createWireItem(this, node->portScenePos(portIndex), node->portScenePos(portIndex));
}

void WiringScene::completeWireTo(NodeGraphicsItem *node, int portIndex)
{
    if (wireStartNode_ == 0 || wireStartNode_ == node || document_ == 0) {
        return;
    }
    if (wireRubberBand_ != 0) {
        removeItem(wireRubberBand_);
        delete wireRubberBand_;
        wireRubberBand_ = 0;
    }
    createWireItem(this, wireStartNode_->portScenePos(wireStartPort_), node->portScenePos(portIndex));

    CanvasWire wire;
    wire.id = nextWireId();
    wire.layerId = layerIdForNewItems();
    wire.fromElementId = wireStartNode_->elementId();
    wire.fromPort = wireStartPort_;
    wire.toElementId = node->elementId();
    wire.toPort = portIndex;
    document_->sceneData().wires().append(wire);

    wireStartNode_ = 0;
    wireStartPort_ = -1;
    emit sceneMutated();
}

void WiringScene::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    QGraphicsScene::mousePressEvent(event);
    NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(itemAt(event->scenePos(), QTransform()));
    if (node != 0) {
        selectedElementId_ = node->elementId();
        emit elementSelectionChanged(selectedElementId_);
        if (event->button() == Qt::RightButton) {
            const int port = node->portAt(event->scenePos());
            if (port >= 0) {
                if (wireStartNode_ == 0) {
                    startWireFrom(node, port);
                } else {
                    completeWireTo(node, port);
                }
            }
        }
    } else {
        selectedElementId_.clear();
        emit elementSelectionChanged(QString());
    }
}

void WiringScene::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    QGraphicsScene::mouseMoveEvent(event);
    if (wireRubberBand_ != 0 && wireStartNode_ != 0) {
        const QLineF line(wireStartNode_->portScenePos(wireStartPort_), event->scenePos());
        wireRubberBand_->setLine(line);
    }
}

void WiringScene::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    QGraphicsScene::mouseReleaseEvent(event);
    (void)event;
}

void WiringScene::deleteSelectedItems()
{
    if (document_ == 0) {
        return;
    }
    const QList<QGraphicsItem *> selected = selectedItems();
    for (int i = 0; i < selected.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(selected.at(i));
        if (node == 0) {
            continue;
        }
        const QString id = node->elementId();
        QList<CanvasElement> &elements = document_->sceneData().elements();
        for (int e = elements.size() - 1; e >= 0; --e) {
            if (elements.at(e).id == id) {
                elements.removeAt(e);
            }
        }
        QList<CanvasWire> &wires = document_->sceneData().wires();
        for (int w = wires.size() - 1; w >= 0; --w) {
            if (wires.at(w).fromElementId == id || wires.at(w).toElementId == id) {
                wires.removeAt(w);
            }
        }
        document_->sceneData().removeBinding(id);
    }
    rebuildFromDocument();
    emit sceneMutated();
}

} // namespace canvas
} // namespace arp
