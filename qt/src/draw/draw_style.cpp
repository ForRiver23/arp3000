#include "draw_style.h"

#include <QApplication>
#include <QFont>
#include <QFontMetrics>
#include <QString>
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
    const QFontMetrics metrics(font);
    // 标题带比字高一截，避免分组框上沿把「图元库」「画面图元」切掉。
    const int titleGap = metrics.height() + 6;
    app.setStyleSheet(QString(
        "QWidget { font-size: 11pt; }"
        "QMainWindow, QWidget#quickEdit { background: #f4f6f8; }"
        "QTableView, QListWidget { background: #ffffff; alternate-background-color: #f3f6f9;"
        " selection-background-color: #1f4e79; selection-color: #ffffff; }"
        "QHeaderView::section { background: #e6edf3; padding: 1px 4px; font-weight: 600; }"
        "QSplitter::handle { background: #c5d0db; margin: 0; }"
        "QSplitter::handle:horizontal { width: 4px; }"
        "QSplitter::handle:vertical { height: 4px; }"
        "QGroupBox { font-weight: 600; border: 1px solid #d5dde6; margin-top: %1px; padding: 4px; }"
        "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 8px;"
        " padding: 0 4px; background-color: #f4f6f8; }"
        "QToolBar { spacing: 4px; padding: 0px; margin: 0px; }"
        "QToolButton { padding: 1px 6px; }"
        "QPushButton { padding: 2px 6px; }"
        "QPushButton#saveButton { background: #1f7a4d; color: white; }"
        "QLabel#statusNormal { color: #1f7a4d; font-weight: 600; }"
        "QLabel#statusAlarm { color: #a33b32; font-weight: 600; }"
        "QLabel#statusMaintain { color: #8a6d1d; font-weight: 600; }"
        "QPlainTextEdit#writeLog { background: #1c2430; color: #d7e0ea;"
        " font-family: \"DejaVu Sans Mono\", monospace; font-size: 9pt; }")
                          .arg(titleGap));
}

}
