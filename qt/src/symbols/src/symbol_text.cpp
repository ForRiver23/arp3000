#include "symbol_text.h"

#include <QFont>
#include <QFontMetrics>
#include <QPainter>

namespace arp {
namespace symbols {
namespace detail {

namespace {

QString wrapToWidth(const QFontMetrics &metrics, const QString &text, int maxWidth)
{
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

int blockWidth(const QFontMetrics &metrics, const QString &text, int *linesOut)
{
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

// 选字号、按需换行：font 带回选定的像素字号，返回实际要画的文字。
QString fitText(const QRectF &rect, const QString &text, QFont *fontInOut)
{
    QFont &font = *fontInOut;
    int pixel = static_cast<int>(rect.height() * 0.62);
    const int widthCap = static_cast<int>(rect.width() * 0.5);
    if (pixel > widthCap) {
        pixel = widthCap;
    }
    if (pixel > 32) {
        pixel = 32;
    }
    if (pixel < 6) {
        pixel = 6;
    }
    const int maxWidth = static_cast<int>(rect.width());
    const int maxHeight = static_cast<int>(rect.height());
    QString drawn = text;
    int chosen = 4;
    bool fitted = false;
    for (int size = pixel; size >= 4; --size) {
        font.setPixelSize(size);
        QFontMetrics metrics(font);
        if (metrics.horizontalAdvance(text) <= maxWidth && metrics.lineSpacing() <= maxHeight) {
            drawn = text;
            chosen = size;
            fitted = true;
            break;
        }
    }
    if (!fitted) {
        for (int size = pixel; size >= 4; --size) {
            font.setPixelSize(size);
            QFontMetrics metrics(font);
            drawn = wrapToWidth(metrics, text, maxWidth);
            int lines = 1;
            const int widest = blockWidth(metrics, drawn, &lines);
            chosen = size;
            if (widest <= maxWidth && lines * metrics.lineSpacing() <= maxHeight) {
                break;
            }
        }
    }
    font.setPixelSize(chosen);
    return drawn;
}

} // namespace

void drawFittedText(QPainter *painter, const QRectF &rect, const QString &text, const QColor &color)
{
    if (!painter || text.isEmpty() || rect.width() <= 4.0 || rect.height() <= 4.0) {
        return;
    }
    QFont font = painter->font();
    const QString drawn = fitText(rect, text, &font);
    painter->save();
    painter->setFont(font);
    painter->setPen(color);
    painter->drawText(rect, Qt::AlignCenter, drawn);
    painter->restore();
}

QRectF fittedTextBounds(const QFont &base, const QRectF &rect, const QString &text)
{
    if (text.isEmpty() || rect.width() <= 4.0 || rect.height() <= 4.0) {
        return QRectF();
    }
    QFont font = base;
    const QString drawn = fitText(rect, text, &font);
    return QFontMetricsF(font).boundingRect(rect, Qt::AlignCenter, drawn);
}

void drawCenterLabel(QPainter *painter, const QRectF &rect, const QString &text, const QColor &color)
{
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

} // namespace detail
} // namespace symbols
} // namespace arp
