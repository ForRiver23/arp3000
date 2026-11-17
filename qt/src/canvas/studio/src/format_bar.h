#ifndef ARP_CANVAS_FORMAT_BAR_H
#define ARP_CANVAS_FORMAT_BAR_H

#include "arp/canvas/canvas_scene_data.h"
#include "arp/ui/tool_bar.h"

#include <QColor>

#include <functional>

class QComboBox;
class QFont;
class QFontComboBox;
class QToolButton;

namespace arp {
namespace canvas {

class EditorScene;
class SceneEditor;

/*
 * 画面编辑页的格式工具栏（用户 2026-11-17 给的 NS3000 工具栏截图，「线宽线形需要能够配置」）：
 * 图层、字体、字号、粗体、斜体、下划线、文字颜色、线条颜色、填充颜色、线型、线宽。
 * 改动对全部选中的对象一起生效，一次改动一条撤销记录：
 *   - 基本图形：改它自己的样式（ShapeStyle）；有字的（文字、按钮、遥测文本框）也改字体和文字颜色；
 *   - 设备等图元：字体、文字颜色改它的名称标注；线宽是线条粗细的倍数，线型同基本图形；
 *   - 连线：线条颜色、线型、线宽（格式版本 14）。
 * 图层下拉框选了别的层：选中的图元移过去，之后新放的图元也放在这一层。
 * 选中改变时按第一个选中的对象把各项显示出来。
 */
class FormatBar : public arp::ui::ToolBar {
    Q_OBJECT
public:
    FormatBar(SceneEditor *editor, EditorScene *scene, QWidget *parent = nullptr);

    /* 画面内容变了（图层增删、撤销）或选中变了：重填图层，按选中的对象显示各项。 */
    void refresh();
    /* 右键「文字样式…」：给选中的对象一次设字体、字号、粗体、斜体、下划线和文字颜色（color 无效时
     * 不改颜色），一条撤销记录。没有可改的返回 false。 */
    bool applyTextStyle(const QFont &font, const QColor &color);

private:
    typedef std::function<bool(CanvasElement &)> ElementChange;
    typedef std::function<bool(CanvasWire &)> WireChange;

    /* 对选中的图元和连线做一次改动；没有选中、或什么也没改时不入撤销栈，返回 false。 */
    bool apply(const QString &text, const ElementChange &element, const WireChange &wire);
    void pickColor(int which);
    void updateColorIcons();

    SceneEditor *m_editor;
    EditorScene *m_scene;
    QComboBox *m_layer;
    QFontComboBox *m_font;
    QComboBox *m_size;
    QAction *m_bold;
    QAction *m_italic;
    QAction *m_underline;
    QToolButton *m_textColor;
    QToolButton *m_lineColor;
    QToolButton *m_fillColor;
    QComboBox *m_lineStyle;
    QComboBox *m_lineWidth;
    QColor m_colors[3];
    bool m_syncing;
};

}  // namespace canvas
}  // namespace arp

#endif
