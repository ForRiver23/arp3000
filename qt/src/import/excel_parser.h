#ifndef ARP_EXCEL_PARSER_H
#define ARP_EXCEL_PARSER_H

#include "import_document.h"

#include <QString>

namespace arp {
namespace import {

class ExcelParser {
public:
    static bool parseFile(const QString &path, ImportDocument *document, QString *errorMessage);
};

} // namespace import
} // namespace arp

#endif
