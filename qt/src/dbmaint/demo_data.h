#ifndef ARP_DBMAINT_DEMO_DATA_H
#define ARP_DBMAINT_DEMO_DATA_H

#include "dbmaint_session.h"

namespace arp {
namespace dbmaint {

bool seedDemo(MemorySession *session, QString *errorMessage);

} // namespace dbmaint
} // namespace arp

#endif
