#ifndef SYMBOL_PAINTER_H
#define SYMBOL_PAINTER_H

class QPainter;
class QRectF;

namespace draw {

class SymbolPainter {
public:
    static void paint(QPainter* painter, const QRectF& rect, int graType);
};

}

#endif
