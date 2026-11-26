#ifndef ARP_DBMAINT_WORKER_H
#define ARP_DBMAINT_WORKER_H

#include "dbmaint_service.h"

#include <QAtomicInt>
#include <QObject>
#include <QStringList>
#include <QVector>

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
    bool begin(const QString &token);
    void finish();
    QVector<QStringList> gridRows(const SqlResult &result) const;

    QAtomicInt *m_cancel;
    // 宿主给的会话（系统维护里接组态外框的配置库连接），不转让所有权。
    Session *m_session;
    bool m_busy;
    bool m_planValid;
    CleanupPlan m_plan;
};

} // namespace dbmaint
} // namespace arp

#endif
