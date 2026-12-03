#ifndef ARP_REPORT_REPORT_PAGE_H
#define ARP_REPORT_REPORT_PAGE_H

#include "arp/report/export.h"
#include "arp/report/report_document.h"
#include "arp/report/report_grid_model.h"
#include "arp/report/report_period.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_run_engine.h"
#include "arp/report/report_schema.h"
#include "arp/report/report_source_panel.h"

#include <QDate>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QRect>
#include <QTime>
#include <QWidget>

#include <functional>
#include <memory>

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
class QStandardItemModel;
class QTableView;
class QTextBrowser;
class QToolButton;
class QTreeWidget;
class QUndoStack;

namespace arp {

namespace hisstore {
class QueryWorker;
}
namespace db {
class Database;
}

namespace report {

/*
 * 报表页（docs/ui/rpt-window.md）。运行态和编辑态分开，建页时定、之后不变，同原报表工具分
 * run-view、run-edit 两种启动：
 *  - Viewer（运行态，arp_client 的报表窗口）：左边是按周期分组的报表清单和所选报表的存档，中间是
 *    只读的报表。选报表、选日期（前后翻一个周期），点「运行」看结果，打印、导出、存档，打开以前的
 *    存档。每次运行前从库里重读报表定义，组态工具里存的修改下一次运行就生效；改不了报表。
 *  - Designer（编辑态，组态工具的「报表组态」）：一页一张报表或一个模板，网格占满整页，上面是公式栏
 *    和一条紧凑的「格式与统计」条（类型、统计或取值、小数位、偏移、合格率限值、加粗与对齐），没有
 *    右侧属性栏（用户 2026-11-30「组态内的属性窗口貌似冗余无必要」）。保存、另存为、另存为模板，
 *    信号关联、时间关联、清除关联，合并、拆分，报表设置，撤销重做；列头右键改整列统计类型与小数位、
 *    清除整列关联、插入删除列。运行试算的结果与缺数原因写在底部状态条和单元格悬停提示里，不改设计
 *    内容。从组态工具「报表组态 → 数据」页签把时间项、信号点、设备拖到列头或该列的格上就关联整列
 *    （dropPayload，用户 2026-11-30「报表组态改为列拖动关联时间与信号点」）。新建、删除在导航里。
 *
 * 宿主只需 new 出来并 setDatabase。下面不弹对话框的方法供宿主和自检调用，界面上的按钮在确认后
 * 调用同样的方法。isModified、modifiedChanged、pageTitle、titleChanged、undoStack 与
 * docs/ui/studio-frame.md 第 3 节 ConfigPage 的同名接口一致，挂进组态工具时直接转接。
 */
class ARP_REPORT_EXPORT ReportPage : public QWidget {
    Q_OBJECT

public:
    enum class Role { Viewer, Designer };

    explicit ReportPage(Role role, QWidget *parent = nullptr);
    ~ReportPage() override;

    Role role() const;

    /* 配置库连接。为空时只能在内存里编辑和运行（信号单元格显示缺数）。页面不拥有连接。 */
    void setDatabase(arp::db::Database *db);

    ReportDocument *document();
    const ReportDocument *document() const;

