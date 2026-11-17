#include "arp/ui/qt_translation.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QTranslator>

namespace arp {
namespace ui {

namespace {

// 一个进程一份，挂在 QCoreApplication 下，随程序释放。
QTranslator *g_translator = nullptr;
QString g_loadedFile;
bool g_installed = false;

// qtbase_zh_CN 是 Qt 5 的基础模块译文；windeployqt 把用到的模块合成 qt_zh_CN。
const char *const kCatalogs[] = {"qtbase_zh_CN", "qt_zh_CN"};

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
    if (g_installed) {
        return true;
    }
    if (g_translator != nullptr) {
        g_installed = app->installTranslator(g_translator);
        return g_installed;
    }
    const QStringList dirs = searchDirectories();
    for (int d = 0; d < dirs.size(); ++d) {
        for (size_t c = 0; c < sizeof(kCatalogs) / sizeof(kCatalogs[0]); ++c) {
            const QString name = QLatin1String(kCatalogs[c]);
            QTranslator *translator = new QTranslator(app);
            if (translator->load(name, dirs.at(d))) {
                g_translator = translator;
                g_loadedFile = QFileInfo(QDir(dirs.at(d)), name + QStringLiteral(".qm"))
                                   .absoluteFilePath();
                g_installed = app->installTranslator(g_translator);
                return g_installed;
            }
            delete translator;
        }
    }
    return false;
}

void QtTranslation::remove(QCoreApplication *app)
{
    if (app != nullptr && g_translator != nullptr) {
        app->removeTranslator(g_translator);
    }
    g_installed = false;
}

QString QtTranslation::loadedFile()
{
    return g_installed ? g_loadedFile : QString();
}

}  // namespace ui
}  // namespace arp
