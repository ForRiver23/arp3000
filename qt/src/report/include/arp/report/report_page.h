#ifndef ARP_REPORT_REPORT_PAGE_H
#define ARP_REPORT_REPORT_PAGE_H

#include "arp/report/report_document.h"
#include "arp/report/report_grid_model.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_schema.h"

#include <QDate>
#include <QList>
#include <QRect>
#include <QWidget>

class QComboBox;
class QPrinter;
class QSettings;
class QDateEdit;
class QLabel;
class QLineEdit;
class QModelIndex;
class QPushButton;
class QSpinBox;
class QStandardItemModel;
class QTableView;

namespace arp {

namespace db {
class Database;
}

namespace report {

/*
 * 报表页：左边是配置库里的报表清单，中间是网格，右边是单元格属性。
 * 编辑模式设计报表（新建、打开、保存、另存为、删除，铺信号、铺时间轴，写公式），
 * 运行模式按日期运行并导出。
 *
 * 宿主（arp_studio、arp_client）只需 new 出来并 setDatabase。下面不弹对话框的方法供宿主和自检调用，
 * 界面上的按钮在确认后调用同样的方法。isModified、modifiedChanged、pageTitle、titleChanged
 * 与 docs/ui/studio-frame.md 第 3 节 ConfigPage 的同名接口一致，挂进组态工具时直接转接。
 */
class ReportPage : public QWidget {
    Q_OBJECT

public:
    explicit ReportPage(QWidget *parent = nullptr);
    ~ReportPage() override;

    /* 配置库连接。为空时只能在内存里编辑和运行（信号单元格显示缺数）。页面不拥有连接。 */
    void setDatabase(arp::db::Database *db);

    ReportDocument *document();
    const ReportDocument *document() const;

    /* 换成 reportType 周期的新报表（起始版面见 ReportDocument::startingLayout），不询问是否保存。 */
    void newReport(int reportType);
    bool openReport(qint64 reportId, QString *error);
    bool saveReport(QString *error);
    bool saveReportAs(const QString &name, QString *error);
    /* 删除当前报表（库里的），之后换成一张新日报。没保存过的报表只清空。 */
    bool deleteReport(QString *error);
    bool runReport(const QDate &date, QString *error);
    /* 打印当前内容（运行模式打运行结果，编辑模式打设计内容）到准备好的打印机。 */
    bool printTo(QPrinter *printer, QString *error);
    /* 按本报表准备打印机：份数、文档名、本机记住的页面设置。 */
    void preparePrinter(QPrinter *printer);
    /* 本机设置（页面设置存在这里）。为空时用缺省的 QSettings。页面不拥有它。 */
    void setSettings(QSettings *settings);

    /* 把最近一次运行的结果存进 WEBREPORT。还没运行过时返回假。 */
    bool archiveRun(qint64 *archiveId, QString *error);
    /* 导出的标题：报表名，运行后加上周期（如「电量日报 2026-01-10」）。 */
    QString exportTitle() const;

    /* 把登记按时间轴方向铺到 area（x 列、y 行）上，返回铺了几格。见 ReportSignalMapper。 */
    int mapSignals(const QRect &area, const QList<HTDAYSTORE> &registrations, int valueType);
    int fillTimeAxis(const QRect &area);

    bool refreshReportList(QString *error);
    QList<ReportSummary> reportList() const;
    /* HTDAYSTORE 的全部登记，选信号用。 */
    bool registrations(QList<HTDAYSTORE> *out, QString *error) const;

    bool isModified() const;
    QString pageTitle() const;
    bool isEditMode() const;
    ReportGridModel *gridModel();

public slots:
    void setEditMode();
    void setRunMode();

signals:
    void modifiedChanged(bool modified);
    void titleChanged();
    void reportSaved(qint64 reportId);
    void runCompleted(bool ok);

private slots:
    void onNewTriggered();
    void onSaveClicked();
    void onSaveAsClicked();
    void onDeleteClicked();
    void onRunClicked();
    void onExportCsv();
    void onExportHtml();
    void onExportPdf();
    void onPrintPreview();
    void onPrintClicked();
    void onPageSetup();
    void onPrintSettings();
    void onArchiveClicked();
    void onReportActivated(const QModelIndex &index);
    void onRefreshList();
    void onPickSignals();
    void onFillTimeAxis();
    void onPeriodTypeChanged(int index);
    void onTimeAxisChanged(int index);
    void onNameEdited();
    void onCurrentCellChanged();
    void onTypeChanged(int index);
    void onContentEdited();
    void onValueTypeChanged(int index);
    void onDecimalsChanged(int value);
    void onOffsetChanged(int value);
    void onCellEdited();

private:
    void buildToolbar();
    void buildSide();
    void buildDetail();
    void replaceDocument(const ReportDocument &document, bool modified);
    void syncHeader();
    void setModified(bool modified);
    bool confirmDiscard();
    QRect selectedArea() const;
    ReportCell *currentCell();
    void refreshModeUi();
    void refreshDetail();

    ReportDocument m_document;
    ReportGridModel m_model;
    arp::db::Database *m_db;
    QSettings *m_settings;
    QList<ReportSummary> m_reports;
    bool m_modified;
    bool m_hasRun;
    QDate m_lastRunDate;
    bool m_editMode;
    bool m_detailLock;

    QLabel *m_modeCaption;
    QPushButton *m_editModeButton;
    QPushButton *m_runModeButton;
    QTableView *m_listView;
    QStandardItemModel *m_listModel;
    QLabel *m_listHint;
    QLineEdit *m_nameEdit;
    QComboBox *m_periodCombo;
    QComboBox *m_axisCombo;
    QWidget *m_dateGroup;
    QDateEdit *m_runDate;
    QWidget *m_designGroup;
    QPushButton *m_saveButton;
    QPushButton *m_runButton;
    QLabel *m_sheetHint;
    QTableView *m_table;
    QLabel *m_emptyHint;
    QWidget *m_propertyPanel;
    QLabel *m_detailCell;
    QComboBox *m_typeCombo;
    QLineEdit *m_contentEdit;
    QLabel *m_signalLabel;
    QWidget *m_valueTypeRow;
    QComboBox *m_valueTypeCombo;
    QWidget *m_decimalsRow;
    QSpinBox *m_decimalsSpin;
    QWidget *m_offsetRow;
    QLabel *m_offsetLabel;
    QSpinBox *m_offsetSpin;
    QLabel *m_runValueLabel;
    QWidget *m_designButtons;
};

ReportPage *createReportPage(QWidget *parent, arp::db::Database *db);

} // namespace report
} // namespace arp

#endif
