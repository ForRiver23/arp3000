#ifndef ARP_DBMAINT_WINDOW_H
#define ARP_DBMAINT_WINDOW_H

#include "dbmaint_hooks.h"
#include "dbmaint_session.h"

#include <QAtomicInt>
#include <QMainWindow>
#include <QThread>

class QComboBox;
class QLabel;
class QShowEvent;

namespace arp {
namespace dbmaint {

class GridModel;
class TaskWorker;

class DbMaintWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit DbMaintWindow(QWidget *parent = 0);
    ~DbMaintWindow();

    void setSession(Session *session);
    void setHooks(MaintenanceHooks *hooks);
    void start();
    void selectPage(int index);

protected:
    void showEvent(QShowEvent *event);

signals:
    void settled();
    void requestPreviewImport(QString table, QString path);
    void requestCommitImport(QString table, QString path);
    void requestPreviewExport(QString table);
    void requestCommitExport(QString table, QString path);
    void requestLoadUpgrade();
    void requestWriteCfg(QString id, QString version, QString timeText);
    void requestWriteDb(QString id, QString flag, QString timeText, QString result);
    void requestPreviewCleanup();
    void requestCommitCleanup(QStringList tables);
    void requestWriteRetention(QString id, QString years);
    void requestLoadHistory(QString table);
    void requestLoadBackup();
    void requestBackup(QString note);
    void requestRestore(QString note);
    void requestOpenLibrary(QString iniPath);
    void requestUseMemory();

private:
    struct Pages;

    void buildUi();
    void showResult(QLabel *label, bool ok, const QString &text);
    void setBusy(bool busy, int page);
    void fillConfigHeaders(GridModel *model, const QString &table);
    QString currentConfigTable(QComboBox *box) const;
    bool confirmAction(const QString &title, const QString &text);
    void armPage(int index);
    void applySplit();
    void toggleNavigation();

    Pages *m_pages;
    TaskWorker *m_worker;
    QThread m_thread;
    Session *m_session;
    MaintenanceHooks *m_hooks;
    SchemaGapHooks *m_ownedHooks;
    QAtomicInt m_cancel;
    bool m_started;
    bool m_busy;
    bool m_splitApplied;
    int m_busyPage;
};

} // namespace dbmaint
} // namespace arp

#endif
