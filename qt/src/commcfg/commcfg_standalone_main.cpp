#include "arp/core/cli.h"
#include "arp/ui/palette.h"
#include "arp/ui/qt_translation.h"
#include "commcfg_page.h"

#include <QApplication>
#include <QStringList>

#include <string>
#include <vector>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // 独立演示只有 --help 和 --version，参数由 arp_core 的 Cli 处理。
    arp::core::Cli cli("arp_commcfg_demo", "用法：arp_commcfg_demo [选项]");
    std::vector<std::string> args;
    const QStringList qtArgs = app.arguments();
    for (int i = 0; i < qtArgs.size(); ++i) {
        args.push_back(qtArgs.at(i).toStdString());
    }
    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    arp::ui::Palette::applyPaper(&app);
    arp::ui::QtTranslation::install(&app);

    arp::commcfg::CommCfgPage page;
    page.setWindowTitle(QObject::tr("通讯配置"));
    page.resize(1480, 920);
    page.show();

    return app.exec();
}
