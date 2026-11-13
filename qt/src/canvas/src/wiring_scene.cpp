#include "arp/canvas/wiring_scene.h"

#include "wiring_route.h"

#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"
#include "arp/canvas/chart_schema_records.h"
#include "arp/canvas/signal_point_records.h"

#include <QBrush>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QVector>
#include <QStyleOptionGraphicsItem>

namespace arp {
namespace canvas {

namespace {

// 名称标注的尺寸与位置：竖向图元的名称在右侧，横向母线的名称在上方。
const qreal kLabelGap = 4.0;
const qreal kLabelWidth = 96.0;
const qreal kBusLabelWidth = 120.0;
const qreal kLabelHeight = 16.0;
// 端子小圆点的半径，以及鼠标命中端子的距离。
const qreal kPortDotRadius = 2.0;
const qreal kPortHitRadius = 8.0;
// 运行外观（docs/ui/sld-style.md）：设备编号 14pt 白字，遥测值写在名称下方一行；闪烁暗相的透明度。
const qreal kRuntimeLabelWidth = 120.0;
const qreal kRuntimeLabelHeight = 22.0;
const qreal kBlinkDimOpacity = 0.15;
const int kRuntimeLabelPointSize = 14;

const qint64 kCurveRealtimeGraId = 3001;
const qint64 kCurveHistGraId = 3002;
const qint64 kCurveStatGraId = 3003;

// 没有 GRAID 的曲线元素，按图表类型补 GRAID，与曲线统计目录对齐。
qint64 graIdForElement(const CanvasElement &element)
{
    if (element.graId != 0) {
        return element.graId;
    }
    switch (element.chart.kind) {
    case ChartElementKind::RealtimeCurve:
        return kCurveRealtimeGraId;
    case ChartElementKind::HistoryCurve:
        return kCurveHistGraId;
    case ChartElementKind::StatisticChart:
        return kCurveStatGraId;
    case ChartElementKind::None:
        break;
    }
    return 0;
}

// 连线颜色取端点设备的电压色：接在变压器下端（低压侧）的连线取低压侧电压；
// 两端都没有电压时用深底墨色。
qreal endpointVoltage(const NodeGraphicsItem *node, int port)
{
    const symbols::SymbolLook &look = node->look();
    if (look.lowVoltageKv > 0.0 && port == 1) {
        return look.lowVoltageKv;
    }
    return look.voltageKv;
}

QColor wireColor(const NodeGraphicsItem *from, int fromPort, const NodeGraphicsItem *to, int toPort)
{
    qreal kv = endpointVoltage(from, fromPort);
    if (kv <= 0.0) {
        kv = endpointVoltage(to, toPort);
    }
    if (kv > 0.0 && arp::ui::SymbolColors::hasVoltage(kv)) {
        return arp::ui::SymbolColors::voltage(kv);
    }
    return arp::ui::SymbolColors::ink(true);
}

QGraphicsLineItem *createRubberBand(WiringScene *scene, const QPointF &from, const QPointF &to)
{
    QGraphicsLineItem *line = new QGraphicsLineItem(QLineF(from, to));
    line->setPen(QPen(arp::ui::SymbolColors::wire(scene->darkCanvas()), 2.0));
    scene->addItem(line);
    return line;
}

} // namespace

NodeGraphicsItem::NodeGraphicsItem(const QString &elementId,
                                   const QString &label,
                                   qint64 graId,
                                   QGraphicsItem *parent)
    : QGraphicsItem(parent),
      elementId_(elementId),
      label_(label),
      graId_(graId),
      symbolState_(symbols::SymbolState::Normal),
      nameVisible_(true),
      decisionFillActive_(false),
      decisionBlink_(false),
      decisionLampOn_(false),
      decisionHidden_(false),
      decisionMorphFileId_(0),
      length_(0.0),
      runtime_(false),
      hasDisplay_(false),
      flashOn_(true),
      nameBoundsValid_(false)
{
    info_ = symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId_));
    terminals_ = info_.terminals;
    setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);
}

