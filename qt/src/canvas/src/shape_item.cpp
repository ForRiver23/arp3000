#include "arp/canvas/shape_item.h"

#include "arp/canvas/control_action.h"
#include "arp/canvas/unit_text.h"
#include "arp/canvas/wiring_scene.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/symbol_colors.h"

#include <QCursor>
#include <QFontMetricsF>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QStyleOptionGraphicsItem>

namespace arp {
namespace canvas {

/* 基本图形没给宽高时的缺省尺寸（场景单位）。 */
QSizeF defaultShapeSize(const QString &shape) {
    if (shape == QLatin1String("text")) {
        return QSizeF(100.0, 24.0);
    }
    if (shape == QLatin1String("button")) {
        return QSizeF(96.0, 28.0);
    }
    if (shape == QLatin1String("analog")) {
        return QSizeF(96.0, 24.0);
    }
    if (shape == QLatin1String("ellipse") || shape == QLatin1String("arc")) {
        return QSizeF(60.0, 60.0);
    }
    if (shape == QLatin1String("line")) {
        return QSizeF(80.0, 0.0);
    }
    return QSizeF(80.0, 50.0);
}

bool shapeUsesPoints(const QString &shape) {
    return shape == QLatin1String("line") || shape == QLatin1String("polyline") ||
           shape == QLatin1String("polygon");
}

/* 折线类图形的顶点：没存顶点时按缺省尺寸给一组。 */
QVector<QPointF> shapePoints(const CanvasElement &element, const QString &shape) {
    if (!element.points.isEmpty()) {
        return element.points;
    }
    const QSizeF size = defaultShapeSize(shape);
    QVector<QPointF> points;
    if (shape == QLatin1String("line")) {
        points << QPointF(0.0, 0.0) << QPointF(size.width(), 0.0);
    } else if (shape == QLatin1String("polyline")) {
        points << QPointF(0.0, size.height()) << QPointF(size.width() / 2.0, 0.0)
               << QPointF(size.width(), size.height());
    } else {
        points << QPointF(size.width() / 2.0, 0.0) << QPointF(size.width(), size.height())
               << QPointF(0.0, size.height());
    }
    return points;
}

QSizeF shapeSize(const CanvasElement &element, const QString &shape) {
    if (shapeUsesPoints(shape)) {
        QRectF box;
        const QVector<QPointF> points = shapePoints(element, shape);
        for (int i = 0; i < points.size(); ++i) {
            box = box.united(QRectF(points.at(i), QSizeF(0.001, 0.001)));
        }
        return box.size();
    }
    const QSizeF fallback = defaultShapeSize(shape);
    return QSizeF(element.width > 0.0 ? element.width : fallback.width(),
                  element.height > 0.0 ? element.height : fallback.height());
}

namespace {

/* 选中框的颜色随画布深浅，同设备图元、名称标注、连线（SymbolColors::editSelection）。 */
QColor selectionColor(const QGraphicsItem *item) {
    const WiringScene *ws = qobject_cast<const WiringScene *>(item->scene());
    return arp::ui::SymbolColors::editSelection(ws == nullptr || ws->darkCanvas());
}

}  // namespace

ShapeItem::ShapeItem(const CanvasElement &element)
    : m_element(element),
      m_shape(shapeKindOf(element)),
      m_display(),
      m_hasDisplay(false),
      m_flashOn(true),
      m_runtime(false) {
    setFlags(ItemIsMovable | ItemIsSelectable | ItemSendsGeometryChanges);
    setPos(element.x, element.y);
    // 图元改了就整个重建，字的范围在这里量一次（boundingRect 调用极频繁）。
    m_textBounds = measureText();
}

QRectF ShapeItem::body() const {
    return m_textBounds.isEmpty() ? frame() : frame().united(m_textBounds);
}

QRectF ShapeItem::manualBadgeRect() const {
    const QRectF r = frame();
    return QRectF(r.right() + 2.0, r.center().y() - 9.0, 18.0, 18.0);
}

QRectF ShapeItem::boundingRect() const {
    const qreal pad = qMax<qreal>(m_element.style.lineWidth, 1.0) + 4.0;
    QRectF r = body().adjusted(-pad, -pad, pad, pad);
    if (m_runtime && m_shape == QLatin1String("analog")) {
        r = r.united(manualBadgeRect());
    }
    return r;
}

void ShapeItem::setElement(const CanvasElement &element) {
    prepareGeometryChange();
    m_element = element;
    // 图片换了（或从文件名换成导入的图）下次画时重新解。
    if (m_element.style.imageData != m_imageBytes || m_element.style.imageData.isEmpty()) {
        m_imageBytes.clear();
        m_image = QImage();
    }
    m_shape = shapeKindOf(element);
    setPos(element.x, element.y);
    m_textBounds = measureText();
    update();
}

void ShapeItem::setRuntime(bool runtime) {
    m_runtime = runtime;
    setFlag(ItemIsMovable, !runtime);
    setFlag(ItemIsSelectable, !runtime);
    if (runtime && controlLinkOf(m_element) != ControlLink::None) {
        setCursor(Qt::PointingHandCursor);
    } else {
        unsetCursor();
    }
    if (m_shape == QLatin1String("analog")) {
        prepareGeometryChange();
        m_textBounds = measureText();
        update();
    }
}

void ShapeItem::setDisplayText(const QString &text) {
    if (text == m_displayText) {
        return;
    }
    prepareGeometryChange();
    m_displayText = text;
    m_textBounds = measureText();
    update();
}

void ShapeItem::setDisplayState(const DisplayState &state) {
    const bool textChanged = !m_hasDisplay || m_display.text != state.text;
    m_display = state;
    m_hasDisplay = true;
    if (isVisible() != m_display.visible) {
        setVisible(m_display.visible);
    }
    if (textChanged) {
        prepareGeometryChange();
        m_textBounds = measureText();
    }
    update();
}

void ShapeItem::setFlashPhase(bool on) {
    if (m_flashOn == on) {
        return;
    }
    m_flashOn = on;
    if (m_hasDisplay && m_display.blink) {
        update();
    }
}

const QImage &ShapeItem::image() {
    const ShapeStyle &style = m_element.style;
    if (!style.imageData.isEmpty()) {
        if (m_imageBytes != style.imageData) {
            m_imageBytes = style.imageData;
            m_image = QImage::fromData(m_imageBytes);
        }
    } else if (m_image.isNull() && !style.imagePath.isEmpty()) {
        m_image = QImage(style.imagePath);
    }
    return m_image;
}

// 遥测数值框：越限时红底亮红边、粗白字（sld-style 第 4 节），通讯中断时字取中断色。
void ShapeItem::paintAnalogValue(QPainter *painter, const QRectF &r, const QColor &ink) {
    const ShapeStyle &style = m_element.style;
    const bool alarm = m_runtime && m_hasDisplay && m_display.overLimit && !m_display.interrupted;
    painter->save();
    if (alarm) {
        painter->setBrush(arp::ui::SymbolColors::mark(arp::ui::MarkTone::AlarmFill));
        painter->setPen(QPen(arp::ui::SymbolColors::mark(arp::ui::MarkTone::AlarmEdge),
                             qMax<qreal>(style.lineWidth, 1.4)));
        painter->drawRoundedRect(r, 2.0, 2.0);
    } else if (style.lineWidth > 0.0 || (style.filled && style.fillColor.isValid())) {
        if (style.lineWidth <= 0.0) {
            painter->setPen(Qt::NoPen);
        }
        painter->drawRect(r);
    }
    QRectF textRect;
    int align = 0;
    const QString text = textLayout(&textRect, &align);
    if (!text.isEmpty()) {
        QFont font = textFont();
        // 优先级：越限红底白字 > 通讯中断色 > 图元上设的字色（相别色等）> 设过的线色 > 量测白
        // （sld-style 第 7 节）。
        QColor textColor = style.textColor.isValid()   ? style.textColor
                           : style.lineColor.isValid() ? ink
                                                       : arp::ui::SymbolColors::measureText();
        if (alarm) {
            font.setBold(true);
            textColor = arp::ui::SymbolColors::mark(arp::ui::MarkTone::LightText);
        } else if (m_runtime && m_hasDisplay && m_display.interrupted) {
            textColor = arp::ui::StatusColors::foreground(arp::ui::StatusTone::CommBreak, true);
        }
        painter->setFont(font);
        painter->setPen(textColor);
        painter->drawText(textRect, align, text);
    }
    painter->restore();
}

void ShapeItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) {
    Q_UNUSED(option);
    Q_UNUSED(widget);
    const ShapeStyle &style = m_element.style;
    const QColor ink =
        style.lineColor.isValid() ? style.lineColor : arp::ui::SymbolColors::ink(true);
    QPen pen(ink, style.lineWidth, static_cast<Qt::PenStyle>(qBound(1, style.lineStyle, 5)));
    pen.setCosmetic(style.lineWidth <= 1.0);
    painter->setPen(pen);
    painter->setBrush(style.filled && style.fillColor.isValid() ? QBrush(style.fillColor)
                                                                : QBrush());
    const QRectF r = frame();
    if (m_shape == QLatin1String("rect")) {
        painter->drawRect(r);
    } else if (m_shape == QLatin1String("roundrect")) {
        painter->drawRoundedRect(r, 6.0, 6.0);
    } else if (m_shape == QLatin1String("ellipse")) {
        painter->drawEllipse(r);
    } else if (m_shape == QLatin1String("arc")) {
        painter->drawArc(r, qRound(style.startAngle * 16.0), qRound(style.spanAngle * 16.0));
    } else if (m_shape == QLatin1String("line") || m_shape == QLatin1String("polyline")) {
        painter->drawPolyline(shapePoints(m_element, m_shape));
    } else if (m_shape == QLatin1String("polygon")) {
        painter->drawPolygon(shapePoints(m_element, m_shape));
    } else if (m_shape == QLatin1String("image")) {
        const QImage &picture = image();
        if (!picture.isNull()) {
            painter->setRenderHint(QPainter::SmoothPixmapTransform, true);
            painter->drawImage(r, picture);
        } else {
            painter->drawRect(r);
            painter->drawLine(r.topLeft(), r.bottomRight());
            painter->drawLine(r.topRight(), r.bottomLeft());
        }
    } else if (m_shape == QLatin1String("button")) {
        painter->setBrush(style.filled && style.fillColor.isValid()
                              ? QBrush(style.fillColor)
                              : QBrush(arp::ui::SymbolColors::navButton()));
        painter->drawRoundedRect(r, 4.0, 4.0);
    } else if (m_shape == QLatin1String("analog")) {
        // 闪烁同 NS3000 的数值（CNumbericRefresh 没配第二个背景时隐现）：灭相框和字都不画，
        // 人工置数、封锁的标记照常。
        if (!(m_runtime && m_hasDisplay && m_display.blink && !m_flashOn)) {
            paintAnalogValue(painter, r, ink);
        }
        if (m_runtime && m_hasDisplay && m_display.manual != 0) {
            const bool blocked = m_display.manual == 2;
            const QRectF badge = manualBadgeRect();
            painter->save();
            painter->setPen(Qt::NoPen);
            painter->setBrush(blocked ? arp::ui::SymbolColors::manualBlocked()
                                      : arp::ui::SymbolColors::manualSet());
            painter->drawRoundedRect(badge, 2.0, 2.0);
            QFont font = painter->font();
            font.setPixelSize(14);
            font.setBold(true);
            painter->setFont(font);
            painter->setPen(arp::ui::SymbolColors::manualText());
            painter->drawText(badge, Qt::AlignCenter,
                              blocked ? WiringScene::tr("封") : WiringScene::tr("置"));
            painter->restore();
        }
        if (isSelected()) {
            painter->setPen(QPen(selectionColor(this), 1.0, Qt::DashLine));
            painter->setBrush(Qt::NoBrush);
            painter->drawRect(body().adjusted(-3.0, -3.0, 3.0, 3.0));
        }
        return;
    }
    QRectF textRect;
    int align = 0;
    const QString text = textLayout(&textRect, &align);
    if (!text.isEmpty()) {
        painter->setFont(textFont());
        painter->setPen(style.textColor.isValid() ? style.textColor : ink);
        painter->drawText(textRect, align, text);
    }
    if (isSelected()) {
        painter->setPen(QPen(selectionColor(this), 1.0, Qt::DashLine));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(body().adjusted(-3.0, -3.0, 3.0, 3.0));
    }
}

QVariant ShapeItem::itemChange(GraphicsItemChange change, const QVariant &value) {
    if (change == ItemPositionHasChanged) {
        WiringScene *ws = qobject_cast<WiringScene *>(scene());
        if (ws != nullptr) {
            ws->syncElementPosition(m_element.id, pos().x(), pos().y());
        }
    }
    return QGraphicsItem::itemChange(change, value);
}

QRectF ShapeItem::frame() const {
    if (shapeUsesPoints(m_shape)) {
        QRectF box;
        const QVector<QPointF> points = shapePoints(m_element, m_shape);
        for (int i = 0; i < points.size(); ++i) {
            box = box.united(QRectF(points.at(i), QSizeF(0.001, 0.001)));
        }
        return box;
    }
    return QRectF(QPointF(0.0, 0.0), shapeSize(m_element, m_shape));
}

QFont ShapeItem::textFont() const {
    const ShapeStyle &style = m_element.style;
    QFont font(style.fontFamily.isEmpty() ? arp::ui::Metrics::fontFamily() : style.fontFamily);
    // 同程序字体的画法（灰度抗锯齿），黑底上的字不出 ClearType 的彩边。
    arp::ui::Metrics::applyTextRendering(&font);
    const int points = style.fontPointSize > 0 ? style.fontPointSize : 12;
    font.setPixelSize(qMax(1, qRound(points * 96.0 / 72.0)));
    font.setBold(style.bold);
    font.setItalic(style.italic);
    font.setUnderline(style.underline);
    return font;
}

QString ShapeItem::textLayout(QRectF *rect, int *align) const {
    const QRectF r = frame();
    if (m_shape == QLatin1String("text")) {
        *rect = r;
        *align = m_element.style.textAlign;
        return m_element.label;
    }
    if (m_shape == QLatin1String("button")) {
        *rect = r;
        *align = Qt::AlignCenter;
        return m_displayText.isEmpty() ? m_element.label : m_displayText;
    }
    if (m_shape == QLatin1String("analog")) {
        const ShapeStyle &style = m_element.style;
        *rect = r.adjusted(6.0, 0.0, -6.0, 0.0);
        *align = style.textAlign != 0 ? style.textAlign : int(Qt::AlignRight | Qt::AlignVCenter);
        if (m_runtime) {
            // 还没收到值时也写前缀（「Ia --」），一列量测看得出各是什么。
            // 前后缀里的 ℃ 换成 °C（unit_text.h）。
            return displayUnitText(m_hasDisplay && !m_display.text.isEmpty()
                                       ? m_display.text
                                       : style.prefix + QStringLiteral("--"));
        }
        // 编辑时显示格式本身，带上前后缀，对齐按属性窗里选的。
        const QString format =
            style.valueFormat.isEmpty() ? QStringLiteral("##.###") : style.valueFormat;
        return displayUnitText(style.prefix + (style.showValue ? format : QString()) +
                               style.suffix);
    }
    return QString();
}

QRectF ShapeItem::measureText() const {
    QRectF rect;
    int align = 0;
    const QString text = textLayout(&rect, &align);
    if (text.isEmpty()) {
        return QRectF();
    }
    return QFontMetricsF(textFont()).boundingRect(rect, align, text);
}

}  // namespace canvas
}  // namespace arp
