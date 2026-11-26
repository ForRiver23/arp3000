#ifndef ARP_UI_LINE_ICON_ENGINE_H
#define ARP_UI_LINE_ICON_ENGINE_H

#include <QIcon>
#include <QIconEngine>

namespace arp {
namespace ui {

/*
 * Qt 自带控件要的标准图标（QStyle::standardIcon）改成和界面图标一个风格的细线图（用户 2026-11-26
 * 「图标统一风格重新设计」）：24 格网格，墨色 #303030，24 像素时线宽 1.5 像素（按边长等比，不细于
 * 1.25），圆头圆角，不填色；禁用时变灰。按要的大小直接画，不缩放图片，高分屏下也不糊。
 * 消息框的警告、信息、提问、错误也是单色线框：颜色只表示状态，图标不带颜色（README「图标」）。
 */
class LineIconEngine : public QIconEngine {
public:
    enum class Glyph {
        Close,        // 停靠窗关闭、搜索框清除：一道细线叉
        Float,        // 停靠窗浮动：两个错开的方框
        Warning,      // 消息框：三角里一个叹号
        Information,  // 消息框：圆里一个 i
        Question,     // 消息框：圆里一个问号
        Critical,     // 消息框：圆里一个叉
        ArrowLeft,    // 日历翻页等：细线折角
        ArrowRight,
        ArrowUp,
        ArrowDown,
        MoreHorizontal,  // 工具栏放不下时的溢出按钮：两道折角
        MoreVertical,
    };

    explicit LineIconEngine(Glyph glyph);

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State state) override;
    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override;
    QIconEngine *clone() const override;

    /* 一种细线图标。 */
    static QIcon icon(Glyph glyph);

private:
    Glyph m_glyph;
};

}  // namespace ui
}  // namespace arp

#endif
