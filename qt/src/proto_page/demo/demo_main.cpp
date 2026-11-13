#include "arp/core/cli.h"
#include "arp/proto_page/monitor_table_model.h"
#include "arp/proto_page/proto_monitor_page.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QStringList>

#include <string>
#include <vector>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);

    arp::core::Cli cli("arp_proto_page_demo", "用法：arp_proto_page_demo [--smoke]");
    cli.addOption("smoke", false, "无界面自检：加载演示数据，表里有行则返回 0。");
    std::vector<std::string> args;
    const QStringList qtArgs = app.arguments();
    for (int i = 0; i < qtArgs.size(); ++i) {
        args.push_back(qtArgs.at(i).toStdString());
    }
    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const bool smoke = cli.has("smoke");

    arp::proto_page::ProtoMonitorPage page;
    page.setWindowTitle(arp::proto_page::ProtoPageUi::demoWindowTitle());
    page.resize(1024, 640);
    page.loadDemoRecords();

    if (smoke) {
        if (page.tableModel()->rowCount() < 1) {
            return arp::core::kExitFailure;
        }
        return arp::core::kExitOk;
    }

    page.show();
    return app.exec();
}
