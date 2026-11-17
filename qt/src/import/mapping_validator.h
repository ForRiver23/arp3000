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
    /* 按映射改过的行校验：主键、必填列、数值列，映射造成的同列冲突；目标表没有的列只提示不导入。 */
    static MappingValidationResult validate(const ImportDocument &document, const ColumnMapper &mapper);
};

} // namespace import
} // namespace arp

#endif
