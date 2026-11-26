#include "arp/report/report_page.h"

#include "arp/report/report_archive.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_exporter.h"
#include "arp/report/report_history_reader.h"
#include "arp/report/report_period.h"
#include "arp/report/report_printer.h"
#include "arp/report/report_run_engine.h"
#include "arp/report/report_signal_mapper.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include "signal_picker_dialog.h"

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPageSetupDialog>
#include <QPrintDialog>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSizePolicy>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStringList>
#include <QTableView>
#include <QTextBrowser>
#include <QTimeEdit>
#include <QToolButton>
#include <QTreeWidget>
#include <QUndoCommand>
#include <QUndoStack>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

// 用户还没答复的取值（docs/ui/rpt-window.md 第 7 节），集中在这里，答复后只改这里：
// 换了运行日期不自动运行，点「运行」才运行。
const bool kRunWhenDateChanges = false;

const int kReportIdRole = Qt::UserRole + 1;
const int kSummaryReasons = 30;

// 公式栏没选中格子或选中文字、公式格时的提示；上下文与 ReportPage 的 tr() 一致，翻译时归在一处。
QString contentHint()
{
    return QCoreApplication::translate("arp::report::ReportPage",
                                       "选中单元格后在这里输入文字，以 = 开头写公式，回车写入");
}

void showNotice(QWidget *parent, QMessageBox::Icon icon, const QString &title, const QString &text)
{
    QMessageBox box(parent);
    box.setIcon(icon);
    box.setWindowTitle(title);
    box.setText(text);
    box.setStandardButtons(QMessageBox::Ok);
    box.setButtonText(QMessageBox::Ok, QObject::tr("确定"));
    box.exec();
}

QString askSavePath(QWidget *parent, const QString &title, const QString &filter)
{
    QFileDialog dialog(parent, title);
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.setNameFilter(filter);
    dialog.setLabelText(QFileDialog::Accept, QObject::tr("保存"));
    dialog.setLabelText(QFileDialog::Reject, QObject::tr("取消"));
    dialog.setLabelText(QFileDialog::FileName, QObject::tr("文件名："));
    dialog.setLabelText(QFileDialog::LookIn, QObject::tr("查找位置："));
    dialog.setLabelText(QFileDialog::FileType, QObject::tr("文件类型："));
    if (dialog.exec() != QDialog::Accepted) {
        return QString();
    }
    const QStringList files = dialog.selectedFiles();
    return files.isEmpty() ? QString() : files.first();
}

QScrollArea *makeColumn(QWidget *body, const QString &objectName)
{
    QScrollArea *scroll = new QScrollArea;
    scroll->setObjectName(objectName);
    scroll->setWidget(body);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    return scroll;
}

/* 一行「标签 + 控件」，放在属性栏里。 */
QWidget *labeledRow(const QString &text, QWidget *field, QLabel **labelOut = nullptr)
{
    QWidget *row = new QWidget;
    QHBoxLayout *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(ui::Metrics::gap());
    QLabel *label = new QLabel(text, row);
    layout->addWidget(label);
    layout->addWidget(field, 1);
    if (labelOut != nullptr) {
        *labelOut = label;
    }
    return row;
}

QToolButton *toolButton(const QString &text, ui::IconKind icon, QWidget *parent, const char *name)
{
    QToolButton *button = new QToolButton(parent);
    button->setObjectName(QLatin1String(name));
    button->setText(text);
    button->setIcon(ui::Icons::icon(icon));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    return button;
}

QHBoxLayout *row(QWidget *owner)
{
    QHBoxLayout *layout = new QHBoxLayout(owner);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(ui::Metrics::gap());
    return layout;
}

/* 图例里的一块色样和文字。 */
QWidget *legendItem(const QColor &color, const QString &text, QWidget *parent)
{
    QWidget *item = new QWidget(parent);
    QHBoxLayout *layout = row(item);
    QLabel *swatch = new QLabel(item);
    const int side = item->fontMetrics().height();
    swatch->setFixedSize(side, side);
    swatch->setAutoFillBackground(true);
    QPalette palette = swatch->palette();
    palette.setColor(QPalette::Window, color);
    swatch->setPalette(palette);
    swatch->setFrameShape(QFrame::StyledPanel);
    layout->addWidget(swatch);
    layout->addWidget(new QLabel(text, item), 1);
    return item;
}

} // namespace

/* 一次设计修改：整份设计内容的前后两份（文档按值保存，开销小）。 */
class DocumentEditCommand : public QUndoCommand {
public:
    DocumentEditCommand(ReportPage *page, const QString &text, const ReportDocument &before,
                        const ReportDocument &after)
        : QUndoCommand(text), m_page(page), m_before(before), m_after(after), m_first(true)
    {
    }

    void undo() override { m_page->restoreDocument(m_before); }

    void redo() override
    {
        // 第一次 redo 是入栈时，修改已经做过了。
        if (m_first) {
            m_first = false;
            return;
        }
        m_page->restoreDocument(m_after);
    }

private:
    ReportPage *m_page;
    ReportDocument m_before;
    ReportDocument m_after;
    bool m_first;
};

ReportPage::ReportPage(QWidget *parent)
    : QWidget(parent)
    , m_db(nullptr)
    , m_settings(nullptr)
    , m_modified(false)
    , m_hasRun(false)
    , m_queryStartTime(0, 0)
    , m_lastRunSpan(0)
    , m_editMode(false)
    , m_detailLock(false)
    , m_fittingColumns(false)
    , m_designAllowed(true)
    , m_hasTrial(false)
    , m_showingArchive(false)
    , m_undo(new QUndoStack(this))
{
    setObjectName(QStringLiteral("ReportPage"));
    m_document = ReportDocument::startingLayout(kReportTypeDaily, tr("新建日报"));
    m_snapshot = m_document;
    m_model.setDocument(&m_document);
    m_model.setMode(ReportGridModel::RunMode);

    QVBoxLayout *layout = new QVBoxLayout(this);
    const int gap = ui::Metrics::gap();
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap + gap / 2);
    buildToolbar();
    QFrame *topDivider = new QFrame(this);
    topDivider->setFrameShape(QFrame::HLine);
    topDivider->setFrameShadow(QFrame::Plain);
    QPalette divPalette = topDivider->palette();
    divPalette.setColor(QPalette::WindowText, divPalette.color(QPalette::Mid));
    topDivider->setPalette(divPalette);
    layout->addWidget(topDivider);
    buildSide();
    buildDetail();
    syncHeader();
    refreshModeUi();
}

ReportPage::~ReportPage()
{
}