// 场景析构时 WiringScene 部分已经拆掉，qobject_cast 取不到它，也就不碰已销毁的索引。
NodeGraphicsItem::~NodeGraphicsItem() {
    WiringScene *ws = qobject_cast<WiringScene *>(scene());
    if (ws != 0) {
        ws->unindexNode(this);
    }
}

QRectF NodeGraphicsItem::symbolRect() const
{
    // 未知 GRAID 不画图形，只保留名称，尺寸取默认的 48 方块，便于选中。
    QSizeF size = info_.kind == symbols::SymbolKindNone ? QSizeF(48.0, 48.0) : info_.size;
    if (length_ > 0.0 && size.width() >= 2.0 * size.height()) {
        size.setWidth(length_);
    }
    return QRectF(QPointF(0.0, 0.0), size);
}

QRectF NodeGraphicsItem::labelRect() const
{
    const QRectF body = symbolRect();
    if (body.width() >= 2.0 * body.height()) {
        // 母线名称放在左端上方，避开母线下方挂接的元件。
        if (runtime_) {
            return QRectF(body.left(), body.top() - kRuntimeLabelHeight - 6.0, kRuntimeLabelWidth * 1.5,
                          kRuntimeLabelHeight);
        }
        return QRectF(body.left(), body.top() - kLabelHeight - kLabelGap, kBusLabelWidth, kLabelHeight);
    }
    if (runtime_ && info_.kind == symbols::SymbolKindFeeder) {
        // 运行外观：馈线名称在箭头下方居中，避开右侧的分支设备。
        return QRectF(body.center().x() - kRuntimeLabelWidth, body.bottom() + 4.0, kRuntimeLabelWidth * 2.0,
                      kRuntimeLabelHeight);
    }
    if (runtime_) {
        return QRectF(body.right() + 8.0, body.center().y() - kRuntimeLabelHeight / 2.0, kRuntimeLabelWidth,
                      kRuntimeLabelHeight);
    }
    return QRectF(body.right() + kLabelGap, body.center().y() - kLabelHeight / 2.0, kLabelWidth, kLabelHeight);
}

QRectF NodeGraphicsItem::valueRect() const
{
    const QRectF label = labelRect();
    return QRectF(label.left(), label.bottom(), kRuntimeLabelWidth, kRuntimeLabelHeight);
}

QString NodeGraphicsItem::labelText() const
{
    QString text = label_;
    if (decisionLampOn_) {
        text += QString::fromLatin1("\nON");
    }
    if (decisionMorphFileId_ > 0) {
        text += QString::fromLatin1("\nF%1").arg(decisionMorphFileId_);
    }
    return text;
}

// 量字要逐个字号试，boundingRect 又调用得极频繁，量一次记下；名称、外观、长度变了才重量。
QRectF NodeGraphicsItem::nameBounds() const
{
    if (!nameVisible_ || label_.isEmpty() || runtime_) {
        return QRectF();
    }
    if (!nameBoundsValid_) {
        nameBounds_ = symbols::SymbolRenderer::nameBounds(labelRect(), labelText(), QFont());
        nameBoundsValid_ = true;
    }
    return nameBounds_;
}

void NodeGraphicsItem::nameChanging()
{
    prepareGeometryChange();
    nameBoundsValid_ = false;
}

QRectF NodeGraphicsItem::boundingRect() const
{
    QRectF r = symbolRect().adjusted(-kPortHitRadius, -kPortHitRadius, kPortHitRadius, kPortHitRadius);
    if (nameVisible_ && !label_.isEmpty()) {
        r = r.united(labelRect()).united(nameBounds());
    }
    if (runtime_) {
        r = r.united(valueRect());
    }
    return r;
}

// 编辑时鼠标只认图形（含端子一圈）和名称实际的字；名称框里没字的空白不挡住压在下面的图元，
// 旁边放的文字也点得中。
QPainterPath NodeGraphicsItem::shape() const
{
    if (runtime_) {
        return QGraphicsItem::shape();
    }
    QPainterPath path;
    path.addRect(symbolRect().adjusted(-kPortHitRadius, -kPortHitRadius, kPortHitRadius, kPortHitRadius));
    const QRectF name = nameBounds();
    if (!name.isEmpty()) {
        path.addRect(name.adjusted(-2.0, -2.0, 2.0, 2.0));
    }
    path.setFillRule(Qt::WindingFill);
    return path;
}

