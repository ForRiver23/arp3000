#ifndef ARP_CANVAS_WIRING_SCENE_H
#define ARP_CANVAS_WIRING_SCENE_H

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "canvas_document.h"
#include "decision_appearance.h"

#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QMap>

class QGraphicsLineItem;
class QGraphicsPathItem;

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

    // 按端子重走正交折线。图元移动后调用。
    void refreshWires();

    // 图元的显示状态（合、分、不定、检修、通讯中断）。只影响绘制，不入库；实时数据接入后由调用方设置。
    void setElementState(const QString &elementId, symbols::SymbolState state);

    // 名称标注开关。关闭后只画图形，名称不画。
    void setSymbolNamesVisible(bool visible);
    bool symbolNamesVisible() const { return symbolNamesVisible_; }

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
    QGraphicsPathItem *addWireItem(const CanvasWire &wire);
    QString nextElementId();
    QString nextWireId();
    QString layerIdForNewItems() const;

    CanvasDocument *document_;
    QString selectedElementId_;
    NodeGraphicsItem *wireStartNode_;
    int wireStartPort_;
    QGraphicsLineItem *wireRubberBand_;
    QMap<QString, QGraphicsPathItem *> wireItems_;
    bool symbolNamesVisible_;
    int idCounter_;
};

// 图元节点。形状由 arp::symbols::SymbolRenderer 画，端子取自 SymbolKindTable，名称单独画在图形右侧。
class NodeGraphicsItem : public QGraphicsItem {
public:
    NodeGraphicsItem(const QString &elementId, const QString &label, qint64 graId, QGraphicsItem *parent = 0);

    QRectF boundingRect() const override;

    QString elementId() const { return elementId_; }
    qint64 graId() const { return graId_; }

    void applyDecisionEffect(const DecisionPreviewStyle &style);
    void resetDecisionEffect();

    void setSymbolState(symbols::SymbolState state);
    symbols::SymbolState symbolState() const { return symbolState_; }
    void setNameVisible(bool visible);

    // 图形在图元坐标里的矩形，左上角为原点。
    QRectF symbolRect() const;
    int portCount() const;
    QPointF portScenePos(int portIndex) const;
    // 端子向外的单位方向，场景坐标。图元没有旋转，所以就是端子表里的方向。
    QPointF portScenePortDir(int portIndex) const;
    int portAt(const QPointF &scenePos) const;

protected:
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    QRectF labelRect() const;
    QString labelText() const;

    QString elementId_;
    QString label_;
    qint64 graId_;
    symbols::SymbolKindInfo info_;
    symbols::SymbolState symbolState_;
    bool nameVisible_;
    bool decisionFillActive_;
    QColor decisionFill_;
    bool decisionBlink_;
    bool decisionLampOn_;
    bool decisionHidden_;
    qint64 decisionMorphFileId_;
};

} // namespace canvas
} // namespace arp

#endif
