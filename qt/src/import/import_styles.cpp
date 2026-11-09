#include "import_styles.h"

#include <QApplication>
#include <QFile>
#include <QWidget>

namespace arp {
namespace import {

QString ImportStyles::loadStylesheet()
{
    QFile file(QString::fromUtf8(":/import/import_styles.qss"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString();
    }
    return QString::fromUtf8(file.readAll());
}

void ImportStyles::apply(QWidget *widget)
{
    if (widget == 0) {
        return;
    }
    const QString sheet = loadStylesheet();
    if (sheet.isEmpty()) {
        return;
    }
    widget->setStyleSheet(sheet);
    if (qApp != 0) {
        qApp->setStyle(QString::fromUtf8("Fusion"));
    }
}

} // namespace import
} // namespace arp