    /* 编辑态：换成一张还没存的新报表（宿主按模板生成，见 ReportTemplateStore::createReport），
     * 不询问是否保存。 */
    void newReport(const ReportDocument &document);
    bool openReport(qint64 reportId, QString *error);
    /* 编辑态：改一个模板。templateId 为 0 时打开 reportType 的内置模板，保存时存成库里的新模板。 */
    bool openTemplate(qint64 templateId, int reportType, QString *error);
    bool isTemplate() const;
    /* 正在改的模板的编号（REPORTMODEL.REPORTID），内置的或不是模板时为 0。 */
    qint64 templateId() const;
    /* 存报表；改的是模板时存模板（ReportTemplateStore）。 */
    bool saveReport(QString *error);
    /* 另存为新报表（模板时另存为新模板），成功后页面就是新的那份。 */
    bool saveReportAs(const QString &name, QString *error);
    /* 编辑态：把当前报表另存为模板（不带信号关联，见 ReportTemplateStore::templateOf），页面还是
     * 这张报表。 */
    bool saveAsTemplate(const QString &name, qint64 *templateId, QString *error);
    bool runReport(const QDate &date, QString *error);
    bool runReport(const ReportPeriod &period, QString *error);
    const RunDiagnostics &lastDiagnostics() const;
    /* 打印当前内容（运行态打运行结果，编辑态打设计内容）到准备好的打印机。 */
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
    /* 把 (row, col) 设为查询时段格并打开 ISQUERYSHOW，运行时写查询的起止时间；已经是它时关掉。 */
    bool toggleQueryRangeCell(int row, int col);
    int clearSelectionBindings(const QRect &area);
    bool mergeSelection(const QRect &area);
    bool unmergeSelection(const QRect &area);

    /*
     * Excel 式的行列和剪贴板（同原报表工具的 F1J 表格），编辑态才做，每次记一条撤销：
     * 插入 count 行（列）到 index 前、删掉从 index 起的 count 行（列），公式引用跟着改；
     * 复制、剪切一块到剪贴板（本程序里带信号和时间关联，别的程序拿到的是按 Tab 分隔的字），
     * 粘贴到 (row, col) 起（本程序复制的整块贴，别的程序的字按 Tab、换行分到格子里）。
     */
    bool insertLines(bool rows, int index, int count);
    bool removeLines(bool rows, int index, int count);
    bool copyCells(const QRect &area);
    bool cutCells(const QRect &area);
    bool pasteCells(int row, int col);

    bool refreshReportList(QString *error);
    QList<ReportSummary> reportList() const;
    /* HTDAYSTORE 的全部登记，选信号用。 */
    bool registrations(QList<HTDAYSTORE> *out, QString *error) const;

    bool isModified() const;
    /* 页签上的名字：报表名，模板加「（模板）」。同 ConfigPage，不带修改记号，由外框加。 */
    QString pageTitle() const;
    ReportGridModel *gridModel();

    /* 编辑态：组态工具里登录的不是维护角色时只读（同原工具的编辑程序要登录才能改）。 */
    void setEditable(bool editable);
    bool isEditable() const;
    /* 编辑态挂进组态工具时，保存、撤销、重做由外框的菜单和工具条做，页里这几个按钮和快捷键不要
     * （同一个快捷键两处都有时 Qt 哪个都不触发）。 */
    void setFrameCommands(bool frame);
    /* 编辑态网格上方的「格式与统计」条；运行态为空。 */
    QWidget *cellBar() const;

