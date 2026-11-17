#include "dbcfg_page.h"

#include "arp/ui/icons.h"
#include "arp/ui/qt_translation.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMainWindow>
#include <QScreen>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("arp"));
    QApplication::setApplicationName(QStringLiteral("arp_dbcfg"));
    QApplication::setWindowIcon(arp::ui::Icons::appIcon(arp::ui::AppIcon::DbConfig));
    arp::ui::QtTranslation::install(&app);

#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
    static_assert(__cplusplus >= 201103L && __cplusplus < 201402L, "arp_dbcfg requires C++11");
#endif

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QCoreApplication::translate("arp.dbcfg", "数据库配置与数据浏览独立预览"));
    parser.addHelpOption();
    QCommandLineOption iniOption(
        QStringList() << QStringLiteral("i") << QStringLiteral("ini"),
        QCoreApplication::translate("arp.dbcfg", "数据库配置文件路径"),
        QCoreApplication::translate("arp.dbcfg", "路径"));
    parser.addOption(iniOption);
    QCommandLineOption libraryDirOption(
        QStringLiteral("library-dir"),
        QCoreApplication::translate("arp.dbcfg", "驱动库搜索目录"),
        QCoreApplication::translate("arp.dbcfg", "目录"));
    parser.addOption(libraryDirOption);
    parser.process(app);

    QString iniPath = parser.value(iniOption);
    if (iniPath.isEmpty()) {
        iniPath = QDir(QCoreApplication::applicationDirPath())
                        .absoluteFilePath(QStringLiteral("database.ini"));
    }

    QString libraryDir = parser.value(libraryDirOption);

#if defined(ARP_DBCFG_WITH_ARP_DB)
    arp::dbcfg::installLiveBackendFactory(&arp::dbcfg::createArpLiveBackend);
#endif

    QMainWindow window;
    window.setWindowTitle(QCoreApplication::translate("arp.dbcfg", "数据库配置"));

    arp::dbcfg::DbcfgPage *page = new arp::dbcfg::DbcfgPage(&window);
    page->setIniPath(iniPath);
    if (!libraryDir.isEmpty()) {
        page->setLibraryDir(libraryDir);
    } else {
        /* 驱动库与程序放在同一目录（安装到 bin/ 后）；不再往上找 ..。 */
        const QString binDir = QCoreApplication::applicationDirPath();
        if (QFileInfo::exists(binDir)) {
            page->setLibraryDir(binDir);
        }
    }
    window.setCentralWidget(page);
    QRect area(0, 0, 1600, 960);
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        area = screen->availableGeometry();
    }
    window.resize(area.width(), area.height());
    window.showMaximized();

    return app.exec();
}
