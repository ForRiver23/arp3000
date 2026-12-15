#ifndef ARP_DBMAINT_EXPORT_PANEL_H
#define ARP_DBMAINT_EXPORT_PANEL_H

#include <QCoreApplication>
#include <QList>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

class ArchiveRunner;

/*
 * 数据库维护「配置库导出」页：单表表格文件（可在表格软件里编辑），或数据包（按类别、按厂站、
 * 模板，含二进制内容，用来在系统之间搬配置）。做法见 archive/README.md。
 * 表单只显示当前方式要填的几行（单表选内容，按类别勾类别，按厂站选厂站），不摆一排灰掉的输入框。
 */
class ExportPanel : public QWidget {
    Q_OBJECT

public:
    explicit ExportPanel(QWidget *parent = nullptr);

    /* 没接配置库时传空指针，页上的操作都不可用。 */
    void setDatabase(arp::db::Database *database);
    /* 窗口里有后台任务在跑时为真：这时页上的操作不可用。 */
    void setBusy(bool busy);
    /* 当前是否正在执行本页长操作（含进度弹窗事件处理期间）。 */
    bool isRunning() const;
    /* 通知正在运行的导出操作尽快取消。 */
    void cancelActiveOperation();

signals:
    void busyChanged(bool busy);

private:
    class OperationGuard;
    enum Mode { ModeTable, ModeCategories, ModeSite, ModeTemplate };

    void applyDatabase(arp::db::Database *database);
    void updateMode();
    void updateEnabled();
    void loadSites();
    void browse();
    void runExport();

    arp::db::Database *m_database;
    arp::db::Database *m_pendingDatabase;
    bool m_hasPendingDatabase;
    bool m_busy;
    bool m_running;
    ArchiveRunner *m_activeRunner;
    QLabel *m_state;
    QComboBox *m_mode;
    QLabel *m_tableCaption;
    QComboBox *m_table;
    QLabel *m_categoryCaption;
    QWidget *m_categoryBox;
    QList<QCheckBox *> m_categories;  // 每个勾选框的 "tables" 属性是这一类的表
    QLabel *m_siteCaption;
    QWidget *m_siteBox;
    QComboBox *m_site;
    QCheckBox *m_common;
    QLineEdit *m_path;
    QLabel *m_noteCaption;
    QLineEdit *m_note;
    QPushButton *m_browse;
    QPushButton *m_export;
    QLabel *m_result;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_EXPORT_PANEL_H
