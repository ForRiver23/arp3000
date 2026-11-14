#ifndef ARP_CANVAS_LABEL_DIALOG_H
#define ARP_CANVAS_LABEL_DIALOG_H

#include "arp/canvas/canvas_scene_data.h"

#include <QColor>
#include <QDialog>
#include <QPointF>
#include <QString>

class QCheckBox;
class QFontComboBox;
class QLineEdit;
class QSpinBox;
class QToolButton;

namespace arp {
namespace canvas {

class SceneEditor;

/*
 * 文字属性窗：双击图元的名称标注时弹出（模态，不阻塞事件循环）。改名称的文字、字体、字号、粗体、
 * 斜体、颜色，运行画面上隐藏，或回到缺省位置。「确定」把改动作为一条可撤销的命令写进画面。
 * 只读时（未登录、运行预览中）控件可看不可改。
 */
class LabelDialog : public QDialog {
    Q_OBJECT
public:
    /* currentOffset 是名称现在相对图元原点的位置：没挪过位置的名称要改成显示时，按它记下位置。 */
    LabelDialog(SceneEditor *editor, const QString &elementId, const QPointF &currentOffset,
                bool editable, QWidget *parent = nullptr);

    QString elementId() const { return m_id; }
    /* 按窗里的设置算出的文字和名称标注。 */
    QString text() const;
    NameLabel nameLabel() const;
    /* 写进画面（一条撤销记录）；没有改动时不入栈，返回 false。 */
    bool apply();

private:
    void pickColor();

    SceneEditor *m_editor;
    QString m_id;
    QString m_text;
    NameLabel m_label;
    qint64 m_graId;
    QPointF m_offset;
    bool m_bus;
    QColor m_color;
    // 字体框打开时显示的字体：机器上没有缺省字体时字体框显示的是替代字体，没改过就不算改。
    QString m_shownFamily;
    QLineEdit *m_textEdit;
    QFontComboBox *m_family;
    QSpinBox *m_size;
    QCheckBox *m_bold;
    QCheckBox *m_italic;
    QToolButton *m_colorButton;
    QCheckBox *m_hidden;
    QCheckBox *m_autoPlace;
};

}  // namespace canvas
}  // namespace arp

#endif
