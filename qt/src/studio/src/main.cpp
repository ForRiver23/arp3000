#include "arp/core/build_info.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/single_instance_guard.h"
#include "arp/ui/style.h"
#include "db_self_check.h"
#include "arp/studio/studio_app.h"
#include "studio_modules.h"
#include "studio_check.h"
#include "studio_i18n.h"
#include "studio_snap.h"
#include "studio_ui.h"
#include "arp/studio/studio_window.h"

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
        "用法：arp_studio [选项]\n"
        "组态工具：左边配置导航（数据库组态、图形组态、报表组态、通讯组态、程序化操作组态、AGVC 控制组态），\n"
        "中间文档页签，下面信息输出。系统维护（用户与权限、数据库维护、连接配置）\n"
        "是单独的程序 arp_maint。\n"
        "\n"
        "选项：\n"
        "  --db-config <ini>          连接配置库；口令只从环境变量 ARP_DB_PASSWORD 读。\n"
        "                             不给时自动接入本地可写示例 SQLite 配置库\n"
        "  --session-channel <名字>   任务栏登录共享通道名，缺省 arp_session_<操作系统用户名>\n"
        "  --check                    "
        "自检：建好外框、逐类打开页面、撤销、关闭询问、信息输出定位，然后退出\n"
        "  --check-db <驱动库> <建表脚本>  经 arp_db_sqlite 在临时库上自检数据层，然后退出\n"
        "  --snap <文件>              后台静默截图（窗口不上屏）：整窗存为 <文件>，各页另存\n"
        "                             <文件>-page-<序号>.png，然后退出\n"
        "  --snap-size <宽x高>        与 --snap 同用，缺省 1920x1080\n"
        "  --layout-check <宽x高>     "
        "版面检查：按该屏幕物理像素摆好外框、打开各类页（不上屏），找出文字\n"
        "                             放不下的控件，通过返回 0；缩放由 QT_SCALE_FACTOR 决定\n"
        "  --help                     显示本帮助并退出\n"
        "  -v, --version              显示版本、提交号和编译时间并退出\n");
}

void printVersion()
{
    // 版本、提交号、编译时间：与界面「关于」同一份（arp/core/build_info.h）。
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QString::fromStdString(arp::core::versionText("arp_studio"));
}

void printError(const QString &text) {
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_studio: ") << text << QStringLiteral("\n");
}

bool takeValue(const QStringList &args, int *index, QString *value, const QString &missing) {
    if (*index + 1 >= args.size()) {
        printError(missing);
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
    QCoreApplication::setApplicationName(QStringLiteral("arp_studio"));
    QApplication::setWindowIcon(arp::ui::Icons::appIcon(arp::ui::AppIcon::Studio));
    arp::ui::Palette::applyPaper(&app);
    // 组态工具的页签、导航树、表格照 NS3000 的经典样子画，选中铺钢蓝（用户 2026-11-25「参照 NS3000
    // 的样子」「优化表格列宽显示，与选中效果」）。
    if (arp::ui::Style *style = dynamic_cast<arp::ui::Style *>(QApplication::style())) {
        style->setClassicLook(true);
    }
    arp::ui::Palette::applyClassicSelection(&app);
    arp::studio::StudioI18n::install(&app);

    QString dbConfig;
    QString channel;
    QString snapFile;
    QSize snapSize(1920, 1080);
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        QString value;
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version") || arg == QLatin1String("-v")) {
            printVersion();
            return 0;
        }
        if (arg == QLatin1String("--check")) {
            return arp::studio::runStudioCheck();
        }
        if (arg == QLatin1String("--check-db")) {
            if (i + 2 >= args.size()) {
                printError(QStringLiteral("--check-db 需要驱动库和建表脚本两个参数"));
                return 2;
            }
            return arp::studio::runStudioDbSelfCheck(args.at(i + 1), args.at(i + 2));
        }
        if (arg == QLatin1String("--db-config")) {
            if (!takeValue(args, &i, &dbConfig, QStringLiteral("--db-config 需要配置文件路径"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--session-channel")) {
            if (!takeValue(args, &i, &channel, QStringLiteral("--session-channel 需要通道名"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--snap")) {
            if (!takeValue(args, &i, &snapFile, QStringLiteral("--snap 需要输出文件路径"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--layout-check")) {
            QSize screen;
            if (!takeValue(args, &i, &value,
                           QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080")) ||
                !parseSize(value, &screen)) {
                printError(QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            return arp::studio::runStudioLayoutCheck(screen);
        }
        if (arg == QLatin1String("--snap-size")) {
            if (!takeValue(args, &i, &value, QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080")) ||
                !parseSize(value, &snapSize)) {
                printError(QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }

    if (!snapFile.isEmpty()) {
        return arp::studio::runStudioSnap(snapFile, snapSize);
    }

    // 交互运行模式只允许一个实例：重复打开时把已有组态窗口弹出到前台后直接退出。
    arp::ui::SingleInstanceGuard singleInstance(QStringLiteral("arp_studio"));
    if (!singleInstance.tryAcquireOrActivate()) {
        return 0;
    }

    arp::studio::StudioApp studio(arp::studio::studioProduct());
    QString error;
    if (!dbConfig.isEmpty()) {
        if (!studio.openDatabase(dbConfig, &error)) {
            printError(QStringLiteral("无法连接配置库：") + error);
            return 1;
        }
    } else if (!studio.openSampleDatabase(&error, QString(), arp::studio::seedSamplePicture)) {
        printError(QStringLiteral("无法接入示例配置库，退回内存示例：") + error);
        studio.messages()->append(
            arp::studio::MessageLevel::Warning, studio.product().title,
            arp::studio::StudioUi::tr("无法接入示例配置库，退回内存示例（不写库）：%1").arg(error));
        QString fixtureError;
        if (!studio.loadFixture(&fixtureError)) {
            printError(QStringLiteral("合成数据装入失败：") + fixtureError);
            return 1;
        }
    }
    studio.registerModules();
    arp::studio::StudioWindow *window = studio.createWindow();
    window->restoreLayout();
    if (QGuiApplication::primaryScreen() != nullptr) {
        window->adaptToScreen(QGuiApplication::primaryScreen()->availableGeometry().size());
    }
    studio.startSessionChannel(channel);
    QObject::connect(&singleInstance, &arp::ui::SingleInstanceGuard::activateRequested, window,
                     [window]() { arp::ui::SingleInstanceGuard::bringWindowToFront(window); });
    window->show();
    // 任务栏已登录时，登录状态在这段时间里经共享通道送到，不再弹框；单独启动时直接请人登录，
    // 免得整个界面都是只读的灰色。
    studio.askLoginWithoutSession(800);
    return app.exec();
}