    /*
     * 列拖放（用户 2026-11-30「报表组态改为列拖动关联时间与信号点」），时间轴纵向的报表：
     *  - 时间项：把 col 列从数据首行起填满整周期的时间格（已有时间轴时从它的首行起，表头空时写
     *    「时间」）；「查询时段」把 (row, col) 设成查询时段格（row 为 -1 即拖到列头时用第 1 行）。
     *  - 信号点：从 col 列起每个信号一列向右铺开（不够时加列），行范围取现有时间轴（没有时按周期从
     *    数据首行起），统计类别缺省按周期和遥测、遥脉自动；数据首行上两行写信号名、上一行写单位
     *    （RTANALOG、RTPOWER 的 SIGUNITNAMEID → STDVALUNIT，没有单位时空着；只有一行时写「名（单位）」）。
     *    模板、只读态不接信号。
     * 整次拖放（含表头、单位、整列关联）记一条撤销。不接时返回假，message 写原因；接了写做了什么。
     */
    bool dropPayload(const ReportDropPayload &payload, int col, int row, QString *message);
    bool canDropPayload(const ReportDropPayload &payload, QString *why) const;
    /* 拖信号到 col 列时会占的列数（不够时要加的列也算），给拖动时的整列高亮用。 */
    int dropColumnSpan(const ReportDropPayload &payload) const;
    /* 现有的时间轴：最长的一段连续时间格所在的列、首行、行数、第一格的时段和是不是 15 分钟。
     * 没有时间格时返回假。 */
    bool timeAxis(int *column, int *first, int *count, int *startOffset, bool *quarter) const;
    /* 列头右键（每次一条撤销）：整列信号格改统计类型（只改适用这类信号的格）、改小数位，清除整列的
     * 信号与时间关联（文字表头留着）。返回改了几格。 */
    int setColumnStatType(int col, int statType);
    int setColumnDecimals(int col, int decimals);
    int clearColumnBindings(int col);
    /* 运行日期；改日期不自动运行，点「运行」才运行。stepPeriod 前后翻 delta 个周期。 */
    QDate runDate() const;
    void setRunDate(const QDate &date);
    void stepPeriod(int delta);
    /* 当前报表的存档（新的在前，不带内容），打开一份在中间只读显示；运行或换报表后回到报表。 */
    QList<WEBREPORT> archives() const;
    bool openArchive(qint64 archiveId, QString *error);
    bool showingArchive() const;
    /* 编辑态试算：按运行日期算一遍，结果写在底部状态条和单元格的悬停提示里，设计内容不变。 */
    bool trialRun(QString *error);
    QString trialText(int row, int col) const;
    /* 设计修改的撤销栈：每次修改一条，打开、新建、保存后清空。 */
    QUndoStack *undoStack() const;
    /*
     * 后台运行当前周期（运行态的「运行」、F5）：在 hisstore 的查询线程里按这条连接的配置另开连接
     * 运行，窗口不卡（年报读一年的分钟数据要一两秒）；跑完换上结果，发 runCompleted。期间再运行
     * 以新的为准，换报表时作废。没有接库时就地运行（只给提示）。
     */
    void startRun();
    bool isRunning() const;
    /* 报表上方的标题：报表名，运行后加周期，看存档时加「（存档）」。 */
    QString headingText() const;
    /* 运行结果下面的一行：缺数个数与运行时间；编辑态是试算结论、拖放的结果。 */
    QString runSummary() const;
    /* 编辑态单元格的悬停提示（设计说明，试算过时加上试算结果与缺数原因），自检用。 */
    QString cellToolTip(int row, int col) const;

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

signals:
    void modifiedChanged(bool modified);
    void titleChanged();
    void reportSaved(qint64 reportId);
    /* 存了模板（保存、另存为、另存为模板）。 */
    void templateSaved(qint64 templateId);
    void runCompleted(bool ok);

private slots:
    void onSaveClicked();
    void onSaveAsClicked();
    void onSaveAsTemplateClicked();
    void onReportSettingsClicked();
    void onRunClicked();
    void onQueryOptionsClicked();
    void onExportCsv();
    void onExportHtml();
    void onExportPdf();
    void onPrintPreview();
    void onPrintClicked();
    void onPageSetup();
    void onArchiveClicked();
    void onReportActivated(qint64 reportId);
    void onRefreshList();
    void onPickSignals();
    void onTimeAssociation();
    void onQueryRangeCell();
    void onTableMenu(const QPoint &pos);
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
    void buildViewerBar(QWidget *top);
    void buildDesignerBars(QWidget *top);
    void buildSide();
    void buildCellBar(QWidget *parent);
    void showColumnMenu(const QPoint &pos);
    /* 拖动经过 viewPos（网格或列头的视口坐标）：落在哪一列、哪一行（列头上为 -1）。 */
    bool dropTarget(QObject *watched, const QPoint &viewPos, int *col, int *row) const;
    void showDropHighlight(int col, int span);
    void hideDropHighlight();
    /* 信号的单位（STDVALUNIT.VALUNITNAME），按 HTDAYSTORE.ID。没接库或查不到时空着。 */
    QHash<qint64, QString> signalUnits(const QList<HTDAYSTORE> &list) const;
    void setDesignStatus(const QString &text, bool alarm);
    void recordEdit(const QString &text);
    void restoreDocument(const ReportDocument &document);
    void refreshArchives();
    void refreshHeading();
    void filterReports(const QString &text);
    void replaceDocument(const ReportDocument &document, bool modified);
    void syncHeader();
    void setModified(bool modified);
    void announceSaved();
    QRect selectedArea() const;
    ReportCell *currentCell();
    int applyToSelection(const std::function<bool(ReportCell *)> &change);
    void refreshUi();
    void refreshDetail();
    void refreshFormulaBar(const ReportCell *cell, bool batch);
    void syncTableSpans();
    void fitColumns();
    void fitRows();
    bool showArchiveGrid(const QString &html);
    ReportPeriod currentRunPeriod() const;
    struct PendingRun;
    void cancelRun();
    void onRunFinished(quint64 ticket, bool ok, const QString &error);
    void finishRun(const ReportPeriod &period, const RunDiagnostics &diagnostics, bool ok);

