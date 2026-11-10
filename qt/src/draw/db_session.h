#ifndef ARP_DB_SESSION_H
#define ARP_DB_SESSION_H

#include <string>
#include <vector>

namespace arp_db {

struct ExecResult {
    int code;
    int affected;
    std::string message;
    std::vector<std::string> columns;
    std::vector<std::vector<std::string> > rows;

    ExecResult() : code(1), affected(0) {}
};

// 与 arp_db 写回同一形状：一句 SQL 进，一张结果出。
class Session {
public:
    virtual ~Session() {}
    virtual ExecResult exec(const std::string& statement) = 0;
};

typedef Session* (*SessionFactory)();

void set_session_factory(SessionFactory factory);
Session* open_session();

}

#endif
