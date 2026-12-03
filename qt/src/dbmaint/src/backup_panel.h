#ifndef ARP_DBMAINT_BACKUP_PANEL_H
#define ARP_DBMAINT_BACKUP_PANEL_H

#include <QCoreApplication>
#include <QList>
#include <QString>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

/*
 * 数据库维护「备份恢复」页：备份到备份目录、列出目录里的备份文件、校验、恢复。
 * 恢复前强制把当前库再备份一次（放在同一目录）。备份目录按用户记在本机设置里，不写库。
 */
class BackupPanel : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(BackupPanel)

public:
    explicit BackupPanel(QWidget *parent = nullptr);

    void setDatabase(arp::db::Database *database);
    /* 窗口里有后台任务在跑时为真：这时页上的操作不可用（后台任务和这里用同一个连接）。 */
    void setBusy(bool busy);
    /* 只读模式下禁止备份/恢复，仍允许浏览和校验备份文件。 */
    void setEditable(bool editable);
    /* 重读备份目录里的文件。 */
    void refresh();

private:
    QString selectedFile() const;
    void updateEnabled();
    void browse();
    void runBackup();
    void runVerify();
    void runRestore();

    arp::db::Database *m_database;
    bool m_busy;
    bool m_editable = true;
    QLabel *m_state;
    QLineEdit *m_dir;
    QPushButton *m_browse;
    QComboBox *m_scope;
    QLineEdit *m_note;
    QPushButton *m_backup;
    QTableWidget *m_files;
    QPushButton *m_refresh;
    QPushButton *m_verify;
    QPushButton *m_restore;
    QLabel *m_result;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_BACKUP_PANEL_H
