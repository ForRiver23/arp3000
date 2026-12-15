#include "arp/ui/qt_translation.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QPointer>
#include <QTranslator>

#include <cstring>

namespace arp {
namespace ui {

namespace {

// qtbase_zh_CN 是 Qt 5 的基础模块译文；windeployqt 把用到的模块合成 qt_zh_CN。
const char *const kCatalogs[] = {"qtbase_zh_CN", "qt_zh_CN"};

/*
 * 内置的兜底译文：Qt 自带对话框和控件里最常见的英文（标准按钮、选颜色、输入框和数值框的右键菜单、
 * 选文件、消息框的详细信息）。Qt 5.15.2 的官方安装里没有简体中文的 qtbase 译文，找不到官方译文时
 * 这些照样是中文；找得到时官方译文装在它上面，优先用官方的。
 * 表里是 Qt 源码里的上下文、英文原文和区分说明（disambiguation，没有的写 nullptr），不是本程序的界面文字。
 */
struct Entry {
    const char *context;
    const char *source;
    const char *disambiguation;
    const char *text;
};

const Entry kEntries[] = {
    {"QPlatformTheme", "OK", nullptr, "确定"},
    {"QPlatformTheme", "Save", nullptr, "保存"},
    {"QPlatformTheme", "Save All", nullptr, "全部保存"},
    {"QPlatformTheme", "Open", nullptr, "打开"},
    {"QPlatformTheme", "&Yes", nullptr, "是(&Y)"},
    {"QPlatformTheme", "Yes to &All", nullptr, "全部是(&A)"},
    {"QPlatformTheme", "&No", nullptr, "否(&N)"},
    {"QPlatformTheme", "N&o to All", nullptr, "全部否(&O)"},
    {"QPlatformTheme", "Abort", nullptr, "中止"},
    {"QPlatformTheme", "Retry", nullptr, "重试"},
    {"QPlatformTheme", "Ignore", nullptr, "忽略"},
    {"QPlatformTheme", "Close", nullptr, "关闭"},
    {"QPlatformTheme", "Cancel", nullptr, "取消"},
    {"QPlatformTheme", "Discard", nullptr, "放弃"},
    {"QPlatformTheme", "Help", nullptr, "帮助"},
    {"QPlatformTheme", "Apply", nullptr, "应用"},
    {"QPlatformTheme", "Reset", nullptr, "重置"},
    {"QPlatformTheme", "Restore Defaults", nullptr, "恢复默认"},
    {"QColorDialog", "Hu&e:", nullptr, "色调(&E)："},
    {"QColorDialog", "&Sat:", nullptr, "饱和度(&S)："},
    {"QColorDialog", "&Val:", nullptr, "亮度(&V)："},
    {"QColorDialog", "&Red:", nullptr, "红(&R)："},
    {"QColorDialog", "&Green:", nullptr, "绿(&G)："},
    {"QColorDialog", "Bl&ue:", nullptr, "蓝(&U)："},
    {"QColorDialog", "A&lpha channel:", nullptr, "透明度(&L)："},
    {"QColorDialog", "&HTML:", nullptr, "&HTML："},
    {"QColorDialog", "Select Color", nullptr, "选择颜色"},
    {"QColorDialog", "&Basic colors", nullptr, "基本颜色(&B)"},
    {"QColorDialog", "&Custom colors", nullptr, "自定义颜色(&C)"},
    {"QColorDialog", "&Add to Custom Colors", nullptr, "添加到自定义颜色(&A)"},
    {"QColorDialog", "&Pick Screen Color", nullptr, "从屏幕取色(&P)"},
    {"QColorDialog", "Cursor at %1, %2\nPress ESC to cancel", nullptr, "光标在 %1, %2\n按 Esc 取消"},
    {"QLineEdit", "&Undo", nullptr, "撤销(&U)"},
    {"QLineEdit", "&Redo", nullptr, "重做(&R)"},
    {"QLineEdit", "Cu&t", nullptr, "剪切(&T)"},
    {"QLineEdit", "&Copy", nullptr, "复制(&C)"},
    {"QLineEdit", "&Paste", nullptr, "粘贴(&P)"},
    {"QLineEdit", "Delete", nullptr, "删除"},
    {"QLineEdit", "Select All", nullptr, "全选"},
    {"QWidgetTextControl", "&Undo", nullptr, "撤销(&U)"},
    {"QWidgetTextControl", "&Redo", nullptr, "重做(&R)"},
    {"QWidgetTextControl", "Cu&t", nullptr, "剪切(&T)"},
    {"QWidgetTextControl", "&Copy", nullptr, "复制(&C)"},
    {"QWidgetTextControl", "Copy &Link Location", nullptr, "复制链接地址(&L)"},
    {"QWidgetTextControl", "&Paste", nullptr, "粘贴(&P)"},
    {"QWidgetTextControl", "Delete", nullptr, "删除"},
    {"QWidgetTextControl", "Select All", nullptr, "全选"},
    {"QAbstractSpinBox", "&Select All", nullptr, "全选(&S)"},
    {"QAbstractSpinBox", "&Step up", nullptr, "增大(&S)"},
    {"QAbstractSpinBox", "Step &down", nullptr, "减小(&D)"},
    {"QMessageBox", "Show Details...", nullptr, "显示详细信息..."},
    {"QMessageBox", "Hide Details...", nullptr, "隐藏详细信息..."},
    {"QFileDialog", "Look in:", nullptr, "查找范围："},
    {"QFileDialog", "File &name:", nullptr, "文件名(&N)："},
    {"QFileDialog", "Files of type:", nullptr, "文件类型："},
    {"QFileDialog", "&Open", nullptr, "打开(&O)"},
    {"QFileDialog", "&Save", nullptr, "保存(&S)"},
    {"QFileDialog", "&Choose", nullptr, "选择(&C)"},
    {"QFileDialog", "Open", nullptr, "打开"},
    {"QFileDialog", "Save As", nullptr, "另存为"},
    {"QFileDialog", "Find Directory", nullptr, "选择目录"},
    {"QFileDialog", "Directory:", nullptr, "目录："},
    {"QFileDialog", "Back", nullptr, "后退"},
    {"QFileDialog", "Forward", nullptr, "前进"},
    {"QFileDialog", "Parent Directory", nullptr, "上一级目录"},
    {"QFileDialog", "Create New Folder", nullptr, "新建文件夹"},
    {"QFileDialog", "New Folder", nullptr, "新建文件夹"},
    {"QFileDialog", "&New Folder", nullptr, "新建文件夹(&N)"},
    {"QFileDialog", "List View", nullptr, "列表"},
    {"QFileDialog", "Detail View", nullptr, "详细信息"},
    {"QFileDialog", "All Files (*)", nullptr, "所有文件 (*)"},
    {"QFileDialog", "&Rename", nullptr, "重命名(&R)"},
    {"QFileDialog", "&Delete", nullptr, "删除(&D)"},
    {"QFileDialog", "Show &hidden files", nullptr, "显示隐藏文件(&H)"},
    {"QFileDialog", "Recent Places", nullptr, "最近访问"},
    {"QFileSystemModel", "Name", nullptr, "名称"},
    {"QFileSystemModel", "Size", nullptr, "大小"},
    {"QFileSystemModel", "Type", "All other platforms", "类型"},
    {"QFileSystemModel", "Date Modified", nullptr, "修改日期"},
    {"QFileSystemModel", "My Computer", nullptr, "我的电脑"},
    {"QFileSystemModel", "Computer", nullptr, "计算机"},
    {"QInputDialog", "Enter a value:", nullptr, "输入一个值："},
};

bool sameText(const char *a, const char *b)
{
    if (a == nullptr || a[0] == '\0') {
        return b == nullptr || b[0] == '\0';
    }
    return b != nullptr && std::strcmp(a, b) == 0;
}

class FallbackTranslator : public QTranslator {
public:
    explicit FallbackTranslator(QObject *parent) : QTranslator(parent) {}

