#include "arp/canvas/wiring_scene.h"

#include "wiring_route.h"

#include "arp/canvas/control_action.h"
#include "arp/canvas/element_geometry.h"
#include "arp/canvas/name_label_item.h"
#include "arp/canvas/shape_item.h"
#include "arp/symbols/symbol_kind_info.h"
#include "arp/symbols/symbol_renderer.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"
#include "arp/canvas/analog_text.h"
#include "arp/canvas/chart_schema_records.h"
#include "arp/canvas/signal_point_records.h"

#include <QBrush>
#include <QDateTime>
#include <QFont>
#include <QFontMetricsF>
#include <QGraphicsLineItem>
#include <QGraphicsPathItem>
#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QPen>
#include <QSet>
#include <QVector>
#include <QStyleOptionGraphicsItem>
#include <QTimer>
#include <QTransform>

#include <cmath>

namespace arp {
namespace canvas {

namespace {

// 端子小圆点的半径，以及鼠标命中端子的距离。
const qreal kPortDotRadius = 2.0;
const qreal kPortHitRadius = 8.0;
// 名称标注压在自己的图元上面、下一个图元下面（图元的 Z 值按次序每个加 1）。
const qreal kLabelZOffset = 0.5;
// 人工置数、封锁的小方牌边长（场景单位），挂在图形左侧、与图形顶边对齐，隔开 2。
const qreal kManualBadge = 18.0;
const qreal kManualBadgeGap = 2.0;

// 连线图元上记连线号的数据键（QGraphicsItem::data）。
const int kWireIdKey = 0x5752;
// 连线的缺省线宽（场景单位），和鼠标点中连线的宽度。
const qreal kWireDefaultWidth = 2.0;
const qreal kWireHitWidth = 8.0;

/* 连线：可以点选（编辑画面上设线宽、线型、颜色）。点中的范围比线宽宽一些，选中时在线下面
 * 铺一层选中色，不画 Qt 缺省的虚线外框（L 形连线的外框是一大块矩形）。 */
class WireItem : public QGraphicsPathItem {
public:
    explicit WireItem(const QString &id) { setData(kWireIdKey, id); }

    QPainterPath shape() const override
    {
        QPainterPathStroker stroker;
        stroker.setWidth(qMax(kWireHitWidth, pen().widthF()));
        return stroker.createStroke(path());
    }

