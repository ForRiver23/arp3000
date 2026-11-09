#include "draw_style.h"

#include <QApplication>
#include <QFont>
#include <QStyleFactory>

namespace draw_style {

void apply(QApplication& app) {
    app.setStyle(QStyleFactory::create("Fusion"));
    QFont font("WenQuanYi Micro Hei");
    font.setPointSize(11);
    if (!font.exactMatch()) {
        font = QFont("Sans Serif");
        font.setPointSize(11);
    }
    app.setFont(font);
    app.setStyleSheet(
        "QWidget { font-size: 11pt; }"
        "QMainWindow, QWidget#quickEdit { background: #f4f6f8; }"
        "QTableView, QListWidget { background: #ffffff; alternate-background-color: #f3f6f9;"
        " selection-background-color: #1f4e79; selection-color: #ffffff; }"
        "QHeaderView::section { background: #e6edf3; padding: 2px 6px; font-weight: 600; }"
        "QSplitter::handle { background: #c5d0db; }"
        "QSplitter::handle:horizontal { width: 6px; }"
        "QSplitter::handle:vertical { height: 6px; }"
        "QGroupBox { font-weight: 600; margin-top: 6px; padding-top: 2px; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 6px; padding: 0 2px; }"
        "QToolBar { spacing: 4px; padding: 0px 2px; }"
        "QToolButton { padding: 2px 8px; }"
        "QPushButton { padding: 3px 8px; }"
        "QPushButton#saveButton { background: #1f7a4d; color: white; }"
        "QLabel#statusNormal { color: #1f7a4d; font-weight: 600; }"
        "QLabel#statusAlarm { color: #a33b32; font-weight: 600; }"
        "QLabel#statusMaintain { color: #8a6d1d; font-weight: 600; }"
        "QPlainTextEdit#writeLog { background: #1c2430; color: #d7e0ea;"
        " font-family: \"DejaVu Sans Mono\", monospace; font-size: 9pt; }");
}

}