void ReportPage::buildToolbar()
{
    QVBoxLayout *root = static_cast<QVBoxLayout *>(layout());
    QWidget *top = new QWidget(this);
    top->setObjectName(QStringLiteral("ReportToolbar"));
    QHBoxLayout *bar = row(top);

    // 窗口窄时把左边的报表清单收起来，表格占满。
    QToolButton *sideToggle = new QToolButton(top);
    sideToggle->setObjectName(QStringLiteral("report.sideToggle"));
    sideToggle->setIcon(ui::Icons::icon(ui::IconKind::Folder));
    sideToggle->setCheckable(true);
    sideToggle->setChecked(true);
    sideToggle->setToolTip(tr("显示或收起报表清单"));
    bar->addWidget(sideToggle);
    connect(sideToggle, &QToolButton::toggled, this, [this](bool shown) {
        QWidget *side = findChild<QWidget *>(QStringLiteral("ReportSide"));
        if (side != nullptr) {
            side->setVisible(shown);
        }
    });

    // 查看：前后翻一个周期、日期、今天、运行；打印、导出、存档。
    m_viewBar = new QWidget(top);
    QHBoxLayout *view = row(m_viewBar);
    QToolButton *previous = new QToolButton(m_viewBar);
    previous->setObjectName(QStringLiteral("report.previous"));
    previous->setArrowType(Qt::LeftArrow);
    previous->setToolTip(tr("上一个周期"));
    m_runDate = new QDateEdit(QDate::currentDate(), m_viewBar);
    m_runDate->setObjectName(QStringLiteral("report.date"));
    m_runDate->setCalendarPopup(true);
    QToolButton *next = new QToolButton(m_viewBar);
    next->setObjectName(QStringLiteral("report.next"));
    next->setArrowType(Qt::RightArrow);
    next->setToolTip(tr("下一个周期"));
    QPushButton *today = new QPushButton(tr("今天"), m_viewBar);
    QToolButton *queryOptions = new QToolButton(m_viewBar);
    queryOptions->setObjectName(QStringLiteral("report.queryOptions"));
    queryOptions->setText(tr("选项…"));
    queryOptions->setToolTip(tr("设置查询起始时间、跨度、整点分钟偏移与极值统计口径"));
    m_runButton = new ui::CommandButton(tr("运行"), ui::CommandRole::Primary, m_viewBar);
    m_runButton->setObjectName(QStringLiteral("report.run"));
    QToolButton *printButton = toolButton(tr("打印"), ui::IconKind::Print, m_viewBar, "report.print");
    printButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *printMenu = new QMenu(printButton);
    printMenu->addAction(tr("打印预览…"), this, SLOT(onPrintPreview()));
    printMenu->addAction(tr("打印…"), this, SLOT(onPrintClicked()));
    printMenu->addAction(tr("页面设置…"), this, SLOT(onPageSetup()));
    printMenu->addSeparator();
    printMenu->addAction(tr("份数与自动打印…"), this, SLOT(onPrintSettings()));
    printButton->setMenu(printMenu);
    QToolButton *exportButton = toolButton(tr("导出"), ui::IconKind::Export, m_viewBar, "ReportExport");
    exportButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *exportMenu = new QMenu(exportButton);
    exportMenu->addAction(tr("CSV…"), this, SLOT(onExportCsv()));
    exportMenu->addAction(tr("HTML…"), this, SLOT(onExportHtml()));
    exportMenu->addAction(tr("PDF…"), this, SLOT(onExportPdf()));
    exportButton->setMenu(exportMenu);
    QToolButton *archiveButton = toolButton(tr("存档"), ui::IconKind::Save, m_viewBar, "report.archive");
    archiveButton->setToolTip(tr("把这次运行的结果存档，以后可以在左边的存档里打开"));
    view->addWidget(previous);
    view->addWidget(m_runDate);
    view->addWidget(next);
    view->addWidget(today);
    view->addWidget(queryOptions);
    view->addWidget(m_runButton);
    view->addSpacing(ui::Metrics::gap() * 3);
    view->addWidget(printButton);
    view->addWidget(exportButton);
    view->addWidget(archiveButton);
    m_runOutputs << printButton << exportButton << archiveButton;

    // 设计：新建、保存、另存为、删除，名称、周期、时间轴。
    m_designGroup = new QWidget(top);
    QHBoxLayout *design = row(m_designGroup);
    QToolButton *newButton = toolButton(tr("新建"), ui::IconKind::New, m_designGroup, "report.new");
    newButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *newMenu = new QMenu(newButton);
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    for (int i = 0; i < 3; ++i) {
        QAction *action = newMenu->addAction(reportTypeTitle(types[i]), this, SLOT(onNewTriggered()));
        action->setData(types[i]);
    }
    newButton->setMenu(newMenu);
    m_saveButton = new ui::CommandButton(tr("保存"), ui::CommandRole::Primary, m_designGroup);
    m_saveButton->setObjectName(QStringLiteral("report.save"));
    QToolButton *saveAsButton = toolButton(tr("另存为"), ui::IconKind::Save, m_designGroup, "report.saveAs");
    QToolButton *deleteButton = toolButton(tr("删除"), ui::IconKind::Delete, m_designGroup, "report.delete");
    m_nameEdit = new QLineEdit(m_designGroup);
    m_nameEdit->setObjectName(QStringLiteral("report.name"));
    m_nameEdit->setPlaceholderText(tr("报表名称"));
    m_periodCombo = new QComboBox(m_designGroup);
    for (int i = 0; i < 3; ++i) {
        m_periodCombo->addItem(reportTypeTitle(types[i]), types[i]);
    }
    m_periodCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_axisCombo = new QComboBox(m_designGroup);
    m_axisCombo->addItem(tr("横向"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("纵向"), kTimeAxisVertical);
    m_axisCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    design->addWidget(newButton);
    design->addWidget(m_saveButton);
    design->addWidget(saveAsButton);
    design->addWidget(deleteButton);
    design->addSpacing(ui::Metrics::gap() * 3);
    design->addWidget(new QLabel(tr("名称"), m_designGroup));
    design->addWidget(m_nameEdit, 1);
    design->addWidget(new QLabel(tr("周期"), m_designGroup));
    design->addWidget(m_periodCombo);
    design->addWidget(new QLabel(tr("时间轴"), m_designGroup));
    design->addWidget(m_axisCombo);

    // 右端：查看、设计两态切换和刷新清单。
    m_viewButton = new QToolButton(top);
    m_viewButton->setObjectName(QStringLiteral("report.view"));
    m_viewButton->setText(tr("查看"));
    m_viewButton->setCheckable(true);
    m_designButton = new QToolButton(top);
    m_designButton->setObjectName(QStringLiteral("report.design"));
    m_designButton->setText(tr("设计"));
    m_designButton->setCheckable(true);
    QButtonGroup *modes = new QButtonGroup(this);
    modes->setExclusive(true);
    modes->addButton(m_viewButton);
    modes->addButton(m_designButton);
    QToolButton *reload = new QToolButton(top);
    reload->setObjectName(QStringLiteral("report.reload"));
    reload->setIcon(ui::Icons::icon(ui::IconKind::Reload));
    reload->setToolTip(tr("刷新清单"));
    bar->addWidget(m_viewBar);
    bar->addWidget(m_designGroup, 1);
    bar->addStretch(0);
    bar->addWidget(m_viewButton);
    bar->addWidget(m_designButton);
    bar->addWidget(reload);
    root->addWidget(top);

    // 设计的第二行：撤销、重做，铺信号、设时间轴，运行试算。
    m_designBar2 = new QWidget(this);
    QHBoxLayout *second = row(m_designBar2);
    QAction *undo = m_undo->createUndoAction(this, tr("撤销"));
    QAction *redo = m_undo->createRedoAction(this, tr("重做"));
    undo->setIcon(ui::Icons::icon(ui::IconKind::Undo));
    redo->setIcon(ui::Icons::icon(ui::IconKind::Redo));
    undo->setShortcut(QKeySequence::Undo);
    undo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    redo->setShortcut(QKeySequence::Redo);
    redo->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    QShortcut *saveShortcut = new QShortcut(QKeySequence::Save, this);
    saveShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(saveShortcut, &QShortcut::activated, this, [this]() {
        if (m_editMode && m_saveButton != nullptr && m_saveButton->isEnabled()) {
            m_saveButton->click();
        }
    });
    QToolButton *undoButton = new QToolButton(m_designBar2);
    undoButton->setObjectName(QStringLiteral("report.undo"));
    undoButton->setDefaultAction(undo);
    undoButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QToolButton *redoButton = new QToolButton(m_designBar2);
    redoButton->setObjectName(QStringLiteral("report.redo"));
    redoButton->setDefaultAction(redo);
    redoButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QPushButton *pickButton = new QPushButton(tr("铺信号…"), m_designBar2);
    pickButton->setObjectName(QStringLiteral("report.pickSignals"));
    pickButton->setToolTip(tr("先在表格里选一块区域"));
    QPushButton *timeButton = new QPushButton(tr("设为时间轴"), m_designBar2);
    timeButton->setObjectName(QStringLiteral("report.timeAxis"));
    timeButton->setToolTip(tr("把选区的第一列（纵向）或第一行（横向）设成时段"));
    m_timeAxis15mButton = new QPushButton(tr("15分钟轴"), m_designBar2);
    m_timeAxis15mButton->setObjectName(QStringLiteral("report.timeAxis15m"));
    m_timeAxis15mButton->setToolTip(tr("仅日报可用：按 15 分钟步长设置时间轴（OFFSETTIME >= 100）"));
    QPushButton *mergeButton = new QPushButton(tr("合并"), m_designBar2);
    mergeButton->setObjectName(QStringLiteral("report.merge"));
    QPushButton *unmergeButton = new QPushButton(tr("拆分"), m_designBar2);
    unmergeButton->setObjectName(QStringLiteral("report.unmerge"));
    QPushButton *clearButton = new QPushButton(tr("清空"), m_designBar2);
    clearButton->setObjectName(QStringLiteral("report.clearCells"));
    clearButton->setToolTip(tr("清空选区内的信号绑定、时间单元格、公式与文字"));
    QPushButton *trialButton = new QPushButton(tr("运行试算"), m_designBar2);
    trialButton->setObjectName(QStringLiteral("report.trial"));
    trialButton->setToolTip(tr("按运行日期算一遍，结果显示在右边的属性里"));
    second->addWidget(undoButton);
    second->addWidget(redoButton);
    second->addSpacing(ui::Metrics::gap() * 2);
    second->addWidget(pickButton);
    second->addWidget(timeButton);
    second->addWidget(m_timeAxis15mButton);
    second->addSpacing(ui::Metrics::gap() * 2);
    second->addWidget(mergeButton);
    second->addWidget(unmergeButton);
    second->addWidget(clearButton);
    second->addSpacing(ui::Metrics::gap() * 2);
    second->addWidget(trialButton);
    second->addStretch(1);
    root->addWidget(m_designBar2);

    connect(previous, &QToolButton::clicked, this, [this]() { stepPeriod(-1); });
    connect(next, &QToolButton::clicked, this, [this]() { stepPeriod(1); });
    connect(today, &QPushButton::clicked, this, [this]() { setRunDate(QDate::currentDate()); });
    connect(queryOptions, &QToolButton::clicked, this, &ReportPage::onQueryOptionsClicked);
    connect(m_runDate, &QDateEdit::dateChanged, this, [this]() {
        if (kRunWhenDateChanges && !m_editMode) {
            onRunClicked();
        }
    });
    connect(archiveButton, &QToolButton::clicked, this, &ReportPage::onArchiveClicked);
    connect(m_viewButton, &QToolButton::clicked, this, &ReportPage::setRunMode);
    connect(m_designButton, &QToolButton::clicked, this, &ReportPage::setEditMode);
    connect(reload, &QToolButton::clicked, this, &ReportPage::onRefreshList);
    connect(m_nameEdit, SIGNAL(editingFinished()), this, SLOT(onNameEdited()));
    connect(m_periodCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPeriodTypeChanged(int)));
    connect(m_axisCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTimeAxisChanged(int)));
    connect(m_runButton, SIGNAL(clicked()), this, SLOT(onRunClicked()));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(saveAsButton, SIGNAL(clicked()), this, SLOT(onSaveAsClicked()));
    connect(deleteButton, SIGNAL(clicked()), this, SLOT(onDeleteClicked()));
    connect(pickButton, SIGNAL(clicked()), this, SLOT(onPickSignals()));
    connect(timeButton, SIGNAL(clicked()), this, SLOT(onFillTimeAxis()));
    connect(m_timeAxis15mButton, SIGNAL(clicked()), this, SLOT(onFillTimeAxis15Min()));
    connect(mergeButton, SIGNAL(clicked()), this, SLOT(onMergeCells()));
    connect(unmergeButton, SIGNAL(clicked()), this, SLOT(onUnmergeCells()));
    connect(clearButton, SIGNAL(clicked()), this, SLOT(onClearBindings()));
    connect(trialButton, &QPushButton::clicked, this, [this]() {
        QString error;
        if (!trialRun(&error) && !error.isEmpty()) {
            showNotice(this, QMessageBox::Warning, tr("运行试算"), error);
        }
    });
}