    const Role m_role;
    const bool m_design; // m_role 是 Designer
    ReportDocument m_document;
    ReportGridModel m_model;
    arp::db::Database *m_db;
    QSettings *m_settings;
    QList<ReportSummary> m_reports;
    bool m_modified;
    bool m_hasRun;
    QDate m_lastRunDate;
    QTime m_queryStartTime;
    int m_runSpan; // 运行态的时间区段（REPORTINFOU.OFFSETTIME），运行后记进库
    QDateTime m_ranAt;
    RunDiagnostics m_lastDiagnostics;
    bool m_detailLock;
    bool m_fittingColumns;
    bool m_editable;
    bool m_isTemplate;
    qint64 m_templateId;
    ReportDocument m_snapshot;  // 上一次修改后的设计内容，撤销记录的「之前」
    ReportDocument m_trial;     // 试算的结果
    bool m_hasTrial;
    QList<WEBREPORT> m_archives;
    bool m_showingArchive;
    QString m_archiveTitle;
    QString m_archiveNote;
    QUndoStack *m_undo;
    hisstore::QueryWorker *m_runWorker;
    quint64 m_runTicket;
    std::shared_ptr<PendingRun> m_pendingRun;

    QList<QWidget *> m_runOutputs;
    QList<QWidget *> m_editors;      // 编辑态只读时不能用的按钮和输入框
    QList<QWidget *> m_frameButtons; // 外框有同样命令时藏起来的保存、撤销、重做
    QList<QAction *> m_frameActions;
    QTreeWidget *m_reportTree;
    QListWidget *m_archiveList;
    QLabel *m_listHint;
    QLabel *m_heading;
    QStackedWidget *m_center;
    QTextBrowser *m_archiveView;
    QTableView *m_archiveTable;
    QStandardItemModel *m_archiveModel;
    QWidget *m_formulaBar;
    QLabel *m_runSummary;
    QLineEdit *m_nameEdit;
    QComboBox *m_periodCombo;
    QComboBox *m_axisCombo;
    QDateEdit *m_runDate;
    QPushButton *m_saveButton;
    QPushButton *m_saveAsTemplateButton;
    QPushButton *m_pickButton;
    QLabel *m_sheetHint;
    QTableView *m_table;
    QWidget *m_cellBar;
    QWidget *m_dropHighlight;
    // 编辑态底部状态条的字（试算结论、拖放结果）；拖动时临时换成落点说明，离开后换回来。
    QString m_designStatus;
    bool m_designStatusAlarm;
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
};

ARP_REPORT_EXPORT ReportPage *createReportPage(ReportPage::Role role, QWidget *parent, arp::db::Database *db);

} // namespace report
} // namespace arp

#endif