int NodeGraphicsItem::portCount() const
{
    return terminals_.size();
}

QPointF NodeGraphicsItem::portScenePos(int portIndex) const
{
    const QRectF body = symbolRect();
    if (portIndex < 0 || portIndex >= portCount()) {
        return mapToScene(body.center());
    }
    const QPointF pos = terminals_.at(portIndex).pos;
    return mapToScene(QPointF(body.width() * pos.x(), body.height() * pos.y()));
}

QPointF NodeGraphicsItem::portScenePortDir(int portIndex) const
{
    if (portIndex < 0 || portIndex >= portCount()) {
        return QPointF(0.0, -1.0);
    }
    return terminals_.at(portIndex).dir;
}

int NodeGraphicsItem::portAt(const QPointF &scenePos) const
{
    const QPointF local = mapFromScene(scenePos);
    const QRectF body = symbolRect();
    for (int i = 0; i < portCount(); ++i) {
        const QPointF pos = terminals_.at(i).pos;
        const QPointF terminal(body.width() * pos.x(), body.height() * pos.y());
        if (QLineF(local, terminal).length() < kPortHitRadius) {
            return i;
        }
    }
    return -1;
}

void NodeGraphicsItem::setSymbolState(symbols::SymbolState state)
{
    symbolState_ = state;
    update();
}

void NodeGraphicsItem::setNameVisible(bool visible)
{
    nameChanging();
    nameVisible_ = visible;
    update();
}

int NodeGraphicsItem::busTapCount(qreal length)
{
    // 每 200 像素一个分接，至少 5 个，与缺省母线（480 长、5 个分接）兼容。
    const int n = static_cast<int>(length / 200.0);
    return n < 5 ? 5 : n;
}

void NodeGraphicsItem::setLook(const symbols::SymbolLook &look, qreal length)
{
    nameChanging();
    look_ = look;
    length_ = length;
    terminals_ = info_.terminals;
    const QSizeF size = info_.size;
    if (length_ > 0.0 && size.width() >= 2.0 * size.height() && terminals_.size() >= 2) {
        // 伸长的母线：保留两端，上下各 n 个分接均匀分布在每段中点。
        QVector<symbols::SymbolTerminal> taps;
        taps.append(terminals_.at(0));
        taps.append(terminals_.at(1));
        const int n = busTapCount(length_);
        for (int side = 0; side < 2; ++side) {
            for (int k = 0; k < n; ++k) {
                symbols::SymbolTerminal t;
                t.pos = QPointF((k + 0.5) / n, side == 0 ? 0.0 : 1.0);
                t.dir = QPointF(0.0, side == 0 ? -1.0 : 1.0);
                taps.append(t);
            }
        }
        terminals_ = taps;
    }
    update();
}

void NodeGraphicsItem::setRuntime(bool runtime)
{
    nameChanging();
    runtime_ = runtime;
    // 不改 look_.onDark：编辑时它跟画布（setLook 带进来的黑底或浅底），运行外观在 paintRuntime
    // 里按黑底画。 运行画面只读：不能拖动、不显示选中框。
    setFlag(QGraphicsItem::ItemIsMovable, !runtime);
    setFlag(QGraphicsItem::ItemIsSelectable, !runtime);
    update();
}

void NodeGraphicsItem::setDisplayState(const DisplayState &state)
{
    display_ = state;
    hasDisplay_ = true;
    if (isVisible() != display_.visible) {
        setVisible(display_.visible);
    }
    update();
}

void NodeGraphicsItem::setFlashPhase(bool on)
{
    if (flashOn_ == on) {
        return;
    }
    flashOn_ = on;
    if (isBlinking()) {
        update();
    }
}

