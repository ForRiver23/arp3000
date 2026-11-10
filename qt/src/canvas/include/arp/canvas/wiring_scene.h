#ifndef ARP_CANVAS_WIRING_SCENE_H
#define ARP_CANVAS_WIRING_SCENE_H

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/canvas/sld_decision.h"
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

    // 运行外观（docs/ui/sld-style.md）：黑底、按电压着色、不画端子与选中框、名称白字，
    // 图元按 DisplayState 画（灰、闪烁、挂牌、显隐、遥测文字、灯）。编辑器保持浅色外观。
    void setRuntimeLook(bool runtime);
    bool runtimeLook() const { return runtimeLook_; }
    // 编辑态也用黑底（组态工具的画面编辑器，docs/ui/studio-frame.md 第 2 节）：图元、名称、端子和连线按深色底取色。
    // 只影响编辑外观，运行外观由 setRuntimeLook 决定。
    void setDarkCanvas(bool dark);
    bool darkCanvas() const { return darkCanvas_; }
    // 运行时按决策结果更新一个图元；只重画这个图元。
    void applyDisplayState(const DisplayState &state);
    // 全局闪烁相位（500 ms 翻转）。只重画正在闪烁的图元。
    void setFlashPhase(bool on);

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
    bool runtimeLook_;
    bool flashOn_;
    bool darkCanvas_;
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

    // 显示属性：电压等级、手车等（来自 CanvasElement）。length 大于 0 时横向图元（母线）按它伸长。
    void setLook(const symbols::SymbolLook &look, qreal length);
    // 伸长的母线按长度均匀分接：端口 0 左端、1 右端、2..2+n-1 上侧、2+n..2+2n-1 下侧，n = busTapCount(length)。
    static int busTapCount(qreal length);
    const symbols::SymbolLook &look() const { return look_; }
    void setRuntime(bool runtime);
    void setDisplayState(const DisplayState &state);
    bool hasDisplayState() const { return hasDisplay_; }
    bool isBlinking() const { return hasDisplay_ && display_.blink; }
    void setFlashPhase(bool on);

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
    QRectF valueRect() const;
    symbols::SymbolState shownState() const;
    void paintRuntime(QPainter *painter);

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
    symbols::SymbolLook look_;
    qreal length_;
    QVector<symbols::SymbolTerminal> terminals_;
    bool runtime_;
    bool hasDisplay_;
    DisplayState display_;
    bool flashOn_;
};

} // namespace canvas
} // namespace arp

#endif