void ReportPage::buildSide()
{
    const int gap = ui::Metrics::gap();
    QWidget *sideBody = new QWidget(this);
    sideBody->setObjectName(QStringLiteral("ReportSideBody"));
    QVBoxLayout *sideLayout = new QVBoxLayout(sideBody);
    sideLayout->setContentsMargins(0, 0, gap, 0);
    sideLayout->setSpacing(gap);
    QLineEdit *search = new QLineEdit(sideBody);
    search->setObjectName(QStringLiteral("report.search"));
    search->setPlaceholderText(tr("搜索报表"));
    search->setClearButtonEnabled(true);
    sideLayout->addWidget(search);
    m_listHint = new QLabel(tr("没有连接配置库。"), sideBody);
    ui::TextRoles::apply(m_listHint, ui::TextRole::Hint);
    m_listHint->setWordWrap(true);
    sideLayout->addWidget(m_listHint);
    m_reportTree = new QTreeWidget(sideBody);
    m_reportTree->setObjectName(QStringLiteral("ReportNav"));
    m_reportTree->setHeaderHidden(true);
    m_reportTree->setRootIsDecorated(true);
    sideLayout->addWidget(m_reportTree, 3);
    sideLayout->addSpacing(gap);
    QLabel *archiveTitle = new QLabel(tr("存档"), sideBody);
    ui::TextRoles::apply(archiveTitle, ui::TextRole::Title);
    sideLayout->addWidget(archiveTitle);
    m_archiveList = new QListWidget(sideBody);
    m_archiveList->setObjectName(QStringLiteral("report.archives"));
    sideLayout->addWidget(m_archiveList, 2);

    QWidget *center = new QWidget(this);
    QVBoxLayout *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(gap);
    m_heading = new QLabel(center);
    m_heading->setObjectName(QStringLiteral("report.heading"));
    m_heading->setAlignment(Qt::AlignCenter);
    QFont headingFont = m_heading->font();
    headingFont.setBold(true);
    headingFont.setPointSizeF(headingFont.pointSizeF() * 1.25);
    m_heading->setFont(headingFont);
    centerLayout->addWidget(m_heading);
    m_formulaBar = new QWidget(center);
    QHBoxLayout *formula = row(m_formulaBar);
    QLabel *fx = new QLabel(tr("fx"), m_formulaBar);
    ui::TextRoles::apply(fx, ui::TextRole::Title);
    m_contentEdit = new QLineEdit(m_formulaBar);
    m_contentEdit->setObjectName(QStringLiteral("report.formula"));
    m_contentEdit->setPlaceholderText(contentHint());
    formula->addWidget(fx);
    formula->addWidget(m_contentEdit, 1);
    centerLayout->addWidget(m_formulaBar);
    m_sheetHint = new QLabel(tr("空表。输入文字，以 = 开头写公式；选一块区域后铺信号或设为时间轴。"), center);
    ui::TextRoles::apply(m_sheetHint, ui::TextRole::Hint);
    m_sheetHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    centerLayout->addWidget(m_sheetHint);
    m_center = new QStackedWidget(center);
    m_table = new QTableView(m_center);
    m_table->setObjectName(QStringLiteral("ReportTable"));
    m_table->setModel(&m_model);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    // 行高 1.6 倍字高，与告警窗一致。
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() * 8 / 5);
    m_archiveView = new QTextBrowser(m_center);
    m_archiveView->setObjectName(QStringLiteral("report.archiveView"));
    m_center->addWidget(m_table);
    m_center->addWidget(m_archiveView);
    centerLayout->addWidget(m_center, 1);
    m_runSummary = new QLabel(center);
    m_runSummary->setObjectName(QStringLiteral("report.summary"));
    m_runSummary->setWordWrap(true);
    ui::TextRoles::apply(m_runSummary, ui::TextRole::Hint);
    centerLayout->addWidget(m_runSummary);

    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("ReportSplit"));
    split->setChildrenCollapsible(false);
    split->addWidget(makeColumn(sideBody, QStringLiteral("ReportSide")));
    split->addWidget(center);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    static_cast<QVBoxLayout *>(layout())->addWidget(split, 1);

    connect(search, &QLineEdit::textChanged, this, &ReportPage::filterReports);
    connect(m_reportTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        if (!item->data(0, kReportIdRole).isNull()) {
            onReportActivated(item->data(0, kReportIdRole).toLongLong());
        }
    });
    connect(m_reportTree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
        if (!item->data(0, kReportIdRole).isNull()) {
            onReportActivated(item->data(0, kReportIdRole).toLongLong());
        }
    });
    connect(m_archiveList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        QString error;
        if (!openArchive(item->data(kReportIdRole).toLongLong(), &error)) {
            showNotice(this, QMessageBox::Warning, tr("存档"), error);
        }
    });
    connect(m_contentEdit, SIGNAL(returnPressed()), this, SLOT(onContentEdited()));
    connect(m_table->selectionModel(), SIGNAL(currentChanged(QModelIndex,QModelIndex)), this,
            SLOT(onCurrentCellChanged()));
    connect(m_table->selectionModel(), SIGNAL(selectionChanged(QItemSelection,QItemSelection)), this,
            SLOT(onCurrentCellChanged()));
    connect(&m_model, SIGNAL(cellEdited(int,int)), this, SLOT(onCellEdited()));
    connect(m_table->horizontalHeader(), &QHeaderView::sectionResized, this,
            [this](int logicalIndex, int, int newSize) {
                if (m_editMode && !m_fittingColumns && logicalIndex >= 0 && newSize > 0) {
                    m_document.columnWidths().insert(logicalIndex, newSize);
                    setModified(true);
                }
            });
}

void ReportPage::buildDetail()
{
    const int gap = ui::Metrics::gap();
    QWidget *detailBody = new QWidget(this);
    detailBody->setObjectName(QStringLiteral("ReportDetailBody"));
    QVBoxLayout *detailLayout = new QVBoxLayout(detailBody);
    detailLayout->setContentsMargins(gap, 0, 0, 0);
    detailLayout->setSpacing(gap);
    QLabel *title = new QLabel(tr("单元格"), detailBody);
    ui::TextRoles::apply(title, ui::TextRole::Title);
    detailLayout->addWidget(title);
    m_emptyHint = new QLabel(tr("选中一个单元格看它的属性。"), detailBody);
    m_emptyHint->setWordWrap(true);
    ui::TextRoles::apply(m_emptyHint, ui::TextRole::Hint);
    detailLayout->addWidget(m_emptyHint);

    m_propertyPanel = new QWidget(detailBody);
    QVBoxLayout *propertyLayout = new QVBoxLayout(m_propertyPanel);
    propertyLayout->setContentsMargins(0, 0, 0, 0);
    propertyLayout->setSpacing(gap);
    m_detailCell = new QLabel(m_propertyPanel);
    propertyLayout->addWidget(m_detailCell);
    m_typeCombo = new QComboBox(m_propertyPanel);
    m_typeCombo->setObjectName(QStringLiteral("report.cellType"));
    const int types[] = {kCellTypeText, kCellTypeFormula, kCellTypeSignal, kCellTypeTimeLabel,
                         kCellTypeStaticNumber};
    const QString typeNames[] = {tr("文本"), tr("公式"), tr("信号"), tr("时间"), tr("数值")};
    for (int i = 0; i < 5; ++i) {
        m_typeCombo->addItem(typeNames[i], types[i]);
    }
    m_typeRow = labeledRow(tr("类型"), m_typeCombo);
    propertyLayout->addWidget(m_typeRow);
    m_signalLabel = new QLabel(m_propertyPanel);
    m_signalLabel->setWordWrap(true);
    propertyLayout->addWidget(m_signalLabel);
    m_valueTypeCombo = new QComboBox(m_propertyPanel);
    m_valueTypeCombo->setObjectName(QStringLiteral("report.valueType"));
    const int valueTypes[] = {kValueTypeRealtime, kValueTypeMax, kValueTypeMin, kValueTypeAvg, kValueTypeSum,
                              kValueTypeCurvePoint};
    for (int i = 0; i < 6; ++i) {
        m_valueTypeCombo->addItem(valueTypeTitle(valueTypes[i]), valueTypes[i]);
    }
    m_valueTypeRow = labeledRow(tr("取值"), m_valueTypeCombo);
    propertyLayout->addWidget(m_valueTypeRow);
    m_decimalsSpin = new QSpinBox(m_propertyPanel);
    m_decimalsSpin->setObjectName(QStringLiteral("report.decimals"));
    m_decimalsSpin->setRange(0, 10);
    m_decimalsRow = labeledRow(tr("小数位"), m_decimalsSpin);
    propertyLayout->addWidget(m_decimalsRow);
    m_offsetSpin = new QSpinBox(m_propertyPanel);
    m_offsetSpin->setRange(-100000, 100000);
    m_offsetRow = labeledRow(tr("偏移"), m_offsetSpin, &m_offsetLabel);
    propertyLayout->addWidget(m_offsetRow);
    m_limitRow = new QWidget(m_propertyPanel);
    QHBoxLayout *limitLayout = row(m_limitRow);
    m_lowLimitSpin = new QDoubleSpinBox(m_limitRow);
    m_lowLimitSpin->setRange(-1e9, 1e9);
    m_lowLimitSpin->setDecimals(2);
    m_upLimitSpin = new QDoubleSpinBox(m_limitRow);
    m_upLimitSpin->setRange(-1e9, 1e9);
    m_upLimitSpin->setDecimals(2);
    limitLayout->addWidget(new QLabel(tr("限值"), m_limitRow));
    limitLayout->addWidget(m_lowLimitSpin, 1);
    limitLayout->addWidget(new QLabel(QStringLiteral("~"), m_limitRow));
    limitLayout->addWidget(m_upLimitSpin, 1);
    propertyLayout->addWidget(m_limitRow);

    m_styleRow = new QWidget(m_propertyPanel);
    QHBoxLayout *styleLayout = row(m_styleRow);
    m_boldButton = new QToolButton(m_styleRow);
    m_boldButton->setText(tr("粗"));
    m_boldButton->setCheckable(true);
    m_boldButton->setToolTip(tr("加粗"));
    m_alignLeftButton = new QToolButton(m_styleRow);
    m_alignLeftButton->setText(tr("左"));
    m_alignLeftButton->setCheckable(true);
    m_alignCenterButton = new QToolButton(m_styleRow);
    m_alignCenterButton->setText(tr("中"));
    m_alignCenterButton->setCheckable(true);
    m_alignRightButton = new QToolButton(m_styleRow);
    m_alignRightButton->setText(tr("右"));
    m_alignRightButton->setCheckable(true);
    styleLayout->addWidget(new QLabel(tr("格式"), m_styleRow));
    styleLayout->addWidget(m_boldButton);
    styleLayout->addWidget(m_alignLeftButton);
    styleLayout->addWidget(m_alignCenterButton);
    styleLayout->addWidget(m_alignRightButton);
    styleLayout->addStretch(1);
    propertyLayout->addWidget(m_styleRow);

    m_runValueLabel = new QLabel(m_propertyPanel);
    m_runValueLabel->setObjectName(QStringLiteral("report.trialValue"));
    m_runValueLabel->setWordWrap(true);
    m_runValueRow = labeledRow(tr("试算"), m_runValueLabel);
    propertyLayout->addWidget(m_runValueRow);
    detailLayout->addWidget(m_propertyPanel);
    detailLayout->addStretch(1);

    // 图例：设计时各类单元格的底色（颜色取自报表网格，见 ReportGridModel）。
    QLabel *legendTitle = new QLabel(tr("底色"), detailBody);
    ui::TextRoles::apply(legendTitle, ui::TextRole::Hint);
    detailLayout->addWidget(legendTitle);
    const int legendTypes[] = {kCellTypeTimeLabel, kCellTypeSignal, kCellTypeFormula};
    const QString legendNames[] = {tr("时间"), tr("信号"), tr("公式")};
    for (int i = 0; i < 3; ++i) {
        detailLayout->addWidget(
            legendItem(ReportGridModel::kindColor(legendTypes[i]), legendNames[i], detailBody));
    }

    QSplitter *split = findChild<QSplitter *>(QStringLiteral("ReportSplit"));
    QScrollArea *column = makeColumn(detailBody, QStringLiteral("ReportDetail"));
    m_detailColumn = column;
    split->addWidget(column);
    split->setStretchFactor(2, 0);
    const QFontMetrics metrics(font());
    split->setSizes(QList<int>() << metrics.averageCharWidth() * 30 << metrics.averageCharWidth() * 100
                                 << metrics.averageCharWidth() * 32);

    connect(m_typeCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTypeChanged(int)));
    connect(m_valueTypeCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onValueTypeChanged(int)));
    connect(m_decimalsSpin, SIGNAL(valueChanged(int)), this, SLOT(onDecimalsChanged(int)));
    connect(m_offsetSpin, SIGNAL(valueChanged(int)), this, SLOT(onOffsetChanged(int)));
    connect(m_lowLimitSpin, SIGNAL(editingFinished()), this, SLOT(onLimitsChanged()));
    connect(m_upLimitSpin, SIGNAL(editingFinished()), this, SLOT(onLimitsChanged()));
    connect(m_boldButton, SIGNAL(clicked()), this, SLOT(onStyleToggled()));
    connect(m_alignLeftButton, SIGNAL(clicked()), this, SLOT(onStyleToggled()));
    connect(m_alignCenterButton, SIGNAL(clicked()), this, SLOT(onStyleToggled()));
    connect(m_alignRightButton, SIGNAL(clicked()), this, SLOT(onStyleToggled()));
}

