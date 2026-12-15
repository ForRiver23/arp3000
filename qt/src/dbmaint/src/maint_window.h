#ifndef ARP_DBMAINT_WINDOW_H
#define ARP_DBMAINT_WINDOW_H

#include "session.h"

#include <QAtomicInt>
#include <QMainWindow>
#include <QStringList>
#include <QThread>

#include <memory>

class QCloseEvent;
class QComboBox;
class QLabel;

namespace arp {
namespace dbmaint {

class GridModel;
class TaskWorker;

/*
 * 数据库维护的六项（配置库导入、配置库导出、版本升级、备份恢复、历史清理、历史记录），一次显示一项。
 * 窗口里没有自己的导航和连接栏：系统维护里由左边配置导航「数据库维护」下的六个节点切换
 * （selectPage），连接由「连接配置」页管、宿主经 setSession / setDatabase 给进来（用户 2026-11-26
 * 截图「优化界面设计」：原先页里另有一列导航和一行连接栏，和外框重复）。
 */
class MaintWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MaintWindow(QWidget *parent = 0);
    ~MaintWindow();

    /* 六项的键（"import"、"export"、"upgrade"、"backup"、"cleanup"、"history"）和名称，顺序同
     * selectPage 的下标。宿主的导航按键挂节点。 */
    static QStringList pageKeys();
    static QStringList pageTitles();

    void setSession(Session *session);
    /* 导入、导出、备份、恢复用的配置库连接（不转让所有权）；没接库时传空指针。
     * 工作线程不共享该连接对象，而是按连接配置独立开关连接（SQLite 内存库在当前线程串行）。 */
    void setDatabase(arp::db::Database *database);
    /* 改库的人：写回系统参数时记进版本记录。没登录时为空，记作「数据库维护」。 */
    void setOperatorName(const QString &name);
    /* 只读模式下保持查看、滚动与校验可用，仅禁用会改库的写回、导入、备份、恢复与清理动作。 */
    void setEditable(bool editable);
    void start();
    void selectPage(int index);
    /* 按键切换，不认识的键返回 false。 */
    bool selectPage(const QString &key);
    int currentPage() const;
    /* 是否有后台维护任务或前台归档长操作正在执行。 */
    bool isBusy() const;
    /* 是否有前台模态归档长操作（导入/导出/备份/恢复/校验）正在执行。 */
    bool isArchiveBusy() const;

signals:
    void settled();
    void busyChanged(bool busy);
    void archiveBusyChanged(bool busy);
    void requestLoadUpgrade();
    void requestWriteCfg(QString id, QString version, QString timeText, QString operatorName);
    void requestPreviewCleanup();
    void requestCommitCleanup(QStringList tables);
    void requestWriteRetention(QString id, QString years, QString operatorName);
    void requestLoadHistory(QString table);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    struct Pages;

    void buildUi();
    void buildUpgradePage();
    void buildCleanupPage();
    void buildHistoryPage();
    void applyDatabase(arp::db::Database *database);
    void syncWorkerSource();
    void startWorker();
    void stopWorker();
    void onArchiveBusyChanged(bool busy);
    void showResult(QLabel *label, bool ok, const QString &text);
    void setBusy(bool busy, int page);
    void updateActionStates();
    void fillConfigHeaders(GridModel *model, const QString &table);
    QString currentConfigTable(QComboBox *box) const;
    bool confirmAction(const QString &title, const QString &text, const QString &action);
    void armPage(int index);

    Pages *m_pages;
    TaskWorker *m_worker;
    QThread m_thread;
    Session *m_session;
    std::unique_ptr<BorrowedDatabaseSession> m_borrowedSession;
    arp::db::Database *m_database;
    arp::db::Database *m_pendingDatabase;
    bool m_hasPendingDatabase;
    bool m_hasWorkerConfig;
    arp::db::DatabaseConfig m_workerConfig;
    bool m_singleThreadWorker;
    bool m_workerThreaded;
    QAtomicInt m_cancel;
    bool m_started;
    bool m_busy;
    bool m_archiveBusy;
    bool m_editable;
    QString m_operatorName;
    int m_busyPage;
};

} // namespace dbmaint
} // namespace arp

#endif
