#include "arp/report/report_memory_db.h"
#include "arp/report/report_public.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QMainWindow>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QString::fromUtf8("arp_report"));
    arp::ui::Palette::applyPaper(&app);
    QMainWindow window;
    arp::report::ReportDbCallbacks callbacks = arp::report::memoryReportDbCallbacks();
    arp::report::ReportPage *page = arp::report::createReportPage(&window, &callbacks);
    window.setCentralWidget(page);
    window.resize(1024, 640);
    window.setWindowTitle(QObject::tr("报表模块（独立运行）"));
    window.show();
    return app.exec();
}
