#include "symbol_painter.h"

#include "symbol_kind.h"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QString>

#include <cmath>

namespace draw {

namespace {

class Unit {
public:
    explicit Unit(const QRectF& rect) : rect_(rect) {}

    QPointF p(qreal x, qreal y) const {
        return QPointF(rect_.left() + rect_.width() * x / 100.0,
                       rect_.top() + rect_.height() * y / 100.0);
    }

    QRectF box(qreal x, qreal y, qreal w, qreal h) const {
        return QRectF(p(x, y), QSizeF(rect_.width() * w / 100.0, rect_.height() * h / 100.0));
    }

    void line(QPainter* painter, qreal x1, qreal y1, qreal x2, qreal y2) const {
        painter->drawLine(p(x1, y1), p(x2, y2));
    }

private:
    QRectF rect_;
};

void circle(QPainter* painter, const Unit& unit, qreal cx, qreal cy, qreal radius) {
    painter->drawEllipse(unit.box(cx - radius, cy - radius, radius * 2.0, radius * 2.0));
}

void earth(QPainter* painter, const Unit& unit, qreal x, qreal y) {
    unit.line(painter, x - 14.0, y, x + 14.0, y);
    unit.line(painter, x - 9.0, y + 5.0, x + 9.0, y + 5.0);
    unit.line(painter, x - 4.0, y + 10.0, x + 4.0, y + 10.0);
}

void sine(QPainter* painter, const Unit& unit, qreal x, qreal y, qreal width, qreal amp) {
    QPainterPath path;
    const int steps = 12;
    for (int i = 0; i <= steps; ++i) {
        qreal t = static_cast<qreal>(i) / static_cast<qreal>(steps);
        QPointF point = unit.p(x + width * t, y + amp * std::sin(t * 6.283185307179586));
        if (i == 0) {
            path.moveTo(point);
        } else {
            path.lineTo(point);
        }
    }
    painter->drawPath(path);
}

void paintBreaker(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 32);
    painter->drawRect(unit.box(32, 32, 36, 36));
    unit.line(painter, 50, 68, 50, 98);
}

void paintDisconnector(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 34);
    unit.line(painter, 40, 34, 60, 34);
    unit.line(painter, 50, 74, 74, 36);
    painter->drawEllipse(unit.box(46, 70, 8, 8));
    unit.line(painter, 50, 74, 50, 98);
}

void paintEarthing(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 28);
    unit.line(painter, 40, 28, 60, 28);
    unit.line(painter, 50, 58, 72, 30);
    painter->drawEllipse(unit.box(46, 54, 8, 8));
    unit.line(painter, 50, 58, 50, 74);
    earth(painter, unit, 50, 78);
}

void paintTransformer2(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 24);
    circle(painter, unit, 50, 40, 16);
    circle(painter, unit, 50, 64, 16);
    unit.line(painter, 50, 80, 50, 98);
}

void paintTransformer3(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 20);
    circle(painter, unit, 50, 34, 14);
    circle(painter, unit, 34, 60, 14);
    circle(painter, unit, 66, 60, 14);
}

void paintBusbar(QPainter* painter, const QRectF& rect) {
    QPen pen = painter->pen();
    qreal width = pen.widthF() * 3.0;
    if (width < 2.0) {
        width = 2.0;
    }
    pen.setWidthF(width);
    pen.setCapStyle(Qt::FlatCap);
    painter->setPen(pen);
    qreal y = rect.center().y();
    painter->drawLine(QPointF(rect.left() + 2.0, y), QPointF(rect.right() - 2.0, y));
}

void paintCurrentTransformer(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 98);
    circle(painter, unit, 50, 50, 16);
}

void paintVoltageTransformer(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 98);
    unit.line(painter, 50, 38, 32, 38);
    circle(painter, unit, 24, 50, 11);
    circle(painter, unit, 24, 68, 11);
}

