#include "client_check.h"
#include "palette.h"
#include "run_window.h"

#include "arp_canvas/mock_canvas_data.h"
#include "arp_canvas/runtime_catalog_loader.h"
#include "arp/db/database.h"

#include <QApplication>
#include <QCoreApplication>
#include <QPixmap>
#include <QRegularExpression>
#include <QSize>
#include <QStringList>
#include <QTimer>
#include <QTextStream>

namespace {

const char kVersion[] = "0.1.0";

void printHelp()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("用法：arp_client [选项]\n"
                          "运行主程序：启动即显示主接线图。\n"
                          "\n"
                          "选项：\n"
                          "  --check     离屏自检，核对界面后自行退出，通过返回 0\n"
                          "  --help      显示本帮助并退出\n"
                          "  --version   显示版本并退出\n"
                          "  --instance <实例名>  接入实时库，主接线图由刷新器驱动\n"
                          "  --db-config <ini>    与 --instance 同用：运行目录从配置库装入\n"
                          "  --snap <文件>        打开主窗口，首次刷新后把整个窗口存成 PNG 并退出（界面验收用）\n"
                          "  --snap-size <宽x高>  与 --snap 同用，窗口尺寸，缺省 1920x1080\n");
}

void printVersion()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("arp_client ") << QString::fromLatin1(kVersion) << QStringLiteral("\n");
}

/* 主窗口显示后打印一行就绪标记，供 arp_launcher 判定就绪（UTF-8，LF 结尾）。 */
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

} // namespace

int main(int argc, char **argv)
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_client"));
    arp::client::Palette::apply(&app);

    QString instance;
    QString dbConfig;
    QString snapFile;
    QSize snapSize(1920, 1080);
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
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
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--instance 需要实例名"));
                return 2;
            }
            instance = args.at(++i);
            continue;
        }
        if (arg == QLatin1String("--db-config")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--db-config 需要配置文件路径"));
                return 2;
            }
            dbConfig = args.at(++i);
            continue;
        }
        if (arg == QLatin1String("--snap-size")) {
            const QStringList wh = i + 1 < args.size() ? args.at(i + 1).split(QLatin1Char('x')) : QStringList();
            const int w = wh.size() == 2 ? wh.at(0).toInt() : 0;
            const int h = wh.size() == 2 ? wh.at(1).toInt() : 0;
            if (w < 320 || h < 240) {
                printError(QStringLiteral("--snap-size 需要「宽x高」，例如 1920x1080"));
                return 2;
            }
            snapSize = QSize(w, h);
            ++i;
            continue;
        }
        if (arg == QLatin1String("--snap")) {
            if (i + 1 >= args.size()) {
                printError(QStringLiteral("--snap 需要输出文件路径"));
                return 2;
            }
            snapFile = args.at(++i);
            continue;
        }
        printError(QStringLiteral("未知选项：") + arg + QStringLiteral("（用 --help 查看用法）"));
        return 2;
    }

    arp::client::RunWindow window;
    if (!dbConfig.isEmpty() && instance.isEmpty()) {
        printError(QStringLiteral("--db-config 需要同时给 --instance"));
        return 2;
    }
    if (!instance.isEmpty()) {
        arp::canvas::RuntimeCatalog catalog;
        if (!dbConfig.isEmpty()) {
            /* 运行目录来自配置库；装入失败直接报错退出，不退回样例目录。 */
            arp::db::Database db;
            QString dbError;
            if (!db.loadFromIni(dbConfig, &dbError) || !db.open(&dbError)
                || !arp::canvas::loadRuntimeCatalog(db, arp::canvas::MockCanvasData::pictureFileName(),
                                                    &catalog, &dbError)) {
                printError(QStringLiteral("装入运行目录失败：") + dbError);
                return 1;
            }
            db.close();
        }
        window.attachLive(instance, catalog);
    }
    if (!snapFile.isEmpty()) {
        window.resize(snapSize);
    }
    window.show();
    printReady();
    if (!snapFile.isEmpty()) {
        // 等一个半刷新周期，让刷新器至少推一次状态，再截主接线图。
        QTimer::singleShot(1500, &app, [&window, &app, snapFile]() {
            // 截整个主窗口（含底栏），用于多分辨率下核对字体、间距、控件宽高；
            // 告警弹窗开着时另存一张「<文件名>-alarm.png」。
            const bool saved = window.grab().save(snapFile, "PNG");
            QWidget *alarm = window.findChild<QWidget *>(QStringLiteral("alarm.window"));
            if (saved && alarm != nullptr && alarm->isVisible()) {
                QString alarmFile = snapFile;
                alarmFile.replace(QRegularExpression(QStringLiteral("\\.png$"),
                                                     QRegularExpression::CaseInsensitiveOption),
                                  QStringLiteral("-alarm.png"));
                alarm->grab().save(alarmFile, "PNG");
            }
            if (!saved) {
                printError(QStringLiteral("无法写入截图：") + snapFile);
            }
            app.exit(saved ? 0 : 1);
        });
    }
    return app.exec();
}
