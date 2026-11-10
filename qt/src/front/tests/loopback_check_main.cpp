// arp_front_loopback_check 的入口。命令行约定遵循 GNU：--help 与 --version 输出到 stdout 并返回 0；
// 未知选项写到 stderr 并返回 2；检查失败返回 1。

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

#include "check_config.h"
#include "loopback_check.h"

namespace {

QString helpText()
{
    return QStringLiteral(
        "Usage: arp_front_loopback_check [OPTION]\n"
        "Front-end communication loopback self-check.\n"
        "\n"
        "Runs an IEC 60870-5-104 master (STARTDT, general interrogation) and a Modbus TCP\n"
        "master (holding and input register reads) over TCP against the simulated peers\n"
        "in this process. Both use the loopback address on a random port.\n"
        "Exits 0 when every step passes; exits 1 when a step fails or 30 seconds pass.\n"
        "\n"
        "  --help       show this help and exit\n"
        "  --version    show the version and exit\n");
}

QString versionText()
{
    return QString::fromLatin1(arp::front::kCheckProgramName) + QStringLiteral(" ") +
           QString::fromLatin1(arp::front::kCheckVersion) + QStringLiteral("\n");
}

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);

    const QStringList args = app.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QStringLiteral("--help")) {
            arp::front::writeStdout(helpText());
            return 0;
        }
        if (arg == QStringLiteral("--version")) {
            arp::front::writeStdout(versionText());
            return 0;
        }
        arp::front::writeStderrLine(QStringLiteral("unrecognized option '%1'").arg(arg));
        arp::front::writeStderrLine(QStringLiteral("Try '--help' for more information."));
        return 2;
    }

    arp::front::LoopbackCheck check;
    if (!check.start()) {
        return 1;
    }
    return app.exec();
}