    QString translate(const char *context, const char *sourceText, const char *disambiguation,
                      int n) const override
    {
        Q_UNUSED(n);
        if (context == nullptr || sourceText == nullptr) {
            return QString();
        }
        for (size_t i = 0; i < sizeof(kEntries) / sizeof(kEntries[0]); ++i) {
            const Entry &e = kEntries[i];
            if (std::strcmp(e.context, context) == 0 && std::strcmp(e.source, sourceText) == 0 &&
                sameText(e.disambiguation, disambiguation)) {
                return QString::fromUtf8(e.text);
            }
        }
        return QString();
    }

    bool isEmpty() const override { return false; }
};

// 一个进程一份，挂在 QCoreApplication 下，随程序释放；用 QPointer 防程序对象销毁后悬空。
QPointer<QTranslator> g_fallback;
QPointer<QTranslator> g_official;
QPointer<QCoreApplication> g_ownerApp;
QString g_loadedFile;
bool g_installed = false;

QTranslator *loadOfficial(QCoreApplication *app, QString *file)
{
    const QStringList dirs = QtTranslation::searchDirectories();
    for (int d = 0; d < dirs.size(); ++d) {
        for (size_t c = 0; c < sizeof(kCatalogs) / sizeof(kCatalogs[0]); ++c) {
            const QString name = QLatin1String(kCatalogs[c]);
            QTranslator *translator = new QTranslator(app);
            if (translator->load(name, dirs.at(d))) {
                *file = QFileInfo(QDir(dirs.at(d)), name + QStringLiteral(".qm")).absoluteFilePath();
                return translator;
            }
            delete translator;
        }
    }
    return nullptr;
}

}  // namespace

QStringList QtTranslation::searchDirectories()
{
    QStringList dirs;
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appDir.isEmpty()) {
        dirs << QDir(appDir).filePath(QStringLiteral("translations"));
    }
    const QString qtDir = QLibraryInfo::location(QLibraryInfo::TranslationsPath);
    if (!qtDir.isEmpty() && !dirs.contains(qtDir)) {
        dirs << qtDir;
    }
    return dirs;
}

bool QtTranslation::install(QCoreApplication *app)
{
    if (app == nullptr) {
        return false;
    }
    if (g_installed && g_ownerApp == app && g_fallback != nullptr) {
        return true;
    }
    if (g_fallback == nullptr || g_ownerApp != app) {
        g_loadedFile.clear();
        g_fallback = new FallbackTranslator(app);
        g_official = loadOfficial(app, &g_loadedFile);
        g_ownerApp = app;
    }
    // 后装的先查：官方译文装在兜底译文上面。
    app->installTranslator(g_fallback);
    if (g_official != nullptr) {
        app->installTranslator(g_official);
    }
    g_installed = true;
    return true;
}

void QtTranslation::remove(QCoreApplication *app)
{
    if (app != nullptr) {
        if (g_official != nullptr) {
            app->removeTranslator(g_official);
        }
        if (g_fallback != nullptr) {
            app->removeTranslator(g_fallback);
        }
    }
    g_installed = false;
}

QString QtTranslation::loadedFile()
{
    return g_installed && g_official != nullptr ? g_loadedFile : QString();
}

bool QtTranslation::hasOfficialCatalog()
{
    return g_official != nullptr;
}

}  // namespace ui
}  // namespace arp