void paintArrester(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 28);
    painter->drawRect(unit.box(36, 28, 28, 28));
    unit.line(painter, 50, 56, 50, 70);
    earth(painter, unit, 50, 76);
}

void paintCapacitor(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 40);
    unit.line(painter, 28, 40, 72, 40);
    unit.line(painter, 28, 52, 72, 52);
    unit.line(painter, 50, 52, 50, 98);
}

void paintReactor(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 22);
    for (int i = 0; i < 4; ++i) {
        qreal y = 22.0 + static_cast<qreal>(i) * 14.0;
        painter->drawArc(unit.box(43, y, 14, 14), 90 * 16, -180 * 16);
    }
    unit.line(painter, 50, 78, 50, 98);
}

void paintGenerator(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 28);
    circle(painter, unit, 50, 52, 22);
    sine(painter, unit, 32, 52, 36, 8);
    unit.line(painter, 50, 74, 50, 98);
}

void paintPhotovoltaic(QPainter* painter, const Unit& unit) {
    unit.line(painter, 8, 8, 20, 16);
    unit.line(painter, 8, 16, 18, 26);
    unit.line(painter, 50, 2, 50, 18);
    painter->drawRect(unit.box(22, 18, 56, 60));
    unit.line(painter, 22, 48, 78, 48);
    unit.line(painter, 50, 18, 50, 78);
    unit.line(painter, 50, 78, 50, 98);
}

void paintWind(QPainter* painter, const Unit& unit) {
    QPointF hub = unit.p(50, 42);
    qreal blade = std::abs(unit.p(78, 42).x() - hub.x());
    const qreal pi = 3.141592653589793;
    for (int i = 0; i < 3; ++i) {
        qreal angle = (-90.0 + 120.0 * static_cast<qreal>(i)) * pi / 180.0;
        QPointF tip(hub.x() + std::cos(angle) * blade, hub.y() + std::sin(angle) * blade);
        painter->drawLine(hub, tip);
    }
    circle(painter, unit, 50, 42, 5);
    unit.line(painter, 50, 48, 50, 98);
}

void paintStorage(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 18);
    const qreal y[7] = {20, 30, 40, 50, 60, 70, 80};
    for (int i = 0; i < 7; ++i) {
        if ((i % 2) == 0) {
            unit.line(painter, 32, y[i], 68, y[i]);
        } else {
            unit.line(painter, 40, y[i], 60, y[i]);
        }
    }
    unit.line(painter, 50, 80, 50, 98);
}

void paintInverter(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 22);
    painter->drawRect(unit.box(22, 22, 56, 54));
    unit.line(painter, 28, 42, 44, 42);
    unit.line(painter, 28, 52, 44, 52);
    sine(painter, unit, 50, 47, 22, 7);
    unit.line(painter, 50, 76, 50, 98);
}

void paintSvg(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 22);
    painter->drawRect(unit.box(18, 22, 52, 54));
    sine(painter, unit, 24, 49, 34, 8);
    unit.line(painter, 78, 30, 78, 68);
    unit.line(painter, 78, 30, 72, 40);
    unit.line(painter, 78, 30, 84, 40);
    unit.line(painter, 78, 68, 72, 58);
    unit.line(painter, 78, 68, 84, 58);
    unit.line(painter, 50, 76, 50, 98);
}

void paintBoxTransformer(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 2, 50, 14);
    painter->drawRect(unit.box(16, 14, 68, 72));
    circle(painter, unit, 50, 40, 13);
    circle(painter, unit, 50, 62, 13);
    unit.line(painter, 50, 86, 50, 98);
}

