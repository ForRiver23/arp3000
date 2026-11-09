#ifndef ARP_DBCFG_BROWSE_WIDGET_H
#define ARP_DBCFG_BROWSE_WIDGET_H

#include "dbcfg_backend.h"
#include "dbcfg_schema.h"
#include "dbcfg_table_model.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QTableView;
class QProgressDialog;
class QThread;

namespace arp {
namespace dbcfg {

class DbcfgWriteWorker;

class DbcfgBrowseWidget : public QWidget {
    Q_OBJECT

public:
    explicit DbcfgBrowseWidget(QWidget *parent = 0);

    void setBackend(DbCfgBackend *backend);
    bool loadSchemaCatalog();
    void refreshTable();

signals:
    void statusMessage(const QString &message);

private slots:
    void onTableChanged(int index);
    void onRefreshClicked();
    void onWriteClicked();
    void onWriteProgress(int percent, const QString &message);
    void onWriteFinished(bool success, const QString &message);

private:
    void buildUi();
    void reloadCurrentTable();
    void teardownWriteThread();
    void showError(const QString &message);

    DbCfgBackend *m_backend;
    SchemaCatalog m_catalog;
    DbcfgTableModel m_model;

    QComboBox *m_tableCombo;
    QTableView *m_tableView;
    QPushButton *m_refreshButton;
    QPushButton *m_writeButton;
    QLabel *m_backendLabel;

    QThread *m_writeThread;
    DbcfgWriteWorker *m_writeWorker;
    QProgressDialog *m_progress;
};

} // namespace dbcfg
} // namespace arp

#endif