void ReportPage::setDatabase(arp::db::Database *db)
{
    m_db = db;
    QString error;
    refreshReportList(&error);
    refreshArchives();
}

ReportDocument *ReportPage::document()
{
    return &m_document;
}

const ReportDocument *ReportPage::document() const
{
    return &m_document;
}

ReportGridModel *ReportPage::gridModel()
{
    return &m_model;
}

QUndoStack *ReportPage::undoStack() const
{
    return m_undo;
}

bool ReportPage::isModified() const
{
    return m_modified;
}

bool ReportPage::isEditMode() const
{
    return m_editMode;
}

QString ReportPage::pageTitle() const
{
    const QString name = m_document.meta().REPORTNAME.isEmpty() ? tr("未命名报表") : m_document.meta().REPORTNAME;
    return m_modified ? name + QLatin1Char('*') : name;
}

void ReportPage::setModified(bool modified)
{
    if (m_modified == modified) {
        return;
    }
    m_modified = modified;
    emit modifiedChanged(modified);
    emit titleChanged();
}

/* 一次设计修改记一条撤销记录；试算的结果作废。 */
void ReportPage::recordEdit(const QString &text)
{
    m_hasTrial = false;
    m_undo->push(new DocumentEditCommand(this, text, m_snapshot, m_document));
    m_snapshot = m_document;
    setModified(true);
}

void ReportPage::restoreDocument(const ReportDocument &document)
{
    m_document = document;
    m_snapshot = document;
    m_hasTrial = false;
    m_model.reload();
    syncTableSpans();
    syncHeader();
    setModified(true);
    refreshModeUi();
}

void ReportPage::replaceDocument(const ReportDocument &document, bool modified)
{
    m_document = document;
    m_snapshot = document;
    m_hasRun = false;
    m_hasTrial = false;
    m_showingArchive = false;
    m_lastDiagnostics = RunDiagnostics();
    const QDateTime savedBase = m_document.baseDateTime();
    m_queryStartTime = savedBase.isValid() ? QTime(savedBase.time().hour(), savedBase.time().minute(), 0)
                                           : QTime(0, 0);
    m_lastRunSpan = m_document.querySpan();
    m_undo->clear();
    m_model.reload();
    syncTableSpans();
    syncHeader();
    setModified(modified);
    emit titleChanged();
    refreshArchives();
    refreshModeUi();
    fitColumns();
}

void ReportPage::syncHeader()
{
    m_detailLock = true;
    m_nameEdit->setText(m_document.meta().REPORTNAME);
    m_periodCombo->setCurrentIndex(qMax(0, m_periodCombo->findData(m_document.reportType())));
    m_axisCombo->setCurrentIndex(qMax(0, m_axisCombo->findData(m_document.timeAxisOrientation())));
    /* 运行日期的格式跟周期走：日报选到日，月报选到月，年报选到年。 */
    const int type = m_document.reportType();
    m_runDate->setDisplayFormat(type == kReportTypeYearly    ? QStringLiteral("yyyy")
                                : type == kReportTypeMonthly ? QStringLiteral("yyyy-MM")
                                                             : QStringLiteral("yyyy-MM-dd"));
    if (m_timeAxis15mButton != nullptr) {
        m_timeAxis15mButton->setEnabled(type == kReportTypeDaily);
    }
    m_detailLock = false;
}

void ReportPage::newReport(int reportType)
{
    const int normalized = normalizeReportType(reportType);
    const QString name = tr("新建%1").arg(reportTypeTitle(normalized));
    ReportDocument doc;
    bool usedModel = false;
    if (m_db != nullptr) {
        REPORTMODEL model;
        bool found = false;
        QString modelError;
        if (ReportRepository(m_db).loadReportModel(normalized, &model, &found, &modelError) && found) {
            doc = ReportDocument::startingLayout(model, name);
            usedModel = true;
        }
    }
    if (!usedModel) {
        doc = ReportDocument::startingLayout(normalized, name);
    }
    replaceDocument(doc, true);
    setEditMode();
}

bool ReportPage::openReport(qint64 reportId, QString *error)
{
    ReportRepository repo(m_db);
    ReportDocument loaded;
    QStringList warnings;
    if (!repo.loadReport(reportId, &loaded, error, &warnings)) {
        return false;
    }
    replaceDocument(loaded, false);
    if (!warnings.isEmpty() && error != nullptr) {
        *error = warnings.join(QLatin1Char('\n'));
    }
    return true;
}

bool ReportPage::saveReport(QString *error)
{
    ReportRepository repo(m_db);
    if (!repo.saveReport(&m_document, error)) {
        return false;
    }
    // 保存给新行分配了编号：撤销不能退回到没有编号的样子。
    m_snapshot = m_document;
    m_undo->clear();
    setModified(false);
    QString listError;
    refreshReportList(&listError);
    refreshArchives();
    emit reportSaved(m_document.meta().REPORTID);
    return true;
}

bool ReportPage::saveReportAs(const QString &name, QString *error)
{
    ReportRepository repo(m_db);
    if (!repo.saveReportAs(&m_document, name, error)) {
        return false;
    }
    m_snapshot = m_document;
    m_undo->clear();
    syncHeader();
    setModified(false);
    emit titleChanged();
    QString listError;
    refreshReportList(&listError);
    refreshArchives();
    emit reportSaved(m_document.meta().REPORTID);
    return true;
}

bool ReportPage::deleteReport(QString *error)
{
    const qint64 reportId = m_document.meta().REPORTID;
    if (reportId > 0) {
        ReportRepository repo(m_db);
        if (!repo.deleteReport(reportId, error)) {
            return false;
        }
    }
    replaceDocument(ReportDocument::startingLayout(kReportTypeDaily, tr("新建日报")), false);
    QString listError;
    refreshReportList(&listError);
    return true;
}

ReportPeriod ReportPage::currentRunPeriod() const
{
    const int type = m_document.reportType();
    const int span = m_document.querySpan();
    const int minOff = m_document.minutesOffset();
    if (type == kReportTypeDaily && (m_queryStartTime != QTime(0, 0) || span > 0 || minOff > 0)) {
        return ReportPeriod(type, QDateTime(m_runDate->date(), m_queryStartTime), span, minOff);
    }
    if ((type == kReportTypeMonthly || type == kReportTypeYearly) && span > 0) {
        return ReportPeriod(type, QDateTime(m_runDate->date(), QTime(0, 0)), span, minOff);
    }
    return ReportPeriod(type, m_runDate->date());
}

bool ReportPage::runReport(const QDate &date, QString *error)
{
    m_runDate->setDate(date);
    return runReport(ReportPeriod(m_document.reportType(), date), error);
}