QString wrap_to_width(const QFontMetrics& metrics, const QString& text, int maxWidth) {
    if (text.isEmpty() || maxWidth < 1) {
        return text;
    }
    if (metrics.horizontalAdvance(text) <= maxWidth) {
        return text;
    }
    QString wrapped;
    QString line;
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (ch == QLatin1Char('\n')) {
            if (!wrapped.isEmpty()) {
                wrapped += QLatin1Char('\n');
            }
            wrapped += line;
            line.clear();
            continue;
        }
        const QString trial = line + ch;
        if (line.isEmpty() || metrics.horizontalAdvance(trial) <= maxWidth) {
            line = trial;
            continue;
        }
        if (!wrapped.isEmpty()) {
            wrapped += QLatin1Char('\n');
        }
        wrapped += line;
        line = QString(ch);
    }
    if (!line.isEmpty()) {
        if (!wrapped.isEmpty()) {
            wrapped += QLatin1Char('\n');
        }
        wrapped += line;
    }
    return wrapped;
}

int block_width(const QFontMetrics& metrics, const QString& text, int* linesOut) {
    int lines = 0;
    int widest = 0;
    QString line;
    for (int i = 0; i <= text.size(); ++i) {
        const bool atEnd = i == text.size();
        if (!atEnd && text.at(i) != QLatin1Char('\n')) {
            line.append(text.at(i));
            continue;
        }
        const int width = metrics.horizontalAdvance(line);
        if (width > widest) {
            widest = width;
        }
        ++lines;
        line.clear();
    }
    if (lines < 1) {
        lines = 1;
    }
    if (linesOut) {
        *linesOut = lines;
    }
    return widest;
}

QRectF ink_plate(QPainter* painter, const QRectF& rect, bool rounded) {
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    qreal weight = qMin(rect.width(), rect.height()) / 28.0;
    if (weight < 1.0) {
        weight = 1.0;
    }
    QPen pen(QColor("#1a1a1a"));
    pen.setWidthF(weight);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::FlatCap);
    painter->setPen(pen);
    painter->setBrush(QColor("#ffffff"));
    QRectF plate = rect.adjusted(weight * 0.5, weight * 0.5, -weight * 0.5, -weight * 0.5);
    if (rounded) {
        qreal radius = qMin(plate.width(), plate.height()) * 0.18;
        if (radius < 2.0) {
            radius = 2.0;
        }
        painter->drawRoundedRect(plate, radius, radius);
    } else {
        painter->drawRect(plate);
    }
    return plate;
}

QPen ink_pen(const QRectF& rect) {
    QPen pen(QColor("#1a1a1a"));
    qreal weight = qMin(rect.width(), rect.height()) / 12.0;
    if (weight < 1.0) {
        weight = 1.0;
    }
    if (weight > 2.4) {
        weight = 2.4;
    }
    pen.setWidthF(weight);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::FlatCap);
    return pen;
}

void draw_fitted_text(QPainter* painter, const QRectF& textRect, const QString& name) {
    if (!painter || name.isEmpty() || textRect.width() <= 4.0 || textRect.height() <= 4.0) {
        return;
    }
    QFont font = painter->font();
    int pixel = static_cast<int>(textRect.height() * 0.62);
    const int widthCap = static_cast<int>(textRect.width() * 0.5);
    if (pixel > widthCap) {
        pixel = widthCap;
    }
    if (pixel > 32) {
        pixel = 32;
    }
    if (pixel < 6) {
        pixel = 6;
    }
    const int maxWidth = static_cast<int>(textRect.width());
    const int maxHeight = static_cast<int>(textRect.height());
    QString drawn = name;
    int chosen = 4;
    bool fitted = false;
    for (int size = pixel; size >= 4; --size) {
        font.setPixelSize(size);
        QFontMetrics metrics(font);
        if (metrics.horizontalAdvance(name) <= maxWidth && metrics.lineSpacing() <= maxHeight) {
            drawn = name;
            chosen = size;
            fitted = true;
            break;
        }
    }
    if (!fitted) {
        for (int size = pixel; size >= 4; --size) {
            font.setPixelSize(size);
            QFontMetrics metrics(font);
            drawn = wrap_to_width(metrics, name, maxWidth);
            int lines = 1;
            const int widest = block_width(metrics, drawn, &lines);
            chosen = size;
            if (widest <= maxWidth && lines * metrics.lineSpacing() <= maxHeight) {
                break;
            }
        }
    }
    font.setPixelSize(chosen);
    painter->setFont(font);
    painter->setPen(QColor("#1a1a1a"));
    painter->drawText(textRect, Qt::AlignCenter, drawn);
}

