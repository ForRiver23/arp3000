#ifndef ARP_CSV_PARSER_H
#define ARP_CSV_PARSER_H

#include "import_document.h"

#include <QString>

namespace arp {
namespace import {

class CsvParser {
public:
    static bool parseFile(const QString &path, ImportDocument *document, QString *errorMessage);

private:
    static QStringList splitCsvLine(const QString &line);
};

} // namespace import
} // namespace arp

#endif