symbols::SymbolState NodeGraphicsItem::shownState() const
{
    if (!hasDisplay_) {
        return symbolState_;
    }
    // 通讯中断时照样按最后的位置、灯的亮灭画，提示靠白底块（sld-runtime 第 3、4 节）。
    if (info_.kind == symbols::SymbolKindSignalLamp) {
        // 信号灯：动作（灯亮）为红，复归为绿（sld-style 第 8 节）。
        return display_.lampOn ? symbols::SymbolState::Closed : symbols::SymbolState::Open;
    }
    switch (display_.position) {
    case SwitchPosition::Open:
        return symbols::SymbolState::Open;
    case SwitchPosition::Closed:
        return symbols::SymbolState::Closed;
    case SwitchPosition::Indeterminate:
        return symbols::SymbolState::Indeterminate;
    case SwitchPosition::Unknown:
        break;
    }
    return symbols::SymbolState::Normal;
}

void NodeGraphicsItem::paintRuntime(QPainter *painter)
{
    const QRectF body = symbolRect();
    painter->save();
    if (isBlinking() && !flashOn_) {
        painter->setOpacity(kBlinkDimOpacity);
    }
    symbols::SymbolLook look = look_;
    look.onDark = true;
    look.tagged = look_.tagged || (hasDisplay_ && display_.tagged);
    // 通讯中断提示（sld-runtime 第 3、4 节）：开关和状态信号画在白底块上，底块比图形大一圈，不闪；
    // 数值量只把数换成 ***（第 5 节）。
    const bool interrupted = hasDisplay_ && display_.interrupted;
    if (interrupted && display_.text.isEmpty()) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(arp::ui::SymbolColors::interruptedBlock());
        painter->drawRect(body.adjusted(-4.0, -4.0, 4.0, 4.0));
        // 白底块上按浅底画：线条用深色墨，合红分绿不变；黄、青这些电压色在白底上看不清。
        look.onDark = false;
    }
    // 显示策略的背景决策（底色）和颜色决策（图形颜色）；通讯中断时不用，开关类的颜色不由策略定。
    const bool policyColors = hasDisplay_ && !interrupted;
    if (policyColors && display_.fillColor.isValid()) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(display_.fillColor);
        painter->drawRoundedRect(body.adjusted(-4.0, -4.0, 4.0, 4.0), 4.0, 4.0);
    }
    if (policyColors && display_.strokeColor.isValid() && info_.stateCount < 3) {
        look.inkOverride = display_.strokeColor;
    }
    symbols::SymbolRenderer::paint(painter, static_cast<symbols::SymbolKind>(graId_), shownState(), body, look);

    QFont font = painter->font();
    font.setPointSize(kRuntimeLabelPointSize);
    painter->setFont(font);
    // 运行外观只标设备编号和主要设备名；避雷器不标名称（与参考画面一致，避免挤在分支旁）。
    const bool showName = nameVisible_ && !label_.isEmpty() && info_.kind != symbols::SymbolKindArrester;
    if (showName) {
        const bool horizontal = body.width() >= 2.0 * body.height();
        QFont nameFont = font;
        if (horizontal) {
            // 母线名：16pt 粗体，放在左端上方（sld-style 第 6 节）。
            nameFont.setPointSize(16);
            nameFont.setBold(true);
        }
        painter->setFont(nameFont);
        painter->setPen(QColor(255, 255, 255));
        const Qt::Alignment align = info_.kind == symbols::SymbolKindFeeder ? Qt::AlignHCenter : Qt::AlignLeft;
        painter->drawText(labelRect(), align | Qt::AlignVCenter | Qt::TextDontClip, label_);
        painter->setFont(font);
    }
    if (hasDisplay_ && !display_.text.isEmpty()) {
        // 遥测值（sld-runtime 第 5 节）：白字；通讯中断时是 ***；越限反色，只在越限未复归时。
        const QRectF box = valueRect();
        if (display_.overLimit && !interrupted) {
            const qreal w = QFontMetricsF(font).horizontalAdvance(display_.text) + 8.0;
            painter->setPen(Qt::NoPen);
            painter->setBrush(arp::ui::StatusColors::background(arp::ui::StatusTone::Alarm, true));
            painter->drawRect(QRectF(box.left(), box.top(), w, box.height()));
            painter->setPen(QColor(0, 0, 0));
        } else {
            painter->setPen(QColor(255, 255, 255));
        }
        painter->drawText(box.adjusted(4.0, 0.0, 0.0, 0.0), Qt::AlignLeft | Qt::AlignVCenter, display_.text);
    }
    painter->restore();
}

