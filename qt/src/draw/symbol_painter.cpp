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
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    QPen pen(QColor("#1a1a1a"));
    qreal weight = qMin(rect.width(), rect.height()) / 28.0;
    if (weight < 1.0) {
        weight = 1.0;
    }
    pen.setWidthF(weight);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::FlatCap);
    painter->setPen(pen);
    painter->setBrush(QColor("#ffffff"));
    QRectF plate = rect.adjusted(weight * 0.5, weight * 0.5, -weight * 0.5, -weight * 0.5);
    qreal radius = qMin(plate.width(), plate.height()) * 0.18;
    if (radius < 2.0) {
        radius = 2.0;
    }
    painter->drawRoundedRect(plate, radius, radius);

    QRectF textRect = plate.adjusted(3.0, 2.0, -3.0, -2.0);
    if (!name.isEmpty() && textRect.width() > 4.0 && textRect.height() > 4.0) {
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
        font.setPixelSize(chosen);
        painter->setFont(font);
        painter->setPen(QColor("#1a1a1a"));
        painter->drawText(textRect, Qt::AlignCenter, drawn);
    }
    painter->restore();
}

}
