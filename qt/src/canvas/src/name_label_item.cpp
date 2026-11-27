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

// 光字牌牌面上的字（用户 2026-11-23「光字牌也是拖动时将描述展示在光字牌」）：在牌面里折行、
// 居中，放不下时字号往下减，最小 9 像素，再放不下末行省略。牌面边框与 symbols 的
// paintAnnunciatorPanel 一致（短边的 0.1，至少 2），字离边框再留 2。
const int kTileMinPixelSize = 9;
const qreal kTilePad = 2.0;
const int kTileTextFlags = Qt::AlignCenter | Qt::TextWordWrap;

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

QRectF annunciatorTextRect(const QRectF &body) {
    const qreal frame = qMax<qreal>(2.0, qMin(body.width(), body.height()) * 0.1) + kTilePad;
    const QRectF inner = body.adjusted(frame, frame, -frame, -frame);
    return inner.isValid() ? inner : QRectF(body.center(), QSizeF(0.0, 0.0));
}

QFont fitAnnunciatorFont(const QString &text, const QFont &base, const QSizeF &box) {
    QFont font = base;
    if (text.isEmpty() || box.width() <= 0.0 || box.height() <= 0.0) {
        return font;
    }
    const QRectF area(QPointF(0.0, 0.0), box);
    for (int px = qMax(base.pixelSize(), kTileMinPixelSize); px >= kTileMinPixelSize; --px) {
        font.setPixelSize(px);
        const QRectF used = QFontMetricsF(font).boundingRect(area, kTileTextFlags, text);
        if (used.width() <= box.width() + 0.5 && used.height() <= box.height() + 0.5) {
            return font;
        }
    }
    font.setPixelSize(kTileMinPixelSize);
    return font;
}

