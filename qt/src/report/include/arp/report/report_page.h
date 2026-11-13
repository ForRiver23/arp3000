#ifndef ARP_REPORT_REPORT_PAGE_H
#define ARP_REPORT_REPORT_PAGE_H

#include "arp/report/report_db_callbacks.h"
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
namespace report {

class ReportPage : public QWidget {
    Q_OBJECT

public:
    explicit ReportPage(QWidget *parent = 0);

    void setDbCallbacks(const ReportDbCallbacks *callbacks);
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
    const ReportDbCallbacks *m_callbacks;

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

ReportPage *createReportPage(QWidget *parent, const ReportDbCallbacks *callbacks);

} // namespace report
} // namespace arp

#endif
