#ifndef ARP_MAPPING_VALIDATOR_H
#define ARP_MAPPING_VALIDATOR_H

#include "column_mapper.h"
#include "import_document.h"

#include <QString>
#include <QStringList>

namespace arp {
namespace import {

struct MappingValidationResult {
    bool ok;
    QStringList errors;
    QStringList warnings;
};

class MappingValidator {
public:
    static MappingValidationResult validate(const ImportDocument &document, const ColumnMapper &mapper);
};

} // namespace import
} // namespace arp

#endif
