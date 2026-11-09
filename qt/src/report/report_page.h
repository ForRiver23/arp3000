#ifndef ARP_REPORT_PAGE_H
#define ARP_REPORT_PAGE_H

#include "report_db_callbacks.h"
#include "report_document.h"
#include "report_grid_model.h"

#include <QWidget>

class QComboBox;
class QDateEdit;
class QLabel;
class QPushButton;
class QTableView;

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

private:
    void refreshModeUi();
    void refreshDetail();
    bool confirmSave() const;

    ReportDocument m_document;
    ReportGridModel m_model;
    const ReportDbCallbacks *m_callbacks;

    QComboBox *m_periodCombo;
    QComboBox *m_axisCombo;
    QLabel *m_dateLabel;
    QDateEdit *m_runDate;
    QTableView *m_table;
    QPushButton *m_mapButton;
    QPushButton *m_saveButton;
    QPushButton *m_runButton;
    QLabel *m_detailCell;
    QLabel *m_detailKind;
    QLabel *m_detailBody;
    QLabel *m_detailRun;
    bool m_editMode;
};

ReportPage *createReportPage(QWidget *parent, const ReportDbCallbacks *callbacks);

} // namespace report
} // namespace arp

#endif
