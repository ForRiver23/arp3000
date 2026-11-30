#include "client_check.h"
#include "picture_check.h"
#include "process_guard.h"
#include "task_bar.h"

#include "arp/canvas/sld_binding.h"
#include "arp/db/database.h"
#include "arp/hisstore/history_store_config.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/qt_translation.h"
#include "arp/ui/single_instance_guard.h"

#include "arp/core/build_info.h"

#include <QApplication>
#include <QCoreApplication>
#include <QFileInfo>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QTextStream>

namespace {

const int kDefaultAlarmPollMs = 2000;
// 等一个半刷新周期，让刷新器至少推一次状态再截图。
const int kSnapDelayMs = 1500;

void printHelp()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral(
        "用法：arp_client [选项]\n"
        "运行主程序：屏幕底部是任务栏（开始菜单、快捷按钮、信息区、登录、告警灯、时钟），\n"
        "上方是只显示图元和实时动画的主接线图。本机后台进程由任务栏按 launcher.ini\n"
        "拉起和守护，退出系统时逆序停止。\n"
        "\n"
        "选项：\n"
        "  --check                离屏自检，核对界面后自行退出，通过返回 0\n"
        "  --layout-check <宽x高> "
        "版面检查：按该屏幕物理像素摆好全部窗口（不上屏），找出文字放不下的\n"
        "                         控件，通过返回 0；缩放由 QT_SCALE_FACTOR 决定\n"
        "  --pictures-check <驱动> <建库脚本>\n"
        "                         自检：临时 SQLite 库里放合成画面，核对运行画面的装入、跳转、\n"
        "                         返回和画面清单，通过返回 0\n"
        "  --help                 显示本帮助并退出\n"
        "  -v, --version          显示版本、提交号和编译时间并退出\n"
        "  --instance <实例名>    接入实时库，主接线图由刷新器驱动\n"
        "  --db-config <ini>      连接配置库：运行画面和运行目录从库装入，告警窗从事件表取数；\n"
        "                         口令只从环境变量 ARP_DB_PASSWORD 读\n"
        "  --picture <画面号>     与 --db-config 同用：起始画面（PICFILEINFO.PICID）；缺省用本机\n"
        "                         记住的上一次画面，再没有就用编号最小、存过的画面\n"
        "  --alarm-poll-ms <毫秒> 告警事件表的读取周期，缺省 2000\n"
        "  --launcher-config <ini> 后台进程配置，缺省安装根的 "
        "conf/launcher.ini（不存在就不拉起）；\n"
        "                         本机已有 arp_launcher 守护时不重复拉起\n"
        "  --session-channel <名字> 登录共享通道名（组态工具从这里拿到登录身份），\n"
        "                         缺省 arp_session_<操作系统用户名>\n"
        "  --snap <文件>          后台静默截图（窗口不上屏）：首次刷新后把主接线图和任务栏\n"
        "                         按屏幕位置拼成一张 PNG，告警窗开着时另存 "
        "<文件>-alarm.png，然后退出\n"
        "  --snap-size <宽x高>    与 --snap 同用，屏幕的物理像素，缺省 1920x1080；\n"
        "                         截图尺寸就是它，缩放比例由 QT_SCALE_FACTOR 决定\n");
}

void printVersion()
{
    // 版本、提交号、编译时间：与界面「关于」同一份（arp/core/build_info.h）。
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QString::fromStdString(arp::core::versionText("arp_client"));
}

/* 任务栏显示后打印一行就绪标记（UTF-8，LF 结尾）：由 arp_launcher 拉起时它据此判定就绪。 */
void printReady()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("ARP_READY\n");
    out.flush();
}

void printError(const QString &text)
{
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QStringLiteral("arp_client: ") << text << QStringLiteral("\n");
}

/* 「宽x高」形式的屏幕物理像素。 */
bool parseScreenSize(const QString &value, QSize *size) {
    const QStringList wh = value.split(QLatin1Char('x'));
    const int w = wh.size() == 2 ? wh.at(0).toInt() : 0;
    const int h = wh.size() == 2 ? wh.at(1).toInt() : 0;
    if (w < 320 || h < 240) {
        return false;
    }
    *size = QSize(w, h);
    return true;
}

