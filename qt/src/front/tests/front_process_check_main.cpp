// arp_front_process_check 的入口。命令行约定同 arp_front_loopback_check：--help、--version 输出到
// stdout， 未知选项写到 stderr 并返回 2，检查失败返回 1。

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

#include "check_config.h"
#include "front_process_check.h"

namespace {

const char kProcessCheckProgram[] = "arp_front_process_check";

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QStringLiteral("--help")) {
            arp::front::writeStdout(QStringLiteral(
                "Usage: arp_front_process_check [OPTION]\n"
                "Front process end-to-end check: starts arp_rtdbmng and arp_front, drives "
                "simulated\n"
                "IEC 60870-5-104 (two sides) and Modbus TCP peers, and checks the shared "
                "real-time\n"
                "database, the SOE queue and failover. Exits 0 on success within 60 seconds.\n"
                "\n"
                "  --help       show this help and exit\n"
                "  --version    show the version and exit\n"));
            return 0;
        }
        if (arg == QStringLiteral("--version")) {
            arp::front::writeStdout(QStringLiteral("arp_front_process_check 0.1\n"));
            return 0;
        }
        arp::front::writeErrorLine(kProcessCheckProgram,
                                   QStringLiteral("unrecognized option '%1'").arg(arg));
        arp::front::writeErrorLine(kProcessCheckProgram,
                                   QStringLiteral("Try '--help' for more information."));
        return 2;
    }

    arp::front::FrontProcessCheck check;
    if (!check.start()) {
        return 1;
    }
    return app.exec();
}