bool ReportPage::runReport(const ReportPeriod &period, QString *error)
{
    m_runDate->setDate(period.start().date());
    ReportRunEngine engine(&m_document, m_db);
    const bool ok = engine.run(period, error);
    m_lastDiagnostics = engine.diagnostics();
    m_hasRun = true;
    m_lastRunDate = period.start().date();
    m_lastRunSpan = period.isCustomRange() ? period.span() : 0;
    m_ranAt = QDateTime::currentDateTime();
    m_showingArchive = false;
    // 运行结果写在单元格的运行字段里，不算设计修改；撤销记录的「之前」跟着换成带结果的这份。
    m_snapshot = m_document;
    setRunMode();
    emit runCompleted(ok);
    return ok;
}

const RunDiagnostics &ReportPage::lastDiagnostics() const
{
    return m_lastDiagnostics;
}

QDate ReportPage::runDate() const
{
    return m_runDate->date();
}

void ReportPage::setRunDate(const QDate &date)
{
    m_runDate->setDate(date);
}

void ReportPage::stepPeriod(int delta)
{
    const int type = m_document.reportType();
    const QDate date = m_runDate->date();
    setRunDate(type == kReportTypeYearly    ? date.addYears(delta)
               : type == kReportTypeMonthly ? date.addMonths(delta)
                                            : date.addDays(delta));
}

bool ReportPage::trialRun(QString *error)
{
    ReportDocument trial = m_document;
    ReportRunEngine engine(&trial, m_db);
    const bool ok = engine.run(m_runDate->date(), error);
    m_trial = trial;
    m_hasTrial = true;
    refreshDetail();
    return ok;
}

QString ReportPage::trialText(int row, int col) const
{
    if (!m_hasTrial || !m_trial.contains(row, col)) {
        return QString();
    }
    const ReportCell &cell = m_trial.cellAt(row, col);
    const QString shown = cell.runDisplay();
    QString text = shown.isEmpty() ? tr("空") : shown;
    if (!cell.runMessage.isEmpty()) {
        text += tr("（%1）").arg(cell.runMessage);
    }
    return text;
}

void ReportPage::setSettings(QSettings *settings)
{
    m_settings = settings;
}

void ReportPage::preparePrinter(QPrinter *printer)
{
    ReportPrinter::prepare(printer, m_document, exportTitle(), m_settings);
}

bool ReportPage::printTo(QPrinter *printer, QString *error)
{
    return ReportPrinter::print(m_document, !m_editMode, exportTitle(), printer, error);
}

bool ReportPage::archiveRun(qint64 *archiveId, QString *error)
{
    if (!m_hasRun) {
        *error = tr("先运行报表再存档。");
        return false;
    }
    ReportArchive archive(m_db);
    const bool ok =
        archive.archiveRun(m_document, ReportPeriod(m_document.reportType(), m_lastRunDate), archiveId,
                           error);
    refreshArchives();
    return ok;
}

QList<WEBREPORT> ReportPage::archives() const
{
    return m_archives;
}

void ReportPage::refreshArchives()
{
    m_archives.clear();
    m_archiveList->clear();
    const qint64 reportId = m_document.meta().REPORTID;
    QString error;
    if (m_db == nullptr || reportId <= 0
        || !ReportArchive(m_db).listArchives(reportId, &m_archives, &error)) {
        return;
    }
    for (int i = 0; i < m_archives.size(); ++i) {
        const WEBREPORT &row = m_archives.at(i);
        const QString period = ReportPeriod(m_document.reportType(), row.DATE_BEGIN.date()).title();
        QListWidgetItem *item = new QListWidgetItem(
            tr("%1　存于 %2").arg(period, row.DATE_OPER.toString(QStringLiteral("MM-dd hh:mm"))),
            m_archiveList);
        item->setData(kReportIdRole, row.ID);
    }
}

bool ReportPage::openArchive(qint64 archiveId, QString *error)
{
    WEBREPORT row;
    if (!ReportArchive(m_db).loadArchive(archiveId, &row, error)) {
        return false;
    }
    m_archiveView->setHtml(QString::fromUtf8(row.WEBFILE));
    for (int i = 0; i < m_archiveList->count(); ++i) {
        if (m_archiveList->item(i)->data(kReportIdRole).toLongLong() == archiveId) {
            m_archiveList->setCurrentRow(i);
            break;
        }
    }
    m_archiveTitle = tr("%1 %2（存档）")
                         .arg(m_document.meta().REPORTNAME,
                              ReportPeriod(m_document.reportType(), row.DATE_BEGIN.date()).title());
    m_showingArchive = true;
    setRunMode();
    return true;
}

bool ReportPage::showingArchive() const
{
    return m_showingArchive;
}

QString ReportPage::exportTitle() const
{
    if (!m_hasRun || m_editMode) {
        return m_document.meta().REPORTNAME;
    }
    return tr("%1 %2").arg(m_document.meta().REPORTNAME,
                           ReportPeriod(m_document.reportType(), m_lastRunDate).title());
}

QString ReportPage::headingText() const
{
    return m_heading->text();
}

QString ReportPage::runSummary() const
{
    return m_runSummary->text();
}

void ReportPage::refreshHeading()
{
    m_runSummary->setToolTip(QString());
    if (m_showingArchive && !m_editMode) {
        m_heading->setText(m_archiveTitle);
    } else {
        // 离开存档时左边存档表的选中也一起去掉，免得看着像还在看存档。
        m_archiveList->clearSelection();
        m_archiveList->setCurrentItem(nullptr);
        m_heading->setText(m_editMode ? m_document.meta().REPORTNAME : exportTitle());
    }
    if (m_editMode || m_showingArchive) {
        m_runSummary->clear();
        return;
    }
    if (!m_hasRun) {
        m_runSummary->setText(tr("选好日期后点「运行」。"));
        return;
    }
    QStringList reasons;
    for (int r = 0; r < m_document.rowCount(); ++r) {
        for (int c = 0; c < m_document.colCount(); ++c) {
            const ReportCell &cell = m_document.cellAt(r, c);
            if (cell.missing || cell.hasError) {
                reasons << tr("%1 %2").arg(cell.cellKey(), cell.runMessage);
            }
        }
    }
    const QString when = tr("运行于 %1").arg(m_ranAt.toString(QStringLiteral("MM-dd hh:mm:ss")));
    if (m_lastDiagnostics.hasEmptyDataWarning()) {
        m_runSummary->setText(tr("%1 %2").arg(m_lastDiagnostics.emptyDataMessage(), when));
        if (!reasons.isEmpty()) {
            QStringList shown = reasons.mid(0, kSummaryReasons);
            if (reasons.size() > kSummaryReasons) {
                shown << tr("……另有 %1 格").arg(reasons.size() - kSummaryReasons);
            }
            m_runSummary->setToolTip(shown.join(QLatin1Char('\n')));
        }
        return;
    }
    if (reasons.isEmpty()) {
        m_runSummary->setText(when);
        return;
    }
    m_runSummary->setText(tr("缺数 %1 格（显示 *），如 %2；悬停这一行看全部。%3")
                              .arg(reasons.size())
                              .arg(reasons.first(), when));
    // 提示里最多列 kSummaryReasons 条，再多的省略，免得提示框比屏幕还高。
    QStringList shown = reasons.mid(0, kSummaryReasons);
    if (reasons.size() > kSummaryReasons) {
        shown << tr("……另有 %1 格").arg(reasons.size() - kSummaryReasons);
    }
    m_runSummary->setToolTip(shown.join(QLatin1Char('\n')));
}

int ReportPage::mapSignals(const QRect &area, const QList<HTDAYSTORE> &registrations, int valueType)
{
    const int mapped = ReportSignalMapper::applyBindings(&m_document, area, registrations, valueType);
    if (mapped > 0) {
        m_model.refresh();
        recordEdit(tr("铺信号"));
        refreshModeUi();
    }
    return mapped;
}

int ReportPage::mapStatSignals(const QRect &area, const QList<HTDAYSTORE> &registrations,
                               int statType, qint64 startOffset, int decimals, bool hasUpLimit,
                               double upLimit, bool hasLowLimit, double lowLimit)
{
    const int mapped = ReportSignalMapper::applyStatBindings(&m_document, area, registrations, statType,
                                                             startOffset, decimals, hasUpLimit, upLimit,
                                                             hasLowLimit, lowLimit);
    if (mapped > 0) {
        m_model.refresh();
        recordEdit(tr("铺信号"));
        refreshModeUi();
    }
    return mapped;
}

int ReportPage::fillTimeAxis(const QRect &area)
{
    return fillTimeAxis(area, 0, false);
}

int ReportPage::fillTimeAxis(const QRect &area, qint64 startOffset, bool fifteenMinuteMode)
{
    const int filled = ReportSignalMapper::fillTimeAxis(&m_document, area, startOffset, fifteenMinuteMode);
    if (filled > 0) {
        m_model.refresh();
        recordEdit(fifteenMinuteMode ? tr("设为15分钟时间轴") : tr("设为时间轴"));
        refreshModeUi();
    }
    return filled;
}

int ReportPage::clearSelectionBindings(const QRect &area)
{
    const int cleared = ReportSignalMapper::clearBindings(&m_document, area);
    if (cleared > 0) {
        m_model.refresh();
        recordEdit(tr("清空选区"));
        refreshModeUi();
    }
    return cleared;
}

bool ReportPage::mergeSelection(const QRect &area)
{
    if (!m_document.mergeCells(area)) {
        return false;
    }
    syncTableSpans();
    recordEdit(tr("合并单元格"));
    refreshModeUi();
    return true;
}

bool ReportPage::unmergeSelection(const QRect &area)
{
    if (!m_document.unmergeCells(area)) {
        return false;
    }
    syncTableSpans();
    recordEdit(tr("拆分单元格"));
    refreshModeUi();
    return true;
}

