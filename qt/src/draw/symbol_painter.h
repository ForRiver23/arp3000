#ifndef SYMBOL_PAINTER_H
#define SYMBOL_PAINTER_H

class QPainter;
class QRectF;
class QString;

namespace draw {

class SymbolPainter {
public:
    static void paint(QPainter* painter, const QRectF& rect, int graType);
    static void paintName(QPainter* painter, const QRectF& rect, const QString& name);
};

}

#endif
