/* 维护窗口的自检程序。
 * 用法：
 *   arp_dbmaint_flow_check --self-test
 *   arp_dbmaint_flow_check --self-test-sqlite <驱动路径> <01_schema.sql>
 *   arp_dbmaint_flow_check --help | --version
 * 通过返回 0。命令行由 arp_core 的 Cli 解析。 */

#include "dbmaint_style.h"
#include "self_check.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QApplication>
#include <QLocale>
#include <QMetaType>
#include <QStringList>
#include <QVector>

#include <iostream>

int main(int argc, char **argv) {
    arp::core::setupConsoleUtf8();

    arp::core::Cli cli(std::string("arp_dbmaint_flow_check"),
                       std::string("用法：arp_dbmaint_flow_check --self-test | "
                                   "--self-test-sqlite <驱动路径> <01_schema.sql>"));
    cli.addOption("self-test", false, "跑内存示例的维护流程自检");
    cli.addOption("self-test-sqlite", false, "在临时 SQLite 库上跑维护流程，后面跟驱动路径和 01_schema.sql");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    if (!cli.has("self-test") && !cli.has("self-test-sqlite")) {
        cli.printHelp(std::cerr);
        return arp::core::kExitUsage;
    }

    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    arp::dbmaint::DbMaintStyle::apply(&app);
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");

    if (cli.has("self-test-sqlite")) {
        const std::vector<std::string> &rest = cli.positional();
        if (rest.size() < 2) {
            cli.printHelp(std::cerr);
            return arp::core::kExitUsage;
        }
        return arp::dbmaint::runSqliteSelfCheck(QString::fromUtf8(rest.at(0).c_str()),
                                                QString::fromUtf8(rest.at(1).c_str()));
    }
    return arp::dbmaint::runSelfCheck();
}
