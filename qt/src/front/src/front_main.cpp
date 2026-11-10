// arp_front：前置进程。按端口配置驱动规约，结果写入共享实时库。
// 命令行：--instance 实时库实例名（必填），--config 本机配置（缺省 conf/front.ini），
// --run-for-ms 运行时长（0 为一直运行），--help、--version。

#include <QtCore/QCommandLineOption>
#include <QtCore/QCommandLineParser>
#include <QtCore/QCoreApplication>
#include <QtCore/QTextStream>
#include <QtCore/QTimer>
#include <cstdio>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "arp/front/config_port_source.h"
#include "arp/front/front_log.h"
#include "arp/front/front_runtime.h"
#include "arp/front/ini_port_config_source.h"

namespace {

const char kProgramName[] = "arp_front";
const char kProgramVersion[] = "0.1";

// 帮助和版本按 UTF-8 写出，避免 QCommandLineParser::showHelp 按本地编码输出中文。
void printUtf8(FILE* stream, const QString& text)
{
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text;
    out.flush();
}

// 命令行错误在日志建立之前输出，按「程序名: 内容」格式写到 stderr。
void printCliError(const QString& text)
{
    printUtf8(stderr, QString::fromLatin1(kProgramName) + QStringLiteral(": ") + text +
                          QStringLiteral("\n"));
}

}  // namespace

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
#ifdef _WIN32
    // 标准输出按二进制写出，换行就是 LF。文本模式下 CRT 会把 LF 改成 CRLF，launcher 按行读取会多出 CR。
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral("arp3000 前置进程：按端口配置驱动规约，结果写入实时库。"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption(QStringLiteral("instance"),
                                        QStringLiteral("实时库实例名，必填。"),
                                        QStringLiteral("实例名")));
    parser.addOption(QCommandLineOption(QStringLiteral("config"), QStringLiteral("本机配置文件。"),
                                        QStringLiteral("文件"), QStringLiteral("conf/front.ini")));
    parser.addOption(QCommandLineOption(QStringLiteral("db"),
                                        QStringLiteral("arp_db 配置文件。给出时端口配置从数据库装载，否则读 --config。"),
                                        QStringLiteral("文件")));
    parser.addOption(QCommandLineOption(QStringLiteral("run-for-ms"),
                                        QStringLiteral("运行这么多毫秒后退出，0 为一直运行。"),
                                        QStringLiteral("毫秒"), QStringLiteral("0")));

    if (!parser.parse(QCoreApplication::arguments())) {
        printCliError(parser.errorText());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        printUtf8(stdout, parser.helpText());
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        printUtf8(stdout, QString::fromLatin1(kProgramName) + QStringLiteral(" ") +
                              QString::fromLatin1(kProgramVersion) + QStringLiteral("\n"));
        return 0;
    }

    const QString instance = parser.value(QStringLiteral("instance"));
    if (instance.isEmpty()) {
        printCliError(QStringLiteral("--instance 必填"));
        return 2;
    }
    bool runOk = false;
    const qint64 runForMs = parser.value(QStringLiteral("run-for-ms")).toLongLong(&runOk);
    if (!runOk || runForMs < 0) {
        printCliError(QStringLiteral("--run-for-ms 需要不小于 0 的整数"));
        return 2;
    }

    arp::front::IniPortConfigSource iniSource(parser.value(QStringLiteral("config")));
    arp::front::ConfigPortSource dbSource(parser.value(QStringLiteral("db")));
    const bool fromDb = !parser.value(QStringLiteral("db")).isEmpty();
    const arp::front::PortConfigSource& source = fromDb
        ? static_cast<const arp::front::PortConfigSource&>(dbSource)
        : static_cast<const arp::front::PortConfigSource&>(iniSource);
    arp::front::FrontRuntime runtime;
    QString error;
    if (!runtime.start(instance, source, &error)) {
        arp::front::logError(error);
        return 1;
    }
    // 附着成功且端口驱动都已创建后，按约定打印一行 ARP_READY，launcher 据此判断就绪。
    printUtf8(stdout, QStringLiteral("ARP_READY\n"));
    arp::front::logInfo(
        QStringLiteral("运行，实时库 %1，通道 %2 个").arg(instance).arg(runtime.channelCount()));
    if (runForMs > 0) {
        QTimer::singleShot(static_cast<int>(runForMs), &app, SLOT(quit()));
    }
    const int code = app.exec();
    runtime.stop();
    arp::front::logInfo(QStringLiteral("退出"));
    return code;
}