void NodeGraphicsItem::applyDecisionEffect(const DecisionPreviewStyle &style)
{
    nameChanging();
    decisionHidden_ = !style.visible;
    decisionFillActive_ = style.fillColor.isValid();
    decisionFill_ = style.fillColor;
    decisionBlink_ = style.blink;
    decisionLampOn_ = style.lampOn;
    decisionMorphFileId_ = style.morphFileId;
    setVisible(!decisionHidden_);
    update();
}

void NodeGraphicsItem::resetDecisionEffect()
{
    nameChanging();
    decisionHidden_ = false;
    decisionFillActive_ = false;
    decisionBlink_ = false;
    decisionLampOn_ = false;
    decisionMorphFileId_ = 0;
    setVisible(true);
    update();
}

void NodeGraphicsItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget)
{
    Q_UNUSED(option);
    Q_UNUSED(widget);
    if (runtime_) {
        paintRuntime(painter);
        return;
    }
    const QRectF body = symbolRect();
    if (decisionBlink_ || decisionFillActive_) {
        // 决策闪烁与预览底色画在图形底下，颜色由决策配置给出。
        const QColor fill = decisionBlink_ ? QColor(255, 235, 180) : decisionFill_;
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawRoundedRect(body.adjusted(-4.0, -4.0, 4.0, 4.0), 4.0, 4.0);
    }
    symbols::SymbolRenderer::paint(painter, static_cast<symbols::SymbolKind>(graId_), symbolState_, body, look_);

    painter->setPen(Qt::NoPen);
    painter->setBrush(arp::ui::SymbolColors::wire(look_.onDark));
    for (int i = 0; i < portCount(); ++i) {
        const QPointF pos = terminals_.at(i).pos;
        painter->drawEllipse(QPointF(body.width() * pos.x(), body.height() * pos.y()),
                             kPortDotRadius, kPortDotRadius);
    }

    if (nameVisible_ && !label_.isEmpty()) {
        symbols::SymbolRenderer::paintName(painter, labelRect(), labelText(), look_);
    }
    if (isSelected()) {
        painter->setPen(QPen(arp::ui::Palette::highlight(), 1.0, Qt::DashLine));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(body.adjusted(-3.0, -3.0, 3.0, 3.0));
    }
}

QVariant NodeGraphicsItem::itemChange(GraphicsItemChange change, const QVariant &value)
{
    if (change == ItemSceneChange) {
        WiringScene *from = qobject_cast<WiringScene *>(scene());
        if (from != 0) {
            from->unindexNode(this);
        }
        WiringScene *to = qobject_cast<WiringScene *>(value.value<QGraphicsScene *>());
        if (to != 0) {
            to->indexNode(this);
        }
    } else if (change == ItemPositionHasChanged) {
        WiringScene *ws = qobject_cast<WiringScene *>(scene());
        if (ws != 0) {
            ws->syncElementPosition(elementId_, pos().x(), pos().y());
            ws->refreshWires();
        }
    }
    return QGraphicsItem::itemChange(change, value);
}

WiringScene::WiringScene(QObject *parent)
    : QGraphicsScene(parent),
      document_(0),
      wireStartNode_(0),
      wireStartPort_(-1),
      wireRubberBand_(0),
      symbolNamesVisible_(true),
      idCounter_(1),
      runtimeLook_(false),
      flashOn_(true),
      darkCanvas_(false)
{
    setSceneRect(-520.0, -80.0, 1040.0, 1000.0);
}

void WiringScene::setDarkCanvas(bool dark)
{
    darkCanvas_ = dark;
    if (!runtimeLook_) {
        // 黑底与运行画面同一个纯黑（sld-style 第 1 节）。
        setBackgroundBrush(dark ? QBrush(QColor(0, 0, 0)) : QBrush());
    }
    rebuildFromDocument();
}