bool ReportPage::refreshReportList(QString *error)
{
    m_reports.clear();
    m_reportTree->clear();
    if (m_db == nullptr) {
        m_listHint->setText(tr("没有连接配置库。"));
        m_listHint->setVisible(true);
        return true;
    }
    ReportRepository repo(m_db);
    if (!repo.listReports(&m_reports, error)) {
        m_listHint->setText(tr("读报表清单失败：%1").arg(*error));
        m_listHint->setVisible(true);
        return false;
    }
    // 按周期分组：日报、月报、年报。
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    for (int t = 0; t < 3; ++t) {
        QTreeWidgetItem *group = new QTreeWidgetItem(m_reportTree);
        group->setText(0, reportTypeTitle(types[t]));
        group->setFlags(Qt::ItemIsEnabled);
        for (int i = 0; i < m_reports.size(); ++i) {
            const ReportSummary &summary = m_reports.at(i);
            if (summary.REPORTTYPE != types[t]) {
                continue;
            }
            QTreeWidgetItem *item = new QTreeWidgetItem(group);
            item->setText(0, summary.legacy ? tr("%1（旧版）").arg(summary.REPORTNAME)
                                            : summary.REPORTNAME);
            item->setData(0, kReportIdRole, summary.REPORTID);
            item->setToolTip(0, tr("编号 %1").arg(summary.REPORTID));
        }
        group->setHidden(group->childCount() == 0);
    }
    m_reportTree->expandAll();
    m_listHint->setText(tr("配置库里还没有报表。"));
    m_listHint->setVisible(m_reports.isEmpty());
    return true;
}

void ReportPage::filterReports(const QString &text)
{
    for (int g = 0; g < m_reportTree->topLevelItemCount(); ++g) {
        QTreeWidgetItem *group = m_reportTree->topLevelItem(g);
        bool any = false;
        for (int i = 0; i < group->childCount(); ++i) {
            const bool shown =
                text.isEmpty() || group->child(i)->text(0).contains(text, Qt::CaseInsensitive);
            group->child(i)->setHidden(!shown);
            any = any || shown;
        }
        group->setHidden(!any);
    }
}

QList<ReportSummary> ReportPage::reportList() const
{
    return m_reports;
}

bool ReportPage::registrations(QList<HTDAYSTORE> *out, QString *error) const
{
    ReportHistoryReader reader(m_db);
    return reader.registrations(out, error);
}

bool ReportPage::confirmDiscard()
{
    if (!m_modified) {
        return true;
    }
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("报表"));
    box.setText(tr("「%1」有未保存的修改。").arg(m_document.meta().REPORTNAME));
    box.setStandardButtons(QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    box.setButtonText(QMessageBox::Save, tr("保存"));
    box.setButtonText(QMessageBox::Discard, tr("不保存"));
    box.setButtonText(QMessageBox::Cancel, tr("取消"));
    const int answer = box.exec();
    if (answer == QMessageBox::Cancel) {
        return false;
    }
    if (answer == QMessageBox::Save) {
        QString error;
        if (!saveReport(&error)) {
            showNotice(this, QMessageBox::Warning, tr("保存失败"), error);
            return false;
        }
    }
    return true;
}

QRect ReportPage::selectedArea() const
{
    const QModelIndexList indexes = m_table->selectionModel()->selectedIndexes();
    if (indexes.isEmpty()) {
        return QRect();
    }
    QRect area(indexes.first().column(), indexes.first().row(), 1, 1);
    for (int i = 1; i < indexes.size(); ++i) {
        area = area.united(QRect(indexes.at(i).column(), indexes.at(i).row(), 1, 1));
    }
    return area;
}

ReportCell *ReportPage::currentCell()
{
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid() || !m_document.contains(current.row(), current.column())) {
        return nullptr;
    }
    return &m_document.cellAt(current.row(), current.column());
}

void ReportPage::setDesignAllowed(bool allowed)
{
    m_designAllowed = allowed;
    if (!allowed && m_editMode) {
        setRunMode();
    }
    refreshModeUi();
}

bool ReportPage::designAllowed() const
{
    return m_designAllowed;
}

void ReportPage::setEditMode()
{
    if (!m_designAllowed) {
        refreshModeUi();
        return;
    }
    m_editMode = true;
    m_showingArchive = false;
    m_model.setMode(ReportGridModel::EditMode);
    refreshModeUi();
    fitColumns();
}

void ReportPage::setRunMode()
{
    m_editMode = false;
    m_model.setMode(ReportGridModel::RunMode);
    refreshModeUi();
    fitColumns();
}

void ReportPage::refreshModeUi()
{
    m_viewButton->setChecked(!m_editMode);
    m_designButton->setChecked(m_editMode);
    m_designButton->setEnabled(m_designAllowed);
    m_designButton->setToolTip(m_designAllowed ? tr("修改报表") : tr("用维护用户登录后可以修改报表"));
    m_viewBar->setVisible(!m_editMode);
    m_designGroup->setVisible(m_editMode);
    m_designBar2->setVisible(m_editMode);
    m_formulaBar->setVisible(m_editMode);
    m_detailColumn->setVisible(m_editMode);
    m_center->setCurrentWidget(m_showingArchive && !m_editMode ? static_cast<QWidget *>(m_archiveView)
                                                               : static_cast<QWidget *>(m_table));
    // 看存档时打印、导出、存档对着的是运行结果，先不让点。
    for (int i = 0; i < m_runOutputs.size(); ++i) {
        m_runOutputs.at(i)->setEnabled(!m_showingArchive);
    }
    m_table->setEditTriggers(m_editMode ? QAbstractItemView::AllEditTriggers : QAbstractItemView::NoEditTriggers);
    bool blank = true;
    for (int row = 0; row < m_document.rowCount() && blank; ++row) {
        for (int col = 0; col < m_document.colCount(); ++col) {
            if (!m_document.cellAt(row, col).isBlank()) {
                blank = false;
                break;
            }
        }
    }
    m_sheetHint->setVisible(blank && m_editMode);
    refreshHeading();
    refreshDetail();
}

/* 右栏属性。选中多格时只留能一起改的两项（取值、小数位），改动用到选中的每个适用的格。 */
void ReportPage::refreshDetail()
{
    const ReportCell *cell = currentCell();
    const int selected = m_table->selectionModel()->selectedIndexes().size();
    const bool batch = selected > 1;
    m_emptyHint->setVisible(cell == nullptr);
    m_propertyPanel->setVisible(cell != nullptr);
    m_detailLock = true;
    refreshFormulaBar(cell, batch);
    if (cell == nullptr) {
        m_detailLock = false;
        return;
    }
    const int type = cell->cellType;
    m_detailCell->setText(batch ? tr("选中 %1 格，取值和小数位可以一起改").arg(selected)
                                : tr("单元格 %1").arg(cell->cellKey()));
    m_typeRow->setVisible(!batch);
    m_typeCombo->setCurrentIndex(qMax(0, m_typeCombo->findData(type)));
    m_signalLabel->setVisible(!batch && type == kCellTypeSignal);
    m_signalLabel->setText(cell->signalName.isEmpty() ? tr("信号（登记 %1）").arg(cell->linkId)
                                                      : cell->signalName);
    m_valueTypeRow->setVisible(batch || type == kCellTypeSignal);
    m_valueTypeCombo->clear();
    if (!batch && type == kCellTypeSignal && isStatCellType(cell->statType)) {
        const QList<int> codes = statTypesFor(m_document.reportType(), cell->sigType);
        for (int i = 0; i < codes.size(); ++i) {
            m_valueTypeCombo->addItem(statTypeTitle(codes.at(i)), codes.at(i));
        }
        m_valueTypeCombo->setCurrentIndex(qMax(0, m_valueTypeCombo->findData(cell->statType)));
    } else {
        const int valueTypes[] = {kValueTypeRealtime, kValueTypeMax, kValueTypeMin,
                                  kValueTypeAvg,      kValueTypeSum, kValueTypeCurvePoint};
        for (int i = 0; i < 6; ++i) {
            m_valueTypeCombo->addItem(valueTypeTitle(valueTypes[i]), valueTypes[i]);
        }
        m_valueTypeCombo->setCurrentIndex(qMax(0, m_valueTypeCombo->findData(cell->valueType)));
    }
    m_decimalsRow->setVisible(batch || type == kCellTypeSignal || type == kCellTypeFormula
                              || type == kCellTypeStaticNumber);
    m_decimalsSpin->setValue(cell->decimalPlaces);
    const bool showOffset = !batch
                            && (type == kCellTypeTimeLabel
                                || (type == kCellTypeSignal
                                    && (!isStatCellType(cell->statType)
                                        || statTypeNeedsOffset(cell->statType))));
    m_offsetRow->setVisible(showOffset);
    m_offsetLabel->setText(type == kCellTypeTimeLabel ? tr("时段")
                           : isStatCellType(cell->statType) ? tr("统计偏移")
                                                            : tr("附加偏移"));
    m_offsetSpin->setValue(static_cast<int>(cell->offsetTime));
    const bool showLimits = !batch && type == kCellTypeSignal && statTypeUsesUpLow(cell->statType);
    m_limitRow->setVisible(showLimits);
    if (showLimits) {
        m_lowLimitSpin->setValue(cell->hasLowLimit ? cell->lowLimit : 0.0);
        m_upLimitSpin->setValue(cell->hasUpLimit ? cell->upLimit : 100.0);
    }
    m_styleRow->setVisible(!batch);
    m_boldButton->setChecked(cell->bold);
    m_alignLeftButton->setChecked(cell->hAlign == 1);
    m_alignCenterButton->setChecked(cell->hAlign == 2);
    m_alignRightButton->setChecked(cell->hAlign == 3);
    // 具名数组：range-for 绑定 `QList() << ...` 返回的引用时临时表已析构。
    QWidget *const fields[] = {m_typeCombo,      m_valueTypeCombo,  m_decimalsSpin,     m_offsetSpin,
                               m_lowLimitSpin,   m_upLimitSpin,     m_boldButton,       m_alignLeftButton,
                               m_alignCenterButton, m_alignRightButton};
    for (QWidget *field : fields) {
        field->setEnabled(m_editMode);
    }
    m_runValueRow->setVisible(!batch);
    refreshTrialValue();
    m_detailLock = false;
}

