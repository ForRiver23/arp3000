#ifndef ARP_UI_QT_TRANSLATION_H
#define ARP_UI_QT_TRANSLATION_H

#include "arp/ui/export.h"

#include <QString>
#include <QStringList>

class QCoreApplication;

namespace arp {
namespace ui {

/*
 * Qt 自带对话框和控件的中文：选颜色、选文件、选字体、消息框和对话框的「确定」「取消」，
 * 输入框的右键菜单等。程序自己的文字用中文源串，不靠译文；这些是 Qt 库里的英文源串，
 * 要装 Qt 的中文译文 qtbase_zh_CN.qm 才是中文。
 *
 * 依次找：可执行文件旁的 translations（windeployqt 和 cmake/products.cmake 的安装位置），
 * 再找 Qt 自己的译文目录（从构建目录运行时）。另有一份内置的兜底译文（标准按钮、选颜色、右键菜单、
 * 选文件等常用的几十条）：Qt 5.15.2 的官方安装里没有简体中文的 qtbase 译文，找不到官方译文时也是中文；
 * 找得到时官方译文优先。
 * 每个有窗口的程序在建好 QApplication 之后调一次 install()；组态工具切到英文时调 remove()。
 */
class ARP_UI_EXPORT QtTranslation {
public:
    // 装上 Qt 自带文字的中文（兜底译文，加上找得到的官方译文）；app 为空时返回 false。
    static bool install(QCoreApplication *app);
    // 卸下（界面切到英文时）。
    static void remove(QCoreApplication *app);
    // 装上的官方译文文件；没有官方译文（只有兜底）或没装上时为空。
    static QString loadedFile();
    // 找到了官方译文（qtbase_zh_CN.qm 或 qt_zh_CN.qm）。
    static bool hasOfficialCatalog();
    // 查找译文的目录，按先后顺序。
    static QStringList searchDirectories();
};

}  // namespace ui
}  // namespace arp

#endif
