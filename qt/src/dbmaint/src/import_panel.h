#ifndef ARP_DBMAINT_IMPORT_PANEL_H
#define ARP_DBMAINT_IMPORT_PANEL_H

#include <QCoreApplication>
#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

class ArchiveRunner;

/*
 * 数据库维护「配置库导入」页：先预览（校验文件、与库里比对），没有问题才能确认导入；
 * 导入在一个事务里做完，失败整体回滚。冲突处理缺省是遇到内容不同的同编号行就停止。
 */
class ImportPanel : public QWidget {
    Q_OBJECT

public:
    explicit ImportPanel(QWidget *parent = nullptr);

    void setDatabase(arp::db::Database *database);
    /* 窗口里有后台任务在跑时为真：这时页上的操作不可用。 */
    void setBusy(bool busy);
    /* 只读模式下禁止确认导入，仍允许浏览和预览。 */
    void setEditable(bool editable);
    /* 当前是否正在执行本页长操作（含进度弹窗事件处理期间）。 */
    bool isRunning() const;
    /* 通知正在运行的预览/导入操作尽快取消。 */
    void cancelActiveOperation();

signals:
    void busyChanged(bool busy);

private:
    class OperationGuard;

    void applyDatabase(arp::db::Database *database);
    bool isTableFile() const;
    QString previewKey() const;
    void browse();
    void updateInputs();
    void runPreview();
    void runImport();

    arp::db::Database *m_database;
    arp::db::Database *m_pendingDatabase;
    bool m_hasPendingDatabase;
    bool m_busy;
    bool m_running;
    bool m_editable;
    ArchiveRunner *m_activeRunner;
    QLabel *m_state;
    QLineEdit *m_path;
    QPushButton *m_browse;
    QComboBox *m_table;
    QComboBox *m_policy;
    QPushButton *m_preview;
    QPushButton *m_commit;
    QTableWidget *m_grid;
    QPlainTextEdit *m_problems;
    QLabel *m_result;
    QString m_previewed;  // 预览通过时的文件和表，变了就要重新预览
    qint64 m_previewRows;
    qint64 m_previewConflicts;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_IMPORT_PANEL_H
