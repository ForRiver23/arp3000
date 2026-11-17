// Qt 自带对话框的中文（arp::ui::QtTranslation）：查找目录的顺序；装上后选颜色对话框、标准按钮的
// 文字是中文（有官方译文用官方的，没有用内置译文），卸下后回到英文，再装上又是中文。

#include "arp/ui/qt_translation.h"

#include "arp/core/build_info.h"
#include "arp/core/text.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QStringList>
#include <QTextStream>

#include <cstdio>

namespace {

const char kProgram[] = "arp_ui_qt_translation_check";

int g_failures = 0;

void expect(bool condition, const QString &what)
{
    if (!condition) {
        QTextStream err(stderr);
        err.setCodec("UTF-8");
        err << kProgram << QStringLiteral(": 失败 ") << what << QStringLiteral("\n");
        ++g_failures;
    }
}

bool hasHan(const QString &text)
{
    for (int i = 0; i < text.size(); ++i) {
        const ushort u = text.at(i).unicode();
        if (u >= 0x4E00 && u <= 0x9FFF) {
            return true;
        }
    }
    return false;
}

// 选颜色对话框和标准按钮里的几条英文源串（Qt 5 的上下文与原文）。
struct Probe {
    const char *context;
    const char *source;
};

const Probe kProbes[] = {{"QColorDialog", "&Basic colors"},
                         {"QColorDialog", "&Custom colors"},
                         {"QColorDialog", "&Add to Custom Colors"},
                         {"QPlatformTheme", "Cancel"},
                         {"QPlatformTheme", "Close"},
                         {"QPlatformTheme", "OK"}};

bool allTranslated()
{
    for (size_t i = 0; i < sizeof(kProbes) / sizeof(kProbes[0]); ++i) {
        const QString text = QCoreApplication::translate(kProbes[i].context, kProbes[i].source);
        if (!hasHan(text)) {
            return false;
        }
    }
    return true;
}

bool noneTranslated()
{
    for (size_t i = 0; i < sizeof(kProbes) / sizeof(kProbes[0]); ++i) {
        const QString source = QLatin1String(kProbes[i].source);
        if (QCoreApplication::translate(kProbes[i].context, kProbes[i].source) != source) {
            return false;
        }
    }
    return true;
}

void printHelp()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("用法：%1 [--help] [--version]\n").arg(QLatin1String(kProgram));
    out << QStringLiteral("检查 Qt 自带对话框的中文译文能否装上、卸下。通过返回 0。\n");
}

}  // namespace

int main(int argc, char **argv)
{
    arp::core::setupConsoleUtf8();
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QString::fromStdString(arp::core::versionText(kProgram));
            return 0;
        }
        QTextStream err(stderr);
        err.setCodec("UTF-8");
        err << kProgram << QStringLiteral(": 不认识的参数 ") << args.at(i) << QStringLiteral("\n");
        return 2;
    }

    using arp::ui::QtTranslation;
    QTextStream out(stdout);
    out.setCodec("UTF-8");

    const QStringList dirs = QtTranslation::searchDirectories();
    expect(!dirs.isEmpty() &&
               QDir::cleanPath(dirs.first()) ==
                   QDir::cleanPath(QDir(QCoreApplication::applicationDirPath())
                                       .filePath(QStringLiteral("translations"))),
           QStringLiteral("先找可执行文件旁的 translations"));
    expect(dirs.contains(QLibraryInfo::location(QLibraryInfo::TranslationsPath)),
           QStringLiteral("再找 Qt 的译文目录"));

    expect(noneTranslated(), QStringLiteral("装之前是英文源串"));
    expect(QtTranslation::loadedFile().isEmpty(), QStringLiteral("装之前没有译文文件"));
    expect(!QtTranslation::install(nullptr), QStringLiteral("空程序对象不装"));

    // 装上后总是中文：找得到官方译文用官方的，找不到用内置的兜底译文（Qt 5.15.2 的官方安装没有
    // 简体中文的 qtbase 译文）。
    expect(QtTranslation::install(&app), QStringLiteral("装上"));
    expect(allTranslated(), QStringLiteral("装上后选颜色对话框和标准按钮是中文"));
    if (QtTranslation::hasOfficialCatalog()) {
        const QString file = QtTranslation::loadedFile();
        expect(QFileInfo(file).isFile(), QStringLiteral("官方译文文件存在"));
        out << QStringLiteral("官方译文：") << file << QStringLiteral("\n");
    } else {
        expect(QtTranslation::loadedFile().isEmpty(), QStringLiteral("没有官方译文时不报文件"));
        out << QStringLiteral("没找到官方译文（查找目录：") << dirs.join(QStringLiteral("；"))
            << QStringLiteral("），用内置译文。\n");
    }
    out << QStringLiteral("选颜色：") << QCoreApplication::translate("QColorDialog", "&Basic colors")
        << QStringLiteral("、") << QCoreApplication::translate("QColorDialog", "&Custom colors")
        << QStringLiteral("；按钮：") << QCoreApplication::translate("QPlatformTheme", "Cancel")
        << QStringLiteral("、") << QCoreApplication::translate("QPlatformTheme", "Close")
        << QStringLiteral("\n");

    QtTranslation::remove(&app);
    expect(noneTranslated(), QStringLiteral("卸下后回到英文"));
    expect(QtTranslation::loadedFile().isEmpty(), QStringLiteral("卸下后没有译文文件"));
    expect(QtTranslation::install(&app), QStringLiteral("再装一次"));
    expect(allTranslated(), QStringLiteral("再装后是中文"));
    expect(QtTranslation::install(&app), QStringLiteral("重复装不出错"));
    QtTranslation::remove(&app);
    expect(noneTranslated(), QStringLiteral("重复装后一次卸下就回到英文"));

    if (g_failures != 0) {
        return 1;
    }
    out << QStringLiteral("Qt 自带对话框的中文译文检查通过。\n");
    return 0;
}
