#ifndef ARP_SYMBOLS_SYMBOL_SHAPES_H
#define ARP_SYMBOLS_SYMBOL_SHAPES_H

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"
#include "symbol_shape_context.h"

#include <QColor>
#include <QRectF>

class QPainter;

namespace arp {
namespace symbols {
namespace detail {

// 同色暗相底色（国内变电站 SCADA「一色一义、不串黄」规范）：
// 将状态色压暗为深色实心底（约 1/3 明度，例如 #FF0000 -> #550000、#00FF00 -> #005500），
// 在纯黑画布上既保持明显明暗跳变，又绝不镂空混同黑底、绝不串色成黄。
inline QColor darkPulseFill(const QColor &color)
{
    if (!color.isValid()) {
        return QColor(0x38, 0x38, 0x38);
    }
    return color.darker(300);
}

// 一次设备、新能源、一次补充。voltageKv 只对母线生效。
void paintPrimaryShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);

// 曲线统计与二次目录项。
void paintCurveShape(ShapeContext &ctx, SymbolKind kind);
void paintSecondaryShape(ShapeContext &ctx, SymbolKind kind);
// 信号表格（遥测表格、遥信表格）的图元库小图：白底小表，深色表头一行，下面几行示意内容。
// 放到画面上的完整表格由 canvas 的 table_painter.h 按实际尺寸画。
void paintTableShape(ShapeContext &ctx, SymbolKind kind);
// 运行状态里不是标注型的：五防（锁）、投入退出（压板）、时间（数码管，文字取 look.text）。
void paintStatusShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);

// 双网元件（装置、交换机、计算机）：深蓝面板、图标、名称（look.text）、型号（look.subText）、
// 通讯状态和 A网、B网两个网口（look.netStates）。直接按矩形画，不随状态铺底块。
void paintDualNet(QPainter *painter, SymbolKind kind, const QRectF &rect, const SymbolLook &look);

// 新能源动态元件（储能 SOC、光伏出力、风机出力、风向、日照）：按 look 的 gauge* 和 text、subText 画。
void paintGauge(QPainter *painter, SymbolKind kind, const QRectF &rect, const SymbolLook &look);

// 目录型标注图元（远方就地、网络状态、遥测显示、遥控、遥调）。直接按矩形画；
// state 决定旋钮指向、网口指示灯与遥控实际合分状态；look.text、look.overLimit、look.blinkAlt 驱动实时数值与闪烁。
void paintCatalogMark(QPainter *painter, SymbolKind kind, const QRectF &rect, SymbolState state,
                      const SymbolLook &look);

} // namespace detail
} // namespace symbols
} // namespace arp

#endif
