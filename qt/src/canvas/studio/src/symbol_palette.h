#ifndef ARP_CANVAS_SYMBOL_PALETTE_H
#define ARP_CANVAS_SYMBOL_PALETTE_H

#include "arp/canvas/studio_export.h"

#include <QWidget>

class QComboBox;
class QLineEdit;
class QListWidget;

namespace arp {
namespace studio {
class StudioContext;
}

namespace canvas {

/*
 * 图形组态「模板」页签：图元库。按符号组分段，每个图元一格，格里是图元的预览图，下面是名称，
 * 悬停看全名和 GRAID。格子拖到画布上生成图元。上面的搜索框按名称或 GRAID 筛选。
 * 库里有 SYMBOLGRPINFO、SYMBOLFILEINFO 的行就用库里的，否则用内置目录。
 * 预览带颜色（用户 2026-11-13 要求）：底色同编辑画布（黑），一次设备（有端子的图元）按上面选的电压
 * 等级着色（缺省 35kV，可选「不着色」），曲线、信号灯、压板、目录型标注不取电压色；拖到画布上的一次
 * 设备带上所选的电压等级。
 */
class ARP_CANVAS_STUDIO_EXPORT SymbolPalette : public QWidget {
    Q_OBJECT
public:
    explicit SymbolPalette(arp::studio::StudioContext *context, QWidget *parent = nullptr);

    QListWidget *list() const;
    QLineEdit *searchBox() const;
    QComboBox *voltageBox() const;
    /* 当前选的电压等级（千伏），「不着色」为 0。 */
    double voltageKv() const;
    void setVoltageKv(double kv);
    /* 一格预览图（自检、截图用）：graId 的图元按当前电压等级画成 side 像素见方。 */
    QPixmap preview(qint64 graId, int side) const;

private:
    void fill(arp::studio::StudioContext *context);
    void applyFilter();
    void repaintPreviews();

    QLineEdit *m_search;
    QComboBox *m_voltage;
    QListWidget *m_list;
};

}  // namespace canvas
}  // namespace arp

#endif