void draw_center_label(QPainter* painter, const QRectF& rect, const QString& text, const QColor& color) {
    if (!painter || text.isEmpty() || rect.width() < 3.0 || rect.height() < 3.0) {
        return;
    }
    painter->save();
    QFont font = painter->font();
    const int maxWidth = static_cast<int>(rect.width());
    const int maxHeight = static_cast<int>(rect.height());
    int pixel = static_cast<int>(rect.height() * 0.72);
    if (pixel > 16) {
        pixel = 16;
    }
    if (pixel < 4) {
        pixel = 4;
    }
    int chosen = 4;
    for (int size = pixel; size >= 4; --size) {
        font.setPixelSize(size);
        QFontMetrics metrics(font);
        chosen = size;
        if (metrics.horizontalAdvance(text) <= maxWidth && metrics.height() <= maxHeight) {
            break;
        }
    }
    font.setPixelSize(chosen);
    painter->setFont(font);
    painter->setPen(color);
    painter->drawText(rect, Qt::AlignCenter, text);
    painter->restore();
}

void split_top_mark(const QRectF& content, QRectF& mark, QRectF& nameRect) {
    const qreal band = content.height() * 0.42;
    mark = QRectF(content.left(), content.top(), content.width(), band);
    const qreal top = mark.bottom() + 1.0;
    nameRect = QRectF(content.left(), top, content.width(), content.bottom() - top);
}

void split_bottom_mark(const QRectF& content, QRectF& nameRect, QRectF& mark) {
    const qreal band = content.height() * 0.36;
    const qreal top = content.bottom() - band;
    nameRect = QRectF(content.left(), content.top(), content.width(), top - content.top() - 1.0);
    mark = QRectF(content.left(), top, content.width(), band);
}

bool is_plate_gra(int graId) {
    return graId == kGraRemoteLocal || graId == kGraNetStatus || graId == kGraAnalogDisplay ||
           graId == kGraRemoteControl || graId == kGraSetpoint;
}

void paint_remote_local_mark(QPainter* painter, const QRectF& badge) {
    const bool wide = badge.width() >= 48.0;
    const QString farText = QString::fromUtf8(wide ? "远方" : "远");
    const QString localText = QString::fromUtf8(wide ? "就地" : "就");
    qreal gap = badge.width() * 0.08;
    if (gap < 2.0) {
        gap = 2.0;
    }
    const qreal half = (badge.width() - gap) / 2.0;
    if (half < 2.0) {
        return;
    }
    QRectF far(badge.left(), badge.top(), half, badge.height());
    QRectF local(badge.left() + half + gap, badge.top(), half, badge.height());
    qreal radius = qMin(far.width(), far.height()) * 0.35;
    if (radius < 2.0) {
        radius = 2.0;
    }
    painter->setPen(ink_pen(badge));
    painter->setBrush(QColor("#1a1a1a"));
    painter->drawRoundedRect(far, radius, radius);
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(local, radius, radius);
    draw_center_label(painter, far.adjusted(1.0, 1.0, -1.0, -1.0), farText, QColor("#ffffff"));
    draw_center_label(painter, local.adjusted(1.0, 1.0, -1.0, -1.0), localText, QColor("#1a1a1a"));
}

