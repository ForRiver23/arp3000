#include "maint_check.h"
#include "maint_product.h"

#include "arp/core/version.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_window.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QSize>
#include <QStringList>
#include <QTextStream>

namespace {

void printHelp() {
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral(
        "用法：arp_maint [选项]\n"
        "系统维护：用户与权限、数据导入、数据库维护、连接配置。外框同组态工具，\n"
        "只给维护角色用（CFGSYSUSERGROUP.SUPERUSERGROUP 非零的组里的用户）。\n"
        "\n"
        "选项：\n"
        "  --db-config <ini>          连接配置库；口令只从环境变量 ARP_DB_PASSWORD 读。\n"
        "                             不给时显示合成数据，修改不写库\n"
        "  --session-channel <名字>   任务栏登录共享通道名，缺省 arp_session_<操作系统用户名>\n"
        "  --check                    自检：外框、只给维护角色、各页能打开、任务栏登录，然后退出\n"
        "  --snap <文件>              后台静默截图（窗口不上屏）：整窗存为 <文件>，各页另存\n"
        "                             <文件>-page-<序号>.png，然后退出\n"
        "  --snap-size <宽x高>        与 --snap 同用，缺省 1920x1080\n"
        "  --layout-check <宽x高>     版面检查：按该屏幕物理像素摆好外框、打开各页（不上屏），\n"
        "                             找出文字放不下的控件，通过返回 0；缩放由 QT_SCALE_FACTOR "
        "决定\n"
        "  --help                     显示本帮助并退出\n"
        "  --version                  显示版本并退出\n");
}

void printVersion() {
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_maint ") << QString::fromLatin1(ARP_CORE_VERSION_STRING);
    const QString commit = QString::fromLatin1(ARP_CORE_BUILD_COMMIT);
    if (!commit.isEmpty()) {
        out << QStringLiteral(" (") << commit << QStringLiteral(")");
    }
    out << QStringLiteral("\n");
}

void printError(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_maint: ") << text << QStringLiteral("\n");
}

bool takeValue(const QStringList &args, int *index, QString *value) {
    if (*index + 1 >= args.size()) {
        return false;
    }
    *index += 1;
    *value = args.at(*index);
    return true;
}

bool parseSize(const QString &text, QSize *size) {
    const QStringList parts = text.toLower().split(QLatin1Char('x'));
    const int width = parts.size() == 2 ? parts.at(0).toInt() : 0;
    const int height = parts.size() == 2 ? parts.at(1).toInt() : 0;
    if (width < 320 || height < 240) {
        return false;
    }
    *size = QSize(width, height);
    return true;
}

}  // namespace

int main(int argc, char **argv) {
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("arp3000"));
    QCoreApplication::setApplicationName(QStringLiteral("arp_maint"));
    QApplication::setWindowIcon(arp::ui::Icons::appIcon(arp::ui::AppIcon::Studio));
    arp::ui::Palette::applyPaper(&app);

    QString dbConfig;
    QString channel;
    QString snapFile;
    QSize snapSize(1920, 1080);
    const QString sizeHint = QStringLiteral("需要「宽x高」，例如 1920x1080");
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        QString value;
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            printVersion();
            return 0;
        }
        if (arg == QLatin1String("--check")) {
            return arp::maint::runMaintCheck();
        }
        if (arg == QLatin1String("--db-config") || arg == QLatin1String("--session-channel") ||
            arg == QLatin1String("--snap")) {
            if (!takeValue(args, &i, &value)) {
                printError(arg + QStringLiteral(" 缺少参数"));
                return 2;
            }
            if (arg == QLatin1String("--db-config")) {
                dbConfig = value;
            } else if (arg == QLatin1String("--session-channel")) {
                channel = value;
            } else {
                snapFile = value;
            }
            continue;
        }
        if (arg == QLatin1String("--snap-size") || arg == QLatin1String("--layout-check")) {
            QSize size;
            if (!takeValue(args, &i, &value) || !parseSize(value, &size)) {
                printError(arg + QStringLiteral(" ") + sizeHint);
                return 2;
            }
            if (arg == QLatin1String("--layout-check")) {
                return arp::maint::runMaintLayoutCheck(size);
            }
            snapSize = size;
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }

    if (!snapFile.isEmpty()) {
        return arp::maint::runMaintSnap(snapFile, snapSize);
    }

    arp::studio::StudioApp maint(arp::maint::maintProduct());
    QString error;
    if (!dbConfig.isEmpty()) {
        if (!maint.openDatabase(dbConfig, &error)) {
            printError(QStringLiteral("无法连接配置库：") + error);
            return 1;
        }
    } else if (!maint.loadFixture(&error)) {
        printError(QStringLiteral("合成数据装入失败：") + error);
        return 1;
    }
    maint.registerModules();
    arp::studio::StudioWindow *window = maint.createWindow();
    window->restoreLayout();
    if (QGuiApplication::primaryScreen() != nullptr) {
        window->adaptToScreen(QGuiApplication::primaryScreen()->availableGeometry().size());
    }
    maint.startSessionChannel(channel);
    window->show();
    // 任务栏已用维护用户登录时，登录状态在这段时间里送到，不再弹框；否则请维护用户登录。
    maint.askLoginWithoutSession(800);
    return app.exec();
}
