#include <QCoreApplication>
#include <QStringList>
#include <QTextStream>

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("arp3000"));

#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
    static_assert(__cplusplus >= 201103L && __cplusplus < 201402L,
                  "arp3000 is locked to C++11");
#endif

    QTextStream output(stdout);
    output.setCodec("UTF-8");
    QTextStream errors(stderr);
    errors.setCodec("UTF-8");

    // GNU 约定：--help、--version 输出到 stdout 并返回 0；未知选项输出到 stderr，格式为「程序名: 内容」。
    const QStringList args = application.arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            output << QStringLiteral("用法：arp3000 [--help] [--version]\n");
            output << QStringLiteral("输出产品名和 C++ 标准，用来确认 C++11 锁定。\n");
            output.flush();
            return 0;
        }
        if (arg == QLatin1String("--version")) {
            output << QStringLiteral("arp3000 开发版\n");
            output.flush();
            return 0;
        }
        errors << application.applicationName() << QStringLiteral(": 无法识别的选项 '") << arg
               << QStringLiteral("'\n");
        errors << QStringLiteral("用 'arp3000 --help' 查看用法。\n");
        errors.flush();
        return 2;
    }

    output << application.applicationName() << '\n';
    output << QStringLiteral("C++11") << '\n';
    output.flush();
    return 0;
}
