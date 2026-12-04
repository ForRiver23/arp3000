#ifndef ARP_CANVAS_WIRING_SCENE_H
#define ARP_CANVAS_WIRING_SCENE_H

#include "arp/canvas/export.h"

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/canvas/chart_painter.h"
#include "arp/canvas/sign_badge_item.h"
#include "arp/canvas/sld_decision.h"
#include "arp/canvas/table_painter.h"
#include "canvas_document.h"
#include "decision_appearance.h"
#include "signal_point_records.h"

#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QImage>
#include <QByteArray>
#include <QHash>
#include <QMap>

class QGraphicsLineItem;
class QTimer;
class QGraphicsPathItem;

namespace arp {
namespace canvas {

class NameLabelItem;
class NodeGraphicsItem;
class ShapeItem;
class SignBadgeItem;

class ARP_CANVAS_EXPORT WiringScene : public QGraphicsScene {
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
    // 连线图元的连线号；不是连线时为空。编辑画面据此取选中的连线。
    static QString wireIdOf(const QGraphicsItem *item);
    // 右键点了起点端子、还没点终点（编辑画面的右键菜单这时不弹）。
    bool wiringInProgress() const { return wireStartNode_ != 0; }
    // 右键端子开始连线后按 Esc：去掉拖着的线，不连。
    void cancelWire();

    // 图元的显示状态（合、分、不定、检修、通讯中断）。只影响绘制，不入库；实时数据接入后由调用方设置。
    void setElementState(const QString &elementId, symbols::SymbolState state);

    // 名称标注开关。关闭后只画图形，名称不画（名称标注是单独的 NameLabelItem，见
    // name_label_item.h）。
    void setSymbolNamesVisible(bool visible);
    bool symbolNamesVisible() const { return symbolNamesVisible_; }
    /* 编辑画面「视图 → 显示隐藏文字」：设成运行时不显示的名称也淡淡画出来；缺省关，只在选中、
     * 鼠标停在上面时画。 */
    void setHiddenNamesShown(bool shown);
    bool hiddenNamesShown() const { return hiddenNamesShown_; }
    // 图元的名称标注；没有这个图元或它是基本图形时为空。
    NameLabelItem *nameLabelOf(const QString &elementId) const;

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
    // 去掉刷新器给的显示状态，图元回到静态外观（模拟预演结束时，预演前还没有显示状态的图元用）。
    void clearDisplayState(const QString &elementId);
    // 一次设备的安全标示牌角标（sign_badge_item.h，docs/ui/sld-runtime.md 第 8.3 节）：
    // 贴在图形本体右上角外侧，图形按「挂牌」画黄底块。badges 为空时去掉。
    // 只在运行外观下画；换画面（重建场景）后由调用方重给。
    void setElementSigns(const QString &elementId, const QList<SignBadge> &badges);
    QList<SignBadge> elementSigns(const QString &elementId) const;
    // 图元的角标项；没有挂牌时为空。自检、悬停认图元用。
    SignBadgeItem *signBadgeItem(const QString &elementId) const;
    /* 运行画面视图的缩放比变了（铺满、滚轮缩放）：角标按它保底字号。 */
    void setSignBadgeViewScale(qreal viewScale);
    /* 画面本身的范围：全部图元、名称、连线，不含挂牌角标这类按视图缩放比放缩的浮层（它们在
     * 视口还没展开时会被放得很大，算进来整幅图就被挤到一角）。 */
    QRectF diagramBoundingRect() const;
    // 运行画面上的基本图形（控件的系统量、自检用）；没有返回空。
    ShapeItem *runtimeShape(const QString &elementId) const;
    // 曲线元件的运行数据（刷新器的 chartSampled 接到这里）。
    void applyChartSeries(const QString &elementId, const QList<arp::canvas::ChartSeries> &series,
                          qint64 endMs);
    // 全局闪烁相位（500 ms 翻转）。只重画正在闪烁的图元。
    void setFlashPhase(bool on);
    // 信号描述（RTDIGITAL.YXSIGNALNAME、RTANALOG.YCSIGNALNAME 等），鼠标停在图元上时显示。
    // 没给的点用画面里绑点时记下的名称。
    void setPointNames(PointTableKind kind, const QHash<qint64, QString> &names);
    // 遥测单位（RTANALOG.SIGUNITNAMEID → STDVALUNIT.VALUNITNAME）。信号表格里描述、单位留空的行
    // 按 setPointNames 和这里给的显示（用户 2026-11-23，table_style.h 的 fillTableBlanks）。
    void setAnalogUnits(const QHash<qint64, QString> &units);

public slots:
    void deleteSelectedItems();

signals:
    void elementSelectionChanged(const QString &elementId);
    void sceneMutated();

protected:
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;
    // 铺画布底色。局部重画时把重画区边上的设备像素整个盖住，见实现里的说明。
    void drawBackground(QPainter *painter, const QRectF &rect) override;

private:
    // 编辑画面有图元在预览决策的闪烁时，自己按运行画面的节拍翻闪烁相位；都不预览了停下、回到亮相。
    void updatePreviewFlash();

protected:

