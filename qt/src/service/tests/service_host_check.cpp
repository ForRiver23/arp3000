// arp_service_host_check：验证统一宿主 arp_service 的帮助、版本、按名/按路径加载、
// UTF-8 参数透传、ARP_PROGRAM_NAME 注入与退出码传递。

#include "arp/core/cli.h"
#include "arp/core/service_launch.h"
#include "arp/core/text.h"

#include <QCoreApplication>
#include <QProcess>
#include <QString>
#include <QStringList>

#include <iostream>

namespace {

const char kProgram[] = "arp_service_host_check";

struct Tally {
    int passed;
    int failed;
};

void expect(Tally *t, bool ok, const QString &label) {
    if (ok) {
        ++t->passed;
    } else {
        ++t->failed;
        std::cerr << kProgram << ": FAIL " << label.toUtf8().constData() << "\n";
    }
}

bool runHost(const QString &exe, const QStringList &args, int *exitCode, QString *out,
             QString *err) {
    QProcess p;
    p.start(exe, args);
    if (!p.waitForStarted(5000)) {
        return false;
    }
    if (!p.waitForFinished(10000)) {
        p.kill();
        p.waitForFinished(2000);
        return false;
    }
    *exitCode = p.exitCode();
    *out = QString::fromUtf8(p.readAllStandardOutput());
    *err = QString::fromUtf8(p.readAllStandardError());
    return p.exitStatus() == QProcess::NormalExit;
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    arp::core::Cli cli(kProgram, "用法：arp_service_host_check <arp_service> <test_plugin>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() < 2) {
        std::cerr << kProgram << ": 需要 <arp_service> 与 <test_plugin> 两个路径参数\n";
        return arp::core::kExitUsage;
    }

    const QString host = QString::fromUtf8(cli.positional()[0].c_str());
    const QString plugin = QString::fromUtf8(cli.positional()[1].c_str());

    Tally t = {0, 0};
    int rc = -1;
    QString out;
    QString err;

    expect(&t, runHost(host, QStringList() << QStringLiteral("--help"), &rc, &out, &err) && rc == 0 &&
                   out.contains(QStringLiteral("--module")),
           QStringLiteral("--help 返回 0 并含用法"));

    expect(&t,
           runHost(host, QStringList() << QStringLiteral("--version"), &rc, &out, &err) && rc == 0 &&
               out.contains(QStringLiteral("arp_service")),
           QStringLiteral("--version 返回 0"));

    expect(&t, runHost(host, QStringList(), &rc, &out, &err) && rc == arp::core::kExitUsage,
           QStringLiteral("缺 --module 返回用法错误 2"));

    expect(&t,
           runHost(host,
                   QStringList() << QStringLiteral("--module") << QStringLiteral("arp_mod_missing"),
                   &rc, &out, &err) &&
               rc == arp::core::kExitFailure && !err.isEmpty(),
           QStringLiteral("不存在的插件返回失败 1"));

    const QStringList args = QStringList()
                             << QStringLiteral("--module") << plugin << QStringLiteral("--")
                             << QStringLiteral("hello") << QStringLiteral("中文参数");
    expect(&t,
           runHost(host, args, &rc, &out, &err) && rc == 0 &&
               out.contains(QStringLiteral("argv0=arp_service_test")) &&
               out.contains(QStringLiteral("env=arp_service_test")) &&
               out.contains(QStringLiteral("arg=hello")) &&
               out.contains(QStringLiteral("arg=中文参数")),
           QStringLiteral("按路径加载插件、推导逻辑名并透传 UTF-8 参数"));

    const QStringList namedArgs = QStringList()
                                  << QStringLiteral("--module") << QStringLiteral("arp_mod_service_test")
                                  << QStringLiteral("--name") << QStringLiteral("custom_service")
                                  << QStringLiteral("--code") << QStringLiteral("7");
    expect(&t,
           runHost(host, namedArgs, &rc, &out, &err) && rc == 7 &&
               out.contains(QStringLiteral("argv0=custom_service")) &&
               out.contains(QStringLiteral("env=custom_service")),
           QStringLiteral("按模块名加载、--name 覆盖逻辑名并传递退出码"));

    QString resolvedProg;
    QStringList resolvedArgs;
    arp::core::resolveServiceLaunch(plugin, QStringList() << QStringLiteral("--flag"), &resolvedProg,
                                    &resolvedArgs);
    expect(&t,
           resolvedProg.endsWith(QStringLiteral("arp_service")) ||
               resolvedProg.endsWith(QStringLiteral("arp_service.exe")),
           QStringLiteral("resolveServiceLaunch 识别插件并解析到 arp_service"));
    expect(&t,
           resolvedArgs.contains(QStringLiteral("--module")) && resolvedArgs.contains(plugin) &&
               resolvedArgs.contains(QStringLiteral("--flag")),
           QStringLiteral("resolveServiceLaunch 组装参数正确"));

    std::cout << kProgram << ": 通过 " << t.passed << " 项，失败 " << t.failed << " 项\n";
    return t.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
