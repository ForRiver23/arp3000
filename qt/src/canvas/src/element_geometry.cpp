#include "arp/canvas/element_geometry.h"

#include "arp/canvas/scene_data.h"
#include "arp/symbols/symbol_kind_info.h"

namespace arp {
namespace canvas {

QTransform elementOrientation(const QRectF &rect, qreal rotation, bool flipX, bool flipY, qreal sx,
                              qreal sy) {
    const QPointF c = rect.center();
    QTransform t;
    t.translate(c.x(), c.y());
    t.rotate(rotation);
    t.scale((flipX ? -1.0 : 1.0) * sx, (flipY ? -1.0 : 1.0) * sy);
    t.translate(-c.x(), -c.y());
    return t;
}

QTransform elementTransform(const Element &element, const QRectF &rect, bool scaled) {
    const bool sizedX = scaled && element.width > 0.0 && rect.width() > 0.0;
    const bool sizedY = scaled && element.height > 0.0 && rect.height() > 0.0;
    return elementOrientation(rect, element.rotation, element.flipX, element.flipY,
                              sizedX ? element.width / rect.width() : 1.0,
                              sizedY ? element.height / rect.height() : 1.0);
}

QRectF symbolBodyRect(const Element &element) {
    const symbols::SymbolKind kind = static_cast<symbols::SymbolKind>(element.graId);
    QSizeF size(48.0, 48.0);
    if (symbols::SymbolKindTable::contains(kind)) {
        const symbols::SymbolKindInfo info = symbols::SymbolKindTable::info(kind);
        size = info.size;
        if (element.handcart && info.baseKind == symbols::SymbolKindBreaker) {
            size = symbols::SymbolKindTable::info(info.kind == symbols::SymbolKindBreakerHorizontal
                                                      ? symbols::SymbolKindHandcartHorizontal
                                                      : symbols::SymbolKindHandcart)
                       .size;
        }
    }
    if (element.length > 0.0 && size.width() >= 2.0 * size.height()) {
        size.setWidth(element.length);
    }
    return QRectF(QPointF(0.0, 0.0), size);
}

QVector<QPointF> elementTerminals(const Element &element) {
    QVector<QPointF> terminals;
    const symbols::SymbolKind kind = static_cast<symbols::SymbolKind>(element.graId);
    if (!shapeKindOf(element).isEmpty() || !symbols::SymbolKindTable::contains(kind)) {
        return terminals;
    }
    const symbols::SymbolKindInfo info = symbols::SymbolKindTable::info(kind);
    QVector<symbols::SymbolTerminal> rawTerminals = info.terminals;
    if (element.length > 0.0 && info.size.width() >= 2.0 * info.size.height() &&
        rawTerminals.size() >= 2) {
        QVector<symbols::SymbolTerminal> taps;
        taps.append(rawTerminals.at(0));
        taps.append(rawTerminals.at(1));
        int n = static_cast<int>(element.length / 200.0);
        if (n < 5) {
            n = 5;
        }
        for (int side = 0; side < 2; ++side) {
            for (int k = 0; k < n; ++k) {
                symbols::SymbolTerminal tap;
                tap.pos = QPointF((k + 0.5) / n, side == 0 ? 0.0 : 1.0);
                tap.dir = QPointF(0.0, side == 0 ? -1.0 : 1.0);
                taps.append(tap);
            }
        }
        rawTerminals = taps;
    }
    const QRectF body = symbolBodyRect(element);
    const QTransform t =
        elementTransform(element, body) * QTransform::fromTranslate(element.x, element.y);
    for (int k = 0; k < rawTerminals.size(); ++k) {
        const QPointF pos = rawTerminals.at(k).pos;
        terminals.append(t.map(QPointF(body.width() * pos.x(), body.height() * pos.y())));
    }
    return terminals;
}

}  // namespace canvas
}  // namespace arp
