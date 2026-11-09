#ifndef MEMORY_SESSION_H
#define MEMORY_SESSION_H

#include "arp_db_session.h"

namespace arp_db {

class MemorySession : public Session {
public:
    MemorySession();
    virtual ~MemorySession();
    virtual ExecResult exec(const std::string& statement);

private:
    struct Impl;
    Impl* impl_;
};

}

#endif
