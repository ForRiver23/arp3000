#include "dbcfg_connect_worker.h"

namespace arp {
namespace dbcfg {

DbcfgConnectWorker::DbcfgConnectWorker(QObject *parent)
    : QObject(parent)
    , m_backend(0) {
}

void DbcfgConnectWorker::setBackend(DbCfgBackend *backend)
{
    m_backend = backend;
}

void DbcfgConnectWorker::run()
{
    if (m_backend == 0) {
        emit finished(false, tr("数据库后端未就绪。"));
        return;
    }
    emit progressChanged(30, tr("正在加载驱动库…"));
    QString error;
    const bool ok = m_backend->testConnection(&error);
    emit progressChanged(100, ok ? tr("连接完成。") : tr("连接未建立。"));
    if (ok) {
        emit finished(true, tr("连接成功。"));
        return;
    }
    if (error.isEmpty()) {
        error = tr("连接失败，不会换用其他驱动库。");
    }
    emit finished(false, error);
}

} // namespace dbcfg
} // namespace arp
