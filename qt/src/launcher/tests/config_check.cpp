// arp_launcher_config_check：配置读取与检查的自检（ctest launcher_config）。
// 临时 ini 文件放在 QTemporaryDir 里，每次运行唯一，结束即删除。
// 用法：arp_launcher_config_check [示例配置文件]。给了示例文件时，还检查它能读出来、结构正确。
// 支持 --help、--version。

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include <iostream>

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/launcher/config.h"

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

bool anyContains(const QStringList &items, const QString &piece) {
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).contains(piece)) {
            return true;
        }
    }
    return false;
}

// 在临时目录里写一个 ini 文件，返回它的路径。
QString writeIni(const QString &dir, const QString &fileName, const QString &text) {
    const QString path = QDir(dir).filePath(fileName);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return QString();
    }
    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    stream << text;
    file.close();
    return path;
}

void checkValidFile(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("valid.ini"),
                                  QStringLiteral("[launcher]\n"
                                                 "log_dir=logs\n"
                                                 "[arp_rtdbmng]\n"
                                                 "program=arp_rtdbmng\n"
                                                 "[arp_front]\n"
                                                 "program=arp_front\n"
                                                 "depends=arp_rtdbmng\n"
                                                 "[arp_scada]\n"
                                                 "program=arp_scada\n"
                                                 "depends=arp_rtdbmng,arp_front\n"
                                                 "autostart=false\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally, !path.isEmpty(), QStringLiteral("写临时配置文件"));
    expect(tally, arp::launcher::loadConfig(path, &config, &errors) && errors.isEmpty(),
           QStringLiteral("合法配置能读出来"));
    expect(tally, config.processes.size() == 3, QStringLiteral("读出三个进程"));
    expect(tally, checkConfig(config, QStringList(), false).isEmpty(),
           QStringLiteral("合法配置检查通过"));

    QStringList order;
    QString cycle;
    expect(tally, arp::launcher::startOrder(config, &order, &cycle),
           QStringLiteral("自启动顺序能算出"));
    expect(tally,
           order == QStringList() << QStringLiteral("arp_rtdbmng") << QStringLiteral("arp_front"),
           QStringLiteral("启动顺序是依赖在前，且只含自启动进程"));
}

void checkDefaults(Tally *tally, const QString &dir) {
    const QString path =
        writeIni(dir, QStringLiteral("defaults.ini"), QStringLiteral("[d]\nprogram=x\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally, arp::launcher::loadConfig(path, &config, &errors),
           QStringLiteral("缺省值配置能读出来"));
    expect(tally,
           config.stopTimeoutMs == 5000 && config.backoffBaseMs == 1000 &&
               config.backoffMaxMs == 60000 && config.restartWindowMs == 600000,
           QStringLiteral("全局缺省值：停止 5000、退避 1000 到 60000、窗口 600000"));
    expect(tally, config.statusName == QStringLiteral("arp_launcher_status"),
           QStringLiteral("状态套接字缺省名"));
    expect(tally,
           QDir::isAbsolutePath(config.logDir) &&
               QDir::cleanPath(config.logDir).startsWith(QDir::cleanPath(dir)),
           QStringLiteral("日志目录相对配置文件目录解析成绝对路径"));
    expect(tally,
           config.processes.size() == 1 && config.processes.at(0).autostart &&
               config.processes.at(0).restartLimit == 3 && config.processes.at(0).readyMs == 1000 &&
               config.processes.at(0).readyText == QStringLiteral("ARP_READY"),
           QStringLiteral("进程缺省值：自启动、重启上限 3、就绪 1000 毫秒、就绪行 ARP_READY"));
}

void checkCycle(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("cycle.ini"),
                                  QStringLiteral("[a]\nprogram=a\ndepends=b\n"
                                                 "[b]\nprogram=b\ndepends=a\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    arp::launcher::loadConfig(path, &config, &errors);
    const QStringList problems = checkConfig(config, QStringList(), false);
    expect(tally, anyContains(problems, QStringLiteral("有环")),
           QStringLiteral("依赖环被检查出来"));

    QStringList order;
    QString cycle;
    expect(tally,
           !arp::launcher::startOrder(config, &order, &cycle) && cycle.contains(QLatin1Char('a')) &&
               cycle.contains(QLatin1Char('b')),
           QStringLiteral("startOrder 对环返回 false，并列出环上的进程"));
}

void checkMissingDependency(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("missing.ini"),
                                  QStringLiteral("[c]\nprogram=c\ndepends=ghost\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    arp::launcher::loadConfig(path, &config, &errors);
    expect(tally, anyContains(checkConfig(config, QStringList(), false), QStringLiteral("不存在")),
           QStringLiteral("缺失的依赖被检查出来"));
}

void checkSelfDependency(Tally *tally, const QString &dir) {
    const QString path =
        writeIni(dir, QStringLiteral("self.ini"), QStringLiteral("[s]\nprogram=s\ndepends=s\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    arp::launcher::loadConfig(path, &config, &errors);
    expect(tally,
           anyContains(checkConfig(config, QStringList(), false), QStringLiteral("不能依赖自己")),
           QStringLiteral("依赖自己被检查出来"));
}

void checkBadName(Tally *tally, const QString &dir) {
    const QString path =
        writeIni(dir, QStringLiteral("badname.ini"), QStringLiteral("[bad-name]\nprogram=x\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    arp::launcher::loadConfig(path, &config, &errors);
    expect(tally, anyContains(checkConfig(config, QStringList(), false), QStringLiteral("不合法")),
           QStringLiteral("进程名含连字符被检查出来"));
}

void checkAutostartDependency(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("autostart.ini"),
                                  QStringLiteral("[p]\nprogram=p\ndepends=q\n"
                                                 "[q]\nprogram=q\nautostart=false\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    arp::launcher::loadConfig(path, &config, &errors);
    expect(tally,
           anyContains(checkConfig(config, QStringList(), false),
                       QStringLiteral("不能依赖不自动启动")),
           QStringLiteral("自启动进程依赖不自启动的进程被检查出来"));
}

void checkPrograms(Tally *tally, const QString &dir) {
    const QString self = QFileInfo(QCoreApplication::applicationFilePath()).absoluteFilePath();
    const QString text = QStringLiteral("[missing]\nprogram=no_such_program_for_launcher_check\n") +
                         QStringLiteral("[present]\nprogram=") + self + QStringLiteral("\n");
    const QString path = writeIni(dir, QStringLiteral("programs.ini"), text);
    arp::launcher::LauncherConfig config;
    QStringList errors;
    arp::launcher::loadConfig(path, &config, &errors);
    const QStringList found = checkConfig(config, QStringList(), true);
    expect(tally,
           anyContains(found, QStringLiteral("找不到程序")) &&
               !anyContains(found, QStringLiteral("present")),
           QStringLiteral("找不到的程序报错，存在的程序不报错"));
    expect(tally, checkConfig(config, QStringList(), false).isEmpty(),
           QStringLiteral("不检查程序时不报错"));
    expect(tally, arp::launcher::resolveProgram(self, QStringList()) == self,
           QStringLiteral("绝对路径的程序解析成自身"));
    expect(tally,
           arp::launcher::resolveProgram(QStringLiteral("no_such_program_for_launcher_check"),
                                         QStringList(dir))
               .isEmpty(),
           QStringLiteral("找不到的程序解析为空串"));
}

void checkOptionalAndWorkDir(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("optional.ini"),
                                  QStringLiteral("[launcher]\nworkdir=..\n"
                                                 "[o]\nprogram=no_such_optional_program_for_check\n"
                                                 "optional=true\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally, arp::launcher::loadConfig(path, &config, &errors) && errors.isEmpty(),
           QStringLiteral("optional 与 workdir 能读出来"));
    expect(tally, config.processes.size() == 1 && config.processes.at(0).optional,
           QStringLiteral("optional=true 读成 optional"));
    expect(tally, checkConfig(config, QStringList(), true).isEmpty(),
           QStringLiteral("可选程序没有安装时不报错"));
    expect(tally,
           QDir::isAbsolutePath(config.workDir) &&
               QDir::cleanPath(config.workDir) ==
                   QDir::cleanPath(QDir(dir).absoluteFilePath(QStringLiteral(".."))),
           QStringLiteral("workdir=.. 相对配置文件目录解析成绝对路径"));

    const QString defaults =
        writeIni(dir, QStringLiteral("workdefault.ini"), QStringLiteral("[d]\nprogram=x\n"));
    arp::launcher::LauncherConfig plain;
    QStringList plainErrors;
    arp::launcher::loadConfig(defaults, &plain, &plainErrors);
    expect(tally,
           !plain.processes.isEmpty() && !plain.processes.at(0).optional &&
               QDir::cleanPath(plain.workDir) ==
                   QDir::cleanPath(QDir(dir).absoluteFilePath(QStringLiteral(".."))),
           QStringLiteral("缺省 optional=false，缺省 workdir 是配置文件目录的上一级"));
}

void checkBadNumber(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("badnumber.ini"),
                                  QStringLiteral("[n]\nprogram=x\nrestart_limit=abc\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally,
           !arp::launcher::loadConfig(path, &config, &errors) &&
               anyContains(errors, QStringLiteral("restart_limit")),
           QStringLiteral("非整数的 restart_limit 在读取时报错"));
}

void checkBadBool(Tally *tally, const QString &dir) {
    const QString path = writeIni(dir, QStringLiteral("badbool.ini"),
                                  QStringLiteral("[b]\nprogram=x\nautostart=maybe\n"));
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally,
           !arp::launcher::loadConfig(path, &config, &errors) &&
               anyContains(errors, QStringLiteral("autostart")),
           QStringLiteral("非法的 autostart 值在读取时报错"));
}

void checkMissingFile(Tally *tally, const QString &dir) {
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally,
           !arp::launcher::loadConfig(QDir(dir).filePath(QStringLiteral("nope.ini")), &config,
                                      &errors) &&
               anyContains(errors, QStringLiteral("找不到配置文件")),
           QStringLiteral("配置文件不存在时报错"));
}

void checkExample(Tally *tally, const QString &examplePath) {
    arp::launcher::LauncherConfig config;
    QStringList errors;
    expect(tally, arp::launcher::loadConfig(examplePath, &config, &errors) && errors.isEmpty(),
           QStringLiteral("示例配置能读出来：") + examplePath);
    expect(tally, checkConfig(config, QStringList(), false).isEmpty(),
           QStringLiteral("示例配置结构正确（不检查程序是否存在）"));
}

void checkModuleSpec(Tally *tally, const QString &dir) {
    const QString both = writeIni(dir, QStringLiteral("both.ini"),
                                  QStringLiteral("[m]\nprogram=x\nmodule=arp_mod_x\n"));
    arp::launcher::LauncherConfig bothCfg;
    QStringList errs;
    arp::launcher::loadConfig(both, &bothCfg, &errs);
    expect(tally,
           anyContains(checkConfig(bothCfg, QStringList(), false), QStringLiteral("不能同时设置")),
           QStringLiteral("program 与 module 同时设置时报错"));

    const QString modIni = writeIni(dir, QStringLiteral("mod.ini"),
                                    QStringLiteral("[m]\nmodule=arp_mod_fake\noptional=true\n"));
    arp::launcher::LauncherConfig modCfg;
    errs.clear();
    expect(tally, arp::launcher::loadConfig(modIni, &modCfg, &errs) && errs.isEmpty(),
           QStringLiteral("module= 配置能读出来"));
    expect(tally,
           modCfg.processes.size() == 1 &&
               modCfg.processes.at(0).module == QStringLiteral("arp_mod_fake"),
           QStringLiteral("module 字段读出正确"));
    expect(tally, checkConfig(modCfg, QStringList(dir), true).isEmpty(),
           QStringLiteral("可选插件未安装时不报错"));
}

void checkUtf8AndCommaArgs(Tally *tally, const QString &dir) {
    const QString iniText = QStringLiteral(
        "[launcher]\n"
        "log_dir=运行日志\n"
        "workdir=工作目录\n"
        "[arp_standby]\n"
        "module=arp_mod_standby\n"
        "args=--instance main --name 一号主节点 --witness 192.0.2.1:22,192.0.2.2:22 "
        "--hub-a 192.0.2.10:29100,192.0.2.11:29100\n"
        "ready_text=服务已就绪\n");
    const QString path = writeIni(dir, QStringLiteral("utf8_comma.ini"), iniText);
    arp::launcher::LauncherConfig cfg;
    QStringList errs;
    expect(tally, arp::launcher::loadConfig(path, &cfg, &errs) && errs.isEmpty(),
           QStringLiteral("UTF-8 中文与含逗号 args 配置读取无报错"));
    expect(tally, QFileInfo(cfg.logDir).fileName() == QStringLiteral("运行日志"),
           QStringLiteral("UTF-8 中文 log_dir 无乱码"));
    expect(tally, QFileInfo(cfg.workDir).fileName() == QStringLiteral("工作目录"),
           QStringLiteral("UTF-8 中文 workdir 无乱码"));
    expect(tally, cfg.processes.size() == 1, QStringLiteral("读出 1 个受管进程"));
    if (cfg.processes.size() == 1) {
        const arp::launcher::ProcessSpec &spec = cfg.processes.at(0);
        const QStringList expectedArgs =
            QStringList() << QStringLiteral("--instance") << QStringLiteral("main")
                          << QStringLiteral("--name") << QStringLiteral("一号主节点")
                          << QStringLiteral("--witness")
                          << QStringLiteral("192.0.2.1:22,192.0.2.2:22")
                          << QStringLiteral("--hub-a")
                          << QStringLiteral("192.0.2.10:29100,192.0.2.11:29100");
        expect(tally, spec.args == expectedArgs,
               QStringLiteral("含逗号的 --witness / --hub-a 参数与中文节点名完整保留"));
        expect(tally, spec.readyText == QStringLiteral("服务已就绪"),
               QStringLiteral("UTF-8 中文 ready_text 无乱码"));
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli("arp_launcher_config_check",
                       "用法：arp_launcher_config_check [示例配置文件]");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    Tally tally = {0, 0};
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::cerr << "FAIL: 无法创建临时目录\n";
        return arp::core::kExitFailure;
    }
    checkValidFile(&tally, dir.path());
    checkDefaults(&tally, dir.path());
    checkCycle(&tally, dir.path());
    checkMissingDependency(&tally, dir.path());
    checkSelfDependency(&tally, dir.path());
    checkBadName(&tally, dir.path());
    checkAutostartDependency(&tally, dir.path());
    checkPrograms(&tally, dir.path());
    checkOptionalAndWorkDir(&tally, dir.path());
    checkBadNumber(&tally, dir.path());
    checkBadBool(&tally, dir.path());
    checkMissingFile(&tally, dir.path());
    checkModuleSpec(&tally, dir.path());
    checkUtf8AndCommaArgs(&tally, dir.path());
    if (!cli.positional().empty()) {
        checkExample(&tally, QString::fromStdString(cli.positional().front()));
    }

    std::cout << "arp_launcher_config_check: 通过 " << tally.passed << " 项，失败 " << tally.failed
              << " 项\n";
    return tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