/* 公式栏：文字、公式、数值格在这里改；信号格、时间格和多选时不在这里改，提示说明从哪里改。 */
void ReportPage::refreshFormulaBar(const ReportCell *cell, bool batch)
{
    const int type = cell != nullptr ? cell->cellType : kCellTypeText;
    const bool fixed = type == kCellTypeSignal || type == kCellTypeTimeLabel;
    m_contentEdit->setEnabled(cell != nullptr && m_editMode && !batch && !fixed);
    if (cell == nullptr || batch) {
        m_contentEdit->clear();
    } else {
        m_contentEdit->setText(type == kCellTypeFormula ? cell->formula : cell->text);
    }
    if (batch) {
        m_contentEdit->setPlaceholderText(tr("选中了多个格，内容逐格改"));
    } else if (cell != nullptr && type == kCellTypeSignal) {
        m_contentEdit->setPlaceholderText(tr("信号格，换信号用「铺信号…」"));
    } else if (cell != nullptr && type == kCellTypeTimeLabel) {
        m_contentEdit->setPlaceholderText(tr("时间格，由时间轴按周期生成"));
    } else {
        m_contentEdit->setPlaceholderText(contentHint());
    }
}

void ReportPage::refreshTrialValue()
{
    const QModelIndex current = m_table->currentIndex();
    const QString trial = trialText(current.row(), current.column());
    m_runValueLabel->setText(trial.isEmpty() ? tr("点上方「运行试算」后显示") : trial);
    const ReportCell *tried = m_hasTrial && m_trial.contains(current.row(), current.column())
                                  ? &m_trial.cellAt(current.row(), current.column())
                                  : nullptr;
    ui::StatusColors::apply(m_runValueLabel, ui::StatusTone::Alarm,
                            tried != nullptr && (tried->missing || tried->hasError));
}

void ReportPage::syncTableSpans()
{
    m_table->clearSpans();
    const QVector<CellSpan> &spans = m_document.mergedRanges();
    for (int i = 0; i < spans.size(); ++i) {
        const CellSpan &s = spans.at(i);
        if (m_document.contains(s.row, s.col) && (s.rowSpan > 1 || s.colSpan > 1)) {
            m_table->setSpan(s.row, s.col, s.rowSpan, s.colSpan);
        }
    }
}

/* 列宽按内容量（查看时量结果，设计时量设计内容），限在 8 到 36 个字符宽之间；
 * 若工作簿保存了显式列宽则优先沿用。 */
void ReportPage::fitColumns()
{
    m_fittingColumns = true;
    const int charWidth = m_table->fontMetrics().averageCharWidth();
    m_table->resizeColumnsToContents();
    for (int col = 0; col < m_model.columnCount(); ++col) {
        const int savedWidth = m_document.columnWidths().value(col, 0);
        if (savedWidth > 0) {
            m_table->setColumnWidth(col, savedWidth);
        } else {
            m_table->setColumnWidth(col,
                                    qBound(charWidth * 8, m_table->columnWidth(col), charWidth * 36));
        }
    }
    m_fittingColumns = false;
}

/* 把一次改动用到选中的每一格（没有选区时用当前格），返回改了几格；
 * change 返回 false 表示这格不适用。 */
int ReportPage::applyToSelection(const std::function<bool(ReportCell *)> &change)
{
    QModelIndexList indexes = m_table->selectionModel()->selectedIndexes();
    if (indexes.isEmpty() && m_table->currentIndex().isValid()) {
        indexes << m_table->currentIndex();
    }
    int changed = 0;
    for (int i = 0; i < indexes.size(); ++i) {
        const QModelIndex &index = indexes.at(i);
        if (m_document.contains(index.row(), index.column())
            && change(&m_document.cellAt(index.row(), index.column()))) {
            ++changed;
        }
    }
    return changed;
}

void ReportPage::onCurrentCellChanged()
{
    refreshDetail();
}

void ReportPage::onCellEdited()
{
    recordEdit(tr("改单元格"));
    refreshModeUi();
}

void ReportPage::onTypeChanged(int index)
{
    ReportCell *cell = currentCell();
    if (m_detailLock || index < 0 || !m_editMode || cell == nullptr) {
        return;
    }
    cell->cellType = m_typeCombo->itemData(index).toInt();
    if (cell->cellType == kCellTypeFormula && cell->formula.isEmpty()) {
        cell->formula = cell->text.startsWith(QLatin1Char('=')) ? cell->text : QStringLiteral("=");
    }
    m_model.refresh();
    recordEdit(tr("改类型"));
    refreshModeUi();
}

void ReportPage::onContentEdited()
{
    const QModelIndex current = m_table->currentIndex();
    if (m_detailLock || !m_editMode || !current.isValid()) {
        return;
    }
    m_model.setData(current, m_contentEdit->text(), Qt::EditRole);
}

void ReportPage::onValueTypeChanged(int index)
{
    if (m_detailLock || index < 0 || !m_editMode) {
        return;
    }
    const int code = m_valueTypeCombo->itemData(index).toInt();
    const bool statMode = isStatCellType(code);
    const int changed = applyToSelection([code, statMode](ReportCell *cell) {
        if (cell->cellType != kCellTypeSignal) {
            return false;
        }
        if (statMode) {
            cell->statType = code;
            cell->valueType = legacyValueTypeFromStat(code);
        } else {
            cell->statType = 0;
            cell->valueType = code;
        }
        return true;
    });
    if (changed > 0) {
        m_model.refresh();
        recordEdit(tr("改取值"));
        refreshDetail();
    }
}

void ReportPage::onLimitsChanged()
{
    ReportCell *cell = currentCell();
    if (m_detailLock || !m_editMode || cell == nullptr || cell->cellType != kCellTypeSignal) {
        return;
    }
    cell->hasLowLimit = true;
    cell->lowLimit = m_lowLimitSpin->value();
    cell->hasUpLimit = true;
    cell->upLimit = m_upLimitSpin->value();
    m_model.refresh();
    recordEdit(tr("改合格限值"));
}

void ReportPage::onStyleToggled()
{
    ReportCell *cell = currentCell();
    if (m_detailLock || !m_editMode || cell == nullptr) {
        return;
    }
    QObject *src = sender();
    if (src == m_boldButton) {
        cell->bold = m_boldButton->isChecked();
    } else if (src == m_alignLeftButton) {
        cell->hAlign = m_alignLeftButton->isChecked() ? 1 : 0;
    } else if (src == m_alignCenterButton) {
        cell->hAlign = m_alignCenterButton->isChecked() ? 2 : 0;
    } else if (src == m_alignRightButton) {
        cell->hAlign = m_alignRightButton->isChecked() ? 3 : 0;
    }
    m_model.refresh();
    recordEdit(tr("改单元格格式"));
    refreshDetail();
}

void ReportPage::onDecimalsChanged(int value)
{
    if (m_detailLock || !m_editMode) {
        return;
    }
    const int changed = applyToSelection([value](ReportCell *cell) {
        if (cell->cellType != kCellTypeSignal && cell->cellType != kCellTypeFormula
            && cell->cellType != kCellTypeStaticNumber) {
            return false;
        }
        cell->decimalPlaces = value;
        return true;
    });
    if (changed > 0) {
        m_model.refresh();
        recordEdit(tr("改小数位"));
    }
}

void ReportPage::onOffsetChanged(int value)
{
    ReportCell *cell = currentCell();
    if (m_detailLock || cell == nullptr) {
        return;
    }
    cell->offsetTime = value;
    m_model.refresh();
    recordEdit(tr("改偏移"));
}

void ReportPage::onNameEdited()
{
    if (m_detailLock || m_nameEdit->text() == m_document.meta().REPORTNAME) {
        return;
    }
    m_document.meta().REPORTNAME = m_nameEdit->text();
    recordEdit(tr("改名称"));
    emit titleChanged();
    refreshHeading();
}

void ReportPage::onPeriodTypeChanged(int index)
{
    if (m_detailLock || index < 0) {
        return;
    }
    m_document.meta().REPORTTYPE = m_periodCombo->itemData(index).toInt();
    syncHeader();
    m_model.refresh();
    recordEdit(tr("改周期"));
}

void ReportPage::onTimeAxisChanged(int index)
{
    if (m_detailLock || index < 0) {
        return;
    }
    m_document.setTimeAxisOrientation(m_axisCombo->itemData(index).toInt());
    recordEdit(tr("改时间轴"));
}

void ReportPage::onNewTriggered()
{
    QAction *action = qobject_cast<QAction *>(sender());
    if (action == nullptr || !confirmDiscard()) {
        return;
    }
    newReport(action->data().toInt());
}

void ReportPage::onReportActivated(qint64 reportId)
{
    if (reportId == m_document.meta().REPORTID && !m_showingArchive) {
        return;
    }
    if (reportId == m_document.meta().REPORTID) {
        m_showingArchive = false;
        refreshModeUi();
        return;
    }
    if (!confirmDiscard()) {
        return;
    }
    QString error;
    if (!openReport(reportId, &error)) {
        showNotice(this, QMessageBox::Warning, tr("打开报表"), error);
    } else if (!error.isEmpty()) {
        showNotice(this, QMessageBox::Information, tr("打开报表"), error);
    }
}

void ReportPage::onRefreshList()
{
    QString error;
    refreshReportList(&error);
    refreshArchives();
}

void ReportPage::onSaveClicked()
{
    QString error;
    if (!saveReport(&error)) {
        showNotice(this, QMessageBox::Warning, tr("保存失败"), error);
    }
}

