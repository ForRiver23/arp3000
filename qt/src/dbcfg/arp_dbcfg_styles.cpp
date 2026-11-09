#include "arp_dbcfg_styles.h"

namespace arp {
namespace dbcfg {

QString applicationStyleSheet()
{
    return QString::fromUtf8(
        "QWidget#arpDbcfgRoot { background: palette(window); }\n"
        "QLabel.arpDbcfgSectionTitle {\n"
        "  font-weight: bold;\n"
        "  padding: 4px 0;\n"
        "}\n"
        "QLabel.arpDbcfgHint {\n"
        "  color: palette(mid);\n"
        "}\n"
        "QLineEdit, QComboBox, QSpinBox {\n"
        "  min-height: 1.4em;\n"
        "  padding: 2px 6px;\n"
        "}\n"
        "QPushButton.arpDbcfgPrimary {\n"
        "  padding: 4px 12px;\n"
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
