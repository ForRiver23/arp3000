#ifndef ARP_IMPORT_API_H
#define ARP_IMPORT_API_H

#include "import_wizard.h"

namespace arp {
namespace import {

inline ImportWizard *createImportWizard(QWidget *parent = 0)
{
    return new ImportWizard(parent);
}

} // namespace import
} // namespace arp

#endif