void paint_net_mark(QPainter* painter, const QRectF& badge) {
    painter->setPen(ink_pen(badge));
    painter->setBrush(Qt::NoBrush);
    const qreal y = badge.top() + qMax(1.5, badge.height() * 0.20);
    const qreal left = badge.left();
    const qreal span = badge.width();
    painter->drawLine(QPointF(left, y), QPointF(left + span * 0.34, y));
    painter->drawLine(QPointF(left + span * 0.48, y), QPointF(left + span * 0.76, y));
    const qreal amp = qMax(1.5, badge.height() * 0.12);
    painter->drawLine(QPointF(left + span * 0.36, y - amp), QPointF(left + span * 0.46, y + amp));
    qreal lamp = qMin(badge.height() * 0.28, span * 0.12);
    if (lamp < 3.0) {
        lamp = 3.0;
    }
    QRectF bulb(left + span * 0.82, y - lamp / 2.0, lamp, lamp);
    painter->setBrush(QColor("#1a1a1a"));
    painter->drawEllipse(bulb);
    painter->setBrush(Qt::NoBrush);
    const bool wide = badge.width() >= 48.0;
    QRectF textRow(badge.left(), badge.top() + badge.height() * 0.42, badge.width(), badge.height() * 0.56);
    const qreal half = textRow.width() * 0.5;
    draw_center_label(painter, QRectF(textRow.left(), textRow.top(), half, textRow.height()),
                      QString::fromUtf8(wide ? "断线" : "断"), QColor("#1a1a1a"));
    draw_center_label(painter, QRectF(textRow.left() + half, textRow.top(), half, textRow.height()),
                      QString::fromUtf8(wide ? "正常" : "常"), QColor("#1a1a1a"));
}

void paint_analog_mark(QPainter* painter, const QRectF& mark) {
    painter->setPen(ink_pen(mark));
    painter->setBrush(Qt::NoBrush);
    qreal tagW = mark.height();
    if (tagW > mark.width() * 0.30) {
        tagW = mark.width() * 0.30;
    }
    if (tagW < 6.0) {
        tagW = mark.width() * 0.28;
    }
    QRectF tag(mark.right() - tagW, mark.top(), tagW, mark.height());
    const qreal gap = qMax(2.0, mark.width() * 0.04);
    qreal barH = mark.height() * 0.18;
    if (barH < 2.0) {
        barH = 2.0;
    }
    const qreal barRight = tag.left() - gap;
    if (barRight > mark.left() + 2.0) {
        QRectF bar(mark.left(), mark.center().y() - barH / 2.0, barRight - mark.left(), barH);
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(QColor("#1a1a1a"));
        painter->drawRect(bar);
        painter->restore();
    }
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(tag);
    draw_center_label(painter, tag.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("值"), QColor("#1a1a1a"));
}

void paint_control_mark(QPainter* painter, const QRectF& badge) {
    qreal gap = badge.width() * 0.08;
    if (gap < 2.0) {
        gap = 2.0;
    }
    const qreal half = (badge.width() - gap) / 2.0;
    if (half < 2.0) {
        return;
    }
    QRectF closeBox(badge.left(), badge.top(), half, badge.height());
    QRectF openBox(badge.left() + half + gap, badge.top(), half, badge.height());
    painter->setPen(ink_pen(badge));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(closeBox);
    painter->drawRect(openBox);
    draw_center_label(painter, closeBox.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("合"), QColor("#1a1a1a"));
    draw_center_label(painter, openBox.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("分"), QColor("#1a1a1a"));
}

void paint_setpoint_mark(QPainter* painter, const QRectF& mark) {
    painter->setPen(ink_pen(mark));
    painter->setBrush(Qt::NoBrush);
    qreal width = mark.width() * 0.70;
    if (width < 10.0) {
        width = mark.width();
    }
    QRectF tag(mark.center().x() - width / 2.0, mark.top(), width, mark.height());
    qreal radius = qMin(tag.width(), tag.height()) * 0.22;
    if (radius < 1.5) {
        radius = 1.5;
    }
    painter->drawRoundedRect(tag, radius, radius);
    draw_center_label(painter, tag.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("设定"), QColor("#1a1a1a"));
}

void paint_label(QPainter* painter, const Unit& unit, qreal x, qreal y, qreal w, qreal h, const char* text) {
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    draw_center_label(painter, unit.box(x, y, w, h), QString::fromUtf8(text), QColor("#1a1a1a"));
}

