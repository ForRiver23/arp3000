#include "import_session.h"
#include "import_translate.h"

namespace arp {
namespace import {

ImportSession::ImportSession(QObject *parent)
    : QObject(parent)
    , cancelled_(false)
{
    QString error;
    backend_.openMemory(&error);
}

ImportDbBackend *ImportSession::backend()
{
    return &backend_;
}

bool ImportSession::connectDb(arp::db::Database *db, QString *errorMessage)
{
    return backend_.openArpDb(db, errorMessage);
}

void ImportSession::disconnectDb()
{
    QString error;
    backend_.openMemory(&error);
}

ImportVersionSync *ImportSession::versionSync()
{
    return &versionSync_;
}

void ImportSession::cancel()
{
    cancelled_ = true;
}

bool ImportSession::isCancelled() const
{
    return cancelled_;
}

bool ImportSession::writeRow(const ImportRow &row, QString *errorMessage)
{
    if (cancelled_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("导入已取消");
        }
        return false;
    }
    return backend_.upsertRow(row, errorMessage);
}

bool ImportSession::applyDocument(const ImportDocument &document, QString *errorMessage)
{
    cancelled_ = false;
    QString localError;
    if (!backend_.beginTransaction(&localError)) {
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }

    const QList<ImportRow> rows = document.rows();
    const int total = rows.size();
    for (int i = 0; i < total; ++i) {
        if (cancelled_) {
            backend_.rollback();
            if (errorMessage != 0) {
                *errorMessage = importTr("导入已取消");
            }
            return false;
        }
        if (!writeRow(rows.at(i), &localError)) {
            backend_.rollback();
            if (errorMessage != 0) {
                *errorMessage = localError;
            }
            return false;
        }
        emit progressChanged(i + 1, total, importTr("写入第 %1/%2 行").arg(i + 1).arg(total));
    }

    if (!backend_.commit(&localError)) {
        backend_.rollback();
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }

    versionSync_.bumpForImport(importTr("外部工程导入"));
    emit progressChanged(total, total, importTr("完成，版本号 %1").arg(versionSync_.currentVersion()));
    return true;
}

} // namespace import
} // namespace arp
