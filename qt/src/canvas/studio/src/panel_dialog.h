#ifndef ARP_CANVAS_PANEL_DIALOG_H
#define ARP_CANVAS_PANEL_DIALOG_H

#include <QDialog>

namespace arp {
namespace canvas {

/*
 * 画面页的弹出窗：图元属性（双击图元）、画面属性（双击空白处）、图层、运行预览。
 * 内容是画面页给的面板；不挡画面（非模态），改动即时入撤销栈，关窗不撤销。
 */
class PanelDialog : public QDialog {
    Q_OBJECT
public:
    /* columns、lines 是初始大小，按字符宽和行高量，不写死像素。 */
    PanelDialog(QWidget *content, int columns, int lines, QWidget *parent);

    /* 显示并弹到最前。 */
    void present();
};

}  // namespace canvas
}  // namespace arp

#endif
