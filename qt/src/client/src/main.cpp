#include "client_check.h"
#include "palette.h"
#include "task_bar.h"

#include "arp/canvas/mock_canvas_data.h"
#include "arp/canvas/runtime_catalog_loader.h"
#include "arp/canvas/sld_binding.h"
#include "arp/db/database.h"

#include <QApplication>
#include <QCoreApplication>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QTextStream>

namespace {

const char kVersion[] = "0.1.0";
const int kDefaultAlarmPollMs = 2000;
// 等一个半刷新周期，让刷新器至少推一次状态再截图。
const int kSnapDelayMs = 1500;

void printHelp()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("用法：arp_client [选项]\n"
                          "运行主程序：屏幕底部是任务栏（登录、系统菜单、进程状态、告警灯、时钟），\n"
                          "上方是只显示图元和实时动画的主接线图。\n"
                          "\n"
                          "选项：\n"
                          "  --check                离屏自检，核对界面后自行退出，通过返回 0\n"
                          "  --help                 显示本帮助并退出\n"
                          "  --version              显示版本并退出\n"
                          "  --instance <实例名>    接入实时库，主接线图由刷新器驱动\n"
                          "  --db-config <ini>      连接配置库：运行目录从库装入，告警窗从事件表取数；\n"
                          "                         口令只从环境变量 ARP_DB_PASSWORD 读\n"
                          "  --alarm-poll-ms <毫秒> 告警事件表的读取周期，缺省 2000\n"
                          "  --status-name <名字>   进程守护的状态套接字名，缺省 arp_launcher_status\n"
                          "  --session-channel <名字> 登录共享通道名（组态工具从这里拿到登录身份），\n"
                          "                         缺省 arp_session_<操作系统用户名>\n"
                          "  --snap <文件>          后台静默截图（窗口不上屏）：首次刷新后把主接线图和任务栏\n"
                          "                         按屏幕位置拼成一张 PNG，告警窗开着时另存 <文件>-alarm.png，然后退出\n"
                          "  --snap-size <宽x高>    与 --snap 同用，屏幕的物理像素，缺省 1920x1080；\n"
                          "                         截图尺寸就是它，缩放比例由 QT_SCALE_FACTOR 决定\n");
}

void printVersion()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_client ") << QString::fromLatin1(kVersion) << QStringLiteral("\n");
}

/* 任务栏显示后打印一行就绪标记，供 arp_launcher 判定就绪（UTF-8，LF 结尾）。 */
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
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_client"));
    arp::client::Palette::apply(&app);

    QString instance;
    QString dbConfig;
    QString statusName;
    QString sessionChannel;
    QString snapFile;
    QSize snapSize(1920, 1080);
    int alarmPollMs = kDefaultAlarmPollMs;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        QString value;
        if (arg == QLatin1String("--check")) {
            return arp::client::runClientCheck();
        }
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            printVersion();
            return 0;
        }
        if (arg == QLatin1String("--instance")) {
            if (!takeValue(args, &i, &instance, QStringLiteral("--instance 需要实例名"))) {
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
        if (arg == QLatin1String("--status-name")) {
            if (!takeValue(args, &i, &statusName, QStringLiteral("--status-name 需要套接字名"))) {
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

    // 配置库在整个运行期间保持打开：告警流按周期读事件表。先于任务栏建、后于任务栏析构。
    arp::db::Database db;
    arp::canvas::RuntimeCatalog catalog;
    arp::client::TaskBar bar;
    bar.setDbConfig(dbConfig);
    bar.setSessionChannel(sessionChannel);
    if (!statusName.isEmpty()) {
        bar.setStatusName(statusName);
    }

    if (!dbConfig.isEmpty()) {
        /* 运行目录来自配置库；装入失败直接报错退出，不退回样例目录。 */
        QString dbError;
        if (!db.loadFromIni(dbConfig, &dbError) || !db.open(&dbError)
            || !arp::canvas::loadRuntimeCatalog(db, arp::canvas::MockCanvasData::pictureFileName(), &catalog,
                                                &dbError)) {
            printError(QStringLiteral("装入运行目录失败：") + dbError);
            return 1;
        }
    }
    if (!instance.isEmpty()) {
        bar.attachLive(instance, catalog);
    }
    if (db.isOpen()) {
        bar.useDatabaseUsers(&db);
        bar.attachAlarmFeed(&db, catalog, alarmPollMs);
    }

    if (snapFile.isEmpty()) {
        bar.placeOnScreen();
    } else {
        bar.placeForSnap(snapSize);
    }
    bar.showAll();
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
