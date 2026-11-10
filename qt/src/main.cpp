// arp_cxx11_check：顶层自检。输出产品名和 C++ 标准，用来确认 C++11 锁定（ctest arp3000_cxx11 核对
// C++11 这一行）。 命令行用 arp::core::Cli：支持 --help 与 --version（「arp3000 版本 (提交号)」）。

#include <QCoreApplication>
#include <QTextStream>

#include "arp/core/cli.h"
#include "arp/core/text.h"

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("arp3000"));

#if !defined(_MSC_VER) /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
    static_assert(__cplusplus >= 201103L && __cplusplus < 201402L, "arp3000 is locked to C++11");
#endif

    arp::core::Cli cli("arp3000", "用法：arp3000 [选项]");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    QTextStream output(stdout);
    output.setCodec("UTF-8");
    output << application.applicationName() << '\n';
    output << QStringLiteral("C++11") << '\n';
    output.flush();
    return arp::core::kExitOk;
}
