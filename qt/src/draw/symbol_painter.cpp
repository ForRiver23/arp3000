#include "symbol_painter.h"

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"

#include <QColor>
#include <QPainter>
#include <QPen>
#include <QString>

namespace draw {

namespace {

// draw 的名牌底：白底、墨色圆角框。这是 draw 自己的版式，不属于图元图形。
QRectF inkPlate(QPainter* painter, const QRectF& rect, bool rounded) {
    painter->setRenderHint(QPainter::Antialiasing, true);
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

void splitTopMark(const QRectF& content, QRectF& mark, QRectF& nameRect) {
    const qreal band = content.height() * 0.42;
    mark = QRectF(content.left(), content.top(), content.width(), band);
    const qreal top = mark.bottom() + 1.0;
    nameRect = QRectF(content.left(), top, content.width(), content.bottom() - top);
}

void splitBottomMark(const QRectF& content, QRectF& nameRect, QRectF& mark) {
    const qreal band = content.height() * 0.36;
    const qreal top = content.bottom() - band;
    nameRect = QRectF(content.left(), content.top(), content.width(), top - content.top() - 1.0);
    mark = QRectF(content.left(), top, content.width(), band);
}

// draw 的图形在白底上画，所以用浅色底的墨色（onDark 为假）。
arp::symbols::SymbolLook paperLook() {
    arp::symbols::SymbolLook look;
    look.onDark = false;
    return look;
}

}

void SymbolPainter::paint(QPainter* painter, const QRectF& rect, int graType) {
    if (!painter || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    const arp::symbols::SymbolKind kind = static_cast<arp::symbols::SymbolKind>(graType);
    QRectF box = rect;
    // 母线按长条画，其余图形取居中的正方形，保证圆、弧不被拉成椭圆。
    if (kind != arp::symbols::SymbolKindBusbar) {
        const qreal side = qMin(rect.width(), rect.height());
        box = QRectF(rect.center().x() - side / 2.0, rect.center().y() - side / 2.0, side, side);
    }
    painter->save();
    arp::symbols::SymbolRenderer::paint(painter, kind, arp::symbols::SymbolState::Normal, box, paperLook());
    painter->restore();
}

void SymbolPainter::paintName(QPainter* painter, const QRectF& rect, const QString& name) {
    if (!painter || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    painter->save();
    const QRectF plate = inkPlate(painter, rect, true);
    arp::symbols::SymbolRenderer::paintName(painter, plate.adjusted(3.0, 2.0, -3.0, -2.0), name, paperLook());
    painter->restore();
}

bool SymbolPainter::paintCatalog(QPainter* painter, const QRectF& rect, int graId, const QString& name,
                                 const QString& hint) {
    const arp::symbols::SymbolKind kind = static_cast<arp::symbols::SymbolKind>(graId);
    if (!arp::symbols::SymbolRenderer::isCatalogMark(kind)) {
        return false;
    }
    if (!painter || rect.width() < 2.0 || rect.height() < 2.0) {
        return true;
    }
    painter->save();
    const QRectF plate = inkPlate(painter, rect, graId != arp::symbols::SymbolKindRemoteControl);
    const QRectF content = plate.adjusted(3.0, 2.0, -3.0, -2.0);
    if (content.width() > 4.0 && content.height() > 4.0) {
        QRectF mark;
        QRectF nameRect;
        const bool markOnTop = kind == arp::symbols::SymbolKindRemoteLocal ||
                               kind == arp::symbols::SymbolKindNetStatus ||
                               kind == arp::symbols::SymbolKindRemoteControl;
        if (markOnTop) {
            splitTopMark(content, mark, nameRect);
        } else {
            splitBottomMark(content, nameRect, mark);
        }
        arp::symbols::SymbolRenderer::paint(painter, kind, arp::symbols::SymbolState::Normal, mark, paperLook());
        const bool showHint = kind == arp::symbols::SymbolKindRemoteControl && !hint.isEmpty() &&
                              nameRect.height() >= 22.0 && nameRect.width() >= 48.0;
        if (showHint) {
            const QRectF titleRect(nameRect.left(), nameRect.top(), nameRect.width(), nameRect.height() * 0.56);
            const QRectF hintRect(nameRect.left(), nameRect.top() + nameRect.height() * 0.58, nameRect.width(),
                                  nameRect.height() * 0.40);
            arp::symbols::SymbolRenderer::paintName(painter, titleRect, name, paperLook());
            arp::symbols::SymbolRenderer::paintName(painter, hintRect, hint, paperLook());
        } else {
            arp::symbols::SymbolRenderer::paintName(painter, nameRect, name, paperLook());
        }
    }
    painter->restore();
    return true;
}

}
