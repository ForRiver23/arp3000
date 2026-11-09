#include "monitor_table_model.h"
#include "proto_monitor_page.h"
#include "proto_page_ui.h"

#include <QApplication>
#include <QStringList>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    const QStringList args = app.arguments();
    const bool smoke = args.contains(QLatin1String("--smoke"));

    arp::proto_page::ProtoMonitorPage page;
    page.setWindowTitle(arp::proto_page::ProtoPageUi::demoWindowTitle());
    page.resize(1024, 640);
    page.loadDemoRecords();

    if (smoke) {
        if (page.tableModel()->rowCount() < 1) {
            return 2;
        }
        return 0;
    }

    page.show();
    return app.exec();
}
