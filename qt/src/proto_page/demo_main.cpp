#include "monitor_table_model.h"
#include "proto_monitor_page.h"

#include <QApplication>
#include <QStringList>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    const QStringList args = app.arguments();
    const bool smoke = args.contains(QLatin1String("--smoke"));

    arp::proto_page::ProtoMonitorPage page;
    page.setWindowTitle(QString::fromUtf8("报文监视页演示"));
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
