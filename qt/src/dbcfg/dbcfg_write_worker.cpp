#include "dbcfg_write_worker.h"
#include "dbcfg_i18n.h"

namespace arp {
namespace dbcfg {

DbcfgWriteWorker::DbcfgWriteWorker(QObject *parent)
    : QObject(parent)
    , m_backend(0) {
}

void DbcfgWriteWorker::setBackend(DbCfgBackend *backend)
{
    m_backend = backend;
}

void DbcfgWriteWorker::setPayload(const QString &tableName,
                                  const QStringList &columnNames,
                                  const QVector<QStringList> &rows)
{
    m_tableName = tableName;
    m_columnNames = columnNames;
    m_rows = rows;
}

void DbcfgWriteWorker::run()
{
    if (m_backend == 0) {
        emit finished(false, dbcfgTr("数据库后端未就绪。"));
        return;
    }
    emit progressChanged(0, dbcfgTr("开始写回…"));

    QString error;
    const bool ok = m_backend->applyTableRows(m_tableName, m_columnNames, m_rows, &error);
    emit progressChanged(100, dbcfgTr("写回完成。"));
    if (ok) {
        emit finished(true, dbcfgTr("写回成功。"));
    } else {
        const QString message = error.isEmpty() ? dbcfgTr("写回失败。") : error;
        emit finished(false, message);
    }
}

} // namespace dbcfg
} // namespace arp