void ReportPage::onSaveAsClicked()
{
    QInputDialog dialog(this);
    dialog.setWindowTitle(tr("另存为"));
    dialog.setLabelText(tr("新报表的名称："));
    dialog.setTextValue(m_document.meta().REPORTNAME);
    dialog.setOkButtonText(tr("保存"));
    dialog.setCancelButtonText(tr("取消"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    if (!saveReportAs(dialog.textValue(), &error)) {
        showNotice(this, QMessageBox::Warning, tr("另存为失败"), error);
    }
}

void ReportPage::onDeleteClicked()
{
    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("删除报表"));
    box.setText(tr("删除「%1」？报表的全部单元格一起删掉。").arg(m_document.meta().REPORTNAME));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setButtonText(QMessageBox::Yes, tr("删除"));
    box.setButtonText(QMessageBox::No, tr("取消"));
    box.setDefaultButton(QMessageBox::No);
    if (box.exec() != QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!deleteReport(&error)) {
        showNotice(this, QMessageBox::Warning, tr("删除失败"), error);
    }
}

void ReportPage::onRunClicked()
{
    /* 对齐 NS3000-S：未修改的已存报表在点「运行」前自动重读库定义，组态修改后无需重启查看端。 */
    const qint64 reportId = m_document.meta().REPORTID;
    if (m_db != nullptr && !m_modified && reportId > 0) {
        ReportDocument fresh;
        QString reloadError;
        if (ReportRepository(m_db).loadReport(reportId, &fresh, &reloadError)) {
            m_document = fresh;
            m_snapshot = fresh;
            m_model.reload();
            syncTableSpans();
        }
    }
    const ReportPeriod period = currentRunPeriod();
    QString error;
    const bool ok = runReport(period, &error);
    if (m_db != nullptr && reportId > 0) {
        QString saveErr;
        ReportRepository(m_db).saveQueryParams(reportId, period.start(),
                                               period.isCustomRange() ? period.span() : 0, &saveErr);
    }
    if (!ok && !error.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("运行报表"), error);
    }
}

void ReportPage::onQueryOptionsClicked()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("查询与统计选项"));
    QFormLayout *form = new QFormLayout(&dialog);
    const int type = m_document.reportType();
    QTimeEdit *startTime = new QTimeEdit(m_queryStartTime, &dialog);
    startTime->setDisplayFormat(QStringLiteral("HH:mm"));
    startTime->setEnabled(type == kReportTypeDaily);
    QSpinBox *spanSpin = new QSpinBox(&dialog);
    spanSpin->setRange(0, type == kReportTypeMonthly ? 31 : (type == kReportTypeYearly ? 12 : 25));
    spanSpin->setSpecialValueText(tr("整周期默认"));
    spanSpin->setValue(m_document.querySpan());
    QSpinBox *minOffSpin = new QSpinBox(&dialog);
    minOffSpin->setRange(0, 59);
    minOffSpin->setValue(m_document.minutesOffset());
    minOffSpin->setEnabled(type == kReportTypeDaily);
    QComboBox *statModeCombo = new QComboBox(&dialog);
    statModeCombo->addItem(tr("全部有效采样点（默认）"), kStatModeFullSamples);
    statModeCombo->addItem(tr("仅按 24 个整点值统计"), kStatModeHourlyClock);
    statModeCombo->setCurrentIndex(qMax(0, statModeCombo->findData(m_document.maxMinMode())));
    QCheckBox *showRange = new QCheckBox(tr("在表内显示查询时间范围"), &dialog);
    showRange->setChecked(m_document.showQueryRange());
    form->addRow(tr("起始时分（日报）"), startTime);
    form->addRow(tr("查询跨度（0 为默认）"), spanSpin);
    form->addRow(tr("整点分钟偏移（分）"), minOffSpin);
    form->addRow(tr("极值/均值口径"), statModeCombo);
    form->addRow(QString(), showRange);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    form->addRow(buttons);
    connect(buttons, SIGNAL(accepted()), &dialog, SLOT(accept()));
    connect(buttons, SIGNAL(rejected()), &dialog, SLOT(reject()));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    m_queryStartTime = startTime->time();
    m_document.setQuerySpan(spanSpin->value());
    m_document.setMinutesOffset(minOffSpin->value());
    m_document.setMaxMinMode(statModeCombo->currentData().toInt());
    m_document.setShowQueryRange(showRange->isChecked());
}

void ReportPage::onPickSignals()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("铺信号"), tr("先在表格里选一块区域。"));
        return;
    }
    QList<HTDAYSTORE> all;
    QString error;
    if (!registrations(&all, &error)) {
        showNotice(this, QMessageBox::Warning, tr("铺信号"), error);
        return;
    }
    if (all.isEmpty()) {
        showNotice(this, QMessageBox::Information, tr("铺信号"), tr("还没有登记历史存储的信号。"));
        return;
    }
    SignalPickerDialog dialog(all, this, m_document.reportType());
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const QList<HTDAYSTORE> chosen = dialog.selected();
    mapStatSignals(area, chosen, dialog.statType(), dialog.startOffset(), dialog.decimals(),
                   dialog.hasLimits(), dialog.upLimit(), dialog.hasLimits(), dialog.lowLimit());
}

void ReportPage::onFillTimeAxis()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("时间轴"), tr("先在表格里选一块区域。"));
        return;
    }
    fillTimeAxis(area, 0, false);
}

void ReportPage::onFillTimeAxis15Min()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("15分钟时间轴"), tr("先在表格里选一块区域。"));
        return;
    }
    fillTimeAxis(area, 0, true);
}

void ReportPage::onMergeCells()
{
    const QRect area = selectedArea();
    if (!area.isValid() || (area.width() <= 1 && area.height() <= 1)) {
        showNotice(this, QMessageBox::Information, tr("合并单元格"), tr("请先选中两个以上连续单元格。"));
        return;
    }
    mergeSelection(area);
}

void ReportPage::onUnmergeCells()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        return;
    }
    unmergeSelection(area);
}

void ReportPage::onClearBindings()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        return;
    }
    clearSelectionBindings(area);
}

void ReportPage::onExportCsv()
{
    const QString path = askSavePath(this, tr("导出 CSV"), tr("CSV 文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!ReportExporter::exportCsv(m_document, !m_editMode, path, &error)) {
        showNotice(this, QMessageBox::Warning, tr("导出 CSV"), error);
    }
}

void ReportPage::onExportHtml()
{
    const QString path = askSavePath(this, tr("导出 HTML"), tr("HTML 文件 (*.html)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!ReportExporter::exportHtml(m_document, !m_editMode, exportTitle(), path, &error)) {
        showNotice(this, QMessageBox::Warning, tr("导出 HTML"), error);
    }
}

void ReportPage::onExportPdf()
{
    const QString path = askSavePath(this, tr("导出 PDF"), tr("PDF 文件 (*.pdf)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!ReportExporter::exportPdf(m_document, !m_editMode, exportTitle(), path, &error)) {
        showNotice(this, QMessageBox::Warning, tr("导出 PDF"), error);
    }
}

void ReportPage::onArchiveClicked()
{
    qint64 archiveId = 0;
    QString error;
    if (!archiveRun(&archiveId, &error)) {
        showNotice(this, QMessageBox::Warning, tr("存档"), error);
        return;
    }
    showNotice(this, QMessageBox::Information, tr("存档"), tr("这次运行的结果已存档，在左边的存档里可以打开。"));
}

void ReportPage::onPrintPreview()
{
    QPrinter printer(QPrinter::HighResolution);
    preparePrinter(&printer);
    QPrintPreviewDialog dialog(&printer, this);
    dialog.setWindowTitle(tr("打印预览"));
    connect(&dialog, &QPrintPreviewDialog::paintRequested, [this](QPrinter *target) {
        QString error;
        printTo(target, &error);
    });
    dialog.exec();
}

void ReportPage::onPrintClicked()
{
    QPrinter printer(QPrinter::HighResolution);
    preparePrinter(&printer);
    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(tr("打印"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    if (!printTo(&printer, &error)) {
        showNotice(this, QMessageBox::Warning, tr("打印"), error);
    }
}

void ReportPage::onPageSetup()
{
    QPrinter printer(QPrinter::HighResolution);
    preparePrinter(&printer);
    QPageSetupDialog dialog(&printer, this);
    dialog.setWindowTitle(tr("页面设置"));
    if (dialog.exec() == QDialog::Accepted) {
        ReportPrinter::savePageLayout(m_document.meta().REPORTID, printer.pageLayout(), m_settings);
    }
}

void ReportPage::onPrintSettings()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("份数与自动打印"));
    QFormLayout *form = new QFormLayout(&dialog);
    QSpinBox *copies = new QSpinBox(&dialog);
    copies->setRange(1, 99);
    copies->setValue(m_document.printCopies());
    QCheckBox *automatic = new QCheckBox(tr("到时间自动打印上一期"), &dialog);
    automatic->setChecked(m_document.autoPrint());
    QTimeEdit *time = new QTimeEdit(m_document.printTime(), &dialog);
    time->setDisplayFormat(QStringLiteral("HH:mm"));
    time->setEnabled(automatic->isChecked());
    connect(automatic, &QCheckBox::toggled, time, &QWidget::setEnabled);
    QLabel *hint = new QLabel(tr("日报每天、月报每月 1 日、年报每年 1 月 1 日到这个时间打印上一期，打完自动存档；"
                                 "由打开了自动打印的值班工作站负责。"),
                              &dialog);
    hint->setWordWrap(true);
    ui::TextRoles::apply(hint, ui::TextRole::Hint);
    form->addRow(tr("份数"), copies);
    form->addRow(QString(), automatic);
    form->addRow(tr("打印时间"), time);
    form->addRow(hint);
    QDialogButtonBox *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    form->addRow(buttons);
    connect(buttons, SIGNAL(accepted()), &dialog, SLOT(accept()));
    connect(buttons, SIGNAL(rejected()), &dialog, SLOT(reject()));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (copies->value() != m_document.printCopies() || automatic->isChecked() != m_document.autoPrint()
        || time->time() != m_document.printTime()) {
        m_document.setPrintCopies(copies->value());
        m_document.setAutoPrint(automatic->isChecked());
        m_document.setPrintTime(time->time());
        recordEdit(tr("改打印设置"));
    }
}

ReportPage *createReportPage(QWidget *parent, arp::db::Database *db)
{
    ReportPage *page = new ReportPage(parent);
    page->setDatabase(db);
    return page;
}

} // namespace report
} // namespace arp
