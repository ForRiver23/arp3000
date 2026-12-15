#ifndef ARP_SYMBOLS_SYMBOL_SHAPES_H
#define ARP_SYMBOLS_SYMBOL_SHAPES_H

#include "arp/symbols/symbol_kind.h"
#include "arp/symbols/symbol_renderer.h"
#include "symbol_shape_context.h"

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QVector>

class QPainter;

namespace arp {
namespace symbols {
namespace detail {

// 一次设备、新能源、一次补充。voltageKv 只对母线生效。
void paintPrimaryShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);

// 厂站高频补充的一次设备与新能源（熔断器、负荷开关、双分裂与自耦变压器、消弧线圈、接地电阻、
// 电动机、负荷、阻波器、SVC、充电机、蓄电池组、柴油发电机、PCS），由 paintPrimaryShape 转来。
void paintStationShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);
// 一次设备画法共用的笔画（symbol_shapes_primary.cpp）：绕组接线方式（WindingConnection）画在
// (cx, cy) 处、外接圆半径 size；接地符号三道横线（第一道纵坐标 y，墨色不跟电压色）；实心多边形；
// 一个周期的正弦（x0 到 x0+width，中心线 y，振幅 amp）。坐标都是设计坐标。
void paintWinding(ShapeContext &ctx, qreal cx, qreal cy, qreal size, int connection,
                  const QColor &color);
void earthSymbol(ShapeContext &ctx, qreal y);
void fillPolygon(ShapeContext &ctx, const QVector<QPointF> &points, const QColor &color);
void sineWave(ShapeContext &ctx, qreal x0, qreal y, qreal width, qreal amp, const QColor &color);
// 刀闸类的动触刀（隔离开关、接地刀闸、负荷开关共用）：支点圆心 (50, pivotY)、半径 pivotR，刀片从
// 圆的边上起；合位竖直到 tipY，分位到 (openX, openY)。取位置色，线宽是引线的 1.6 倍。
void paintBlade(ShapeContext &ctx, qreal pivotY, qreal pivotR, qreal tipY, qreal openX,
                qreal openY);
// 曲线统计与二次目录项。光字牌通讯中断时边框画白（look.interrupted）。
void paintCurveShape(ShapeContext &ctx, SymbolKind kind);
void paintSecondaryShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);
// 信号表格（遥测表格、遥信表格）的图元库小图：白底小表，深色表头一行，下面几行示意内容。
// 放到画面上的完整表格由 canvas 的 table_painter.h 按实际尺寸画。
void paintTableShape(ShapeContext &ctx, SymbolKind kind);
// 运行状态里不是标注型的：五防（锁）、投入退出（压板）、时间（数码管，文字取 look.text）。
void paintStatusShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look);

// 网口（RJ45）的正面：正方形的壳按状态色填，一圈窄边，中间深色插孔、插孔顶上一排铜针脚，在 box 里
// 居中。网络状态（5002）和双网元件的 A网、B网都只调这一处，状态的颜色和记号也只在这里定，各处网口
// 形状、比例、颜色一样（用户 2026-12-04「各网口样式不一致」「网口外宽过宽」）：连通绿；断开红、
// 插孔上一个白叉；数据无效（通讯中断）壳不填色，只把壳边、插孔边和针脚描白（白色面积小，
// 用户 2026-11-19）；不定品红；检修黄；没关联暗色。
enum class PortState { Up, Down, Invalid, Indeterminate, Maintenance, Unlinked };
void paintRjPort(QPainter *painter, const QRectF &box, PortState state);

// 双网元件（装置、交换机、计算机）：深蓝面板、图标、名称（look.text）、型号（look.subText）、
// 通讯状态和 A网、B网两个网口（look.netStates）。直接按矩形画，不随状态铺底块。
void paintDualNet(QPainter *painter, SymbolKind kind, const QRectF &rect, const SymbolLook &look);

// 新能源动态元件（储能 SOC、光伏出力、风机出力、风向、日照）：按 look 的 gauge* 和 text、subText 画。
void paintGauge(QPainter *painter, SymbolKind kind, const QRectF &rect, const SymbolLook &look);
// SymbolRenderer::gaugeAnimationRate 的实现，和画法里判充电、放电的门槛在同一个文件。
qreal gaugeAnimationRate(SymbolKind kind, const SymbolLook &look);
// SymbolRenderer::windDirectionName 的实现：风向角度的八方位名，NaN、±Inf 返回空串。
QString directionName(double degrees);
// 四遥显示的动态监视元件（潮流方向、圆形表盘、模拟量棒图、主变档位），由 paintGauge 转来。
void paintMonitorGauge(QPainter *painter, SymbolKind kind, const QRectF &rect,
                       const SymbolLook &look);
// 四遥显示动态元件的动画速度（只有潮流方向会动），由 gaugeAnimationRate 转来；判待机的门槛和
// 潮流方向的画法在同一个文件。
qreal monitorAnimationRate(SymbolKind kind, const SymbolLook &look);

// 目录型标注图元（远方就地、网络状态、遥测显示、遥控、遥调）。直接按矩形画；
// state 决定旋钮指向、网口状态与遥控实际合分状态；look.text、look.overLimit 驱动实时数值与越限。
void paintCatalogMark(QPainter *painter, SymbolKind kind, const QRectF &rect, SymbolState state,
                      const SymbolLook &look);

} // namespace detail
} // namespace symbols
} // namespace arp

#endif
