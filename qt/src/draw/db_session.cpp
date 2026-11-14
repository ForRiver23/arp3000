#include "db_session.h"

#include "memory_session.h"

namespace arp_db {

Session* open_session() {
    return new MemorySession();
}

}
