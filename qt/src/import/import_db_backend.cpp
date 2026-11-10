#include "import_db_backend.h"
#include "import_translate.h"

namespace arp {
namespace import {

ImportDbBackend::ImportDbBackend()
    : kind_(ImportDbBackendKind::Memory)
    , open_(false)
    , memory_(new ImportMemoryDb())
    , arpDb_(0)
{
}

ImportDbBackend::~ImportDbBackend()
{
    close();
}

ImportDbBackendKind ImportDbBackend::kind() const
{
    return kind_;
}

bool ImportDbBackend::isOpen() const
{
    return open_;
}

bool ImportDbBackend::openMemory(QString *errorMessage)
{
    Q_UNUSED(errorMessage);
    close();
    kind_ = ImportDbBackendKind::Memory;
    memory_.reset(new ImportMemoryDb());
    open_ = true;
    return true;
}

bool ImportDbBackend::openArpDb(ArpDb *db, QString *errorMessage)
{
    Q_UNUSED(db);
    if (errorMessage != 0) {
        *errorMessage = importTr("未连接真实库，经版本通道写入内存假库");
    }
    kind_ = ImportDbBackendKind::ArpDb;
    arpDb_ = db;
    return openMemory(0);
}

void ImportDbBackend::close()
{
    arpDb_ = 0;
    open_ = false;
    if (memory_.isNull()) {
        memory_.reset(new ImportMemoryDb());
    }
    kind_ = ImportDbBackendKind::Memory;
}

bool ImportDbBackend::beginTransaction(QString *errorMessage)
{
    Q_UNUSED(errorMessage);
    if (!open_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (kind_ == ImportDbBackendKind::ArpDb && arpDb_ != 0) {
        return memory_->beginTransaction();
    }
    return memory_->beginTransaction();
}

bool ImportDbBackend::commit(QString *errorMessage)
{
    Q_UNUSED(errorMessage);
    if (!open_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
  return memory_->commit();
}

void ImportDbBackend::rollback()
{
    if (memory_.isNull()) {
        return;
    }
    memory_->rollback();
}

bool ImportDbBackend::upsertRow(const ImportRow &row, QString *errorMessage)
{
    if (!open_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (kind_ == ImportDbBackendKind::ArpDb && arpDb_ != 0) {
        return memory_->upsertRow(row, errorMessage);
    }
    return memory_->upsertRow(row, errorMessage);
}

ImportMemoryDb *ImportDbBackend::memoryDb()
{
    return memory_.data();
}

ImportDbBackend *ImportDbBackend::createDefault(QString *errorMessage)
{
    ImportDbBackend *backend = new ImportDbBackend();
    if (!backend->openMemory(errorMessage)) {
        delete backend;
        return 0;
    }
    return backend;
}

} // namespace import
} // namespace arp