// 局部重画（拖动、框选）只重画变了的那几块。系统缩放是小数（125%、150%）时，重画区的边落在
// 设备像素中间：开着抗锯齿的铺底只盖住边上像素的一部分，底下视口的纸面白底（QAbstractScrollArea
// 先按 Base 色铺满）和图元原来留下的颜色就透出来，成了一道道半透的残线，拖动时就是「残影」。
// 整幅重画时没有这样的边，所以只在局部重画里出现。铺底关掉抗锯齿，并向外多铺两个逻辑像素，
// 实际范围由画笔的裁剪限在本次重画的设备像素里，边上的像素整个盖住，与整幅重画一致。
void WiringScene::drawBackground(QPainter *painter, const QRectF &rect) {
    const QBrush brush = backgroundBrush();
    if (brush.style() == Qt::NoBrush) {
        return;
    }
    const qreal zoom = painter->worldTransform().m11();
    const qreal pad = 2.0 / (qAbs(zoom) > 0.0 ? qAbs(zoom) : 1.0);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setBrushOrigin(0, 0);
    painter->fillRect(rect.adjusted(-pad, -pad, pad, pad), brush);
    painter->restore();
}

void WiringScene::setDocument(CanvasDocument *document)
{
    document_ = document;
    rebuildFromDocument();
}

void WiringScene::clearSceneItems()
{
    clear();
    nodes_.clear();
    wireRubberBand_ = 0;
    wireStartNode_ = 0;
    wireStartPort_ = -1;
    selectedElementId_.clear();
    wireItems_.clear();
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
        NodeGraphicsItem *node = new NodeGraphicsItem(element.id, element.label, graIdForElement(element));
        node->setPos(element.x, element.y);
        node->setNameVisible(symbolNamesVisible_);
        symbols::SymbolLook look;
        look.onDark = darkCanvas_;
        look.voltageKv = element.voltageKv;
        look.lowVoltageKv = element.lowVoltageKv;
        look.handcart = element.handcart;
        node->setLook(look, element.length);
        node->setOpacity(qBound(0, element.opacity, 100) / 100.0);
        node->setRuntime(runtimeLook_);
        node->setToolTip(toolTipFor(element));
        addItem(node);
    }
    const QList<CanvasWire> &wires = document_->sceneData().wires();
    for (int i = 0; i < wires.size(); ++i) {
        addWireItem(wires.at(i));
    }
    refreshWires();
}

QGraphicsPathItem *WiringScene::addWireItem(const CanvasWire &wire)
{
    QGraphicsPathItem *item = new QGraphicsPathItem();
    item->setPen(QPen(arp::ui::SymbolColors::wire(darkCanvas_), 2.0));
    item->setZValue(-1.0);
    addItem(item);
    wireItems_.insert(wire.id, item);
    return item;
}

void WiringScene::refreshWires()
{
    if (document_ == 0) {
        return;
    }
    const QList<CanvasWire> &wires = document_->sceneData().wires();
    for (int i = 0; i < wires.size(); ++i) {
        const CanvasWire &wire = wires.at(i);
        QGraphicsPathItem *item = wireItems_.value(wire.id, 0);
        if (item == 0) {
            continue;
        }
        NodeGraphicsItem *fromNode = findNode(wire.fromElementId);
        NodeGraphicsItem *toNode = findNode(wire.toElementId);
        if (fromNode == 0 || toNode == 0) {
            item->setVisible(false);
            continue;
        }
        // 黑底（运行画面、组态黑底画布）连线按两端设备的电压等级着色；浅底用统一的连线色。
        if (runtimeLook_ || darkCanvas_) {
            item->setPen(QPen(wireColor(fromNode, wire.fromPort, toNode, wire.toPort), 2.0));
        } else {
            item->setPen(QPen(arp::ui::SymbolColors::wire(darkCanvas_), 2.0));
        }
        const QPolygonF route = orthogonalRoute(fromNode->portScenePos(wire.fromPort),
                                                fromNode->portScenePortDir(wire.fromPort),
                                                toNode->portScenePos(wire.toPort),
                                                toNode->portScenePortDir(wire.toPort));
        QPainterPath path;
        path.addPolygon(route);
        item->setPath(path);
        item->setVisible(true);
    }
}

