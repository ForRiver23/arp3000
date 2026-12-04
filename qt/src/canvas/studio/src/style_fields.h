#ifndef ARP_CANVAS_STYLE_FIELDS_H
#define ARP_CANVAS_STYLE_FIELDS_H

#include "arp/canvas/studio_export.h"

#include <QIcon>
#include <QSize>
#include <QString>

class QCheckBox;
class QComboBox;
class QFontComboBox;
class QFormLayout;
class QSpinBox;
class QWidget;

namespace arp {
namespace canvas {

class ColorButton;

/* 线型下拉框（格式工具栏、图元属性窗的「样式」、设置图形共用；原来各写一份、项数不一样，
 * 属性窗把点划线读成点线）：实线、虚线、点线、点划线，每项前面一段样例；项的数据是
 * Qt::PenStyle 的值，同画面内容里存的 lineStyle。 */
ARP_CANVAS_STUDIO_EXPORT QComboBox *createLineStyleCombo(QWidget *parent);
/* 选中 lineStyle 那一项；表里没有的按实线。 */
ARP_CANVAS_STUDIO_EXPORT void setLineStyle(QComboBox *combo, int lineStyle);
ARP_CANVAS_STUDIO_EXPORT int lineStyleOf(const QComboBox *combo);
/* 线型、线宽的样例：一段横线，墨色同界面图标。 */
ARP_CANVAS_STUDIO_EXPORT QIcon lineSampleIcon(Qt::PenStyle style, qreal width, const QSize &size);

struct TextStyleOptions {
    bool defaultSize = false;  // 字号可以是「缺省」（值 0：图元没设字号，按缺省字号画）
    bool underline = true;     // 有没有下划线（名称标注没有）
    QString noColor;           // 颜色的空值叫法：「缺省」「不改颜色」
};

struct TextStyleFields {
    QFontComboBox *family = nullptr;
    QSpinBox *size = nullptr;
    QCheckBox *bold = nullptr;
    QCheckBox *italic = nullptr;
    QCheckBox *underline = nullptr;  // options.underline 为假时是 nullptr
    ColorButton *color = nullptr;
};

/* 在表单里加文字样式的四行：字体、字号（磅）、字形（粗体、斜体、下划线）、颜色。
 * 「设置文字」「文字属性」「文字样式」三个窗用同一套控件和行名（studio-frame.md 2.1）。 */
ARP_CANVAS_STUDIO_EXPORT TextStyleFields addTextStyleRows(QFormLayout *form, QWidget *parent,
                                                          const TextStyleOptions &options);

}  // namespace canvas
}  // namespace arp

#endif
