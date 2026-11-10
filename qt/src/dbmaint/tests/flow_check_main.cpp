/* 维护窗口的自检程序。
 * 用法：
 *   arp_dbmaint_flow_check --self-test
 *   arp_dbmaint_flow_check --self-test-sqlite <驱动路径> <01_schema.sql>
 *   arp_dbmaint_flow_check --help | --version
 * 通过返回 0。 */

#include "dbmaint_style.h"
#include "self_check.h"

#include <QApplication>
#include <QLocale>
#include <QMetaType>
#include <QStringList>
#include <QVector>

#include <cstdio>

namespace {

void printUsage(std::FILE *out) {
    std::fprintf(out,
                 "用法: arp_dbmaint_flow_check --self-test\n"
                 "       arp_dbmaint_flow_check --self-test-sqlite <驱动路径> <01_schema.sql>\n"
                 "       arp_dbmaint_flow_check --help | --version\n");
}

}  // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QLocale::setDefault(QLocale(QLocale::Chinese, QLocale::China));
    arp::dbmaint::DbMaintStyle::apply(&app);
    qRegisterMetaType<QVector<QStringList> >("QVector<QStringList>");

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printUsage(stdout);
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            std::printf("arp_dbmaint_flow_check 1.0\n");
            return 0;
        }
        if (arg == QLatin1String("--self-test")) {
            return arp::dbmaint::runSelfCheck();
        }
        if (arg == QLatin1String("--self-test-sqlite")) {
            if (i + 2 >= args.size()) {
                printUsage(stderr);
                return 2;
            }
            return arp::dbmaint::runSqliteSelfCheck(args.at(i + 1), args.at(i + 2));
        }
    }
    printUsage(stderr);
    return 2;
}