NodeGraphicsItem *WiringScene::findNode(const QString &elementId) const
{
    return nodes_.value(elementId, 0);
}

void WiringScene::indexNode(NodeGraphicsItem *node) { nodes_.insert(node->elementId(), node); }

void WiringScene::unindexNode(NodeGraphicsItem *node) {
    NodeIndex::iterator it = nodes_.find(node->elementId());
    if (it != nodes_.end() && it.value() == node) {
        nodes_.erase(it);
    }
}

void WiringScene::setPointNames(PointTableKind kind, const QHash<qint64, QString> &names) {
    pointNames_.insert(static_cast<int>(kind), names);
    refreshToolTips();
}

QString WiringScene::pointName(PointTableKind kind, qint64 signalId,
                               const QString &fallback) const {
    const QString name = pointNames_.value(static_cast<int>(kind)).value(signalId);
    if (!name.isEmpty()) {
        return name;
    }
    if (!fallback.isEmpty()) {
        return fallback;
    }
    // 既没有库里的描述、也没有绑点时记下的名称，只能给表和信号号。
    return tr("%1 %2").arg(pointTableTitle(kind)).arg(signalId);
}

QString WiringScene::toolTipFor(const CanvasElement &element) const {
    const PointBinding *binding = document_->sceneData().bindingForElement(element.id);
    if (binding != 0 && binding->signalId > 0) {
        return pointName(binding->tableKind, binding->signalId, binding->signalName);
    }
    if (element.chart.kind != ChartElementKind::None && element.chart.analogSignalId > 0) {
        return pointName(PointTableKind::RtAnalog, element.chart.analogSignalId, QString());
    }
    return QString();
}

void WiringScene::refreshToolTips() {
    if (document_ == 0) {
        return;
    }
    const QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        NodeGraphicsItem *node = findNode(elements.at(i).id);
        if (node != 0) {
            node->setToolTip(toolTipFor(elements.at(i)));
        }
    }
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
        // 格式 @sym:组:图元|名称。图元即 GRAID，与 arp::symbols::SymbolKind 同值。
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
        element.graId = graIdForElement(element);
        element.kind = element.label;
    }
    document_->sceneData().elements().append(element);
    NodeGraphicsItem *node = new NodeGraphicsItem(element.id, element.label, element.graId);
    node->setPos(scenePos);
    node->setNameVisible(symbolNamesVisible_);
    symbols::SymbolLook look;
    look.onDark = darkCanvas_;
    node->setLook(look, element.length);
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
    wireRubberBand_ = createRubberBand(this, node->portScenePos(portIndex), node->portScenePos(portIndex));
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

    CanvasWire wire;
    wire.id = nextWireId();
    wire.layerId = layerIdForNewItems();
    wire.fromElementId = wireStartNode_->elementId();
    wire.fromPort = wireStartPort_;
    wire.toElementId = node->elementId();
    wire.toPort = portIndex;
    document_->sceneData().wires().append(wire);
    addWireItem(wire);
    refreshWires();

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

void WiringScene::setElementState(const QString &elementId, symbols::SymbolState state)
{
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0) {
        node->setSymbolState(state);
    }
}

void WiringScene::setSymbolNamesVisible(bool visible)
{
    symbolNamesVisible_ = visible;
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        it.value()->setNameVisible(visible);
    }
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

void WiringScene::setRuntimeLook(bool runtime)
{
    runtimeLook_ = runtime;
    // 运行画面背景固定纯黑，不跟随调色板（sld-style 第 1、10 节）。
    setBackgroundBrush(runtime || darkCanvas_ ? QBrush(QColor(0, 0, 0)) : QBrush());
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        it.value()->setRuntime(runtime);
    }
    refreshWires();
}

void WiringScene::applyDisplayState(const DisplayState &state)
{
    NodeGraphicsItem *node = findNode(state.elementId);
    if (node != 0) {
        node->setFlashPhase(flashOn_);
        node->setDisplayState(state);
    }
}

void WiringScene::setFlashPhase(bool on)
{
    flashOn_ = on;
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        it.value()->setFlashPhase(on);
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
