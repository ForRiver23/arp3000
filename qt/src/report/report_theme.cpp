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
        "QPushButton, QToolButton { padding: 2px 8px; background: #eef1f4; color: #1c2430; border: 1px solid #c7ced6; }"
        "QPushButton[primary=\"true\"] { background: #2459c7; color: #ffffff; }"
        "QPushButton#ReportMode:checked { background: #1c2430; color: #ffffff; }"
        "QLabel[alarm=\"true\"] { color: #a33b32; background: transparent; }"
        "QScrollArea#ReportSide, QScrollArea#ReportDetail { background: #f4f6f8; }"
        "QSplitter::handle { background: #d5dbe2; }"));
}

} // namespace report
} // namespace arp
