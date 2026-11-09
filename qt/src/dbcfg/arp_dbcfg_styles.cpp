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
        "QLineEdit, QComboBox, QSpinBox {\n"
        "  min-height: 1.2em;\n"
        "  padding: 1px 4px;\n"
        "}\n"
        "QPushButton.arpDbcfgPrimary {\n"
        "  padding: 2px 8px;\n"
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
