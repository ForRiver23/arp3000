#ifndef SYMBOL_PAINTER_H
#define SYMBOL_PAINTER_H

class QPainter;
class QRectF;
class QString;

namespace draw {

// draw 的图元外观。图形由 arp_symbols 的 SymbolRenderer 画，这里只负责 draw 自己的白底、墨框和名牌版式。
class SymbolPainter {
public:
    // graType 为 SYMBOLFILEINFO.GRATYPE，形状图元与 GRAID 同值。
    static void paint(QPainter* painter, const QRectF& rect, int graType);
    static void paintName(QPainter* painter, const QRectF& rect, const QString& name);
    // 5001/5002/6001/6002/6003 画出可区分的名牌。name 用库里的原文。hint 只在遥控名牌放得下时画出。
    static bool paintCatalog(QPainter* painter, const QRectF& rect, int graId, const QString& name,
                             const QString& hint);
};

}

#endif
