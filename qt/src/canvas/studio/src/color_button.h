#ifndef ARP_CANVAS_COLOR_BUTTON_H
#define ARP_CANVAS_COLOR_BUTTON_H

#include "arp/canvas/studio_export.h"

#include <QColor>
#include <QString>
#include <QToolButton>

namespace arp {
namespace canvas {

/*
 * 组态工具里选颜色的按钮：图元属性窗、设置图形、文字样式、决策表、曲线和表格配置、画面属性
 * 都用它，样子和用法一样（docs/ui/studio-frame.md 2.1「颜色按钮与文字样式」）。图标是一块色样
 * （没设颜色时画一道斜线），旁边写颜色值或空值的叫法；点按钮开取色窗。noneText 不空时按钮右边
 * 一格下拉，菜单里是「选择颜色…」和空值一项（「缺省」「不改颜色」「无底色」），选空值就是无效
 * 颜色 QColor()。
 */
class ARP_CANVAS_STUDIO_EXPORT ColorButton : public QToolButton {
    Q_OBJECT
public:
    ColorButton(const QString &noneText, const QString &dialogTitle, QWidget *parent = nullptr);

    QColor color() const { return m_color; }
    /* 程序里设颜色，不发 colorChanged。 */
    void setColor(const QColor &color);
    /* 没设颜色时取色窗从哪个颜色起（缺省白：画布是黑底）。 */
    void setFallback(const QColor &color) { m_fallback = color; }

signals:
    /* 用户在取色窗里选了颜色，或在菜单里选了空值。 */
    void colorChanged(const QColor &color);

private:
    void pick();
    void choose(const QColor &color);

    QColor m_color;
    QColor m_fallback;
    QString m_none;
    QString m_title;
};

}  // namespace canvas
}  // namespace arp

#endif