    /* 编辑态直接按基本图形建 ShapeItem（不先建占位 NodeGraphicsItem 再删掉换掉）。 */
    void setEditShapes(bool on) { editShapes_ = on; }
    /* 只按文档重建场景里的图元与连线项，不重算连线路径（供子类修饰完再统一刷新）。 */
    void rebuildItems();
    NodeGraphicsItem *findNode(const QString &elementId) const;
    ShapeItem *shapeItem(const QString &elementId) const;
    QGraphicsPathItem *findWireItem(const QString &wireId) const;

private:
    friend class NameLabelItem;
    friend class NodeGraphicsItem;
    typedef QHash<QString, NodeGraphicsItem *> NodeIndex;

    void clearSceneItems();
    // 按图元数据建一个图元和它的名称标注（基本图形没有名称标注），加进场景。
    NodeGraphicsItem *addNode(const CanvasElement &element, const PointBinding *binding = 0);
    void addRuntimeShape(const CanvasElement &element);
    void addEditShape(const CanvasElement &element);
    // 编辑画面上单独拖动了名称标注：把偏移写回画面数据。
    void syncNameLabel(const QString &elementId, const NameLabel &label);
    // 图元进出场景时由 NodeGraphicsItem 维护按图元号的索引。
    void indexNode(NodeGraphicsItem *node);
    void unindexNode(NodeGraphicsItem *node);
    QString pointName(PointTableKind kind, qint64 signalId, const QString &fallback) const;
    QString toolTipFor(const CanvasElement &element, const PointBinding *binding) const;
    void refreshToolTips();
    // 信号表格按点表补上留空的描述、单位后的配置。
    TableStyle tableStyleFor(const CanvasElement &element) const;
    void refreshTables();
    QGraphicsPathItem *addWireItem(const CanvasWire &wire);
    QString nextElementId();
    QString nextWireId();
    QString layerIdForNewItems() const;

    CanvasDocument *document_;
    QString selectedElementId_;
    NodeGraphicsItem *wireStartNode_;
    int wireStartPort_;
    QGraphicsLineItem *wireRubberBand_;
    QHash<QString, QGraphicsPathItem *> wireItems_;
    // 画面背景图片：解码一次，字节变了再解（画面属性，格式版本 15）。
    QByteArray backgroundBytes_;
    QImage backgroundImage_;
    // 运行刷新每次按图元号找图元，整屏变状态时逐个遍历场景会随图元数平方增长。
    NodeIndex nodes_;
    // 基本图形（运行态或编辑态由 setEditShapes 开启时都直接按 ShapeItem 建并建索引）。
    QHash<QString, ShapeItem *> shapes_;
    // 安全标示牌角标（运行画面），按图元号。
    QHash<QString, SignBadgeItem *> signBadges_;
    qreal signBadgeViewScale_;
    // 运行画面上会动的动态元件（风机叶片、储能充放电箭头、光伏板光带、潮流方向的人字），
    // animTimer_ 每 100 ms 推一次。
    QList<NodeGraphicsItem *> animated_;
    QHash<int, QHash<qint64, QString> > pointNames_;
    QHash<qint64, QString> analogUnits_;
    bool symbolNamesVisible_;
    bool hiddenNamesShown_;
    int idCounter_;
    bool runtimeLook_;
    bool flashOn_;
    bool darkCanvas_;
    bool editShapes_;
    QTimer *animTimer_;
    QTimer *previewFlashTimer_;
};

// 图元节点。形状由 arp::symbols::SymbolRenderer 画，端子取自 SymbolKindTable；名称是单独的
// NameLabelItem（不随图元旋转、缩放），图元移动、变形、显隐时由这里通知它。
class ARP_CANVAS_EXPORT NodeGraphicsItem : public QGraphicsItem {
public:
    NodeGraphicsItem(const QString &elementId, const QString &label, qint64 graId, QGraphicsItem *parent = 0);
    ~NodeGraphicsItem() override;

    QRectF boundingRect() const override;
    QPainterPath shape() const override;

    QString elementId() const { return elementId_; }
    qint64 graId() const { return graId_; }
    // 图元种类的名称（图元库里的名字）。
    QString kindTitle() const { return info_.name; }

