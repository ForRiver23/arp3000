#ifndef ARP_IMPORT_DB_BACKEND_H
#define ARP_IMPORT_DB_BACKEND_H

#include "import_memory_db.h"

#include <QScopedPointer>
#include <QString>

namespace arp {

namespace db { class Database; }

namespace import {

enum class ImportDbBackendKind {
    Memory,
    ArpDb
};

/* 默认是内存假库。openArpDb 之后经 arp::db::Database 真实写库，写入用 v2 参数绑定。
 * 传入的 arp::db::Database 归调用方所有，必须比这个后端的连接活得久。 */
class ImportDbBackend {
public:
    ImportDbBackend();
    ~ImportDbBackend();

    ImportDbBackendKind kind() const;
    bool isOpen() const;

    bool openMemory(QString *errorMessage);
    bool openArpDb(arp::db::Database *db, QString *errorMessage);
    void close();

    bool beginTransaction(QString *errorMessage);
    bool commit(QString *errorMessage);
    void rollback();

    bool upsertRow(const ImportRow &row, QString *errorMessage);
    ImportMemoryDb *memoryDb();

    static ImportDbBackend *createDefault(QString *errorMessage);

private:
    bool upsertArpDb(const ImportRow &row, QString *errorMessage);

    ImportDbBackendKind m_kind;
    bool m_open;
    QScopedPointer<ImportMemoryDb> m_memory;
    arp::db::Database *m_arpDb;
    bool m_arpTransaction;

    ImportDbBackend(const ImportDbBackend &);
    ImportDbBackend &operator=(const ImportDbBackend &);
};

} // namespace import
} // namespace arp

#endif
