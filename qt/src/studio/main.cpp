#include "db_self_check.h"
#include "self_check.h"
#include "session_dialog.h"
#include "store.h"
#include "studio_i18n.h"
#include "studio_style.h"
#include "studio_window.h"

#include <QApplication>
#include <QCoreApplication>
#include <QPixmap>
#include <QRegularExpression>
#include <QSize>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

namespace studio = arp::studio;

namespace {

const char kVersion[] = "0.2.0";
// 截图前等界面排好版、停靠窗分好大小。
const int kSnapDelayMs = 300;

void printHelp() {
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("用法：arp_studio [选项]\n"
                          "组态工具：左侧配置导航，中间文档页签，底部信息输出。\n"
                          "\n"
                          "选项：\n"
                          "  --db-config <ini>      启动即连接配置库，口令只从环境变量 ARP_DB_PASSWORD 读\n"
                          "  --check                离屏自检，核对外框和各页后自行退出，通过返回 0\n"
                          "  --check --snap <目录>  自检时把外框和每一页存成 PNG\n"
                          "  --check-db <驱动> <结构脚本>  在临时库上核对接库读写\n"
                          "  --snap <文件>          后台静默截图（窗口不上屏）：用第一个未设口令的用户登录，\n"
                          "                         存外框整窗，另存 <文件>-login.png（登录框），然后退出\n"
                          "  --snap-size <宽x高>    与 --snap 同用，屏幕的物理像素，缺省 1920x1080\n"
                          "  --help                 显示本帮助并退出\n"
                          "  --version              显示版本并退出\n");
}

void printError(const QString& text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_studio: ") << text << QStringLiteral("\n");
}

bool takeValue(const QStringList& args, int* index, QString* value, const QString& missing) {
    if (*index + 1 >= args.size()) {
        printError(missing);
        return false;
    }
    *index += 1;
    *value = args.at(*index);
    return true;
}

/* 截图：外框整窗按 snap-size 的物理像素出图；登录框单独一张。 */
int runSnap(const QString& dbConfig, const QString& file, const QSize& pixels) {
    studio::StudioWindow window(dbConfig);
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    const qreal ratio = qApp->devicePixelRatio();
    window.resize(qRound(pixels.width() / ratio), qRound(pixels.height() / ratio));
    window.show();
    window.resize(qRound(pixels.width() / ratio), qRound(pixels.height() / ratio));
    QApplication::processEvents();
    studio::StudioStore* store = window.store();
    const QString table = QLatin1String("CFGSYSUSER");
    for (int row = 0; row < store->rowCount(table); ++row) {
        if (store->cell(table, row, QLatin1String("PASSWORD")).trimmed().isEmpty()) {
            QString error;
            if (window.loginWith(store->cell(table, row, QLatin1String("PERSONNAME")), QString(), &error)) {
                break;
            }
        }
    }
    window.openPage(studio::PagePoints);
    window.openPage(studio::PagePrimary);
    bool saved = false;
    QTimer::singleShot(kSnapDelayMs, &window, [&window, &saved, file]() {
        QString name = file;
        saved = window.grab().save(file, "PNG");
        if (!saved) {
            printError(QStringLiteral("无法写入截图：") + file);
            qApp->exit(1);
            return;
        }
        studio::SessionDialog* login = window.openLoginDialog();
        for (int i = 0; i < 4; ++i) {
            QApplication::processEvents();
        }
        name.replace(QRegularExpression(QStringLiteral("\\.png$"), QRegularExpression::CaseInsensitiveOption),
                     QStringLiteral("-login.png"));
        saved = login->grab().save(name, "PNG");
        login->hide();
        if (!saved) {
            printError(QStringLiteral("无法写入截图：") + name);
        }
        qApp->exit(saved ? 0 : 1);
    });
    return qApp->exec();
}

}  // namespace

int main(int argc, char** argv) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
#if QT_VERSION >= QT_VERSION_CHECK(5, 1, 0)
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QLatin1String("arp3000"));
    QCoreApplication::setApplicationName(QLatin1String("studio"));
    studio::StudioStyle::apply(&app);
    studio::StudioI18n::install(&app);

    const QStringList args = app.arguments();
    QString dbConfig;
    QString snapFile;
    QSize snapSize(1920, 1080);
    bool check = false;
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        QString value;
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("arp_studio ") << QString::fromLatin1(kVersion) << QStringLiteral("\n");
            return 0;
        }
        if (arg == QLatin1String("--check-db")) {
            if (i + 2 >= args.size()) {
                printError(QStringLiteral("--check-db 需要驱动路径和结构脚本"));
                return 2;
            }
            return studio::runStudioDbSelfCheck(args.at(i + 1), args.at(i + 2));
        }
        if (arg == QLatin1String("--check")) {
            check = true;
            continue;
        }
        if (arg == QLatin1String("--db-config")) {
            if (!takeValue(args, &i, &dbConfig, QStringLiteral("--db-config 需要配置文件路径"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--snap")) {
            if (!takeValue(args, &i, &snapFile, QStringLiteral("--snap 需要输出路径"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--snap-size")) {
            if (!takeValue(args, &i, &value, QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080"))) {
                return 2;
            }
            const QStringList wh = value.split(QLatin1Char('x'));
            const int w = wh.size() == 2 ? wh.at(0).toInt() : 0;
            const int h = wh.size() == 2 ? wh.at(1).toInt() : 0;
            if (w < 320 || h < 240) {
                printError(QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            snapSize = QSize(w, h);
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }

    if (check) {
        // 自检用固定版面，不读也不写 QSettings 里记的停靠位置。
        app.setProperty("arp.studio.check", true);
        if (studio::StudioI18n::instance() != nullptr) {
            studio::StudioI18n::instance()->setLanguage(QLatin1String("zh_CN"));
        }
        return studio::runStudioSelfCheck(snapFile);
    }
    if (!snapFile.isEmpty()) {
        app.setProperty("arp.studio.check", true);
        app.setProperty("arp.studio.snap", true);
        return runSnap(dbConfig, snapFile, snapSize);
    }

    /* --db-config <ini>：启动即接库，界面数据来自这个库；接库失败时不显示窗口，返回 1。 */
    studio::StudioWindow window(dbConfig);
    if (!window.dbConnectError().isEmpty()) {
        printError(QStringLiteral("无法连接数据库：") + window.dbConnectError());
        return 1;
    }
    window.show();
    return app.exec();
}