    void applyDecisionEffect(const DecisionPreviewStyle &style);
    void resetDecisionEffect();

    void setSymbolState(symbols::SymbolState state);
    symbols::SymbolState symbolState() const { return symbolState_; }
    void setNameVisible(bool visible);
    NameLabelItem *nameLabel() const { return nameLabel_; }
    // 名称标注要写的字：名称，编辑时加上决策预览的标记（ON、替换图元号）。
    QString labelText() const;

    // 显示属性：电压等级、手车等（来自 CanvasElement）。length 大于 0 时横向图元（母线）按它伸长。
    void setLook(const symbols::SymbolLook &look, qreal length);
    // 伸长的母线按长度均匀分接：端口 0 左端、1 右端、2..2+n-1 上侧、2+n..2+2n-1 下侧，n = busTapCount(length)。
    static int busTapCount(qreal length);
    const symbols::SymbolLook &look() const { return look_; }
    void setRuntime(bool runtime);
    void setDisplayState(const DisplayState &state);
    void clearDisplayState();
    bool hasDisplayState() const { return hasDisplay_; }
    // 设备上有在挂的安全标示牌：同检修，图形画在黄底块上（sld-style 第 4 节）。
    void setSignTagged(bool tagged);
    bool signTagged() const { return signTagged_; }
    const DisplayState &displayState() const { return display_; }
    bool isBlinking() const { return hasDisplay_ && display_.blink; }
    void setFlashPhase(bool on);
    bool flashOn() const { return flashOn_; }
    // 闪烁的灭相（同 NS3000，sld-style 第 4 节）：运行时按 DisplayState 的闪烁，编辑画面按决策
    // 预览的闪烁，相位为灭时整个图元不画。名称标注、人工置数和封锁的标记不闪。
    bool blinkHidden() const;

    // 曲线、统计图元件按 frame 的尺寸画成完整的图表（chart_painter.h），不按图符缩放，字不变形。
    void setChart(const ChartStyle &style, const QSizeF &frame);
    bool isChart() const { return chart_; }
    // 运行时的曲线数据；endMs 大于 0 时横轴按时刻写（实时曲线）。编辑时画示意数据。
    void setChartSeries(const QList<ChartSeries> &series, qint64 endMs);
    const QList<ChartSeries> &chartSeries() const { return chartSeries_; }
    // 信号表格（用户 2026-11-23）按 frame 的尺寸画（table_painter.h），不按图符缩放，字不变形。
    // format 是实时值的显示格式，编辑时画示意值用。运行时各行的值来自 setDisplayState 的
    // rowTexts、rowLamps。
    void setTable(const TableStyle &style, const AnalogTextFormat &format, const QSizeF &frame);
    // 只换表格的行（点表的描述、单位到了），尺寸不变。
    void setTableStyle(const TableStyle &style);
    bool isTable() const { return table_; }
    // 画的表格配置（描述、单位留空的行已按点表补上）；自检用。
    const TableStyle &tableStyle() const { return tableStyle_; }
    // 会动的动态元件：按功率推动画相位（风机叶片、储能充放电箭头、光伏板光带、潮流方向的人字），
    // seconds 是距上次的时间；不动时返回 false。
    bool advanceAnimation(qreal seconds);

    // 图形在图元坐标里的矩形，左上角为原点。
    QRectF symbolRect() const;
    // 图形在场景里的外框（含旋转、缩放）。
    QRectF sceneSymbolRect() const;
    int portCount() const;
    QPointF portScenePos(int portIndex) const;
    // 端子向外的单位方向，场景坐标。图元没有旋转，所以就是端子表里的方向。
    QPointF portScenePortDir(int portIndex) const;
    int portAt(const QPointF &scenePos) const;

protected:
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    QVariant itemChange(GraphicsItemChange change, const QVariant &value) override;

private:
    friend class NameLabelItem;
    friend class WiringScene;

    void attachNameLabel(NameLabelItem *label);
    void detachNameLabel();
    QRectF manualBadgeRect() const;
    symbols::SymbolState shownState() const;
    void paintRuntime(QPainter *painter);
    void paintManualBadge(QPainter *painter);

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
    bool signTagged_;
    bool flashOn_;
    NameLabelItem *nameLabel_;
    bool chart_;
    ChartStyle chartStyle_;
    QSizeF chartFrame_;
    QList<ChartSeries> chartSeries_;
    qint64 chartEndMs_;
    bool table_;
    TableStyle tableStyle_;
    AnalogTextFormat tableFormat_;
    qreal animAngle_;
};

} // namespace canvas
} // namespace arp

#endif
