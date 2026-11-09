#ifndef ARP_DBCFG_CONNECT_WORKER_H
#define ARP_DBCFG_CONNECT_WORKER_H

#include "dbcfg_backend.h"

#include <QObject>
#include <QString>

namespace arp {
namespace dbcfg {

class DbcfgConnectWorker : public QObject {
    Q_OBJECT

public:
    explicit DbcfgConnectWorker(QObject *parent = 0);

    void setBackend(DbCfgBackend *backend);

public slots:
    void run();

signals:
    void progressChanged(int percent, const QString &message);
    void finished(bool success, const QString &message);

private:
    DbCfgBackend *m_backend;
};

} // namespace dbcfg
} // namespace arp

#endif