/* 取选项的值；缺值时报错。 */
bool takeValue(const QStringList &args, int *index, QString *value, const QString &missing)
{
    if (*index + 1 >= args.size()) {
        printError(missing);
        return false;
    }
    *index += 1;
    *value = args.at(*index);
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_client"));
    QApplication::setWindowIcon(arp::ui::Icons::appIcon(arp::ui::AppIcon::Client));
    arp::ui::Palette::applyPaper(&app);
    arp::ui::QtTranslation::install(&app);

    QString instance;
    QString dbConfig;
    QString launcherConfig;
    QString sessionChannel;
    QString snapFile;
    QSize snapSize(1920, 1080);
    int alarmPollMs = kDefaultAlarmPollMs;
    qint64 startPicture = 0;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        QString value;
        if (arg == QLatin1String("--check")) {
            return arp::client::runClientCheck();
        }
        if (arg == QLatin1String("--pictures-check")) {
            if (i + 2 >= args.size()) {
                printError(
                    QStringLiteral("--pictures-check 需要 <arp_db_sqlite 驱动> <01_schema.sql>"));
                return 2;
            }
            return arp::client::runClientPicturesCheck(args.at(i + 1), args.at(i + 2));
        }
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version") || arg == QLatin1String("-v")) {
            printVersion();
            return 0;
        }
        if (arg == QLatin1String("--layout-check")) {
            QSize screen;
            if (!takeValue(args, &i, &value,
                           QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"))) {
                return 2;
            }
            if (!parseScreenSize(value, &screen)) {
                printError(QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            return arp::client::runClientLayoutCheck(screen);
        }
        if (arg == QLatin1String("--instance")) {
            if (!takeValue(args, &i, &instance, QStringLiteral("--instance 需要实例名"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--picture")) {
            if (!takeValue(args, &i, &value, QStringLiteral("--picture 需要画面号"))) {
                return 2;
            }
            bool ok = false;
            startPicture = value.toLongLong(&ok);
            if (!ok || startPicture <= 0) {
                printError(QStringLiteral("--picture 需要正整数画面号：") + value);
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--db-config")) {
            if (!takeValue(args, &i, &dbConfig, QStringLiteral("--db-config 需要配置文件路径"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--session-channel")) {
            if (!takeValue(args, &i, &sessionChannel, QStringLiteral("--session-channel 需要通道名"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--launcher-config")) {
            if (!takeValue(args, &i, &launcherConfig,
                           QStringLiteral("--launcher-config 需要配置文件路径"))) {
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--alarm-poll-ms")) {
            if (!takeValue(args, &i, &value, QStringLiteral("--alarm-poll-ms 需要毫秒数"))) {
                return 2;
            }
            bool ok = false;
            alarmPollMs = value.toInt(&ok);
            if (!ok || alarmPollMs < 100) {
                printError(QStringLiteral("--alarm-poll-ms 需要不小于 100 的整数"));
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--snap-size")) {
            if (!takeValue(args, &i, &value, QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080"))) {
                return 2;
            }
            if (!parseScreenSize(value, &snapSize)) {
                printError(QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080"));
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
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }

    // 截图模式要在建窗口之前标出来：所有窗口建好就设成不上屏。
    if (!snapFile.isEmpty()) {
        app.setProperty("arp.client.snap", true);
    }

    // 交互运行模式只允许一个实例：重复打开时唤起已有窗口到前台后直接退出。
    arp::ui::SingleInstanceGuard singleInstance(QStringLiteral("arp_client"));
    if (snapFile.isEmpty() && !singleInstance.tryAcquireOrActivate()) {
        return 0;
    }
    if (snapFile.isEmpty()) {
        QObject::connect(&singleInstance, &arp::ui::SingleInstanceGuard::activateRequested, &app,
                         []() { arp::ui::SingleInstanceGuard::bringApplicationToFront(); });
    }

    // 配置库在整个运行期间保持打开：告警流按周期读事件表。先于任务栏建、后于任务栏析构。
    arp::db::Database db;
    arp::canvas::RuntimeCatalog catalog;
    arp::client::TaskBar bar;
    bar.setDbConfig(dbConfig);
    bar.setSessionChannel(sessionChannel);

    if (!dbConfig.isEmpty()) {
        /* 运行画面和运行目录来自配置库；装入失败直接报错退出，不退回样例画面。 */
        QString dbError;
        if (!db.loadFromIni(dbConfig, &dbError) || !db.open(&dbError)
            || !bar.attachPictures(&db, startPicture, &catalog, &dbError)) {
            printError(QStringLiteral("装入运行画面失败：") + dbError);
            return 1;
        }
        /* 历史数据存在哪里（同一目录的 history.ini，没有就是关系库）：历史查询、曲线、报表都按它建后端。 */
        arp::hisstore::HistoryStoreConfig historyStore;
        if (!arp::hisstore::loadHistoryStoreBeside(dbConfig, &historyStore, &dbError)) {
            printError(QStringLiteral("历史数据的存放位置配置有误：") + dbError);
            return 1;
        }
        arp::hisstore::setDefaultHistoryStore(historyStore);
    } else if (startPicture != 0) {
        printError(QStringLiteral("--picture 要与 --db-config 同用"));
        return 2;
    }
    if (!instance.isEmpty()) {
        bar.attachLive(instance, catalog);
    }
    if (db.isOpen()) {
        // 仅本地可写示例 SQLite 库（sample.sqlite，预置用户无口令）允许空口令登录；生产库一律拒绝空口令。
        const bool isSampleSqlite =
            db.driver().compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0 &&
            QFileInfo(db.databaseName())
                    .fileName()
                    .compare(QLatin1String("sample.sqlite"), Qt::CaseInsensitive) == 0;
        bar.useDatabaseUsers(&db, isSampleSqlite);
        bar.attachAlarmFeed(&db, catalog, alarmPollMs);
        bar.attachReportDatabase(&db);
        bar.attachOperationLog(&db);
        bar.attachWf(&db);
    }

    if (snapFile.isEmpty()) {
        bar.placeOnScreen();
    } else {
        bar.placeForSnap(snapSize);
    }
    bar.showAll();
    /* 截图只看界面，不拉起后台进程。缺省配置不存在（开发机、纯监视站）时不守护。 */
    const QString guardConfig =
        launcherConfig.isEmpty() ? arp::client::ProcessGuard::defaultConfigPath() : launcherConfig;
    if (snapFile.isEmpty() && (!launcherConfig.isEmpty() || QFileInfo::exists(guardConfig)) &&
        !bar.startProcessGuard(guardConfig)) {
        printError(bar.messageText());
    }
    printReady();
    if (!snapFile.isEmpty()) {
        QTimer::singleShot(kSnapDelayMs, &app, [&bar, &app, snapFile]() {
            QString alarmFile;
            QString error;
            const bool saved = bar.saveSnap(snapFile, &alarmFile, &error);
            if (!saved) {
                printError(error);
            }
            app.exit(saved ? 0 : 1);
        });
    }
    return app.exec();
}
