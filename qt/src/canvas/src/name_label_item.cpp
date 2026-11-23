#include "arp/canvas/name_label_item.h"

#include "arp/canvas/wiring_scene.h"
#include "arp/symbols/symbol_kind.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

namespace arp {
namespace canvas {

namespace {

// sld-style 第 6 节：设备编号 14pt，母线名 16pt 粗体；竖向设备的名称在图形右侧
// 8，母线名在左端上方， 馈线名在箭头下方居中。
const int kDevicePointSize = 14;
const int kBusPointSize = 16;
const qreal kSideGap = 8.0;
const qreal kAboveGap = 4.0;
const qreal kBelowGap = 4.0;
// 遥测值一行（sld-style 第 7 节）：宽度至少 120，越限反色的底比字宽 8。
const qreal kValueMinWidth = 120.0;
const qreal kValueHeight = 22.0;
const qreal kValuePad = 4.0;
// 选中框比名称大 2，加上虚线的线宽，外框四周留 3。
const qreal kSelectPad = 2.0;
const qreal kBoundsPad = 3.0;
const qreal kFadedOpacity = 0.35;
const qreal kBlinkDimOpacity = 0.15;

QFont pixelFont(const QString &family, int points, bool bold, bool italic) {
    QFont font(family.isEmpty() ? arp::ui::Metrics::fontFamily() : family);
    font.setPixelSize(qMax(1, qRound(points * 96.0 / 72.0)));
    font.setBold(bold);
    font.setItalic(italic);
    return font;
}

}  // namespace

QFont nameLabelFont(const NameLabel &label, bool bus) {
    if (!label.styled) {
        return pixelFont(QString(), bus ? kBusPointSize : kDevicePointSize, bus, false);
    }
    const int points =
        label.fontPointSize > 0 ? label.fontPointSize : (bus ? kBusPointSize : kDevicePointSize);
    return pixelFont(label.fontFamily, points, label.bold, label.italic);
}

QColor nameLabelColor(const NameLabel &label, bool onDark) {
    if (label.color.isValid()) {
        return label.color;
    }
    return onDark ? QColor(255, 255, 255) : arp::ui::SymbolColors::ink(false);
}

QSizeF nameLabelSize(const QString &text, const QFont &font) {
    const QFontMetricsF metrics(font);
    if (text.isEmpty()) {
        return QSizeF(0.0, metrics.height());
    }
    const QSizeF size =
        metrics
            .boundingRect(QRectF(0.0, 0.0, 100000.0, 100000.0), Qt::AlignLeft | Qt::AlignTop, text)
            .size();
    return QSizeF(size.width(), qMax(size.height(), metrics.height()));
}

bool nameLabelHidden(const NameLabel &label, qint64 graId) {
    return label.hidden || (!label.placed && graId == arp::symbols::SymbolKindArrester);
}

NameLabelItem::NameLabelItem(NodeGraphicsItem *node, const QString &text, const NameLabel &label)
    : m_node(node),
      m_text(text),
      m_label(label),
      m_runtime(false),
      m_namesOn(true),
      m_following(false) {
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    if (m_node != nullptr) {
        m_node->attachNameLabel(this);
    }
    measure();
    follow();
}

/* 场景清空时图元和标注谁先删不一定：先删的一方把另一方手里的指针清掉。 */
NameLabelItem::~NameLabelItem() {
    if (m_node != nullptr) {
        m_node->nameLabel_ = nullptr;
    }
}

QString NameLabelItem::elementId() const {
    return m_node != nullptr ? m_node->elementId() : QString();
}

bool NameLabelItem::isBus() const {
    if (m_node == nullptr) {
        return false;
    }
    const QRectF body = m_node->symbolRect();
    return body.width() >= 2.0 * body.height();
}

/* 编辑画面带上决策预览的标记（ON、替换图元号），运行画面只写名称。 */
QString NameLabelItem::shownText() const {
    if (!m_runtime && m_node != nullptr) {
        return m_node->labelText();
    }
    return m_text;
}

QRectF NameLabelItem::nameRect() const { return QRectF(QPointF(0.0, 0.0), m_nameSize); }

bool NameLabelItem::nameShown() const {
    if (!m_namesOn || m_text.isEmpty()) {
        return false;
    }
    return !m_runtime || m_node == nullptr || !nameLabelHidden(m_label, m_node->graId());
}

bool NameLabelItem::nameFaded() const {
    return !m_runtime && m_node != nullptr && nameLabelHidden(m_label, m_node->graId());
}

QRectF NameLabelItem::valueRect() const { return m_valueRect; }

void NameLabelItem::measure() {
    m_nameSize = nameLabelSize(shownText(), nameLabelFont(m_label, isBus()));
    m_valueRect = QRectF();
    if (m_runtime && m_node != nullptr && m_node->hasDisplayState() &&
        !m_node->displayState().text.isEmpty()) {
        const QFont font = nameLabelFont(NameLabel(), false);
        const qreal width =
            QFontMetricsF(font).horizontalAdvance(m_node->displayState().text) + kValuePad * 2.0;
        m_valueRect = QRectF(0.0, m_nameSize.height(), qMax(kValueMinWidth, width), kValueHeight);
    }
}

QPointF NameLabelItem::autoPosition() const {
    const QRectF body = m_node->sceneSymbolRect();
    const QSizeF size = m_nameSize;
    if (isBus()) {
        return QPointF(body.left(), body.top() - size.height() - kAboveGap);
    }
    if (m_node->graId() == arp::symbols::SymbolKindFeeder) {
        return QPointF(body.center().x() - size.width() / 2.0, body.bottom() + kBelowGap);
    }
    // 光字牌的字写在牌子里，居中（NS3000 的光字牌就是这样）。
    if (m_node->graId() == arp::symbols::SymbolKindAnnunciatorPanel) {
        return QPointF(body.center().x() - size.width() / 2.0, body.center().y() - size.height() / 2.0);
    }
    return QPointF(body.right() + kSideGap, body.center().y() - size.height() / 2.0);
}

void NameLabelItem::follow() {
    if (m_node == nullptr) {
        return;
    }
    m_following = true;
    setPos(m_label.placed ? m_node->pos() + QPointF(m_label.dx, m_label.dy) : autoPosition());
    m_following = false;
}

void NameLabelItem::refresh() {
    prepareGeometryChange();
    measure();
    follow();
    update();
}

void NameLabelItem::setRuntime(bool runtime) {
    if (m_runtime == runtime) {
        return;
    }
    m_runtime = runtime;
    // 运行画面只读：不能拖动、不显示选中框。
    if (runtime) {
        setFlag(ItemIsMovable, false);
        setFlag(ItemIsSelectable, false);
    }
    refresh();
}

void NameLabelItem::setNamesOn(bool on) {
    m_namesOn = on;
    prepareGeometryChange();
    update();
}

QRectF NameLabelItem::boundingRect() const {
    QRectF r = nameRect();
    if (!m_valueRect.isNull()) {
        r = r.united(m_valueRect);
    }
    return r.adjusted(-kBoundsPad, -kBoundsPad, kBoundsPad, kBoundsPad);
}

/* 鼠标只认名称实际的字（和运行画面的遥测值）；名称不画时整个不挡下面的图元。 */
QPainterPath NameLabelItem::shape() const {
    QPainterPath path;
    if (nameShown()) {
        path.addRect(nameRect().adjusted(-kSelectPad, -kSelectPad, kSelectPad, kSelectPad));
    }
    if (m_runtime && !m_valueRect.isNull()) {
        path.addRect(m_valueRect);
    }
    path.setFillRule(Qt::WindingFill);
    return path;
}

void NameLabelItem::paintValue(QPainter *painter) {
    if (m_valueRect.isNull() || m_node == nullptr) {
        return;
    }
    // 遥测值（sld-runtime 第 5 节）：白字；通讯中断时是 ***；越限反色，只在越限未复归时。
    const DisplayState &display = m_node->displayState();
    const QFont font = nameLabelFont(NameLabel(), false);
    painter->setFont(font);
    if (display.overLimit && !display.interrupted) {
        const qreal width = QFontMetricsF(font).horizontalAdvance(display.text) + kValuePad * 2.0;
        painter->setPen(Qt::NoPen);
        painter->setBrush(arp::ui::StatusColors::background(arp::ui::StatusTone::Alarm, true));
        painter->drawRect(
            QRectF(m_valueRect.left(), m_valueRect.top(), width, m_valueRect.height()));
        painter->setPen(QColor(0, 0, 0));
    } else {
        painter->setPen(QColor(255, 255, 255));
    }
    painter->drawText(m_valueRect.adjusted(kValuePad, 0.0, 0.0, 0.0),
                      Qt::AlignLeft | Qt::AlignVCenter, display.text);
}

void NameLabelItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option,
                          QWidget *widget) {
    Q_UNUSED(option);
    Q_UNUSED(widget);
    if (m_node == nullptr) {
        return;
    }
    painter->save();
    if (m_runtime && m_node->isBlinking() && !m_node->flashOn()) {
        painter->setOpacity(kBlinkDimOpacity);
    } else if (nameFaded()) {
        painter->setOpacity(kFadedOpacity);
    }
    if (nameShown()) {
        painter->setFont(nameLabelFont(m_label, isBus()));
        // 光字牌的字在绿底（动作时红底）的牌子上，没设颜色时用黑字。
        const bool onTile = m_node->graId() == arp::symbols::SymbolKindAnnunciatorPanel && !m_label.color.isValid();
        painter->setPen(onTile ? arp::ui::SymbolColors::ink(false)
                               : nameLabelColor(m_label, m_runtime || m_node->look().onDark));
        painter->drawText(nameRect(), Qt::AlignLeft | Qt::AlignTop, shownText());
    }
    if (m_runtime) {
        paintValue(painter);
    } else if (isSelected() && nameShown()) {
        painter->setOpacity(1.0);
        painter->setPen(QPen(arp::ui::Palette::highlight().lighter(150), 1.0, Qt::DashLine));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(nameRect().adjusted(-kSelectPad, -kSelectPad, kSelectPad, kSelectPad));
    }
    painter->restore();
}

/* 编辑画面上单独拖动标注：记下相对图元原点的偏移。图元也选中时是一起拖，偏移不变（图元动了标注
 * 跟着摆，标注自己再挪一次也落在同一处）。 */
QVariant NameLabelItem::itemChange(GraphicsItemChange change, const QVariant &value) {
    if (change == ItemPositionHasChanged && !m_following && !m_runtime && m_node != nullptr &&
        !m_node->isSelected()) {
        m_label.placed = true;
        m_label.dx = pos().x() - m_node->pos().x();
        m_label.dy = pos().y() - m_node->pos().y();
        WiringScene *ws = qobject_cast<WiringScene *>(scene());
        if (ws != nullptr) {
            ws->syncNameLabel(elementId(), m_label);
        }
    }
    return QGraphicsItem::itemChange(change, value);
}

}  // namespace canvas
}  // namespace arp