QString elideAnnunciatorText(const QString &text, const QFont &font, const QSizeF &box) {
    const QFontMetricsF metrics(font);
    const QRectF area(QPointF(0.0, 0.0), box);
    if (metrics.boundingRect(area, kTileTextFlags, text).height() <= box.height() + 0.5) {
        return text;
    }
    // 放不下：从尾部去字加省略号，直到折行后的高度放得下。
    const QString ellipsis = QString(QChar(0x2026));
    for (int keep = text.size() - 1; keep > 0; --keep) {
        const QString candidate = text.left(keep).trimmed() + ellipsis;
        if (metrics.boundingRect(area, kTileTextFlags, candidate).height() <= box.height() + 0.5) {
            return candidate;
        }
    }
    return ellipsis;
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
    if (mergedWithSymbol()) {
        setFlag(ItemIsMovable, false);
        setFlag(ItemIsSelectable, false);
        setAcceptedMouseButtons(Qt::NoButton);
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

bool isPanelGraId(qint64 graId) {
    return graId == arp::symbols::SymbolKindTelemetryTable ||
           graId == arp::symbols::SymbolKindDigitalTable ||
           graId == arp::symbols::SymbolKindRealtimeCurve ||
           graId == arp::symbols::SymbolKindHistCurve ||
           graId == arp::symbols::SymbolKindStatChart ||
           graId == arp::symbols::SymbolKindClock;
}

/* 新能源动态元件（2001..2005）与自带数码管窗的遥测显示（6001）、遥调（6003）在图元本体内部已画出实时值，
 * 标注不再在名称下方重复画值。 */
bool isSelfDisplayGauge(qint64 graId) {
    return graId == arp::symbols::SymbolKindStorageSoc ||
           graId == arp::symbols::SymbolKindPvOutput ||
           graId == arp::symbols::SymbolKindWindOutput ||
           graId == arp::symbols::SymbolKindWindDirection ||
           graId == arp::symbols::SymbolKindIrradiance ||
           graId == arp::symbols::SymbolKindAnalogDisplay ||
           graId == arp::symbols::SymbolKindSetpoint;
}

bool NameLabelItem::isBus() const {
    return m_node != nullptr && m_node->graId() == arp::symbols::SymbolKindBusbar;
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

bool NameLabelItem::mergedWithSymbol() const {
    return m_node != nullptr && m_node->graId() == arp::symbols::SymbolKindAnnunciatorPanel;
}

/* 光字牌的字总写在牌面里；以前单独挪开过（存了偏移）的也收回牌面，不再错位。 */
bool NameLabelItem::onTile() const { return mergedWithSymbol(); }

QFont NameLabelItem::shownFont() const {
    const QFont base = nameLabelFont(m_label, isBus());
    if (!onTile()) {
        return base;
    }
    return fitAnnunciatorFont(shownText(), base, m_nameSize);
}

void NameLabelItem::measure() {
    if (onTile()) {
        // 名称框就是牌面里写字的区域，字在框里折行居中。
        m_nameSize = annunciatorTextRect(m_node->sceneSymbolRect()).size();
    } else {
        m_nameSize = nameLabelSize(shownText(), nameLabelFont(m_label, isBus()));
    }
    m_valueRect = QRectF();
    if (m_runtime && m_node != nullptr && !isSelfDisplayGauge(m_node->graId()) &&
        m_node->hasDisplayState() && !m_node->displayState().text.isEmpty()) {
        const QFont font = nameLabelFont(NameLabel(), false);
        const qreal width =
            QFontMetricsF(font).horizontalAdvance(m_node->displayState().text) + kValuePad * 2.0;
        m_valueRect = QRectF(0.0, m_nameSize.height(), qMax(kValueMinWidth, width), kValueHeight);
    }
}

QPointF NameLabelItem::autoPosition() const {
    const QRectF body = m_node->sceneSymbolRect();
    const QSizeF size = m_nameSize;
    if (isBus() || isPanelGraId(m_node->graId())) {
        return QPointF(body.left(), body.top() - size.height() - kAboveGap);
    }
    if (m_node->graId() == arp::symbols::SymbolKindFeeder) {
        return QPointF(body.center().x() - size.width() / 2.0, body.bottom() + kBelowGap);
    }
    // 光字牌的字写在牌子里，居中（NS3000 的光字牌就是这样）。
    if (onTile()) {
        return annunciatorTextRect(body).topLeft();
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
    // 遥测值（sld-runtime 第 5 节、sld-style 第 4 节）：白字；通讯中断时是 ***；
    // 越限时亮相红底白字 ↔ 暗相深红底亮红框亮红字（经典反显闪，一色一义不串黄）。
    const DisplayState &display = m_node->displayState();
    const bool blinkAlt = m_node->isBlinking() && !m_node->flashOn();
    QFont font = nameLabelFont(NameLabel(), false);
    if (display.overLimit && !display.interrupted) {
        font.setBold(true);
        painter->setFont(font);
        const qreal width = QFontMetricsF(font).horizontalAdvance(display.text) + kValuePad * 2.0;
        const QRectF box(m_valueRect.left(), m_valueRect.top(), width, m_valueRect.height());
        const QColor border = blinkAlt ? QColor(0xFF, 0x3B, 0x3B) : QColor(0xFF, 0x5A, 0x5A);
        painter->setPen(QPen(border, blinkAlt ? 1.8 : 1.4));
        painter->setBrush(blinkAlt ? QColor(0x38, 0x06, 0x06) : QColor(0xD6, 0x1F, 0x1F));
        painter->drawRoundedRect(box, 2.0, 2.0);
        painter->setPen(blinkAlt ? QColor(0xFF, 0x66, 0x66) : QColor(255, 255, 255));
    } else {
        painter->setFont(font);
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
    // 电力 SCADA 规范（sld-style 第 4 节）：普通设备名称标注常亮不闪，仅编辑态隐藏名称半透提示。
    if (nameFaded()) {
        painter->setOpacity(kFadedOpacity);
    }
    if (nameShown()) {
        if (onTile()) {
            // 光字牌（sld-style 第 4、12 节）：
            // 亮相：正常绿/检修黄/中断白底用黑字；动作红/不定品红底用粗白字（高对比可读）。
            // 暗相：牌面为同色深实心底 + 亮状态色粗内框，文字用粗亮白字（一色一义、两相清晰）。
            QFont font = shownFont();
            const bool blinkAlt = m_runtime && m_node->isBlinking() && !m_node->flashOn();
            const bool hasDisplay = m_runtime && m_node->hasDisplayState();
            const DisplayState &display = m_node->displayState();
            const bool interrupted = hasDisplay && display.interrupted;
            const bool maintenance =
                !interrupted && (m_node->look().tagged || (hasDisplay && display.tagged));
            const bool alarmRed = !interrupted && !maintenance && hasDisplay &&
                                  display.position == SwitchPosition::Closed;
            const bool indet = !interrupted && !maintenance && hasDisplay &&
                               display.position == SwitchPosition::Indeterminate;
            QColor tileInk = m_label.color.isValid() ? m_label.color
                                                     : arp::ui::SymbolColors::ink(false);
            if (blinkAlt) {
                font.setBold(true);
                tileInk = QColor(255, 255, 255);
            } else if (!m_label.color.isValid() && (alarmRed || indet)) {
                font.setBold(true);
                tileInk = QColor(255, 255, 255);
            }
            painter->setFont(font);
            painter->setPen(tileInk);
            painter->drawText(nameRect(), kTileTextFlags,
                              elideAnnunciatorText(shownText(), font, m_nameSize));
        } else {
            painter->setFont(nameLabelFont(m_label, isBus()));
            painter->setPen(nameLabelColor(m_label, m_runtime || m_node->look().onDark));
            painter->drawText(nameRect(), Qt::AlignLeft | Qt::AlignTop, shownText());
        }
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
        !m_node->isSelected() && !mergedWithSymbol()) {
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
