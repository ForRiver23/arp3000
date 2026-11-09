#ifndef ARP_CANVAS_WIRING_SCENE_H
#define ARP_CANVAS_WIRING_SCENE_H

#include "canvas_document.h"
#include "decision_appearance.h"

#include <QGraphicsRectItem>
#include <QGraphicsScene>

class QGraphicsLineItem;

namespace arp {
namespace canvas {

class NodeGraphicsItem;

class WiringScene : public QGraphicsScene {
    Q_OBJECT

public:
    explicit WiringScene(QObject *parent = 0);

    void setDocument(CanvasDocument *document);
    CanvasDocument *document() const { return document_; }

    void rebuildFromDocument();
    void syncElementPosition(const QString &elementId, qreal x, qreal y);

    QString selectedElementId() const { return selectedElementId_; }

    void addElementFromPalette(const QString &kind, const QPointF &scenePos);
    void startWireFrom(NodeGraphicsItem *node, int portIndex);
    void completeWireTo(NodeGraphicsItem *node, int portIndex);

    void applyDecisionPreview(const QString &elementId, const DecisionPreviewStyle &style);
    void clearDecisionPreview(const QString &elementId);

public slots:
    void deleteSelectedItems();

signals:
    void elementSelectionChanged(const QString &elementId);
    void sceneMutated();

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;

private:
    void clearSceneItems();
    NodeGraphicsItem *findNode(const QString &elementId) const;
    QString nextElementId();
    QString nextWireId();
    QString layerIdForNewItems() const;

    CanvasDocument *document_;
    QString selectedElementId_;
    NodeGraphicsItem *wireStartNode_;
    int wireStartPort_;
    QGraphicsLineItem *wireRubberBand_;
    int idCounter_;
};

class NodeGraphicsItem : public QGraphicsRectItem {
public:
    explicit NodeGraphicsItem(const QString &elementId,
                              const QString &label,
                              bool chartItem = false,
                              QGraphicsItem *parent = 0);

    QString elementId() const { return elementId_; }
    void applyDecisionEffect(const DecisionPreviewStyle &style);
    void resetDecisionEffect();
    QPointF portScenePos(int portIndex) const;
    int portAt(const QPointF &scenePos) const;

protected:
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    QString elementId_;
    QString label_;
    bool chartItem_;
    QColor decisionFill_;
    bool decisionFillActive_;
    bool decisionBlink_;
    bool decisionLampOn_;
    bool decisionHidden_;
    qint64 decisionMorphFileId_;
};

} // namespace canvas
} // namespace arp

#endif
