#ifndef SYMBOL_PAINTER_H
#define SYMBOL_PAINTER_H

class QPainter;
class QRectF;
class QString;

namespace draw {

class SymbolPainter {
public:
    // 1–18 保持原有 IEC 形状。27、28、29、30、52、53、54 的 graType 与 GRAID 相同，在此另画。
    static void paint(QPainter* painter, const QRectF& rect, int graType);
    static void paintName(QPainter* painter, const QRectF& rect, const QString& name);
    // 5001/5002/6001/6002/6003 画出可区分的名牌。name 用库里的原文。hint 只在遥控名牌放得下时画出。
    static bool paintCatalog(QPainter* painter, const QRectF& rect, int graId, const QString& name,
                             const QString& hint);
};

}

#endif
