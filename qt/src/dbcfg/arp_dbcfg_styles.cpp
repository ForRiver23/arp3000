#include "arp_dbcfg_styles.h"

namespace arp {
namespace dbcfg {

QString applicationStyleSheet()
{
    return QString::fromUtf8(
        "QWidget#arpDbcfgRoot { background: palette(window); }\n"
        "QLabel.arpDbcfgSectionTitle {\n"
        "  font-weight: bold;\n"
        "  padding: 0;\n"
        "  margin: 0;\n"
        "}\n"
        "QLabel.arpDbcfgHint {\n"
        "  color: palette(mid);\n"
        "  padding: 0;\n"
        "  margin: 0;\n"
        "}\n"
        "QScrollArea#arpDbcfgConnectionScroll {\n"
        "  border: none;\n"
        "  margin: 0;\n"
        "  padding: 0;\n"
        "}\n"
        "QLineEdit, QComboBox, QSpinBox {\n"
        "  min-height: 1.1em;\n"
        "  padding: 0 2px;\n"
        "}\n"
        "QPushButton.arpDbcfgPrimary {\n"
        "  padding: 1px 6px;\n"
        "}\n"
        "QTableView {\n"
        "  gridline-color: palette(midlight);\n"
        "  selection-background-color: palette(highlight);\n"
        "}\n"
        "QProgressDialog {\n"
        "  min-width: 320px;\n"
        "}\n");
}

} // namespace dbcfg
} // namespace arp