// 27 直流屏、28 馈线、29 网门、30 地线、52 站用变、53 接地变、54 有载调压。不改 1–18 的画法。
void paintDcPanel(QPainter* painter, const Unit& unit) {
    painter->drawRect(unit.box(16, 10, 68, 80));
    unit.line(painter, 16, 28, 84, 28);
    unit.line(painter, 28, 10, 28, 28);
    unit.line(painter, 72, 10, 72, 28);
    paint_label(painter, unit, 24, 40, 52, 32, "直流");
}

void paintFeeder(QPainter* painter, const Unit& unit) {
    unit.line(painter, 14, 40, 76, 40);
    unit.line(painter, 76, 40, 60, 28);
    unit.line(painter, 76, 40, 60, 52);
    paint_label(painter, unit, 12, 62, 76, 26, "馈线");
}

void paintBayDoor(QPainter* painter, const Unit& unit) {
    painter->drawRect(unit.box(18, 6, 64, 66));
    unit.line(painter, 50, 6, 50, 72);
    paint_label(painter, unit, 20, 26, 28, 24, "开");
    paint_label(painter, unit, 52, 26, 28, 24, "闭");
    paint_label(painter, unit, 16, 78, 68, 18, "网门");
}

void paintGroundWire(QPainter* painter, const Unit& unit) {
    unit.line(painter, 50, 8, 50, 26);
    unit.line(painter, 18, 32, 82, 32);
    unit.line(painter, 28, 44, 72, 44);
    unit.line(painter, 38, 56, 62, 56);
    paint_label(painter, unit, 16, 68, 68, 22, "地线");
}

void paintStationTransformer(QPainter* painter, const Unit& unit) {
    paintTransformer2(painter, unit);
    paint_label(painter, unit, 38, 32, 24, 16, "站");
}

void paintGroundingTransformer(QPainter* painter, const Unit& unit) {
    Unit coils(unit.box(16, 0, 68, 58));
    paintTransformer2(painter, coils);
    unit.line(painter, 50, 56, 50, 64);
    earth(painter, unit, 50, 64);
    paint_label(painter, unit, 8, 80, 84, 16, "接地变");
}

void paintOltcTransformer(QPainter* painter, const Unit& unit) {
    // 铭牌与库名「有载调压」一致。线圈收在上方，四字放在下方，避免裁成「有载」。
    Unit body(unit.box(0, 0, 100, 74));
    paintTransformer2(painter, body);
    body.line(painter, 66, 36, 78, 36);
    body.line(painter, 78, 36, 78, 18);
    body.line(painter, 78, 18, 70, 28);
    body.line(painter, 78, 18, 86, 28);
    paint_label(painter, unit, 2, 78, 96, 20, "有载调压");
}

}

