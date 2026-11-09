#include <QCoreApplication>
#include <QTextStream>

int main(int argc, char* argv[])
{
    QCoreApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("arp3000"));

    static_assert(__cplusplus >= 201103L && __cplusplus < 201402L,
                  "arp3000 is locked to C++11");

    QTextStream output(stdout);
    output << application.applicationName() << '\n';
    output << QStringLiteral("C++11") << '\n';
    output.flush();
    return 0;
}
