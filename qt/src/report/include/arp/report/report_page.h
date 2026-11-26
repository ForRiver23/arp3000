#ifndef ARP_REPORT_REPORT_PAGE_H
#define ARP_REPORT_REPORT_PAGE_H

#include "arp/report/report_document.h"
#include "arp/report/report_grid_model.h"
#include "arp/report/report_period.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_run_engine.h"
#include "arp/report/report_schema.h"

#include <QDate>
#include <QDateTime>
#include <QList>
#include <QRect>
#include <QTime>
#include <QWidget>

#include <functional>

class QComboBox;
class QDoubleSpinBox;
class QPrinter;
class QSettings;
class QDateEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QModelIndex;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableView;
class QTextBrowser;
class QToolButton;
class QTreeWidget;
class QUndoStack;

namespace arp {

namespace db {
class Database;
}

namespace report {

/*
 * 报表页（docs/ui/rpt-window.md）：左边是按周期分组的报表清单和所选报表的存档，中间是报表，右边
 * 是单元格属性（只在设计时有）。两种状态：
 *  - 查看（运行模式，缺省）：选报表、选日期（前后翻一个周期），点「运行」看结果，打印、导出、存档，
 *    打开以前的存档（只读）；
 *  - 设计（编辑模式，要宿主放开，客户端里是维护角色）：新建、保存、另存为、删除，公式栏，铺信号、
 *    设时间轴，撤销重做，运行试算（结果只在属性栏，不改设计内容）。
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
    bool runReport(const ReportPeriod &period, QString *error);
    const RunDiagnostics &lastDiagnostics() const;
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
    int mapStatSignals(const QRect &area, const QList<HTDAYSTORE> &registrations, int statType,
                       qint64 startOffset = 0, int decimals = 1, bool hasUpLimit = false,
                       double upLimit = 100.0, bool hasLowLimit = false, double lowLimit = 0.0);
    int fillTimeAxis(const QRect &area);
    int fillTimeAxis(const QRect &area, qint64 startOffset, bool fifteenMinuteMode);
    int clearSelectionBindings(const QRect &area);
    bool mergeSelection(const QRect &area);
    bool unmergeSelection(const QRect &area);

    bool refreshReportList(QString *error);
    QList<ReportSummary> reportList() const;
    /* HTDAYSTORE 的全部登记，选信号用。 */
    bool registrations(QList<HTDAYSTORE> *out, QString *error) const;

    bool isModified() const;
    QString pageTitle() const;
    bool isEditMode() const;
    ReportGridModel *gridModel();

    /* 能不能进设计状态（客户端按登录的角色给，缺省能）。不能时「设计」按钮不可用，已在设计状态的
     * 退回查看。 */
    void setDesignAllowed(bool allowed);
    bool designAllowed() const;
    /* 运行日期；改日期不自动运行，点「运行」才运行。stepPeriod 前后翻 delta 个周期。 */
    QDate runDate() const;
    void setRunDate(const QDate &date);
    void stepPeriod(int delta);
    /* 当前报表的存档（新的在前，不带内容），打开一份在中间只读显示；运行或换报表后回到报表。 */
    QList<WEBREPORT> archives() const;
    bool openArchive(qint64 archiveId, QString *error);
    bool showingArchive() const;
    /* 设计时试算：按运行日期算一遍，结果只在属性栏显示，设计内容不变。 */
    bool trialRun(QString *error);
    QString trialText(int row, int col) const;
    /* 设计修改的撤销栈：每次修改一条，打开、新建、保存后清空。 */
    QUndoStack *undoStack() const;
    /* 报表上方的标题：报表名，运行后加周期，看存档时加「（存档）」。 */
    QString headingText() const;
    /* 运行结果下面的一行：缺数个数与运行时间。 */
    QString runSummary() const;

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
    void onQueryOptionsClicked();
    void onExportCsv();
    void onExportHtml();
    void onExportPdf();
    void onPrintPreview();
    void onPrintClicked();
    void onPageSetup();
    void onPrintSettings();
    void onArchiveClicked();
    void onReportActivated(qint64 reportId);
    void onRefreshList();
    void onPickSignals();
    void onFillTimeAxis();
    void onFillTimeAxis15Min();
    void onMergeCells();
    void onUnmergeCells();
    void onClearBindings();
    void onPeriodTypeChanged(int index);
    void onTimeAxisChanged(int index);
    void onNameEdited();
    void onCurrentCellChanged();
    void onTypeChanged(int index);
    void onContentEdited();
    void onValueTypeChanged(int index);
    void onDecimalsChanged(int value);
    void onOffsetChanged(int value);
    void onLimitsChanged();
    void onStyleToggled();
    void onCellEdited();

private:
    friend class DocumentEditCommand;

