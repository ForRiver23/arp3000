#ifndef ARP_IMPORT_DB_BACKEND_H
#define ARP_IMPORT_DB_BACKEND_H

#include "import_memory_db.h"

#include <QScopedPointer>
#include <QString>

namespace arp {

class ArpDb;

namespace import {

enum class ImportDbBackendKind {
    Memory,
    ArpDb
};

/* 写库外形对齐 qt/src/operate/db 的 ArpDb；默认内存假库，不连真实库。 */
class ImportDbBackend {
public:
    ImportDbBackend();
    ~ImportDbBackend();

    ImportDbBackendKind kind() const;
    bool isOpen() const;

    bool openMemory(QString *errorMessage);
    bool openArpDb(ArpDb *db, QString *errorMessage);
    void close();

    bool beginTransaction(QString *errorMessage);
    bool commit(QString *errorMessage);
    void rollback();

    bool upsertRow(const ImportRow &row, QString *errorMessage);
    ImportMemoryDb *memoryDb();

    static ImportDbBackend *createDefault(QString *errorMessage);

private:
    ImportDbBackendKind kind_;
    bool open_;
    QScopedPointer<ImportMemoryDb> memory_;
    ArpDb *arpDb_;

    ImportDbBackend(const ImportDbBackend &);
    ImportDbBackend &operator=(const ImportDbBackend &);
};

} // namespace import
} // namespace arp

#endif
