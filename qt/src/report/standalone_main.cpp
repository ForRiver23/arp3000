#include "report_memory_db.h"
#include "report_public.h"
#include "report_theme.h"

#include <QApplication>
#include <QMainWindow>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setApplicationName(QString::fromUtf8("arp_report"));
    QMainWindow window;
    arp::report::ReportDbCallbacks callbacks = arp::report::memoryReportDbCallbacks();
    arp::report::ReportPage *page = arp::report::createReportPage(&window, &callbacks);
    window.setCentralWidget(page);
    window.resize(1024, 640);
    window.setWindowTitle(QObject::tr("Report module (standalone)"));
    arp::report::applyStudioReportStyle(&window);
    window.show();
    return app.exec();
}
