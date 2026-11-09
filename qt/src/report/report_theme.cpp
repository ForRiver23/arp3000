#include "report_theme.h"

#include <QApplication>
#include <QFile>
#include <QWidget>

namespace arp {
namespace report {

void applyStudioReportStyle(QWidget *root)
{
    if (root == 0) {
        return;
    }
    const QString path = QString::fromUtf8(":/report/report_styles.qss");
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        const QString style = QString::fromUtf8(file.readAll());
        root->setStyleSheet(style);
        return;
    }
    root->setStyleSheet(QString::fromUtf8(
        "QMainWindow, QWidget#ReportPage { background: #f4f6f8; }"
        "QTableView { background: #ffffff; gridline-color: #c7ced6; selection-background-color: #2f6fed; }"
        "QPushButton { padding: 3px 8px; background: #2f6fed; color: #ffffff; border: none; border-radius: 3px; }"
        "QPushButton:disabled { background: #9aa7b8; }"
        "QScrollArea#ReportSide, QScrollArea#ReportDetail, QWidget#ReportSideBody, QWidget#ReportDetailBody { background: #e9edf2; }"
        "QSplitter::handle { background: #c7ced6; }"
        "QLabel[role=\"warning\"] { color: #c0392b; }"));
}

} // namespace report
} // namespace arp
