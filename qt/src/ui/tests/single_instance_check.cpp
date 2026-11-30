#include "arp/core/build_info.h"
#include "arp/ui/single_instance_guard.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QLocalSocket>
#include <QProcess>
#include <QRandomGenerator>
#include <QStringList>
#include <QTextStream>
#include <QTimer>
#include <QWidget>

namespace {

const char kProgram[] = "arp_ui_single_instance_check";

void printHelp()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral(
        "用法：arp_ui_single_instance_check [选项]\n"
        "单实例守卫自检：验证主实例抢锁、重复启动唤起主实例并退出、释放后重新接管。\n\n"
        "选项：\n"
        "  --help           显示本帮助并退出\n"
        "  -v, --version    显示版本并退出\n");
}

void printVersion()
{
    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QString::fromStdString(arp::core::versionText(kProgram));
}

void printError(const QString &text)
{
    QTextStream err(stderr);
    err.setCodec("UTF-8");
    err << QLatin1String(kProgram) << QStringLiteral(": ") << text << QStringLiteral("\n");
}

int runHelper(const QString &key)
{
    arp::ui::SingleInstanceGuard guard(QStringLiteral("check"));
    guard.setKey(key);
    // 期望检测到主实例存在并发送唤起信号，因此 tryAcquireOrActivate 必须返回 false。
    return guard.tryAcquireOrActivate(2000) ? 1 : 0;
}

} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--help")) {
            printHelp();
            return 0;
        }
        if (arg == QLatin1String("--version") || arg == QLatin1String("-v")) {
            printVersion();
            return 0;
        }
        if (arg == QLatin1String("--helper-activate") && i + 1 < args.size()) {
            return runHelper(args.at(i + 1));
        }
        printError(QStringLiteral("未知选项：") + arg);
        return 2;
    }

    const QString uniqueKey = QStringLiteral("arp_single_chk_%1_%2")
                                  .arg(QCoreApplication::applicationPid())
                                  .arg(QRandomGenerator::global()->generate());
    arp::ui::SingleInstanceGuard primary(QStringLiteral("check"));
    primary.setKey(uniqueKey);
    if (!primary.tryAcquireOrActivate(1000) || !primary.isPrimary()) {
        printError(QStringLiteral("主实例未能获取单实例锁"));
        return 1;
    }

    int activations = 0;
    QWidget dummy;
    dummy.resize(200, 120);
    QObject::connect(&primary, &arp::ui::SingleInstanceGuard::activateRequested, &app,
                     [&activations, &dummy]() {
                         ++activations;
                         arp::ui::SingleInstanceGuard::bringWindowToFront(&dummy);
                     });

    // 拉起子进程模拟重复打开：子进程应自动通知主实例并返回 0。
    QProcess second;
    second.start(QCoreApplication::applicationFilePath(),
                 QStringList() << QStringLiteral("--helper-activate") << uniqueKey);
    if (!second.waitForStarted(3000)) {
        printError(QStringLiteral("无法启动模拟重复实例的子进程"));
        return 1;
    }

    QElapsedTimer timer;
    timer.start();
    while ((second.state() != QProcess::NotRunning || activations == 0) && timer.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (second.state() != QProcess::NotRunning) {
            second.waitForFinished(20);
        }
    }
    if (second.state() != QProcess::NotRunning) {
        second.kill();
        second.waitForFinished(1000);
        printError(QStringLiteral("模拟重复实例子进程超时未退出"));
        return 1;
    }
    if (second.exitCode() != 0) {
        printError(QStringLiteral("重复实例误抢占锁或异常退出，exitCode=%1").arg(second.exitCode()));
        return 1;
    }
    if (activations != 1) {
        printError(QStringLiteral("主实例未收到唤起信号，activations=%1").arg(activations));
        return 1;
    }

    // 释放主实例后，新实例应能正常重新获取锁。
    primary.release();
    if (primary.isPrimary()) {
        printError(QStringLiteral("release 后仍标记为主实例"));
        return 1;
    }
    arp::ui::SingleInstanceGuard takeover(QStringLiteral("check"));
    takeover.setKey(uniqueKey);
    if (!takeover.tryAcquireOrActivate(1000) || !takeover.isPrimary()) {
        printError(QStringLiteral("主实例释放后新实例未能重新获取锁"));
        return 1;
    }
    takeover.release();

    const QString lockPath = QDir::temp().filePath(uniqueKey + QStringLiteral(".lock"));
    if (QFileInfo::exists(lockPath)) {
        printError(QStringLiteral("释放后残留锁文件：") + lockPath);
        return 1;
    }

    QTextStream out(stdout);
    out.setCodec("UTF-8");
    out << QStringLiteral("SINGLE_INSTANCE_CHECK_OK\n");
    return 0;
}
