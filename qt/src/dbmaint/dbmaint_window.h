#ifndef ARP_DBMAINT_WINDOW_H
#define ARP_DBMAINT_WINDOW_H

#include "dbmaint_session.h"

#include <QAtomicInt>
#include <QMainWindow>
#include <QThread>

class QComboBox;
class QLabel;
class QShowEvent;

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

class GridModel;
class TaskWorker;

class DbMaintWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit DbMaintWindow(QWidget *parent = 0);
    ~DbMaintWindow();

    void setSession(Session *session);
    /* 导入、导出、备份、恢复用的配置库连接（不转让所有权）；没接库时传空指针。 */
    void setDatabase(arp::db::Database *database);
    /* 改库的人：写回系统参数时记进版本记录。没登录时为空，记作「数据库维护」。 */
    void setOperatorName(const QString &name);
    void start();
    void selectPage(int index);

protected:
    void showEvent(QShowEvent *event);

signals:
    void settled();
    void requestLoadUpgrade();
    void requestWriteCfg(QString id, QString version, QString timeText, QString operatorName);
    void requestPreviewCleanup();
    void requestCommitCleanup(QStringList tables);
    void requestWriteRetention(QString id, QString years, QString operatorName);
    void requestLoadHistory(QString table);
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
    QAtomicInt m_cancel;
    bool m_started;
    bool m_busy;
    QString m_operatorName;
    bool m_splitApplied;
    int m_busyPage;
};

} // namespace dbmaint
} // namespace arp

#endif
