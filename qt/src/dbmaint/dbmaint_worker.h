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
static const char kImportPreview[] = "import-preview";
static const char kImportCommit[] = "import-commit";
static const char kExportPreview[] = "export-preview";
static const char kExportCommit[] = "export-commit";
static const char kUpgradeLoad[] = "upgrade-load";
static const char kUpgradeCfg[] = "upgrade-cfg";
static const char kUpgradeDb[] = "upgrade-db";
static const char kCleanupPreview[] = "cleanup-preview";
static const char kCleanupCommit[] = "cleanup-commit";
static const char kRetention[] = "retention";
static const char kHistory[] = "history";
static const char kBackupLoad[] = "backup-load";
static const char kBackup[] = "backup";
static const char kRestore[] = "restore";
static const char kOpenLibrary[] = "open-library";
static const char kUseMemory[] = "use-memory";
}

class TaskWorker : public QObject {
    Q_OBJECT

public:
    explicit TaskWorker(QAtomicInt *cancel, QObject *parent = 0);
    ~TaskWorker();

    void setSession(Session *session);
    void setHooks(MaintenanceHooks *hooks);

public slots:
    void previewImport(QString table, QString path);
    void commitImport(QString table, QString path);
    void previewExport(QString table);
    void commitExport(QString table, QString path);
    void reloadUpgrade();
    void writeCfg(QString id, QString version, QString timeText);
    void writeDb(QString id, QString flag, QString timeText, QString result);
    void previewCleanup();
    void commitCleanup(QStringList tables);
    void writeRetention(QString id, QString years);
    void loadHistory(QString table);
    void loadBackup();
    void commitBackup(QString note);
    void commitRestore(QString note);
    void openLibrary(QString iniPath);
    void useMemory();

signals:
    void taskProgress(int done, int total, QString text);
    void taskFailed(QString token, QString error);
    void taskMessage(QString token, bool ok, QString message);
    void tableReady(QString token, QStringList columns, QVector<QStringList> rows, int total);
    void upgradeReady(QStringList fields);
    void cleanupReady(QString years, QString cutoff, QString blockReason, QString canDelete,
                      QStringList titles, QStringList tables, QStringList notes,
                      QStringList totals, QStringList deletes, QStringList selectable);

private:
    Session *active() const;
    bool begin(const QString &token);
    void finish();
    QVector<QStringList> gridRows(const SqlResult &result) const;

    QAtomicInt *m_cancel;
    Session *m_injected;
    LibrarySession *m_library;
    MaintenanceHooks *m_hooks;
    bool m_useLibrary;
    bool m_busy;
    bool m_planValid;
    CleanupPlan m_plan;
};

} // namespace dbmaint
} // namespace arp

#endif
