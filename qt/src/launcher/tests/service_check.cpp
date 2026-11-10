// arp_launcher_service_check：开机自启的纯字符串部分（ctest launcher_service）。
// 覆盖服务命令行（ImagePath）的引号处理，以及 systemd
// 单元模板的渲染。注册服务需要管理员权限，不在这里做。 用法：arp_launcher_service_check
// <arp3000.service.in 模板路径>。支持 --help、--version。

#include <QCoreApplication>
#include <QFile>
#include <QStringList>

#include <iostream>

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/launcher/service.h"

namespace {

struct Tally {
    int passed;
    int failed;
};

void expect(Tally *tally, bool ok, const QString &what) {
    if (ok) {
        ++tally->passed;
    } else {
        ++tally->failed;
        std::cerr << "FAIL: " << what.toUtf8().constData() << "\n";
    }
}

void checkImagePath(Tally *tally) {
    using arp::launcher::serviceImagePath;
    const QString exe = QString::fromLatin1(R"(C:\Program Files\arp3000\bin\arp_launcher.exe)");
    const QString cfg = QString::fromLatin1(R"(C:\arp conf\launcher.ini)");
    expect(
        tally,
        serviceImagePath(exe, cfg) ==
            QString::fromLatin1(
                R"("C:\Program Files\arp3000\bin\arp_launcher.exe" --config "C:\arp conf\launcher.ini" --service)"),
        QStringLiteral("ImagePath 把程序与配置都加引号，并带 --service"));
    expect(tally,
           serviceImagePath(QString::fromLatin1(R"(C:\"odd"\a.exe)"), QStringLiteral("cfg.ini")) ==
               QStringLiteral("\"C:\\odd\\a.exe\" --config \"cfg.ini\" --service"),
           QStringLiteral("路径里的双引号去掉"));
    expect(tally, arp::launcher::defaultServiceName() == QStringLiteral("arp3000"),
           QStringLiteral("缺省服务名是 arp3000"));
}

void checkUnit(Tally *tally, const QString &templateText) {
    using arp::launcher::renderServiceUnit;
    const QString unit =
        renderServiceUnit(templateText, QStringLiteral("/opt/arp3000"), QStringLiteral("arp3000"));
    expect(
        tally,
        unit.contains(QStringLiteral(
            "ExecStart=/opt/arp3000/bin/arp_launcher --config /opt/arp3000/conf/launcher.ini\n")),
        QStringLiteral("ExecStart 指向安装根下的 bin 与 conf"));
    expect(tally, unit.contains(QStringLiteral("WorkingDirectory=/opt/arp3000\n")),
           QStringLiteral("WorkingDirectory 是安装根"));
    expect(tally,
           !unit.contains(QStringLiteral("@PREFIX@")) &&
               !unit.contains(QStringLiteral("@SERVICE_NAME@")),
           QStringLiteral("占位符全部替换"));
    expect(tally,
           unit.contains(QStringLiteral("KillSignal=SIGTERM")) &&
               unit.contains(QStringLiteral("Restart=on-failure")),
           QStringLiteral("单元里有 SIGTERM 停止与失败重启"));
    expect(tally, unit.contains(QStringLiteral("Description=arp3000 进程守护（arp3000）")),
           QStringLiteral("服务名替换到 Description"));
    expect(tally, !unit.contains(QStringLiteral("--service")),
           QStringLiteral("Linux 单元不带 --service（systemd 用 SIGTERM 停止）"));

    const QString other = arp::launcher::renderServiceUnit(
        QStringLiteral("x=@OTHER@ @PREFIX@"), QStringLiteral("/p"), QStringLiteral("s"));
    expect(tally, other == QStringLiteral("x=@OTHER@ /p"),
           QStringLiteral("没有对应值的占位符原样保留"));
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli("arp_launcher_service_check", "用法：arp_launcher_service_check <模板路径>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().empty()) {
        std::cerr << "arp_launcher_service_check: 需要模板路径，用 --help 查看用法\n";
        return arp::core::kExitUsage;
    }
    QFile templateFile(QString::fromStdString(cli.positional().front()));
    if (!templateFile.open(QIODevice::ReadOnly)) {
        std::cerr << "arp_launcher_service_check: 无法读取模板\n";
        return arp::core::kExitFailure;
    }
    const QString templateText = QString::fromUtf8(templateFile.readAll());

    Tally tally = {0, 0};
    checkImagePath(&tally);
    checkUnit(&tally, templateText);
    std::cout << "arp_launcher_service_check: 通过 " << tally.passed << " 项，失败 " << tally.failed
              << " 项\n";
    return tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
