#ifndef ARP_SCL_PARSER_H
#define ARP_SCL_PARSER_H

#include "import_document.h"

#include <QString>

namespace arp {
namespace import {

class SclParser {
public:
    static bool parseFile(const QString &path, ImportDocument *document, QString *errorMessage);
};

} // namespace import
} // namespace arp

#endif