    QRectF boundingRect() const override
    {
        const qreal pad = qMax(kWireHitWidth, pen().widthF()) / 2.0 + 2.0;
        return path().boundingRect().adjusted(-pad, -pad, pad, pad);
    }

    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override
    {
        QStyleOptionGraphicsItem plain(*option);
        plain.state &= ~QStyle::State_Selected;
        if (isSelected()) {
            painter->save();
            const WiringScene *ws = qobject_cast<const WiringScene *>(scene());
            QColor glow = arp::ui::SymbolColors::editSelection(ws == nullptr || ws->darkCanvas());
            glow.setAlpha(150);
            painter->setPen(QPen(glow, pen().widthF() + 6.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->drawPath(path());
            painter->restore();
        }
        QGraphicsPathItem::paint(painter, &plain, widget);
    }
};

const int kAnimationMs = 100;
// 编辑画面预览决策的闪烁时翻相位的节拍，同运行画面（sld_refresher 的 500 ms，
// NS3000 画面刷新的缺省周期）。
const int kPreviewFlashMs = 500;
const qint64 kCurveRealtimeGraId = 3001;
const qint64 kCurveHistGraId = 3002;
const qint64 kCurveStatGraId = 3003;

// 「系统时间」控件显示的时刻。
QString systemTimeText() {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"));
}

// 没有 GRAID 的曲线元素，按图表类型补 GRAID，与曲线统计目录对齐。
qint64 graIdForElement(const Element &element)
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

NodeGraphicsItem::NodeGraphicsItem(const QString &elementId, const QString &label, qint64 graId,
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
      signTagged_(false),
      flashOn_(true),
      nameLabel_(0),
      chart_(false),
      chartEndMs_(0),
      table_(false),
      animAngle_(0.0) {
    info_ = symbols::SymbolKindTable::info(static_cast<symbols::SymbolKind>(graId_));
    terminals_ = info_.terminals;
    setFlags(QGraphicsItem::ItemIsMovable | QGraphicsItem::ItemIsSelectable | QGraphicsItem::ItemSendsGeometryChanges);
}

// 场景析构时 WiringScene 部分已经拆掉，qobject_cast 取不到它，也就不碰已销毁的索引。
// 名称标注随图元一起删（它是场景里的顶层项，删掉时自己离开场景）。
NodeGraphicsItem::~NodeGraphicsItem() {
    WiringScene *ws = qobject_cast<WiringScene *>(scene());
    if (ws != 0) {
        ws->unindexNode(this);
    }
    if (nameLabel_ != 0) {
        NameLabelItem *label = nameLabel_;
        nameLabel_ = 0;
        label->m_node = 0;
        delete label;
    }
}

void NodeGraphicsItem::attachNameLabel(NameLabelItem *label) { nameLabel_ = label; }

void NodeGraphicsItem::detachNameLabel() {
    if (nameLabel_ != 0) {
        nameLabel_->m_node = 0;
        nameLabel_ = 0;
    }
}

QRectF NodeGraphicsItem::symbolRect() const
{
    // 未知 GRAID 不画图形，只保留名称，尺寸取默认的 48 方块，便于选中。
    if (chart_ || table_) {
        return QRectF(QPointF(0.0, 0.0), chartFrame_);
    }
    QSizeF size = info_.kind == symbols::SymbolKindNone ? QSizeF(48.0, 48.0) : info_.size;
    // 设成手车的断路器按手车开关的缺省尺寸画（sld-style 第 4.1 节：手车 64、断路器 56）。
    if (look_.handcart && info_.baseKind == symbols::SymbolKindBreaker) {
        size = symbols::SymbolKindTable::info(info_.kind == symbols::SymbolKindBreakerHorizontal
                                                  ? symbols::SymbolKindHandcartHorizontal
                                                  : symbols::SymbolKindHandcart)
                   .size;
    }
    if (length_ > 0.0 && size.width() >= 2.0 * size.height()) {
        size.setWidth(length_);
    }
    return QRectF(QPointF(0.0, 0.0), size);
}

QRectF NodeGraphicsItem::sceneSymbolRect() const { return mapRectToScene(symbolRect()); }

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

QRectF NodeGraphicsItem::boundingRect() const
{
    const QRectF r =
        symbolRect().adjusted(-kPortHitRadius, -kPortHitRadius, kPortHitRadius, kPortHitRadius);
    // 运行画面上图形左侧要放得下人工置数、封锁的小方牌。
    return runtime_ ? r.united(manualBadgeRect()) : r;
}

QRectF NodeGraphicsItem::manualBadgeRect() const {
    const QRectF body = symbolRect();
    return QRectF(body.left() - kManualBadge - kManualBadgeGap, body.top(), kManualBadge,
                  kManualBadge);
}

// 鼠标认图形和端子一圈；名称是单独的标注，点名称选中的是标注。
QPainterPath NodeGraphicsItem::shape() const {
    QPainterPath path;
    path.addRect(boundingRect());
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

void NodeGraphicsItem::setChart(const ChartStyle &style, const QSizeF &frame) {
    prepareGeometryChange();
    chart_ = true;
    chartStyle_ = style;
    chartFrame_ = frame;
    update();
}

void NodeGraphicsItem::setTable(const TableStyle &style, const AnalogTextFormat &format,
                                const QSizeF &frame) {
    prepareGeometryChange();
    table_ = true;
    tableStyle_ = style;
    tableFormat_ = format;
    chartFrame_ = frame;
    update();
}

void NodeGraphicsItem::setTableStyle(const TableStyle &style) {
    if (!table_ || tableStyle_ == style) {
        return;
    }
    tableStyle_ = style;
    update();
}

void NodeGraphicsItem::setChartSeries(const QList<ChartSeries> &series, qint64 endMs) {
    chartSeries_ = series;
    chartEndMs_ = endMs;
    update();
}

bool NodeGraphicsItem::advanceAnimation(qreal seconds) {
    if (!hasDisplay_ || !symbols::SymbolRenderer::isAnimatedGauge(info_.kind)) {
        return false;
    }
    // 速度按功率由 symbols 定（风机、光伏按出力，储能按充放电功率，潮流方向按功率），这里只按
    // 时间推相位。
    symbols::SymbolLook look = look_;
    look.gaugeHasValue = display_.hasValue;
    look.gaugeValue = display_.value;
    look.gaugeHasAux = display_.hasAux;
    look.gaugeAux = display_.auxValue;
    const qreal turns = symbols::SymbolRenderer::gaugeAnimationRate(info_.kind, look);
    if (turns <= 0.0) {
        return false;
    }
    animAngle_ = std::fmod(animAngle_ + 360.0 * turns * seconds, 360.0);
    update();
    return true;
}

void NodeGraphicsItem::setNameVisible(bool visible) {
    nameVisible_ = visible;
    if (nameLabel_ != 0) {
        nameLabel_->setNamesOn(visible);
    }
}

int NodeGraphicsItem::busTapCount(qreal length)
{
    // 每 200 像素一个分接，至少 5 个，与缺省母线（480 长、5 个分接）兼容。
    const int n = static_cast<int>(length / 200.0);
    return n < 5 ? 5 : n;
}

void NodeGraphicsItem::setLook(const symbols::SymbolLook &look, qreal length)
{
    prepareGeometryChange();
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
    // 长度变了图形外框跟着变，自动摆放的名称重新摆。
    if (nameLabel_ != 0) {
        nameLabel_->refresh();
    }
    update();
}

void NodeGraphicsItem::setRuntime(bool runtime)
{
    if (runtime_ == runtime) {
        return;
    }
    prepareGeometryChange();
    runtime_ = runtime;
    // 不改 look_.onDark：编辑时它跟画布（setLook 带进来的黑底或浅底），运行外观在 paintRuntime
    // 里按黑底画。 运行画面只读：不能拖动、不显示选中框。
    setFlag(QGraphicsItem::ItemIsMovable, !runtime);
    setFlag(QGraphicsItem::ItemIsSelectable, !runtime);
    if (nameLabel_ != 0) {
        nameLabel_->setRuntime(runtime);
    }
    update();
}

void NodeGraphicsItem::setDisplayState(const DisplayState &state)
{
    const QString oldText = hasDisplay_ ? display_.text : QString();
    display_ = state;
    hasDisplay_ = true;
    if (isVisible() != display_.visible) {
        setVisible(display_.visible);
    }
    update();
    // 遥测值写在名称标注下方：字变了才重新量（整屏变状态时不逐个量字）。
    if (nameLabel_ != 0) {
        if (display_.text != oldText) {
            nameLabel_->refresh();
        } else {
            nameLabel_->update();
        }
    }
}

void NodeGraphicsItem::clearDisplayState() {
    if (!hasDisplay_) {
        return;
    }
    display_ = DisplayState();
    hasDisplay_ = false;
    if (!decisionHidden_ && !isVisible()) {
        setVisible(true);
    }
    update();
    if (nameLabel_ != 0) {
        nameLabel_->refresh();
    }
}

void NodeGraphicsItem::setSignTagged(bool tagged) {
    if (signTagged_ == tagged) {
        return;
    }
    signTagged_ = tagged;
    update();
    if (nameLabel_ != 0) {
        nameLabel_->update();
    }
}

void NodeGraphicsItem::setFlashPhase(bool on)
{
    if (flashOn_ == on) {
        return;
    }
    flashOn_ = on;
    // 时间图元跟着闪烁的节拍（半秒）重画，画的是当前时间。
    if (graId_ == symbols::SymbolKindClock) {
        update();
    }
    if (isBlinking() || decisionBlink_) {
        update();
        if (nameLabel_ != 0) {
            nameLabel_->update();
        }
    }
}

bool NodeGraphicsItem::blinkHidden() const
{
    return (runtime_ ? isBlinking() : decisionBlink_) && !flashOn_;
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
    if (symbols::SymbolRenderer::isGauge(info_.kind)) {
        // 新能源动态元件：按刷新器给的两路遥测画；还没收到时按没数据画，数据不可信时字是 ***。
        symbols::SymbolLook look = look_;
        look.onDark = true;
        look.gaugeHasValue = hasDisplay_ && display_.hasValue;
        look.gaugeValue = hasDisplay_ ? display_.value : 0.0;
        look.overLimit = hasDisplay_ && display_.overLimit;
        look.gaugeMin = hasDisplay_ && display_.bidirectional ? -look.gaugeMax : 0.0;
        // 检修（挂牌、检修遥信）：动态元件画检修黄边框。
        look.tagged = look_.tagged || signTagged_ || (hasDisplay_ && display_.tagged);
        look.gaugeHasAux = hasDisplay_ && display_.hasAux;
        look.gaugeAux = hasDisplay_ ? display_.auxValue : 0.0;
        look.text = hasDisplay_ ? display_.text : QString();
        look.subText = hasDisplay_ ? display_.auxText : QString();
        look.animAngle = animAngle_;
        symbols::SymbolRenderer::paint(painter, info_.kind, symbols::SymbolState::Normal, body,
                                       look);
        paintManualBadge(painter);
        return;
    }
    if (symbols::SymbolRenderer::isDualNet(info_.kind)) {
        // 双网元件：两路网口按 A网、B网的状态画（没收到状态时按没关联画暗色），不铺白底块。
        symbols::SymbolLook look = look_;
        look.onDark = true;
        look.netStates[0] = hasDisplay_ ? display_.netA : symbols::NetUnknown;
        look.netStates[1] = hasDisplay_ ? display_.netB : symbols::NetUnknown;
        symbols::SymbolRenderer::paint(painter, info_.kind, symbols::SymbolState::Normal, body,
                                       look);
        paintManualBadge(painter);
        return;
    }
    if (table_) {
        // 信号表格：各行的值来自刷新器（DisplayState 的 rowTexts、rowLamps）；
        // 还没收到时按没数据画 --。
        QList<TableRowValue> values;
        for (int r = 0; r < tableStyle_.rows.size(); ++r) {
            TableRowValue value;
            if (hasDisplay_ && r < display_.rowTexts.size()) {
                value.text = display_.rowTexts.at(r);
                value.lamp = r < display_.rowLamps.size() ? display_.rowLamps.at(r) : TableLampNone;
            }
            values.append(value);
        }
        paintSignalTable(painter, body, tableStyle_, values, true, false);
        return;
    }
    if (chart_) {
        // 实时曲线横轴按时刻写，右端是最近一次取样；还没取到样时是现在。
        const bool clock = chartStyle_.curveType == 0;
        const qint64 end = chartEndMs_ > 0 ? chartEndMs_ : QDateTime::currentMSecsSinceEpoch();
        paintChart(painter, body, chartStyle_, chartSeries_, clock ? end : 0);
        return;
    }
    // 闪烁同 NS3000（CDeviceRefresh 没配第二个图符时隐现图元）：灭相整个图元不画，底块、策略底色
    // 一起；人工置数、封锁的标记照常画。
    if (blinkHidden()) {
        paintManualBadge(painter);
        return;
    }
    painter->save();
    symbols::SymbolLook look = look_;
    look.onDark = true;
    look.overLimit = hasDisplay_ && display_.overLimit;
    look.tagged = look_.tagged || signTagged_ || (hasDisplay_ && display_.tagged);
    if (hasDisplay_ && (info_.kind == symbols::SymbolKindAnalogDisplay ||
                        info_.kind == symbols::SymbolKindSetpoint)) {
        look.text = display_.text;
    }
    // 通讯中断提示（sld-runtime 第 3、4 节）：开关和状态信号的图形本体画在贴身的白底块上，块外的
    // 引线照常，信号灯、光字牌外圈画白、灯面牌面留最后的位置色，都由 symbols 画
    // （SymbolLook::interrupted，用户 2026-11-27「优化反白区域」）；带数值的只把数换成 ***；
    // 自带面板/胶囊的遥控、遥测显示、遥调、远方就地、网络状态、投入退出直接在面板内标示。
    const bool interrupted = hasDisplay_ && display_.interrupted;
    const bool ownFaceMark = info_.kind == symbols::SymbolKindAnalogDisplay ||
                             info_.kind == symbols::SymbolKindRemoteControl ||
                             info_.kind == symbols::SymbolKindSetpoint ||
                             info_.kind == symbols::SymbolKindRemoteLocal ||
                             info_.kind == symbols::SymbolKindNetStatus ||
                             info_.kind == symbols::SymbolKindInOut;
    if (interrupted && display_.text.isEmpty() && !ownFaceMark) {
        look.interrupted = true;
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
    // 自带面板的遥控、遥测显示、遥调等通讯中断时走 CommBreak，在面板里标示。
    symbols::SymbolState state = shownState();
    if (interrupted && ownFaceMark) {
        state = symbols::SymbolState::CommBreak;
    }
    symbols::SymbolRenderer::paint(painter, static_cast<symbols::SymbolKind>(graId_), state, body, look);
    painter->restore();
    paintManualBadge(painter);
}

// 人工置数、封锁的标记（sld-style 第 11 节）：图形左上角一块小方牌，不闪。
void NodeGraphicsItem::paintManualBadge(QPainter *painter)
{
    if (hasDisplay_ && display_.manual != 0) {
        const bool blocked = display_.manual == 2;
        const QRectF badge = manualBadgeRect();
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(blocked ? arp::ui::SymbolColors::manualBlocked()
                                  : arp::ui::SymbolColors::manualSet());
        painter->drawRoundedRect(badge, 2.0, 2.0);
        QFont font = painter->font();
        font.setPixelSize(qRound(kManualBadge - 4.0));
        font.setBold(true);
        painter->setFont(font);
        painter->setPen(arp::ui::SymbolColors::manualText());
        painter->drawText(badge, Qt::AlignCenter,
                          blocked ? WiringScene::tr("封") : WiringScene::tr("置"));
        painter->restore();
    }
}

void NodeGraphicsItem::applyDecisionEffect(const DecisionPreviewStyle &style) {
    decisionHidden_ = !style.visible;
    decisionFillActive_ = style.fillColor.isValid();
    decisionFill_ = style.fillColor;
    decisionBlink_ = style.blink;
    decisionLampOn_ = style.lampOn;
    decisionMorphFileId_ = style.morphFileId;
    setVisible(!decisionHidden_);
    if (nameLabel_ != 0) {
        nameLabel_->refresh();
    }
    update();
}

void NodeGraphicsItem::resetDecisionEffect() {
    decisionHidden_ = false;
    decisionFillActive_ = false;
    decisionBlink_ = false;
    decisionLampOn_ = false;
    decisionMorphFileId_ = 0;
    setVisible(true);
    if (nameLabel_ != 0) {
        nameLabel_->refresh();
    }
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
    // 预览决策的闪烁时同运行画面隐现（WiringScene 按 500 ms 翻相位），灭相只留端子和选中框。
    const bool hidden = blinkHidden();
    if (decisionFillActive_ && !hidden) {
        // 背景决策的预览底色画在图形底下。
        painter->setPen(Qt::NoPen);
        painter->setBrush(decisionFill_);
        painter->drawRoundedRect(body.adjusted(-4.0, -4.0, 4.0, 4.0), 4.0, 4.0);
    }
    if (chart_ && !hidden) {
        // 编辑时画示意数据，看得出标题、图例、刻度和各条线的颜色、样式。
        paintChart(painter, body, chartStyle_, sampleChartSeries(chartStyle_), 0);
    }
    if (table_ && !hidden) {
        // 编辑时画示意值（用户 2026-11-23），第一个空行提示拖入信号。
        paintSignalTable(painter, body, tableStyle_, sampleTableValues(tableStyle_, tableFormat_),
                         look_.onDark, true);
    }
    // 编辑时有分合位置的图元按「分」画（绿），与图元库一致；外面给了状态时按给的画。
    const symbols::SymbolKind kind = static_cast<symbols::SymbolKind>(graId_);
    const symbols::SymbolState state = symbolState_ == symbols::SymbolState::Normal
                                           ? symbols::SymbolKindTable::editState(kind)
                                           : symbolState_;
    if (!chart_ && !table_ && !hidden) {
        symbols::SymbolRenderer::paint(painter, kind, state, body, look_);
    }

    painter->setPen(Qt::NoPen);
    painter->setBrush(arp::ui::SymbolColors::wire(look_.onDark));
    for (int i = 0; i < portCount(); ++i) {
        const QPointF pos = terminals_.at(i).pos;
        painter->drawEllipse(QPointF(body.width() * pos.x(), body.height() * pos.y()),
                             kPortDotRadius, kPortDotRadius);
    }

    if (isSelected()) {
        painter->setPen(
            QPen(arp::ui::SymbolColors::editSelection(look_.onDark), 1.0, Qt::DashLine));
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
        if (nameLabel_ != 0) {
            nameLabel_->follow();
        }
        WiringScene *ws = qobject_cast<WiringScene *>(scene());
        if (ws != 0) {
            ws->syncElementPosition(elementId_, pos().x(), pos().y());
            ws->refreshWires();
        }
    } else if (nameLabel_ != 0) {
        // 名称标注跟着图元：旋转缩放后重新摆，显隐、透明度、层次、能否拖动和选中都随图元。
        switch (change) {
            case ItemTransformHasChanged:
                // 光字牌的字写在牌面里，牌子缩放后要重新量（name_label_item.cpp）。
                nameLabel_->refresh();
                break;
            case ItemVisibleHasChanged:
                nameLabel_->setVisible(isVisible());
                break;
            case ItemOpacityHasChanged:
                nameLabel_->setOpacity(opacity());
                break;
            case ItemZValueHasChanged:
                nameLabel_->setZValue(zValue() + kLabelZOffset);
                break;
            case ItemSelectedHasChanged:
                // 隐藏的名称在图元选中时才画（name_label_item.cpp）。
                nameLabel_->update();
                break;
            case ItemFlagsHaveChanged: {
                // 光字牌的字和牌子一体，不单独拖动、选中。
                const bool own = !runtime_ && !nameLabel_->mergedWithSymbol();
                nameLabel_->setFlag(ItemIsMovable, own && (flags() & ItemIsMovable));
                nameLabel_->setFlag(ItemIsSelectable, own && (flags() & ItemIsSelectable));
                break;
            }
            default:
                break;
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
      signBadgeViewScale_(1.0),
      symbolNamesVisible_(true),
      hiddenNamesShown_(false),
      idCounter_(1),
      runtimeLook_(false),
      flashOn_(true),
      darkCanvas_(false),
      editShapes_(false),
      animTimer_(new QTimer(this)),
      previewFlashTimer_(new QTimer(this)) {
    setSceneRect(-520.0, -80.0, 1040.0, 1000.0);
    // 会动的动态元件（风机、储能、光伏）每 100 ms 推一点，只在运行画面上有这几种时走。
    animTimer_->setInterval(kAnimationMs);
    connect(animTimer_, &QTimer::timeout, this, [this]() {
        for (int i = 0; i < animated_.size(); ++i) {
            animated_.at(i)->advanceAnimation(kAnimationMs / 1000.0);
        }
    });
    previewFlashTimer_->setInterval(kPreviewFlashMs);
    connect(previewFlashTimer_, &QTimer::timeout, this, [this]() { setFlashPhase(!flashOn_); });
}

void WiringScene::setDarkCanvas(bool dark)
{
    darkCanvas_ = dark;
    if (!runtimeLook_) {
        // 黑底与运行画面同一个纯黑（sld-style 第 1 节）。
        setBackgroundBrush(dark ? QBrush(arp::ui::SymbolColors::runtimeBackground()) : QBrush());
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
    // 画面属性里导入的背景图片：铺在画面范围（设了长宽按长宽，没设按图片原大）里，画在图元下面。
    if (document_ != 0 && !document_->sceneData().props().backgroundImage.isEmpty()) {
        const PictureProps &props = document_->sceneData().props();
        if (backgroundBytes_ != props.backgroundImage) {
            backgroundBytes_ = props.backgroundImage;
            backgroundImage_ = QImage::fromData(backgroundBytes_);
        }
        if (!backgroundImage_.isNull()) {
            const QRectF target = props.width > 0.0 && props.height > 0.0
                                      ? QRectF(0.0, 0.0, props.width, props.height)
                                      : QRectF(QPointF(0.0, 0.0), QSizeF(backgroundImage_.size()));
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter->drawImage(target, backgroundImage_);
        }
    }
    painter->restore();
}

void WiringScene::setDocument(Document *document)
{
    document_ = document;
    rebuildFromDocument();
}

void WiringScene::clearSceneItems()
{
    // 清空前把节点与名称标注脱钩，避免 clear() 删节点时析构顺手删另一个顶层项，引发
    // QGraphicsScene::topLevelItems 反复中间移除（大量图元时退化为平方级）。
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        it.value()->detachNameLabel();
    }
    nodes_.clear();
    shapes_.clear();
    signBadges_.clear();
    animated_.clear();
    animTimer_->stop();
    wireRubberBand_ = 0;
    wireStartNode_ = 0;
    wireStartPort_ = -1;
    selectedElementId_.clear();
    wireItems_.clear();
    const bool blocked = blockSignals(true);
    const ItemIndexMethod prevIndex = itemIndexMethod();
    if (prevIndex != QGraphicsScene::NoIndex) {
        setItemIndexMethod(QGraphicsScene::NoIndex);
    }
    clearSelection();
    clear();
    if (prevIndex != QGraphicsScene::NoIndex) {
        setItemIndexMethod(prevIndex);
    }
    blockSignals(blocked);
}

void WiringScene::rebuildItems()
{
    clearSceneItems();
    if (document_ == 0) {
        return;
    }
    const QList<Element> &elements = document_->sceneData().elements();
    const QList<Wire> &allWires = document_->sceneData().wires();
    int maxTrailingId = 0;
    const auto scanTrailing = [&maxTrailingId](const QString &id) {
        const int dash = id.lastIndexOf(QLatin1Char('-'));
        if (dash >= 0 && dash + 1 < id.size()) {
            bool ok = false;
            const int n = id.mid(dash + 1).toInt(&ok);
            if (ok && n > maxTrailingId) {
                maxTrailingId = n;
            }
        }
    };
    for (int i = 0; i < elements.size(); ++i) {
        scanTrailing(elements.at(i).id);
    }
    for (int i = 0; i < allWires.size(); ++i) {
        scanTrailing(allWires.at(i).id);
    }
    if (maxTrailingId >= idCounter_) {
        idCounter_ = maxTrailingId + 1;
    }
    const QList<PointBinding> &bindings = document_->sceneData().bindings();
    QHash<QString, const PointBinding *> bindingByElement;
    bindingByElement.reserve(bindings.size());
    for (int i = 0; i < bindings.size(); ++i) {
        if (!bindingByElement.contains(bindings.at(i).elementId)) {
            bindingByElement.insert(bindings.at(i).elementId, &bindings.at(i));
        }
    }
    // 运行外观只画「监控」的图层（画面属性的图层表，格式版本 15）；连到没画的图元的连线跟着不画。
    QSet<QString> unmonitored;
    if (runtimeLook_) {
        const QList<Layer> &layers = document_->sceneData().layers();
        for (int i = 0; i < layers.size(); ++i) {
            if (!layers.at(i).monitor) {
                unmonitored.insert(layers.at(i).id);
            }
        }
    }
    for (int i = 0; i < elements.size(); ++i) {
        const Element &element = elements.at(i);
        if (unmonitored.contains(element.layerId)) {
            continue;
        }
        // 运行画面的基本图形（含遥测数值框 @shape:analog）用与编辑时同一个画法，按 DisplayState 显示实时值。
        // 编辑态启用 editShapes_ 时直接建 ShapeItem，省去先建占位 NodeGraphicsItem 再删掉换掉。
        const QString shape = shapeKindOf(element);
        if (runtimeLook_ && !shape.isEmpty()) {
            addRuntimeShape(element);
        } else if (!runtimeLook_ && editShapes_ && !shape.isEmpty()) {
            addEditShape(element);
        } else {
            addNode(element, bindingByElement.value(element.id, 0));
        }
    }
    const QList<Wire> &wires = document_->sceneData().wires();
    for (int i = 0; i < wires.size(); ++i) {
        addWireItem(wires.at(i));
    }
}

void WiringScene::rebuildFromDocument()
{
    const bool blocked = blockSignals(true);
    const ItemIndexMethod prevIndex = itemIndexMethod();
    if (prevIndex != QGraphicsScene::NoIndex) {
        setItemIndexMethod(QGraphicsScene::NoIndex);
    }
    rebuildItems();
    if (document_ != 0) {
        refreshWires();
    }
    if (prevIndex != QGraphicsScene::NoIndex) {
        setItemIndexMethod(prevIndex);
    }
    blockSignals(blocked);
}

/* 运行画面上的基本图形：不能拖、不能选；控件的系统量里只显示的两项（系统时间、遥控性质）
 * 把字换成当前的值。 */
void WiringScene::addRuntimeShape(const Element &element) {
    ShapeItem *item = new ShapeItem(element);
    item->setRuntime(true);
    item->setTransform(elementTransform(element, item->body(), false));
    item->setOpacity(qBound(0, element.opacity, 100) / 100.0);
    addItem(item);
    shapes_.insert(element.id, item);
    if (controlLinkOf(element) != ControlLink::System) {
        return;
    }
    const SystemFunction function = systemFunctionOf(element);
    if (function == SystemFunction::SystemTime) {
        item->setDisplayText(systemTimeText());
    } else if (function == SystemFunction::ControlNature) {
        // 本系统遥控要核对操作人和监护人（control_dialog.h）；画面没开遥控允许时不能遥控。
        const bool allowed = document_->sceneData().props().allowControl;
        item->setDisplayText(allowed ? tr("监护遥控") : tr("禁止遥控"));
    }
}

void WiringScene::addEditShape(const Element &element) {
    ShapeItem *item = new ShapeItem(element);
    item->setTransform(elementTransform(element, item->body(), false));
    item->setOpacity(qBound(0, element.opacity, 100) / 100.0);
    addItem(item);
    shapes_.insert(element.id, item);
}

ShapeItem *WiringScene::runtimeShape(const QString &elementId) const {
    return runtimeLook_ ? shapes_.value(elementId, nullptr) : nullptr;
}

ShapeItem *WiringScene::shapeItem(const QString &elementId) const {
    return shapes_.value(elementId, nullptr);
}

QGraphicsPathItem *WiringScene::findWireItem(const QString &wireId) const {
    return wireItems_.value(wireId, 0);
}

NodeGraphicsItem *WiringScene::addNode(const Element &element, const PointBinding *binding) {
    NodeGraphicsItem *node =
        new NodeGraphicsItem(element.id, element.label, graIdForElement(element));
    node->setPos(element.x, element.y);
    symbols::SymbolLook look;
    look.onDark = darkCanvas_;
    look.voltageKv = element.voltageKv;
    look.lowVoltageKv = element.lowVoltageKv;
    look.handcart = element.handcart;
    // 图元样式里的线宽是线宽倍数（缺省 1），线型同基本图形（用户 2026-11-17「线宽线形需要能够配置」）。
    look.lineScale = element.style.lineWidth > 0.0 ? element.style.lineWidth : 1.0;
    look.lineStyle = element.style.lineStyle;
    look.fontFamily = element.style.fontFamily;
    look.fontPointSize = element.style.fontPointSize;
    look.bold = element.style.bold;
    look.italic = element.style.italic;
    look.windings[0] = element.windingHigh;
    look.windings[1] = element.windingMiddle;
    look.windings[2] = element.windingLow;
    const symbols::SymbolKind symbolKind =
        static_cast<symbols::SymbolKind>(graIdForElement(element));
    const bool dualNet = symbols::SymbolRenderer::isDualNet(symbolKind);
    if (symbols::SymbolRenderer::isGauge(symbolKind)) {
        // 新能源动态元件：编辑画面画示意值（字按图元的显示格式），运行画面等刷新器给值。
        look.gaugeMax = element.fullScale;
        if (!runtimeLook_) {
            const AnalogTextFormat format = analogTextFormatOf(element.style);
            look = symbols::SymbolRenderer::gaugeSample(symbolKind, look);
            if (element.fullScale > 0.0) {
                look.gaugeMax = element.fullScale;
            }
            look.text = formatAnalogText(look.gaugeValue, format);
            look.subText = look.gaugeHasAux ? formatAnalogText(look.gaugeAux, format) : QString();
        }
    }
    if (dualNet) {
        // 双网元件把名称、型号写在面板里；没起名时写种类名。
        look.text = element.label.isEmpty() ? node->kindTitle() : element.label;
        look.subText = element.netModel;
    }
    node->setLook(look, element.length);
    if (chartKindOf(element) != ChartElementKind::None) {
        // 曲线元件按画面上的宽高画（没改过时取图元的缺省尺寸），不再缩放。
        const QSizeF base = node->symbolRect().size();
        node->setChart(chartStyleOf(element),
                       QSizeF(element.width > 0.0 ? element.width : base.width(),
                              element.height > 0.0 ? element.height : base.height()));
    }
    if (isSignalTable(element.graId)) {
        // 信号表格同曲线元件：按画面上的宽高画，不缩放字。
        const QSizeF base = node->symbolRect().size();
        node->setTable(tableStyleFor(element), analogTextFormatOf(element.style),
                       QSizeF(element.width > 0.0 ? element.width : base.width(),
                              element.height > 0.0 ? element.height : base.height()));
    }
    node->setTransform(elementTransform(element, node->symbolRect()));
    node->setOpacity(qBound(0, element.opacity, 100) / 100.0);
    node->setToolTip(toolTipFor(element, binding));
    addItem(node);
    if (shapeKindOf(element).isEmpty() && !dualNet) {
        NameLabelItem *label = new NameLabelItem(node, element.label, element.nameLabel);
        label->setZValue(node->zValue() + kLabelZOffset);
        label->setOpacity(node->opacity());
        addItem(label);
    }
    node->setNameVisible(symbolNamesVisible_);
    node->setRuntime(runtimeLook_);
    if (runtimeLook_ && symbols::SymbolRenderer::isAnimatedGauge(symbolKind)) {
        animated_.append(node);
        animTimer_->start();
    }
    return node;
}

void WiringScene::syncNameLabel(const QString &elementId, const NameLabel &label) {
    if (document_ == 0) {
        return;
    }
    QList<Element> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == elementId) {
            elements[i].nameLabel = label;
            emit sceneMutated();
            return;
        }
    }
}

QString WiringScene::wireIdOf(const QGraphicsItem *item)
{
    return item == 0 ? QString() : item->data(kWireIdKey).toString();
}

QGraphicsPathItem *WiringScene::addWireItem(const Wire &wire)
{
    QGraphicsPathItem *item = new WireItem(wire.id);
    item->setPen(QPen(arp::ui::SymbolColors::wire(darkCanvas_), kWireDefaultWidth));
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
    const QList<Wire> &wires = document_->sceneData().wires();
    for (int i = 0; i < wires.size(); ++i) {
        const Wire &wire = wires.at(i);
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
        // 连线上设了颜色、线宽、线型的按设的画（格式版本 14）。
        QColor color = wire.color;
        if (!color.isValid()) {
            color = (runtimeLook_ || darkCanvas_)
                        ? wireColor(fromNode, wire.fromPort, toNode, wire.toPort)
                        : arp::ui::SymbolColors::wire(darkCanvas_);
        }
        const Qt::PenStyle style = (wire.lineStyle >= Qt::SolidLine && wire.lineStyle <= Qt::DashDotDotLine)
                                       ? static_cast<Qt::PenStyle>(wire.lineStyle)
                                       : Qt::SolidLine;
        item->setPen(QPen(color, wire.lineWidth > 0.0 ? wire.lineWidth : kWireDefaultWidth, style));
        // 编辑画面上连线可以点选，运行画面不行。
        item->setFlag(QGraphicsItem::ItemIsSelectable, !runtimeLook_);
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

NameLabelItem *WiringScene::nameLabelOf(const QString &elementId) const {
    const NodeGraphicsItem *node = findNode(elementId);
    return node != 0 ? node->nameLabel() : 0;
}

void WiringScene::indexNode(NodeGraphicsItem *node) { nodes_.insert(node->elementId(), node); }

void WiringScene::unindexNode(NodeGraphicsItem *node) {
    NodeIndex::iterator it = nodes_.find(node->elementId());
    if (it != nodes_.end() && it.value() == node) {
        nodes_.erase(it);
    }
}

void WiringScene::setPointNames(PointTableKind kind, const QHash<qint64, QString> &names) {
    const int key = static_cast<int>(kind);
    if (pointNames_.value(key) == names) {
        return;
    }
    pointNames_.insert(key, names);
    refreshToolTips();
    refreshTables();
}

void WiringScene::setAnalogUnits(const QHash<qint64, QString> &units) {
    if (analogUnits_ == units) {
        return;
    }
    analogUnits_ = units;
    refreshTables();
}

TableStyle WiringScene::tableStyleFor(const Element &element) const {
    TableStyle style = tableStyleOf(element);
    fillTableBlanks(&style, pointNames_.value(static_cast<int>(tablePointKind(style.type))),
                    analogUnits_);
    return style;
}

void WiringScene::refreshTables() {
    if (document_ == 0) {
        return;
    }
    const QList<Element> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (!isSignalTable(elements.at(i).graId)) {
            continue;
        }
        NodeGraphicsItem *node = findNode(elements.at(i).id);
        if (node != 0) {
            node->setTableStyle(tableStyleFor(elements.at(i)));
        }
    }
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

/* 编辑画面的悬停提示只写图元名和关联信号的描述，不显示实时值；运行画面由悬停信息卡显示
 * （sld-runtime 第 6 节），这里不给提示，免得两个一起弹。 */
QString WiringScene::toolTipFor(const Element &element, const PointBinding *binding) const {
    if (runtimeLook_) {
        return QString();
    }
    QString signal;
    if (binding != 0 && binding->signalId > 0) {
        signal = pointName(binding->tableKind, binding->signalId, binding->signalName);
    } else if (element.chart.kind != ChartElementKind::None && element.chart.analogSignalId > 0) {
        signal = pointName(PointTableKind::RtAnalog, element.chart.analogSignalId, QString());
    }
    if (signal.isEmpty()) {
        return QString();
    }
    return element.label.isEmpty() || element.label == signal
               ? signal
               : tr("%1\n%2").arg(element.label, signal);
}

void WiringScene::refreshToolTips() {
    if (document_ == 0) {
        return;
    }
    const QList<PointBinding> &bindings = document_->sceneData().bindings();
    QHash<QString, const PointBinding *> bindingByElement;
    bindingByElement.reserve(bindings.size());
    for (int i = 0; i < bindings.size(); ++i) {
        if (!bindingByElement.contains(bindings.at(i).elementId)) {
            bindingByElement.insert(bindings.at(i).elementId, &bindings.at(i));
        }
    }
    const QList<Element> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        NodeGraphicsItem *node = findNode(elements.at(i).id);
        if (node != 0) {
            node->setToolTip(toolTipFor(elements.at(i), bindingByElement.value(elements.at(i).id, 0)));
        }
    }
}

void WiringScene::syncElementPosition(const QString &elementId, qreal x, qreal y)
{
    if (document_ == 0) {
        return;
    }
    QList<Element> &elements = document_->sceneData().elements();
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
    Element element;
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
    addNode(element);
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

void WiringScene::cancelWire() {
    if (wireRubberBand_ != 0) {
        removeItem(wireRubberBand_);
        delete wireRubberBand_;
        wireRubberBand_ = 0;
    }
    wireStartNode_ = 0;
    wireStartPort_ = -1;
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

    Wire wire;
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
    QGraphicsItem *hit = itemAt(event->scenePos(), QTransform());
    NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(hit);
    // 运行画面上点名称或遥测值等于点图元（变位确认）。
    NameLabelItem *label = dynamic_cast<NameLabelItem *>(hit);
    if (node == 0 && runtimeLook_ && label != 0) {
        node = label->node();
    }
    // 运行画面上点控件（画面跳转、系统量）。
    ShapeItem *shape = runtimeLook_ ? dynamic_cast<ShapeItem *>(hit) : nullptr;
    if (node == 0 && shape != nullptr) {
        selectedElementId_ = shape->elementId();
        emit elementSelectionChanged(selectedElementId_);
        return;
    }
    if (node != 0) {
        selectedElementId_ = node->elementId();
        emit elementSelectionChanged(selectedElementId_);
        if (!runtimeLook_ && event->button() == Qt::RightButton) {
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

void WiringScene::setHiddenNamesShown(bool shown)
{
    if (hiddenNamesShown_ == shown) {
        return;
    }
    hiddenNamesShown_ = shown;
    update();
}

void WiringScene::applyDecisionPreview(const QString &elementId, const DecisionPreviewStyle &style)
{
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0) {
        node->applyDecisionEffect(style);
    }
    updatePreviewFlash();
}

void WiringScene::clearDecisionPreview(const QString &elementId)
{
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0) {
        node->resetDecisionEffect();
    }
    updatePreviewFlash();
}

void WiringScene::updatePreviewFlash()
{
    bool previewing = false;
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        if (it.value()->decisionBlink_) {
            previewing = true;
            break;
        }
    }
    if (previewing && !runtimeLook_) {
        if (!previewFlashTimer_->isActive()) {
            previewFlashTimer_->start();
        }
        return;
    }
    previewFlashTimer_->stop();
    setFlashPhase(true);
}

void WiringScene::setRuntimeLook(bool runtime)
{
    runtimeLook_ = runtime;
    // 运行画面背景固定纯黑，不跟随调色板（sld-style 第 1、10 节）。
    setBackgroundBrush(runtime || darkCanvas_ ? QBrush(arp::ui::SymbolColors::runtimeBackground())
                                              : QBrush());
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        it.value()->setRuntime(runtime);
    }
    refreshToolTips();
    refreshWires();
}

void WiringScene::applyDisplayState(const DisplayState &state)
{
    NodeGraphicsItem *node = findNode(state.elementId);
    if (node != 0) {
        node->setFlashPhase(flashOn_);
        node->setDisplayState(state);
        return;
    }
    ShapeItem *shape = runtimeShape(state.elementId);
    if (shape != 0) {
        shape->setFlashPhase(flashOn_);
        shape->setDisplayState(state);
    }
}

void WiringScene::clearDisplayState(const QString &elementId) {
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0) {
        node->clearDisplayState();
    }
}

void WiringScene::setElementSigns(const QString &elementId, const QList<SignBadge> &badges) {
    NodeGraphicsItem *node = findNode(elementId);
    SignBadgeItem *item = signBadges_.value(elementId, 0);
    if (node == 0 || !runtimeLook_ || badges.isEmpty()) {
        if (item != 0) {
            signBadges_.remove(elementId);
            removeItem(item);
            delete item;
        }
        if (node != 0) {
            node->setSignTagged(false);
        }
        return;
    }
    if (item == 0) {
        item = new SignBadgeItem(elementId);
        // 压在全部图元和名称上面：角标摆在图形外侧，不盖住别的图形的主符号。
        item->setZValue(1.0e6);
        addItem(item);
        signBadges_.insert(elementId, item);
    }
    // 贴着图形本体（同检修黄底块的范围），不是整个图元框：放大看时牌也紧挨着设备。
    const QRectF body = node->mapRectToScene(
        symbols::SymbolRenderer::bodyRect(static_cast<symbols::SymbolKind>(node->graId()),
                                          node->symbolRect(), node->look().handcart));
    item->setBadges(badges, body);
    item->setViewScale(signBadgeViewScale_);
    node->setSignTagged(true);
}

QRectF WiringScene::diagramBoundingRect() const {
    QRectF bounds;
    const QList<QGraphicsItem *> all = items();
    for (int i = 0; i < all.size(); ++i) {
        const QGraphicsItem *item = all.at(i);
        if (item->parentItem() != nullptr || !item->isVisible() ||
            dynamic_cast<const SignBadgeItem *>(item) != nullptr) {
            continue;
        }
        bounds = bounds.united(item->sceneBoundingRect());
    }
    return bounds;
}

void WiringScene::setSignBadgeViewScale(qreal viewScale) {
    signBadgeViewScale_ = viewScale;
    for (QHash<QString, SignBadgeItem *>::const_iterator it = signBadges_.constBegin();
         it != signBadges_.constEnd(); ++it) {
        it.value()->setViewScale(viewScale);
    }
}

QList<SignBadge> WiringScene::elementSigns(const QString &elementId) const {
    const SignBadgeItem *item = signBadges_.value(elementId, 0);
    return item != 0 ? item->badges() : QList<SignBadge>();
}

SignBadgeItem *WiringScene::signBadgeItem(const QString &elementId) const {
    return signBadges_.value(elementId, 0);
}

void WiringScene::applyChartSeries(const QString &elementId, const QList<ChartSeries> &series,
                                   qint64 endMs) {
    NodeGraphicsItem *node = findNode(elementId);
    if (node != 0 && node->isChart()) {
        node->setChartSeries(series, endMs);
    }
}

void WiringScene::setFlashPhase(bool on)
{
    flashOn_ = on;
    for (NodeIndex::const_iterator it = nodes_.constBegin(); it != nodes_.constEnd(); ++it) {
        it.value()->setFlashPhase(on);
    }
    // 「系统时间」控件随闪烁相位（半秒）换一次字，遥测数值框随相位闪烁。
    for (QHash<QString, ShapeItem *>::const_iterator it = shapes_.constBegin();
         it != shapes_.constEnd(); ++it) {
        it.value()->setFlashPhase(on);
        const Element &element = it.value()->element();
        if (controlLinkOf(element) == ControlLink::System &&
            systemFunctionOf(element) == SystemFunction::SystemTime) {
            it.value()->setDisplayText(systemTimeText());
        }
    }
}

void WiringScene::deleteSelectedItems()
{
    if (document_ == 0) {
        return;
    }
    const QList<QGraphicsItem *> selected = selectedItems();
    QSet<QString> removed;
    removed.reserve(selected.size());
    for (int i = 0; i < selected.size(); ++i) {
        NodeGraphicsItem *node = dynamic_cast<NodeGraphicsItem *>(selected.at(i));
        if (node != 0) {
            removed.insert(node->elementId());
        }
    }
    if (removed.isEmpty()) {
        return;
    }
    QList<Element> &elements = document_->sceneData().elements();
    QList<Element> keptElements;
    keptElements.reserve(elements.size());
    for (int i = 0; i < elements.size(); ++i) {
        if (!removed.contains(elements.at(i).id)) {
            keptElements.append(elements.at(i));
        }
    }
    elements = keptElements;

    QList<Wire> &wires = document_->sceneData().wires();
    QList<Wire> keptWires;
    keptWires.reserve(wires.size());
    for (int i = 0; i < wires.size(); ++i) {
        if (!removed.contains(wires.at(i).fromElementId) &&
            !removed.contains(wires.at(i).toElementId)) {
            keptWires.append(wires.at(i));
        }
    }
    wires = keptWires;

    QList<PointBinding> &bindings = document_->sceneData().bindings();
    QList<PointBinding> keptBindings;
    keptBindings.reserve(bindings.size());
    for (int i = 0; i < bindings.size(); ++i) {
        if (!removed.contains(bindings.at(i).elementId)) {
            keptBindings.append(bindings.at(i));
        }
    }
    bindings = keptBindings;

    rebuildFromDocument();
    emit sceneMutated();
}

} // namespace canvas
} // namespace arp
