#ifndef ARP_DBCFG_WRITE_WORKER_H
#define ARP_DBCFG_WRITE_WORKER_H

#include "dbcfg_backend.h"

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbcfg {

class DbcfgWriteWorker : public QObject {
    Q_OBJECT

public:
    explicit DbcfgWriteWorker(QObject *parent = 0);

    void setBackend(DbCfgBackend *backend);
    void setPayload(const QString &tableName,
                    const QStringList &columnNames,
                    const QVector<QStringList> &rows);

public slots:
    void run();

signals:
    void progressChanged(int percent, const QString &message);
    void finished(bool success, const QString &message);

private:
    DbCfgBackend *m_backend;
    QString m_tableName;
    QStringList m_columnNames;
    QVector<QStringList> m_rows;
};

} // namespace dbcfg
} // namespace arp

#endif
