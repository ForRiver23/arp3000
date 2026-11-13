/*
 * arp_report_demo：独立窗口里打开报表页，用于手工试用。只在 ARP_BUILD_DEMOS 下编。
 * 给 --db-config 时连接配置库（口令只从 ini 的 password_env 指向的环境变量读），否则只在内存里编辑。
 */

#include "arp/core/cli.h"
#include "arp/db/database.h"
#include "arp/report/report_page.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QMainWindow>
#include <QString>

#include <cstdio>

int main(int argc, char *argv[])
{
    /* 先解析选项再建 QApplication：--help、--version 在没有显示的机器上也能用。 */
    arp::core::Cli cli("arp_report_demo", "用法：arp_report_demo [--db-config <ini>]");
    cli.addOption("db-config", true, "配置库连接 ini；不给时只在内存里编辑");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QApplication app(argc, argv);
    arp::db::Database db;
    arp::db::Database *connected = nullptr;
    if (cli.has("db-config")) {
        QString error;
        const QString ini = QString::fromUtf8(cli.value("db-config").c_str());
        if (!db.loadFromIni(ini, &error) || !db.open(&error)) {
            std::fprintf(stderr, "arp_report_demo: %s\n", error.toUtf8().constData());
            return arp::core::kExitFailure;
        }
        connected = &db;
    }
    arp::ui::Palette::applyPaper(&app);
    QMainWindow window;
    window.setCentralWidget(arp::report::createReportPage(&window, connected));
    window.resize(1024, 640);
    window.setWindowTitle(QObject::tr("报表"));
    window.show();
    return app.exec();
}
