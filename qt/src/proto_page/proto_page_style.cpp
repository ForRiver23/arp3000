#include "proto_page_style.h"

#include <QWidget>

namespace arp {
namespace proto_page {

QString protoPageStyleSheet() {
    return QString::fromUtf8(
        "QWidget#ProtoMonitorPage {"
        "  background-color: #f4f6f8;"
        "}"
        "QWidget#MonitorFilterBar {"
        "  background-color: #ffffff;"
        "  border: 1px solid #d1d5db;"
        "  border-radius: 4px;"
        "  padding: 8px;"
        "}"
        "QLabel#MonitorFilterLabel {"
        "  color: #1f2937;"
        "  font-weight: bold;"
        "}"
        "QWidget#MonitorFilterBar QComboBox {"
        "  min-height: 28px;"
        "  padding: 2px 8px;"
        "}"
        "QLabel#DualNetStatusBarTitle {"
        "  font-weight: bold;"
        "  color: #1f2a37;"
        "}"
        "QLabel#DualNetStatusBarDetail {"
        "  color: #374151;"
        "  padding: 4px 8px;"
        "  background-color: #ffffff;"
        "  border: 1px solid #d1d5db;"
        "  border-radius: 4px;"
        "}"
        "QTableView#MonitorTableView {"
        "  background-color: #ffffff;"
        "  alternate-background-color: #f9fafb;"
        "  gridline-color: #e5e7eb;"
        "  selection-background-color: #dbeafe;"
        "  selection-color: #111827;"
        "  border: 1px solid #d1d5db;"
        "}"
        "QHeaderView::section {"
        "  background-color: #eef2ff;"
        "  color: #1f2937;"
        "  padding: 6px 8px;"
        "  border: none;"
        "  border-right: 1px solid #d1d5db;"
        "  border-bottom: 1px solid #9ca3af;"
        "  font-weight: bold;"
        "}");
}

void applyProtoPageStyle(QWidget* root) {
    if (root == 0) {
        return;
    }
    root->setStyleSheet(protoPageStyleSheet());
}

}  // namespace proto_page
}  // namespace arp