void SymbolPainter::paint(QPainter* painter, const QRectF& rect, int graType) {
    if (!painter || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    QRectF box = rect;
    if (graType != GraBusbar) {
        qreal side = qMin(rect.width(), rect.height());
        box = QRectF(rect.center().x() - side / 2.0,
                     rect.center().y() - side / 2.0,
                     side,
                     side);
    }
    QPen pen(QColor("#1a1a1a"));
    qreal weight = qMin(box.width(), box.height()) / 28.0;
    if (weight < 1.0) {
        weight = 1.0;
    }
    pen.setWidthF(weight);
    pen.setJoinStyle(Qt::MiterJoin);
    pen.setCapStyle(Qt::FlatCap);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    Unit unit(box);
    switch (graType) {
    case GraBreaker:
        paintBreaker(painter, unit);
        break;
    case GraDisconnector:
        paintDisconnector(painter, unit);
        break;
    case GraEarthingSwitch:
        paintEarthing(painter, unit);
        break;
    case GraTransformer2:
        paintTransformer2(painter, unit);
        break;
    case GraTransformer3:
        paintTransformer3(painter, unit);
        break;
    case GraBusbar:
        paintBusbar(painter, rect);
        break;
    case GraCurrentTransformer:
        paintCurrentTransformer(painter, unit);
        break;
    case GraVoltageTransformer:
        paintVoltageTransformer(painter, unit);
        break;
    case GraArrester:
        paintArrester(painter, unit);
        break;
    case GraCapacitor:
        paintCapacitor(painter, unit);
        break;
    case GraReactor:
        paintReactor(painter, unit);
        break;
    case GraGenerator:
        paintGenerator(painter, unit);
        break;
    case GraPhotovoltaic:
        paintPhotovoltaic(painter, unit);
        break;
    case GraWind:
        paintWind(painter, unit);
        break;
    case GraStorage:
        paintStorage(painter, unit);
        break;
    case GraInverter:
        paintInverter(painter, unit);
        break;
    case GraSvg:
        paintSvg(painter, unit);
        break;
    case GraBoxTransformer:
        paintBoxTransformer(painter, unit);
        break;
    case kGraDcPanel:
        paintDcPanel(painter, unit);
        break;
    case kGraFeeder:
        paintFeeder(painter, unit);
        break;
    case kGraBayDoor:
        paintBayDoor(painter, unit);
        break;
    case kGraGroundWire:
        paintGroundWire(painter, unit);
        break;
    case kGraStationTransformer:
        paintStationTransformer(painter, unit);
        break;
    case kGraGroundingTransformer:
        paintGroundingTransformer(painter, unit);
        break;
    case kGraOltcTransformer:
        paintOltcTransformer(painter, unit);
        break;
    default:
        break;
    }
    painter->restore();
}

void SymbolPainter::paintName(QPainter* painter, const QRectF& rect, const QString& name) {
    if (!painter || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    painter->save();
    const QRectF plate = ink_plate(painter, rect, true);
    draw_fitted_text(painter, plate.adjusted(3.0, 2.0, -3.0, -2.0), name);
    painter->restore();
}

bool SymbolPainter::paintCatalog(QPainter* painter, const QRectF& rect, int graId, const QString& name,
                                 const QString& hint) {
    if (!is_plate_gra(graId)) {
        return false;
    }
    if (!painter || rect.width() < 2.0 || rect.height() < 2.0) {
        return true;
    }
    painter->save();
    const QRectF plate = ink_plate(painter, rect, graId != kGraRemoteControl);
    const QRectF content = plate.adjusted(3.0, 2.0, -3.0, -2.0);
    if (content.width() > 4.0 && content.height() > 4.0) {
        QRectF mark;
        QRectF nameRect;
        const bool markOnTop = graId == kGraRemoteLocal || graId == kGraNetStatus || graId == kGraRemoteControl;
        if (markOnTop) {
            split_top_mark(content, mark, nameRect);
        } else {
            split_bottom_mark(content, nameRect, mark);
        }
        if (graId == kGraRemoteLocal) {
            paint_remote_local_mark(painter, mark);
        } else if (graId == kGraNetStatus) {
            paint_net_mark(painter, mark);
        } else if (graId == kGraAnalogDisplay) {
            paint_analog_mark(painter, mark);
        } else if (graId == kGraRemoteControl) {
            paint_control_mark(painter, mark);
        } else if (graId == kGraSetpoint) {
            paint_setpoint_mark(painter, mark);
        }
        const bool showHint = graId == kGraRemoteControl && !hint.isEmpty() && nameRect.height() >= 22.0 &&
                              nameRect.width() >= 48.0;
        if (showHint) {
            const QRectF titleRect(nameRect.left(), nameRect.top(), nameRect.width(), nameRect.height() * 0.56);
            const QRectF hintRect(nameRect.left(), nameRect.top() + nameRect.height() * 0.58, nameRect.width(),
                                  nameRect.height() * 0.40);
            draw_fitted_text(painter, titleRect, name);
            draw_fitted_text(painter, hintRect, hint);
        } else {
            draw_fitted_text(painter, nameRect, name);
        }
    }
    painter->restore();
    return true;
}

}
