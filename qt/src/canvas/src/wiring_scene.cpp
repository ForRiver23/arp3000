#include "arp_canvas/wiring_scene.h"

#include "arp_canvas/chart_schema_records.h"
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
const qreal kChartWidth = 120.0;
const qreal kChartHeight = 72.0;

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

NodeGraphicsItem::NodeGraphicsItem(const QString &elementId,
                                   const QString &label,
                                   bool chartItem,
                                   QGraphicsItem *parent)
    : QGraphicsRectItem(0.0,
                        0.0,
                        chartItem ? kChartWidth : kNodeWidth,
                        chartItem ? kChartHeight : kNodeHeight,
                        parent),
      elementId_(elementId),
      label_(label),
      chartItem_(chartItem),
      decisionFillActive_(false),
      decisionBlink_(false),
      decisionLampOn_(false),
      decisionHidden_(false),
      decisionMorphFileId_(0)
{
    setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);
    if (chartItem) {
        setBrush(QBrush(QColor(255, 248, 220)));
        setPen(QPen(Qt::darkMagenta, 1.5));
    } else {
        setBrush(QBrush(QColor(230, 240, 255)));
        setPen(QPen(Qt::darkBlue, 1.5));
    }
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

void NodeGraphicsItem::applyDecisionEffect(const DecisionPreviewStyle &style)
{
    decisionHidden_ = !style.visible;
    decisionFillActive_ = style.fillColor.isValid();
    decisionFill_ = style.fillColor;
    decisionBlink_ = style.blink;
    decisionLampOn_ = style.lampOn;
    decisionMorphFileId_ = style.morphFileId;
    setVisible(!decisionHidden_);
    if (decisionFillActive_) {
        setBrush(QBrush(decisionFill_));
    }
    update();
}

void NodeGraphicsItem::resetDecisionEffect()
{
    decisionHidden_ = false;
    decisionFillActive_ = false;
    decisionBlink_ = false;
    decisionLampOn_ = false;
    decisionMorphFileId_ = 0;
    setVisible(true);
    if (chartItem_) {
        setBrush(QBrush(QColor(255, 248, 220)));
    } else {
        setBrush(QBrush(QColor(230, 240, 255)));
    }
    update();
}

void NodeGraphicsItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    if (decisionBlink_) {
        const QBrush saved = brush();
        setBrush(QBrush(QColor(255, 235, 180)));
        QGraphicsRectItem::paint(painter, option, widget);
        setBrush(saved);
    } else {
        QGraphicsRectItem::paint(painter, option, widget);
    }
    QString text = label_;
    if (decisionLampOn_) {
        text += QString::fromLatin1("\nON");
    }
    if (decisionMorphFileId_ > 0) {
        text += QString::fromLatin1("\nF%1").arg(decisionMorphFileId_);
    }
    painter->drawText(rect(), Qt::AlignCenter, text);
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
        const bool chartItem = element.chart.kind != ChartElementKind::None;
        NodeGraphicsItem *node = new NodeGraphicsItem(element.id, element.label, chartItem);
        node->setPos(element.x, element.y);
        addItem(node);
        const PointBinding *binding = document_->sceneData().bindingForElement(element.id);
        if (binding != 0 && binding->signalId > 0) {
            node->setToolTip(tr("绑点 %1：%2").arg(pointTableTitle(binding->tableKind)).arg(binding->signalId));
        } else if (chartItem && element.chart.analogSignalId > 0) {
            node->setToolTip(tr("遥测 %1").arg(element.chart.analogSignalId));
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
    if (kind.startsWith(QString::fromLatin1("@sym:"))) {
        const int bar = kind.indexOf(QLatin1Char('|'));
        const QString grpText = bar > 0 ? kind.mid(5, bar - 5) : kind.mid(5);
        const int colon = grpText.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            element.decision.GRPID = grpText.left(colon).toLongLong();
            element.graId = grpText.mid(colon + 1).toLongLong();
        } else {
            element.decision.GRPID = grpText.toLongLong();
        }
        if (bar > 0) {
            element.label = kind.mid(bar + 1);
            element.kind = element.label;
        }
    } else if (kind.startsWith(QString::fromLatin1("@chart:"))) {
        const QString sub = kind.mid(7);
        if (sub == QString::fromLatin1("realtime")) {
            element.chart.kind = ChartElementKind::RealtimeCurve;
            element.label = tr("实时曲线");
        } else if (sub == QString::fromLatin1("history")) {
            element.chart.kind = ChartElementKind::HistoryCurve;
            element.label = tr("历史曲线");
        } else if (sub == QString::fromLatin1("statistic")) {
            element.chart.kind = ChartElementKind::StatisticChart;
            element.label = tr("统计图");
        }
        element.kind = element.label;
    }
    document_->sceneData().elements().append(element);
    const bool chartItem = element.chart.kind != ChartElementKind::None;
    NodeGraphicsItem *node = new NodeGraphicsItem(element.id, element.label, chartItem);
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

void WiringScene::applyDecisionPreview(const QString &elementId, const DecisionPreviewStyle &style)
{
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0) {
        node->applyDecisionEffect(style);
    }
}

void WiringScene::clearDecisionPreview(const QString &elementId)
{
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0) {
        node->resetDecisionEffect();
    }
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
