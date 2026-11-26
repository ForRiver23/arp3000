#ifndef ARP_DB_TRANSACTION_H
#define ARP_DB_TRANSACTION_H

#include "arp/db/export.h"

/*
 * 事务守卫：begin 成功后，没有 commit 就离开作用域时自动回滚。
 *
 *     arp::db::Transaction tx(&db);
 *     if (!tx.begin(&error)) { ... 旧驱动或库不支持事务时在这里失败 ... }
 *     if (!db.execParams(sql, params, &affected, &error)) { return false; }  // 析构时回滚
 *     if (!tx.commit(&error)) { return false; }                              // 失败时驱动已回滚
 *
 * 需要 ABI 版本 3（Database::supportsTransactions()）。一个 Database 同时只能有一个事务。
 */

class QString;

namespace arp {
namespace db {

class Database;

class ARP_DB_EXPORT Transaction {
public:
    explicit Transaction(Database *database);
    ~Transaction();

    bool begin(QString *errorMessage);
    bool commit(QString *errorMessage);
    bool rollback(QString *errorMessage);
    bool isActive() const;

private:
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;

    Database *m_database;
    bool m_active;
};

}  // namespace db
}  // namespace arp

#endif  // ARP_DB_TRANSACTION_H
