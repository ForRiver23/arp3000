#include "arp_db_session.h"

#include "memory_session.h"

namespace arp_db {

namespace {

SessionFactory g_factory = 0;

}

void set_session_factory(SessionFactory factory) {
    g_factory = factory;
}

Session* open_session() {
    if (g_factory) {
        return g_factory();
    }
    return new MemorySession();
}

}
