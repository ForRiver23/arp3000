#ifndef ARP_UI_QT_TRANSLATION_H
#define ARP_UI_QT_TRANSLATION_H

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
 * 再找 Qt 自己的译文目录（从构建目录运行时）。都找不到时对话框留英文，不影响运行。
 * 每个有窗口的程序在建好 QApplication 之后调一次 install()；组态工具切到英文时调 remove()。
 */
class QtTranslation {
public:
    // 装上 Qt 自带文字的中文译文；已装上时直接返回 true。找不到译文文件返回 false。
    static bool install(QCoreApplication *app);
    // 卸下（界面切到英文时）。
    static void remove(QCoreApplication *app);
    // 装上的译文文件；没装上时为空。
    static QString loadedFile();
    // 查找译文的目录，按先后顺序。
    static QStringList searchDirectories();
};

}  // namespace ui
}  // namespace arp

#endif
