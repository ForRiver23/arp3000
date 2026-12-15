#ifndef ARP_UI_LINE_GLYPHS_H
#define ARP_UI_LINE_GLYPHS_H

#include <QColor>
#include <QRect>
#include <QRectF>
#include <QTransform>
#include <Qt>

class QFontMetrics;
class QPainter;

namespace arp {
namespace ui {

/*
 * 样式自己画的线条图形（箭头、勾、加减号、标准图标）共用的画法，和界面图标一个风格
 * （README「图标」）：单色细线、圆头圆角、不填色。线宽随字高（字高的 1/14，不细于 1.25 像素）。
 * 箭头一律是细线折角，下拉框、数字框、滚动条、菜单、表头、日历翻页的箭头大小一致
 * （用户 2026-11-26「图标统一风格重新设计」）。
 */

/* 界面图标、线条记号的墨色：纸面上 #303030（同 tests/icon_painter.h 的 kIconInk），深色底上改用亮色，
 * 标准图标用它。 */
QColor glyphInk();
/* 线宽（逻辑像素）：字高的 1/14，不细于 1.25。 */
qreal glyphPenWidth(const QFontMetrics &metrics);
/* 折角箭头的半宽：字高的 0.24，不小于 3。 */
qreal chevronHalfWidth(const QFontMetrics &metrics);
/* 下拉框、数字框右边放箭头的一格宽度，随字高。 */
int arrowCellWidth(const QFontMetrics &metrics);
/* 在 area 正中画一道细线折角，direction 是尖的朝向，half 是半宽，pen 是线宽。 */
void drawChevron(QPainter *painter, const QRectF &area, Qt::ArrowType direction,
                 const QColor &color, qreal half, qreal pen);
/* 在正方形 box 里画一个勾（复选框、菜单的勾选）。 */
void drawCheckMark(QPainter *painter, const QRectF &box, const QColor &color, qreal pen);

/* 逻辑坐标到设备像素的变换（含高分屏缩放）。 */
QTransform toDevice(const QPainter *painter);
/* 以 box 的中心、按设备像素取一个边长为奇数的正方形（边长不小于 minSide），横竖线能正好居中，
 * 缩放 1.5 倍时也不糊、不缺角。 */
QRect deviceSquare(const QTransform &device, const QRectF &box, int minSide);
/* 按设备像素填一块（logical 是 toDevice 的逆变换），边线正好一个设备像素宽。 */
void fillDevice(QPainter *painter, const QTransform &logical, const QRect &deviceRect,
                const QColor &color);
/* 按设备像素画一圈一个像素宽的边框（rect 是逻辑坐标，边框落在它里面）。 */
void drawDeviceFrame(QPainter *painter, const QRect &rect, const QColor &color);

}  // namespace ui
}  // namespace arp

#endif
