#ifndef ARP_DBMAINT_EXPORT_PANEL_H
#define ARP_DBMAINT_EXPORT_PANEL_H

#include <QCoreApplication>
#include <QList>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace arp {
namespace db {
class Database;
}

namespace dbmaint {

/*
 * 数据库维护「配置库导出」页：单表表格文件（可在表格软件里编辑），或数据包（按类别、按厂站、
 * 模板，含二进制内容，用来在系统之间搬配置）。做法见 archive/README.md。
 */
class ExportPanel : public QWidget {
    Q_DECLARE_TR_FUNCTIONS(ExportPanel)

public:
    explicit ExportPanel(QWidget *parent = nullptr);

    /* 没接配置库时传空指针，页上的操作都不可用。 */
    void setDatabase(arp::db::Database *database);
    /* 窗口里有后台任务在跑时为真：这时页上的操作不可用（后台任务和这里用同一个连接）。 */
    void setBusy(bool busy);

private:
    enum Mode { ModeTable, ModeCategories, ModeSite, ModeTemplate };

    void updateMode();
    void updateEnabled();
    void loadSites();
    void browse();
    void runExport();

    arp::db::Database *m_database;
    bool m_busy;
    QLabel *m_state;
    QComboBox *m_mode;
    QComboBox *m_table;
    QListWidget *m_categories;
    QComboBox *m_site;
    QCheckBox *m_common;
    QLineEdit *m_path;
    QLineEdit *m_note;
    QPushButton *m_browse;
    QPushButton *m_export;
    QLabel *m_result;
};

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_EXPORT_PANEL_H
