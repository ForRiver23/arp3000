// arp_front_process_check 的入口。命令行由 arp_core 的 Cli 处理：--help、--version 输出到 stdout 并返回 0，
// 未知选项写到 stderr 并返回 2，检查失败返回 1。

#include "arp/front/testing/check_config.h"
#include "front_process_check.h"

#include "arp/core/text.h"

#include <QtCore/QCoreApplication>

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments("arp_front_process_check",
                                         "用法：arp_front_process_check [选项]", &exitCode)) {
        return exitCode;
    }
    arp::front::FrontProcessCheck check;
    if (!check.start()) {
        return 1;
    }
    return app.exec();
}
