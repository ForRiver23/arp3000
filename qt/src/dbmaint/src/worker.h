#ifndef ARP_DBMAINT_WORKER_H
#define ARP_DBMAINT_WORKER_H

#include "service.h"

#include <QAtomicInt>
#include <QMutex>
#include <QObject>
#include <QStringList>
#include <QVector>

class QThread;

namespace arp {
namespace dbmaint {

namespace taskid {
static const char kUpgradeLoad[] = "upgrade-load";
static const char kUpgradeCfg[] = "upgrade-cfg";
static const char kCleanupPreview[] = "cleanup-preview";
static const char kCleanupCommit[] = "cleanup-commit";
static const char kRetention[] = "retention";
static const char kHistory[] = "history";
}

class TaskWorker : public QObject {
    Q_OBJECT

public:
    explicit TaskWorker(QAtomicInt *cancel, QObject *parent = 0);

    void setSession(Session *session);
    /* 按连接配置在工作线程内独立打开与关闭数据库连接，绝不跨线程共享同一 QSqlDatabase。 */
    void setDatabaseConfig(const arp::db::DatabaseConfig &config);
    void clearDatabaseConfig();

public slots:
    void reloadUpgrade();
    // operatorName 是改库的人，写进版本记录（空时写「数据库维护」）。
    void writeCfg(QString id, QString version, QString timeText, QString operatorName);
    void previewCleanup();
    void commitCleanup(QStringList tables);
    void writeRetention(QString id, QString years, QString operatorName);
    void loadHistory(QString table);

signals:
    void taskProgress(int done, int total, QString text);
    void taskFailed(QString token, QString error);
    void taskMessage(QString token, bool ok, QString message);
    void tableReady(QString token, QStringList columns, QVector<QStringList> rows, int total);
    void upgradeReady(QStringList fields);
    void cleanupReady(QString sysId, QString years, QString cutoff, QString blockReason,
                      QString canDelete, QStringList titles, QStringList tables, QStringList notes,
                      QStringList totals, QStringList deletes, QStringList selectable);

private:
    struct SessionLease;

    bool begin(const QString &token);
    void finish();
    bool acquireSession(SessionLease *lease, QString *errorMessage);
    QVector<QStringList> gridRows(const SqlResult &result) const;

    QAtomicInt *m_cancel;
    mutable QMutex m_configMutex;
    // 宿主给的内存会话或同线程串行会话；真实库/文件库一律经 m_dbConfig 在本线程开独立连接。
    Session *m_session;
    QThread *m_sessionThread;
    bool m_sessionHasDatabase;
    bool m_hasDbConfig;
    arp::db::DatabaseConfig m_dbConfig;
    bool m_busy;
    bool m_planValid;
    CleanupPlan m_plan;
};

} // namespace dbmaint
} // namespace arp

#endif
