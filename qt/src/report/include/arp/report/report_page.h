#ifndef ARP_REPORT_REPORT_PAGE_H
#define ARP_REPORT_REPORT_PAGE_H

#include "arp/report/report_document.h"
#include "arp/report/report_grid_model.h"

#include <QWidget>

class QComboBox;
class QDateEdit;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableView;
class QWidget;

namespace arp {

namespace db {
class Database;
}

namespace report {

class ReportPage : public QWidget {
    Q_OBJECT

public:
    explicit ReportPage(QWidget *parent = 0);

    /* 配置库连接。为空时只能在内存里编辑和运行（信号单元格显示缺数）。页面不拥有连接。 */
    void setDatabase(arp::db::Database *db);
    ReportDocument *document();
    const ReportDocument *document() const;

public slots:
    void setEditMode();
    void setRunMode();

signals:
    void saveRequested();
    void runCompleted(bool ok);

private slots:
    void onPeriodTypeChanged(int index);
    void onTimeAxisChanged(int index);
    void onApplySignalMapping();
    void onSaveClicked();
    void onRunClicked();
    void onExportCsv();
    void onExportHtml();
    void onPrintClicked();
    void onLoadSample();
    void onCurrentCellChanged();
    void onTypeChanged(int index);
    void onContentEdited();
    void onNavChanged(const QModelIndex &current);

private:
    void refreshModeUi();
    void refreshDetail();
    bool confirmSave() const;

    ReportDocument m_document;
    ReportGridModel m_model;
    arp::db::Database *m_db;

    QPushButton *m_editModeButton;
    QPushButton *m_runModeButton;
    QLabel *m_modeCaption;
    QLabel *m_sheetHint;
    QTableView *m_navView;
    QComboBox *m_periodCombo;
    QComboBox *m_axisCombo;
    QWidget *m_dateGroup;
    QDateEdit *m_runDate;
    QTableView *m_table;
    QPushButton *m_mapButton;
    QPushButton *m_saveButton;
    QPushButton *m_runButton;
    QLabel *m_emptyHint;
    QWidget *m_propertyPanel;
    QLabel *m_detailCell;
    QComboBox *m_typeCombo;
    QLineEdit *m_contentEdit;
    QLabel *m_runValueLabel;
    bool m_editMode;
    bool m_detailLock;
    bool m_navLock;
};

ReportPage *createReportPage(QWidget *parent, arp::db::Database *db);

} // namespace report
} // namespace arp

#endif
