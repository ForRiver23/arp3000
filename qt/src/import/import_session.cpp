#include "import_session.h"
#include "import_table_schema.h"
#include "import_translate.h"

namespace arp {
namespace import {

ImportSession::ImportSession(QObject *parent)
    : QObject(parent)
    , m_cancelled(false)
{
    QString error;
    m_backend.openMemory(&error);
}

ImportDbBackend *ImportSession::backend()
{
    return &m_backend;
}

bool ImportSession::connectDb(arp::db::Database *db, QString *errorMessage)
{
    return m_backend.openArpDb(db, errorMessage);
}

void ImportSession::disconnectDb()
{
    QString error;
    m_backend.openMemory(&error);
}

ImportVersionSync *ImportSession::versionSync()
{
    return &m_versionSync;
}

void ImportSession::cancel()
{
    m_cancelled = true;
}

bool ImportSession::isCancelled() const
{
    return m_cancelled;
}

bool ImportSession::writeRow(const ImportRow &row, QString *errorMessage)
{
    if (m_cancelled) {
        if (errorMessage != 0) {
            *errorMessage = importTr("导入已取消");
        }
        return false;
    }
    /* 只写目标表有的列；其余列在校验结论里已经提示不导入。 */
    return m_backend.upsertRow(targetPart(row), errorMessage);
}

bool ImportSession::applyDocument(const ImportDocument &document, QString *errorMessage)
{
    m_cancelled = false;
    QString localError;
    if (!m_backend.beginTransaction(&localError)) {
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }

    const QList<ImportRow> rows = document.rows();
    const int total = rows.size();
    for (int i = 0; i < total; ++i) {
        if (m_cancelled) {
            m_backend.rollback();
            if (errorMessage != 0) {
                *errorMessage = importTr("导入已取消");
            }
            return false;
        }
        if (!writeRow(rows.at(i), &localError)) {
            m_backend.rollback();
            if (errorMessage != 0) {
                *errorMessage = localError;
            }
            return false;
        }
        emit progressChanged(i + 1, total, importTr("写入第 %1/%2 行").arg(i + 1).arg(total));
    }

    if (!m_backend.commit(&localError)) {
        m_backend.rollback();
        if (errorMessage != 0) {
            *errorMessage = localError;
        }
        return false;
    }

    m_versionSync.bumpForImport(importTr("外部工程导入"));
    emit progressChanged(total, total, importTr("完成，版本号 %1").arg(m_versionSync.currentVersion()));
    return true;
}

} // namespace import
} // namespace arp