    void buildToolbar();
    void buildSide();
    void buildDetail();
    void recordEdit(const QString &text);
    void restoreDocument(const ReportDocument &document);
    void refreshArchives();
    void refreshHeading();
    void filterReports(const QString &text);
    void replaceDocument(const ReportDocument &document, bool modified);
    void syncHeader();
    void setModified(bool modified);
    bool confirmDiscard();
    QRect selectedArea() const;
    ReportCell *currentCell();
    int applyToSelection(const std::function<bool(ReportCell *)> &change);
    void refreshModeUi();
    void refreshDetail();
    void refreshFormulaBar(const ReportCell *cell, bool batch);
    void refreshTrialValue();
    void syncTableSpans();
    void fitColumns();
    ReportPeriod currentRunPeriod() const;

    ReportDocument m_document;
    ReportGridModel m_model;
    arp::db::Database *m_db;
    QSettings *m_settings;
    QList<ReportSummary> m_reports;
    bool m_modified;
    bool m_hasRun;
    QDate m_lastRunDate;
    QTime m_queryStartTime;
    int m_lastRunSpan;
    QDateTime m_ranAt;
    RunDiagnostics m_lastDiagnostics;
    bool m_editMode;
    bool m_detailLock;
    bool m_fittingColumns;

    bool m_designAllowed;
    ReportDocument m_snapshot;  // 上一次修改后的设计内容，撤销记录的「之前」
    ReportDocument m_trial;     // 试算的结果
    bool m_hasTrial;
    QList<WEBREPORT> m_archives;
    bool m_showingArchive;
    QString m_archiveTitle;
    QUndoStack *m_undo;

    QToolButton *m_viewButton;
    QToolButton *m_designButton;
    QWidget *m_viewBar;
    QWidget *m_designBar2;
    QList<QWidget *> m_runOutputs;
    QTreeWidget *m_reportTree;
    QListWidget *m_archiveList;
    QLabel *m_listHint;
    QLabel *m_heading;
    QStackedWidget *m_center;
    QTextBrowser *m_archiveView;
    QWidget *m_formulaBar;
    QLabel *m_runSummary;
    QWidget *m_detailColumn;
    QLineEdit *m_nameEdit;
    QComboBox *m_periodCombo;
    QComboBox *m_axisCombo;
    QDateEdit *m_runDate;
    QWidget *m_designGroup;
    QPushButton *m_saveButton;
    QPushButton *m_runButton;
    QPushButton *m_timeAxis15mButton;
    QLabel *m_sheetHint;
    QTableView *m_table;
    QLabel *m_emptyHint;
    QWidget *m_propertyPanel;
    QLabel *m_detailCell;
    QWidget *m_typeRow;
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
    QWidget *m_limitRow;
    QDoubleSpinBox *m_lowLimitSpin;
    QDoubleSpinBox *m_upLimitSpin;
    QWidget *m_styleRow;
    QToolButton *m_boldButton;
    QToolButton *m_alignLeftButton;
    QToolButton *m_alignCenterButton;
    QToolButton *m_alignRightButton;
    QWidget *m_runValueRow;
    QLabel *m_runValueLabel;
};

ReportPage *createReportPage(QWidget *parent, arp::db::Database *db);

} // namespace report
} // namespace arp

#endif
