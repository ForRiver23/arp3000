#include "arp/report/report_page.h"

#include "arp/report/report_archive.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_exporter.h"
#include "arp/report/report_history_reader.h"
#include "arp/report/report_period.h"
#include "arp/report/report_printer.h"
#include "arp/report/report_run_engine.h"
#include "arp/report/report_signal_mapper.h"
#include "arp/report/report_template.h"
#include "arp/hisstore/query_worker.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include "db_values.h"
#include "signal_picker_dialog.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHelpEvent>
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
#include <QMimeData>
#include <QPageSetupDialog>
#include <QPainter>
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
#include <QStandardItemModel>
#include <QStringList>
#include <QTableView>
#include <QTextBrowser>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextFrame>
#include <QTextTable>
#include <QTimeEdit>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QUndoCommand>
#include <QUndoStack>
#include <QUuid>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

// 用户还没答复的取值（docs/ui/rpt-window.md 第 8 节），集中在这里，答复后只改这里：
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

/* 本程序复制的一块：剪贴板里放一个记号，记号对得上时贴整块（带信号、时间关联和样式）。 */
const char kClipMime[] = "application/x-arp-report-cells";

struct CellClip {
    QByteArray token;
    ReportDocument block;
    QPoint origin; // 复制的左上格，x 列、y 行
};

CellClip &cellClip()
{
    static CellClip clip;
    return clip;
}

/* 别的程序贴过来的字：一行一个表格行，Tab 分格；= 开头的是公式，能读成数的是数，别的是文字。 */
bool textBlock(const QString &text, ReportDocument *block)
{
    QStringList lines = text.split(QLatin1Char('\n'));
    while (!lines.isEmpty() && lines.last().trimmed().isEmpty()) {
        lines.removeLast();
    }
    int cols = 0;
    for (int r = 0; r < lines.size(); ++r) {
        cols = qMax(cols, lines.at(r).count(QLatin1Char('\t')) + 1);
    }
    if (lines.isEmpty()) {
        return false;
    }
    block->resize(lines.size(), cols);
    for (int r = 0; r < lines.size(); ++r) {
        QString line = lines.at(r);
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        const QStringList fields = line.split(QLatin1Char('\t'));
        for (int c = 0; c < fields.size(); ++c) {
            ReportCell &cell = block->cellAt(r, c);
            const QString value = fields.at(c).trimmed();
            bool number = false;
            value.toDouble(&number);
            if (value.startsWith(QLatin1Char('='))) {
                cell.cellType = kCellTypeFormula;
                cell.formula = value;
            } else {
                cell.cellType = number ? kCellTypeStaticNumber : kCellTypeText;
                cell.text = value;
            }
        }
    }
    return true;
}

bool askConfirm(QWidget *parent, const QString &title, const QString &text, const QString &ok)
{
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(title);
    box.setText(text);
    box.setStandardButtons(QMessageBox::Ok | QMessageBox::Cancel);
    box.setButtonText(QMessageBox::Ok, ok);
    box.setButtonText(QMessageBox::Cancel, QObject::tr("取消"));
    return box.exec() == QMessageBox::Ok;
}

/* 信号关联前列出来的计划，同原报表工具：每列（行）关联哪个信号，太长时中间写省略号。 */
QString signalPlan(const QRect &area, bool vertical, const QList<HTDAYSTORE> &chosen)
{
    const int steps = vertical ? area.height() : area.width();
    QString plan = vertical ? QObject::tr("将按列依次关联 %1 个信号，每列 %2 个时段：\n")
                            : QObject::tr("将按行依次关联 %1 个信号，每行 %2 个时段：\n");
    plan = plan.arg(chosen.size()).arg(steps);
    for (int k = 0; k < chosen.size(); ++k) {
        if (k == 12 && chosen.size() > 14) {
            plan += QStringLiteral("  ……\n");
            k = chosen.size() - 2;
            continue;
        }
        const QString lane = vertical
                                 ? QObject::tr("%1 列").arg(ReportCell::colLetter(area.left() + k))
                                 : QObject::tr("第 %1 行").arg(area.top() + k + 1);
        plan += QStringLiteral("  %1：%2\n").arg(lane, chosen.at(k).SIGNAME);
    }
    return plan + QObject::tr("\n确定关联吗？");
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

QDateEdit *dateEdit(QWidget *parent)
{
    QDateEdit *edit = new QDateEdit(QDate::currentDate(), parent);
    edit->setObjectName(QStringLiteral("report.date"));
    edit->setCalendarPopup(true);
    return edit;
}

/* 表格的行高：1.6 倍字高，与告警窗一致。 */
int rowHeightFor(const QFont &font)
{
    return QFontMetrics(font).height() * 8 / 5;
}

/* 选区的写法：A6:A29，一格时只写一格。 */
QString areaText(const QRect &area)
{
    const QString first = ReportCell::colLetter(area.left()) + QString::number(area.top() + 1);
    if (area.width() <= 1 && area.height() <= 1) {
        return first;
    }
    return first + QLatin1Char(':') + ReportCell::colLetter(area.right())
           + QString::number(area.bottom() + 1);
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

/* 拖动时的整列高亮：半透明的选中色底加选中色框，鼠标穿过它落到网格上。 */
class DropHighlight : public QWidget {
public:
    explicit DropHighlight(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("report.dropHighlight"));
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        hide();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        QColor fill = palette().color(QPalette::Highlight);
        const QColor edge = fill;
        fill.setAlpha(80);
        painter.fillRect(rect(), fill);
        painter.setPen(QPen(edge, 2));
        painter.drawRect(rect().adjusted(1, 1, -1, -1));
    }
};

/* 一个周期的时段数：日报 24、月报 31、年报 12。 */
int periodSlots(int reportType)
{
    return reportType == kReportTypeMonthly ? 31 : reportType == kReportTypeYearly ? 12 : 24;
}

/* 拖入信号时的统计类别：valueChoice 为 -1 时自动（日报遥测整点值、遥脉整点时段电度量，15 分钟时间轴
 * 取 15 分钟值、表底；月报、年报遥测取平均、遥脉取累计），否则按旧版取值类型换成本周期的统计码。 */
int dropStatType(int reportType, int sigType, int valueChoice, bool quarter)
{
    const bool power = sigType == kSigTypePower;
    if (valueChoice < 0) {
        if (reportType == kReportTypeDaily) {
            if (quarter) {
                return power ? kStatDayPower15MinMeter : kStatDayAnalog15Min;
            }
            return power ? kStatDayPowerHourEnergy : kStatDayAnalogHour;
        }
        return statTypeFromLegacy(reportType, sigType, power ? kValueTypeSum : kValueTypeAvg, true);
    }
    return statTypeFromLegacy(reportType, sigType, valueChoice, true);
}

/* 列宽按内容量，限在 8 到 36 个字符宽之间；报表存了显式列宽的列沿用。 */
void fitColumnWidths(QTableView *view, const QHash<int, int> &savedWidths)
{
    const int charWidth = view->fontMetrics().averageCharWidth();
    view->resizeColumnsToContents();
    for (int col = 0; col < view->model()->columnCount(); ++col) {
        const int savedWidth = savedWidths.value(col, 0);
        view->setColumnWidth(
            col, savedWidth > 0 ? savedWidth
                                : qBound(charWidth * 8, view->columnWidth(col), charWidth * 36));
    }
}

/* 存档 HTML 里的第一张表；没有表格时为空。 */
QTextTable *firstTable(const QTextDocument &document)
{
    const QList<QTextFrame *> frames = document.rootFrame()->childFrames();
    for (int i = 0; i < frames.size(); ++i) {
        if (QTextTable *table = qobject_cast<QTextTable *>(frames.at(i))) {
            return table;
        }
    }
    return nullptr;
}

/* 表里一格摆成网格的一项：文字、水平对齐、粗体斜体下划线和字号、字色和底色。 */
QStandardItem *archiveItem(const QTextTableCell &cell, const QFont &baseFont)
{
    QTextCursor cursor = cell.firstCursorPosition();
    const QTextCharFormat format = cursor.charFormat();
    // HTML 的 align="right" 解析出来带 AlignAbsolute，去掉，同运行结果的格一样随界面方向。
    const Qt::Alignment align =
        cursor.blockFormat().alignment() & (Qt::AlignHorizontal_Mask & ~Qt::AlignAbsolute);
    cursor.setPosition(cell.lastCursorPosition().position(), QTextCursor::KeepAnchor);
    // 格里换段是 U+2029；空格写的 &nbsp; 是不断行空格，trimmed 一并去掉。
    QStandardItem *item = new QStandardItem(
        cursor.selectedText().replace(QChar::ParagraphSeparator, QLatin1Char('\n')).trimmed());
    item->setEditable(false);
    item->setTextAlignment(align | Qt::AlignVCenter);
    const bool bold = format.fontWeight() > QFont::Normal;
    if (bold || format.fontItalic() || format.fontUnderline() || format.fontPointSize() > 0) {
        QFont font = baseFont;
        font.setBold(bold);
        font.setItalic(format.fontItalic());
        font.setUnderline(format.fontUnderline());
        if (format.fontPointSize() > 0) {
            font.setPointSizeF(format.fontPointSize());
        }
        item->setFont(font);
    }
    if (format.foreground().style() != Qt::NoBrush) {
        item->setForeground(format.foreground());
    }
    if (cell.format().background().style() != Qt::NoBrush) {
        item->setBackground(cell.format().background());
    }
    return item;
}

} // namespace

/* 一次后台运行：文档副本和周期在界面线程备好，引擎在查询线程里把结果写进副本。 */
struct ReportPage::PendingRun {
    PendingRun(const ReportDocument &source, const ReportPeriod &runPeriod)
        : document(source), period(runPeriod), reportId(source.meta().REPORTID)
    {
    }

    ReportDocument document;
    ReportPeriod period;
    RunDiagnostics diagnostics;
    qint64 reportId;
};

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

ReportPage::ReportPage(Role role, QWidget *parent)
    : QWidget(parent)
    , m_role(role)
    , m_design(role == Role::Designer)
    , m_db(nullptr)
    , m_settings(nullptr)
    , m_modified(false)
    , m_hasRun(false)
    , m_queryStartTime(0, 0)
    , m_runSpan(0)
    , m_detailLock(false)
    , m_fittingColumns(false)
    , m_editable(true)
    , m_isTemplate(false)
    , m_templateId(0)
    , m_hasTrial(false)
    , m_showingArchive(false)
    , m_undo(new QUndoStack(this))
    , m_runWorker(new hisstore::QueryWorker(this))
    , m_runTicket(0)
    , m_reportTree(nullptr)
    , m_archiveList(nullptr)
    , m_listHint(nullptr)
    , m_formulaBar(nullptr)
    , m_nameEdit(nullptr)
    , m_periodCombo(nullptr)
    , m_axisCombo(nullptr)
    , m_saveButton(nullptr)
    , m_saveAsTemplateButton(nullptr)
    , m_pickButton(nullptr)
    , m_sheetHint(nullptr)
    , m_cellBar(nullptr)
    , m_dropHighlight(nullptr)
    , m_designStatusAlarm(false)
    , m_contentEdit(nullptr)
{
    setObjectName(QStringLiteral("ReportPage"));
    m_document = ReportDocument::startingLayout(kReportTypeDaily, tr("新建日报"));
    m_snapshot = m_document;
    m_model.setDocument(&m_document);
    m_model.setMode(m_design ? ReportGridModel::EditMode : ReportGridModel::RunMode);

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
    syncHeader();
    refreshUi();
    fitRows();
    connect(m_runWorker, &hisstore::QueryWorker::finished, this, &ReportPage::onRunFinished);
}

ReportPage::~ReportPage()
{
}

ReportPage::Role ReportPage::role() const
{
    return m_role;
}

void ReportPage::buildToolbar()
{
    QWidget *top = new QWidget(this);
    top->setObjectName(QStringLiteral("ReportToolbar"));
    static_cast<QVBoxLayout *>(layout())->addWidget(top);
    if (m_design) {
        buildDesignerBars(top);
    } else {
        buildViewerBar(top);
    }
}

/* 运行态的工具栏：收起清单；前后翻一个周期、日期、今天、时段、运行；打印、导出、存档；刷新清单。
 * 快捷键同原报表工具的运行程序：F5 运行，Ctrl+P 打印。 */
void ReportPage::buildViewerBar(QWidget *top)
{
    QHBoxLayout *bar = row(top);
    m_runDate = dateEdit(top);
    // 窗口窄时把左边的报表清单收起来，表格占满。
    QToolButton *sideToggle = new QToolButton(top);
    sideToggle->setObjectName(QStringLiteral("report.sideToggle"));
    sideToggle->setIcon(ui::Icons::icon(ui::IconKind::Folder));
    sideToggle->setCheckable(true);
    sideToggle->setChecked(true);
    sideToggle->setToolTip(tr("显示或收起报表清单"));
    QToolButton *previous = new QToolButton(top);
    previous->setObjectName(QStringLiteral("report.previous"));
    previous->setArrowType(Qt::LeftArrow);
    previous->setToolTip(tr("上一个周期"));
    QToolButton *next = new QToolButton(top);
    next->setObjectName(QStringLiteral("report.next"));
    next->setArrowType(Qt::RightArrow);
    next->setToolTip(tr("下一个周期"));
    QPushButton *today = new QPushButton(tr("今天"), top);
    QToolButton *queryOptions = new QToolButton(top);
    queryOptions->setObjectName(QStringLiteral("report.queryOptions"));
    queryOptions->setText(tr("时段…"));
    queryOptions->setToolTip(tr("查询的起始时分（日报）和时间区段"));
    QPushButton *run = new ui::CommandButton(tr("运行"), ui::CommandRole::Primary, top);
    run->setObjectName(QStringLiteral("report.run"));
    run->setToolTip(tr("运行所选周期（F5）"));
    QToolButton *printButton = toolButton(tr("打印"), ui::IconKind::Print, top, "report.print");
    printButton->setToolTip(tr("打印（Ctrl+P）"));
    printButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *printMenu = new QMenu(printButton);
    printMenu->addAction(tr("打印预览…"), this, SLOT(onPrintPreview()));
    printMenu->addAction(tr("打印…"), this, SLOT(onPrintClicked()));
    printMenu->addAction(tr("页面设置…"), this, SLOT(onPageSetup()));
    printButton->setMenu(printMenu);
    QToolButton *exportButton = toolButton(tr("导出"), ui::IconKind::Export, top, "ReportExport");
    exportButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *exportMenu = new QMenu(exportButton);
    exportMenu->addAction(tr("CSV…"), this, SLOT(onExportCsv()));
    exportMenu->addAction(tr("HTML…"), this, SLOT(onExportHtml()));
    exportMenu->addAction(tr("PDF…"), this, SLOT(onExportPdf()));
    exportButton->setMenu(exportMenu);
    QToolButton *archiveButton = toolButton(tr("存档"), ui::IconKind::Save, top, "report.archive");
    archiveButton->setToolTip(tr("把这次运行的结果存档，以后可以在左边的存档里打开"));
    QToolButton *reload = new QToolButton(top);
    reload->setObjectName(QStringLiteral("report.reload"));
    reload->setIcon(ui::Icons::icon(ui::IconKind::Reload));
    reload->setToolTip(tr("刷新清单"));
    bar->addWidget(sideToggle);
    bar->addWidget(previous);
    bar->addWidget(m_runDate);
    bar->addWidget(next);
    bar->addWidget(today);
    bar->addWidget(queryOptions);
    bar->addWidget(run);
    bar->addSpacing(ui::Metrics::gap() * 3);
    bar->addWidget(printButton);
    bar->addWidget(exportButton);
    bar->addWidget(archiveButton);
    bar->addStretch(1);
    bar->addWidget(reload);
    m_runOutputs << printButton << exportButton << archiveButton;

    QShortcut *runShortcut = new QShortcut(QKeySequence(Qt::Key_F5), this);
    runShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(runShortcut, &QShortcut::activated, this, &ReportPage::onRunClicked);
    QShortcut *printShortcut = new QShortcut(QKeySequence::Print, this);
    printShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(printShortcut, &QShortcut::activated, this, [this]() {
        if (!m_showingArchive) {
            onPrintClicked();
        }
    });
    connect(sideToggle, &QToolButton::toggled, this, [this](bool shown) {
        QWidget *side = findChild<QWidget *>(QStringLiteral("ReportSide"));
        if (side != nullptr) {
            side->setVisible(shown);
        }
    });
    connect(previous, &QToolButton::clicked, this, [this]() { stepPeriod(-1); });
    connect(next, &QToolButton::clicked, this, [this]() { stepPeriod(1); });
    connect(today, &QPushButton::clicked, this, [this]() { setRunDate(QDate::currentDate()); });
    connect(queryOptions, &QToolButton::clicked, this, &ReportPage::onQueryOptionsClicked);
    connect(m_runDate, &QDateEdit::dateChanged, this, [this]() {
        if (kRunWhenDateChanges) {
            onRunClicked();
        }
    });
    connect(run, SIGNAL(clicked()), this, SLOT(onRunClicked()));
    connect(archiveButton, &QToolButton::clicked, this, &ReportPage::onArchiveClicked);
    connect(reload, &QToolButton::clicked, this, &ReportPage::onRefreshList);
}

/*
 * 编辑态的两行工具栏。第一行：保存、另存为、另存为模板，名称、周期、时间轴，报表设置；第二行：
 * 撤销、重做，信号关联、时间关联、清除关联、查询时段格，合并、拆分，试算日期与运行试算。
 * 几个关联的叫法同原报表工具的编辑程序。保存、撤销、重做的快捷键挂在整页上（Ctrl+S、Ctrl+Z、
 * Ctrl+Y），挂进组态工具时交给外框（setFrameCommands）。
 */
void ReportPage::buildDesignerBars(QWidget *top)
{
    QHBoxLayout *design = row(top);
    m_saveButton = new ui::CommandButton(tr("保存"), ui::CommandRole::Primary, top);
    m_saveButton->setObjectName(QStringLiteral("report.save"));
    QToolButton *saveAsButton = toolButton(tr("另存为"), ui::IconKind::Save, top, "report.saveAs");
    m_saveAsTemplateButton = new QPushButton(tr("另存为模板…"), top);
    m_saveAsTemplateButton->setObjectName(QStringLiteral("report.saveAsTemplate"));
    m_saveAsTemplateButton->setToolTip(tr("把这张报表的版面存成模板，不带信号关联"));
    m_nameEdit = new QLineEdit(top);
    m_nameEdit->setObjectName(QStringLiteral("report.name"));
    m_nameEdit->setPlaceholderText(tr("报表名称"));
    m_periodCombo = new QComboBox(top);
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    for (int i = 0; i < 3; ++i) {
        m_periodCombo->addItem(reportTypeTitle(types[i]), types[i]);
    }
    m_periodCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_axisCombo = new QComboBox(top);
    m_axisCombo->addItem(tr("横向"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("纵向"), kTimeAxisVertical);
    m_axisCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    QPushButton *settingsButton = new QPushButton(tr("报表设置…"), top);
    settingsButton->setObjectName(QStringLiteral("report.settings"));
    settingsButton->setToolTip(tr("行数与列数、统计口径、整点分钟偏移、打印份数与自动打印"));
    design->addWidget(m_saveButton);
    design->addWidget(saveAsButton);
    design->addWidget(m_saveAsTemplateButton);
    design->addSpacing(ui::Metrics::gap() * 3);
    design->addWidget(new QLabel(tr("名称"), top));
    design->addWidget(m_nameEdit, 1);
    design->addWidget(new QLabel(tr("周期"), top));
    design->addWidget(m_periodCombo);
    design->addWidget(new QLabel(tr("时间轴"), top));
    design->addWidget(m_axisCombo);
    design->addWidget(settingsButton);

    QWidget *second = new QWidget(this);
    second->setObjectName(QStringLiteral("ReportDesignBar"));
    QHBoxLayout *edits = row(second);
    QAction *saveAction = new QAction(tr("保存"), this);
    saveAction->setShortcut(QKeySequence::Save);
    QAction *undo = m_undo->createUndoAction(this, tr("撤销"));
    QAction *redo = m_undo->createRedoAction(this, tr("重做"));
    undo->setIcon(ui::Icons::icon(ui::IconKind::Undo));
    redo->setIcon(ui::Icons::icon(ui::IconKind::Redo));
    undo->setShortcut(QKeySequence::Undo);
    redo->setShortcut(QKeySequence::Redo);
    m_frameActions << saveAction << undo << redo;
    for (int i = 0; i < m_frameActions.size(); ++i) {
        m_frameActions.at(i)->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        addAction(m_frameActions.at(i));
    }
    QToolButton *undoButton = new QToolButton(second);
    undoButton->setObjectName(QStringLiteral("report.undo"));
    undoButton->setDefaultAction(undo);
    undoButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QToolButton *redoButton = new QToolButton(second);
    redoButton->setObjectName(QStringLiteral("report.redo"));
    redoButton->setDefaultAction(redo);
    redoButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_frameButtons << m_saveButton << undoButton << redoButton;
    m_pickButton = new QPushButton(tr("信号关联…"), second);
    m_pickButton->setObjectName(QStringLiteral("report.pickSignals"));
    m_pickButton->setToolTip(tr("先在表格里选一块区域，再选信号和统计类别"));
    QPushButton *timeButton = new QPushButton(tr("时间关联…"), second);
    timeButton->setObjectName(QStringLiteral("report.timeAxis"));
    timeButton->setToolTip(tr("把选区的第一列（纵向）或第一行（横向）设成时段"));
    QPushButton *clearButton = new QPushButton(tr("清除关联"), second);
    clearButton->setObjectName(QStringLiteral("report.clearCells"));
    clearButton->setToolTip(tr("清除选区里的信号关联、时间关联、公式和文字"));
    QPushButton *queryCellButton = new QPushButton(tr("查询时段格"), second);
    queryCellButton->setObjectName(QStringLiteral("report.queryCell"));
    queryCellButton->setToolTip(tr("运行时在当前格写查询的起止时间；再点一次取消"));
    QPushButton *mergeButton = new QPushButton(tr("合并"), second);
    mergeButton->setObjectName(QStringLiteral("report.merge"));
    QPushButton *unmergeButton = new QPushButton(tr("拆分"), second);
    unmergeButton->setObjectName(QStringLiteral("report.unmerge"));
    m_runDate = dateEdit(second);
    m_runDate->setToolTip(tr("试算的日期"));
    QPushButton *trialButton = new QPushButton(tr("运行试算"), second);
    trialButton->setObjectName(QStringLiteral("report.trial"));
    trialButton->setToolTip(tr("按左边的日期算一遍，结论写在底部状态条，各格的试算值在悬停提示里"));
    edits->addWidget(undoButton);
    edits->addWidget(redoButton);
    edits->addSpacing(ui::Metrics::gap() * 2);
    edits->addWidget(m_pickButton);
    edits->addWidget(timeButton);
    edits->addWidget(clearButton);
    edits->addWidget(queryCellButton);
    edits->addSpacing(ui::Metrics::gap() * 2);
    edits->addWidget(mergeButton);
    edits->addWidget(unmergeButton);
    edits->addSpacing(ui::Metrics::gap() * 2);
    edits->addWidget(m_runDate);
    edits->addWidget(trialButton);
    edits->addStretch(1);
    static_cast<QVBoxLayout *>(layout())->addWidget(second);
    m_editors << m_saveButton << saveAsButton << m_nameEdit << m_periodCombo << m_axisCombo
              << settingsButton << timeButton << clearButton << queryCellButton << mergeButton
              << unmergeButton;

    connect(saveAction, &QAction::triggered, this, [this]() {
        if (m_editable) {
            onSaveClicked();
        }
    });
    connect(m_nameEdit, SIGNAL(editingFinished()), this, SLOT(onNameEdited()));
    connect(m_periodCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPeriodTypeChanged(int)));
    connect(m_axisCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTimeAxisChanged(int)));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(saveAsButton, SIGNAL(clicked()), this, SLOT(onSaveAsClicked()));
    connect(m_saveAsTemplateButton, SIGNAL(clicked()), this, SLOT(onSaveAsTemplateClicked()));
    connect(settingsButton, SIGNAL(clicked()), this, SLOT(onReportSettingsClicked()));
    connect(m_pickButton, SIGNAL(clicked()), this, SLOT(onPickSignals()));
    connect(timeButton, SIGNAL(clicked()), this, SLOT(onTimeAssociation()));
    connect(clearButton, SIGNAL(clicked()), this, SLOT(onClearBindings()));
    connect(queryCellButton, SIGNAL(clicked()), this, SLOT(onQueryRangeCell()));
    connect(mergeButton, SIGNAL(clicked()), this, SLOT(onMergeCells()));
    connect(unmergeButton, SIGNAL(clicked()), this, SLOT(onUnmergeCells()));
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
    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("ReportSplit"));
    split->setChildrenCollapsible(false);
    static_cast<QVBoxLayout *>(layout())->addWidget(split, 1);
    // 运行态左边是报表清单和存档；编辑态的清单在组态工具的导航里。
    if (!m_design) {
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
        m_archiveList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_archiveList->setTextElideMode(Qt::ElideRight);
        sideLayout->addWidget(m_archiveList, 2);
        split->addWidget(makeColumn(sideBody, QStringLiteral("ReportSide")));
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
    }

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
    if (m_design) {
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
        m_sheetHint = new QLabel(
            tr("空表。输入文字，以 = 开头写公式；选一块区域后做信号关联或时间关联。"), center);
        ui::TextRoles::apply(m_sheetHint, ui::TextRole::Hint);
        m_sheetHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        centerLayout->addWidget(m_sheetHint);
        connect(m_contentEdit, SIGNAL(returnPressed()), this, SLOT(onContentEdited()));
        buildCellBar(center);
        centerLayout->addWidget(m_cellBar);
    }
    m_center = new QStackedWidget(center);
    m_table = new QTableView(m_center);
    m_table->setObjectName(QStringLiteral("ReportTable"));
    m_table->setModel(&m_model);
    if (m_design) {
        // 同原报表工具的 F1J 表格：右键剪切、复制、粘贴，插入、删除行列。
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_table, &QWidget::customContextMenuRequested, this, &ReportPage::onTableMenu);
        // 列头右键：整列统计类型、小数位、清除整列关联、插入删除列。
        m_table->horizontalHeader()->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(m_table->horizontalHeader(), &QWidget::customContextMenuRequested, this,
                &ReportPage::showColumnMenu);
        // 从「报表组态 → 数据」拖时间项、信号点、设备到列头或格上（eventFilter）。
        m_table->setAcceptDrops(true);
        m_table->viewport()->setAcceptDrops(true);
        m_table->horizontalHeader()->setAcceptDrops(true);
        m_table->horizontalHeader()->viewport()->setAcceptDrops(true);
        m_table->viewport()->installEventFilter(this);
        m_table->horizontalHeader()->viewport()->installEventFilter(this);
        m_dropHighlight = new DropHighlight(m_table->viewport());
        const QKeySequence::StandardKey keys[] = {QKeySequence::Cut, QKeySequence::Copy,
                                                  QKeySequence::Paste};
        for (int i = 0; i < 3; ++i) {
            QShortcut *shortcut = new QShortcut(QKeySequence(keys[i]), m_table);
            shortcut->setContext(Qt::WidgetShortcut);
            connect(shortcut, &QShortcut::activated, this, [this, i]() {
                const QRect area = selectedArea();
                if (i == 1) {
                    copyCells(area);
                } else if (i == 0) {
                    cutCells(area);
                } else if (area.isValid()) {
                    pasteCells(area.top(), area.left());
                }
            });
        }
    }
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(rowHeightFor(m_table->font()));
    // 存档按格摆回同样的网格（只读，行号列号都在）；存档里没有表格时退回原样显示 HTML。
    m_archiveModel = new QStandardItemModel(this);
    m_archiveTable = new QTableView(m_center);
    m_archiveTable->setObjectName(QStringLiteral("report.archiveTable"));
    m_archiveTable->setModel(m_archiveModel);
    m_archiveTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_archiveTable->horizontalHeader()->setDefaultAlignment(Qt::AlignCenter);
    m_archiveTable->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_archiveTable->verticalHeader()->setDefaultSectionSize(
        m_table->verticalHeader()->defaultSectionSize());
    m_archiveView = new QTextBrowser(m_center);
    m_archiveView->setObjectName(QStringLiteral("report.archiveView"));
    m_center->addWidget(m_table);
    m_center->addWidget(m_archiveTable);
    m_center->addWidget(m_archiveView);
    centerLayout->addWidget(m_center, 1);
    // 底部状态条：运行态是缺数与运行时间；编辑态是试算结论、拖放的结果，右边是网格底色的图例。
    QWidget *status = new QWidget(center);
    status->setObjectName(QStringLiteral("ReportStatusRow"));
    QHBoxLayout *statusLayout = row(status);
    statusLayout->setSpacing(gap * 3);
    m_runSummary = new QLabel(status);
    m_runSummary->setObjectName(QStringLiteral("report.summary"));
    m_runSummary->setWordWrap(true);
    ui::TextRoles::apply(m_runSummary, ui::TextRole::Hint);
    statusLayout->addWidget(m_runSummary, 1);
    if (m_design) {
        const int legendTypes[] = {kCellTypeTimeLabel, kCellTypeSignal, kCellTypeFormula};
        const QString legendNames[] = {tr("时间"), tr("信号"), tr("公式")};
        for (int i = 0; i < 3; ++i) {
            statusLayout->addWidget(
                legendItem(ReportGridModel::kindColor(legendTypes[i]), legendNames[i], status));
        }
    }
    centerLayout->addWidget(status);
    split->addWidget(center);
    split->setStretchFactor(split->indexOf(center), 1);
    if (!m_design) {
        split->setStretchFactor(0, 0);
        const int charWidth = QFontMetrics(font()).averageCharWidth();
        split->setSizes(QList<int>() << charWidth * 30 << charWidth * 100);
    }

    connect(m_table->selectionModel(), SIGNAL(currentChanged(QModelIndex,QModelIndex)), this,
            SLOT(onCurrentCellChanged()));
    connect(m_table->selectionModel(), SIGNAL(selectionChanged(QItemSelection,QItemSelection)), this,
            SLOT(onCurrentCellChanged()));
    connect(&m_model, SIGNAL(cellEdited(int,int)), this, SLOT(onCellEdited()));
    connect(
        m_table->horizontalHeader(), &QHeaderView::sectionResized, this,
        [this](int logicalIndex, int, int newSize) {
            if (m_design && m_editable && !m_fittingColumns && logicalIndex >= 0 && newSize > 0) {
                m_document.columnWidths().insert(logicalIndex, newSize);
                setModified(true);
            }
        });
}

/* 网格上方的「格式与统计」条（原右侧属性栏的内容，用户 2026-11-30「组态内的属性窗口貌似冗余无必要」）：
 * 当前格与它的信号，类型、统计或取值、小数位、偏移、合格率限值、加粗与对齐，一行排开；对当前格不适用
 * 的项收起，没有选格时整条不能点。 */
void ReportPage::buildCellBar(QWidget *parent)
{
    const int gap = ui::Metrics::gap();
    m_cellBar = new QWidget(parent);
    m_cellBar->setObjectName(QStringLiteral("ReportCellBar"));
    QHBoxLayout *bar = row(m_cellBar);
    bar->setSpacing(gap * 3);
    m_detailCell = new QLabel(m_cellBar);
    m_detailCell->setObjectName(QStringLiteral("report.cellKey"));
    QFont keyFont = m_detailCell->font();
    keyFont.setBold(true);
    m_detailCell->setFont(keyFont);
    bar->addWidget(m_detailCell);
    m_typeCombo = new QComboBox(m_cellBar);
    m_typeCombo->setObjectName(QStringLiteral("report.cellType"));
    const int types[] = {kCellTypeText, kCellTypeFormula, kCellTypeSignal, kCellTypeTimeLabel,
                         kCellTypeStaticNumber};
    const QString typeNames[] = {tr("文本"), tr("公式"), tr("信号"), tr("时间"), tr("数值")};
    for (int i = 0; i < 5; ++i) {
        m_typeCombo->addItem(typeNames[i], types[i]);
    }
    m_typeRow = labeledRow(tr("类型"), m_typeCombo);
    bar->addWidget(m_typeRow);
    m_signalLabel = new QLabel(m_cellBar);
    m_signalLabel->setObjectName(QStringLiteral("report.signalName"));
    bar->addWidget(m_signalLabel);
    m_valueTypeCombo = new QComboBox(m_cellBar);
    m_valueTypeCombo->setObjectName(QStringLiteral("report.valueType"));
    m_valueTypeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_valueTypeRow = labeledRow(tr("统计"), m_valueTypeCombo);
    bar->addWidget(m_valueTypeRow);
    m_decimalsSpin = new QSpinBox(m_cellBar);
    m_decimalsSpin->setObjectName(QStringLiteral("report.decimals"));
    m_decimalsSpin->setRange(0, 10);
    m_decimalsRow = labeledRow(tr("小数位"), m_decimalsSpin);
    bar->addWidget(m_decimalsRow);
    m_offsetSpin = new QSpinBox(m_cellBar);
    m_offsetSpin->setObjectName(QStringLiteral("report.offset"));
    m_offsetSpin->setRange(-100000, 100000);
    m_offsetRow = labeledRow(tr("偏移"), m_offsetSpin, &m_offsetLabel);
    bar->addWidget(m_offsetRow);
    m_limitRow = new QWidget(m_cellBar);
    QHBoxLayout *limitLayout = row(m_limitRow);
    m_lowLimitSpin = new QDoubleSpinBox(m_limitRow);
    m_lowLimitSpin->setObjectName(QStringLiteral("report.lowLimit"));
    m_lowLimitSpin->setRange(-1e9, 1e9);
    m_lowLimitSpin->setDecimals(2);
    m_upLimitSpin = new QDoubleSpinBox(m_limitRow);
    m_upLimitSpin->setObjectName(QStringLiteral("report.upLimit"));
    m_upLimitSpin->setRange(-1e9, 1e9);
    m_upLimitSpin->setDecimals(2);
    limitLayout->addWidget(new QLabel(tr("合格限值"), m_limitRow));
    limitLayout->addWidget(m_lowLimitSpin);
    limitLayout->addWidget(new QLabel(QStringLiteral("~"), m_limitRow));
    limitLayout->addWidget(m_upLimitSpin);
    bar->addWidget(m_limitRow);

    m_styleRow = new QWidget(m_cellBar);
    QHBoxLayout *styleLayout = row(m_styleRow);
    m_boldButton = new QToolButton(m_styleRow);
    m_boldButton->setObjectName(QStringLiteral("report.bold"));
    m_boldButton->setText(tr("粗"));
    m_boldButton->setCheckable(true);
    m_boldButton->setToolTip(tr("加粗"));
    m_alignLeftButton = new QToolButton(m_styleRow);
    m_alignLeftButton->setText(tr("左"));
    m_alignLeftButton->setCheckable(true);
    m_alignLeftButton->setToolTip(tr("左对齐"));
    m_alignCenterButton = new QToolButton(m_styleRow);
    m_alignCenterButton->setText(tr("中"));
    m_alignCenterButton->setCheckable(true);
    m_alignCenterButton->setToolTip(tr("居中"));
    m_alignRightButton = new QToolButton(m_styleRow);
    m_alignRightButton->setText(tr("右"));
    m_alignRightButton->setCheckable(true);
    m_alignRightButton->setToolTip(tr("右对齐"));
    styleLayout->addWidget(m_boldButton);
    styleLayout->addWidget(m_alignLeftButton);
    styleLayout->addWidget(m_alignCenterButton);
    styleLayout->addWidget(m_alignRightButton);
    bar->addWidget(m_styleRow);
    bar->addStretch(1);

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
    cancelRun();
    m_db = db;
    m_runWorker->useDatabase(db);
    if (!m_design) {
        QString error;
        refreshReportList(&error);
        refreshArchives();
    }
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

bool ReportPage::isTemplate() const
{
    return m_isTemplate;
}

qint64 ReportPage::templateId() const
{
    return m_templateId;
}

void ReportPage::setEditable(bool editable)
{
    m_editable = editable;
    refreshUi();
}

bool ReportPage::isEditable() const
{
    return m_design && m_editable;
}

void ReportPage::setFrameCommands(bool frame)
{
    // 与 buildDesignerBars 里 m_frameActions 的次序一致：保存、撤销、重做。
    const QKeySequence::StandardKey keys[] = {QKeySequence::Save, QKeySequence::Undo,
                                              QKeySequence::Redo};
    for (int i = 0; i < m_frameActions.size(); ++i) {
        m_frameActions.at(i)->setShortcut(frame ? QKeySequence() : QKeySequence(keys[i]));
    }
    for (int i = 0; i < m_frameButtons.size(); ++i) {
        m_frameButtons.at(i)->setVisible(!frame);
    }
}

QWidget *ReportPage::cellBar() const
{
    return m_cellBar;
}

QString ReportPage::pageTitle() const
{
    const QString name = m_document.meta().REPORTNAME.isEmpty() ? tr("未命名报表") : m_document.meta().REPORTNAME;
    return m_isTemplate ? tr("%1（模板）").arg(name) : name;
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
    fitRows();
    syncHeader();
    setModified(true);
    refreshUi();
}

void ReportPage::replaceDocument(const ReportDocument &document, bool modified)
{
    cancelRun();
    m_document = document;
    m_snapshot = document;
    m_hasRun = false;
    m_hasTrial = false;
    m_showingArchive = false;
    m_lastDiagnostics = RunDiagnostics();
    const QDateTime savedBase = m_document.baseDateTime();
    m_queryStartTime = savedBase.isValid() ? QTime(savedBase.time().hour(), savedBase.time().minute(), 0)
                                           : QTime(0, 0);
    m_runSpan = m_document.querySpan();
    m_undo->clear();
    m_model.reload();
    syncTableSpans();
    fitRows();
    syncHeader();
    setModified(modified);
    emit titleChanged();
    refreshArchives();
    refreshUi();
    fitColumns();
}

void ReportPage::syncHeader()
{
    /* 日期的格式跟周期走：日报选到日，月报选到月，年报选到年。 */
    const int type = m_document.reportType();
    m_runDate->setDisplayFormat(type == kReportTypeYearly    ? QStringLiteral("yyyy")
                                : type == kReportTypeMonthly ? QStringLiteral("yyyy-MM")
                                                             : QStringLiteral("yyyy-MM-dd"));
    if (!m_design) {
        return;
    }
    m_detailLock = true;
    m_nameEdit->setText(m_document.meta().REPORTNAME);
    m_periodCombo->setCurrentIndex(qMax(0, m_periodCombo->findData(m_document.reportType())));
    m_axisCombo->setCurrentIndex(qMax(0, m_axisCombo->findData(m_document.timeAxisOrientation())));
    m_detailLock = false;
}

void ReportPage::newReport(const ReportDocument &document)
{
    m_isTemplate = false;
    m_templateId = 0;
    replaceDocument(document, true);
}

bool ReportPage::openReport(qint64 reportId, QString *error)
{
    ReportRepository repo(m_db);
    ReportDocument loaded;
    QStringList warnings;
    if (!repo.loadReport(reportId, &loaded, error, &warnings)) {
        return false;
    }
    m_isTemplate = false;
    m_templateId = 0;
    replaceDocument(loaded, false);
    if (!warnings.isEmpty() && error != nullptr) {
        *error = warnings.join(QLatin1Char('\n'));
    }
    return true;
}

bool ReportPage::openTemplate(qint64 templateId, int reportType, QString *error)
{
    ReportDocument loaded;
    if (!ReportTemplateStore(m_db).load(templateId, reportType, &loaded, error)) {
        return false;
    }
    m_isTemplate = true;
    m_templateId = templateId;
    replaceDocument(loaded, false);
    return true;
}

/* 存好以后：保存给新行分配了编号，撤销不能退回到没有编号的样子；标题跟着变，告诉宿主。 */
void ReportPage::announceSaved()
{
    m_snapshot = m_document;
    m_undo->clear();
    syncHeader();
    setModified(false);
    emit titleChanged();
    refreshHeading();
    if (m_isTemplate) {
        emit templateSaved(m_templateId);
    } else {
        emit reportSaved(m_document.meta().REPORTID);
    }
}

bool ReportPage::saveReport(QString *error)
{
    if (m_isTemplate) {
        qint64 id = m_templateId;
        if (!ReportTemplateStore(m_db).save(m_document, &id, error)) {
            return false;
        }
        m_templateId = id;
    } else if (!ReportRepository(m_db).saveReport(&m_document, error)) {
        return false;
    }
    announceSaved();
    return true;
}

bool ReportPage::saveReportAs(const QString &name, QString *error)
{
    if (m_isTemplate) {
        ReportDocument copy = m_document;
        copy.meta().REPORTNAME = name;
        qint64 id = 0;
        if (!ReportTemplateStore(m_db).save(copy, &id, error)) {
            return false;
        }
        m_document = copy;
        m_templateId = id;
    } else if (!ReportRepository(m_db).saveReportAs(&m_document, name, error)) {
        return false;
    }
    announceSaved();
    return true;
}

bool ReportPage::saveAsTemplate(const QString &name, qint64 *templateId, QString *error)
{
    qint64 id = 0;
    if (!ReportTemplateStore(m_db).save(ReportTemplateStore::templateOf(m_document, name), &id,
                                        error)) {
        return false;
    }
    if (templateId != nullptr) {
        *templateId = id;
    }
    emit templateSaved(id);
    return true;
}

ReportPeriod ReportPage::currentRunPeriod() const
{
    const int type = m_document.reportType();
    const int span = m_runSpan;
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
    cancelRun();
    m_runDate->setDate(period.start().date());
    ReportRunEngine engine(&m_document, m_db);
    const bool ok = engine.run(period, error);
    finishRun(period, engine.diagnostics(), ok);
    return ok;
}

void ReportPage::startRun()
{
    const ReportPeriod period = currentRunPeriod();
    if (m_db == nullptr) {
        QString error;
        if (!runReport(period, &error) && !error.isEmpty()) {
            showNotice(this, QMessageBox::Warning, tr("运行报表"), error);
        }
        return;
    }
    std::shared_ptr<PendingRun> run(new PendingRun(m_document, period));
    m_pendingRun = run;
    m_runTicket = m_runWorker->submit([run](const hisstore::QueryContext &context, QString *error) {
        ReportRunEngine engine(&run->document, context.database());
        const bool ok = engine.run(run->period, error);
        run->diagnostics = engine.diagnostics();
        return ok;
    });
    refreshHeading();
}

bool ReportPage::isRunning() const
{
    return m_runTicket != 0;
}

/* 没回来的后台运行作废（换报表、进设计、同步运行前）。 */
void ReportPage::cancelRun()
{
    m_pendingRun.reset();
    m_runTicket = 0;
}

void ReportPage::onRunFinished(quint64 ticket, bool ok, const QString &error)
{
    if (ticket == 0 || ticket != m_runTicket || m_pendingRun == nullptr) {
        return;
    }
    const std::shared_ptr<PendingRun> run = m_pendingRun;
    cancelRun();
    if (run->reportId != m_document.meta().REPORTID || m_design || m_modified) {
        refreshHeading();
        return;
    }
    // 结果只在运行字段里，设计内容就是交出去的那一份，整份换上。
    m_document = run->document;
    m_model.reload();
    syncTableSpans();
    m_runDate->setDate(run->period.start().date());
    finishRun(run->period, run->diagnostics, ok);
    // 查询的起点和跨度记进库，下次打开沿用（同 NS3000-S）；在后台运行回来以后写，不和查询线程抢库。
    if (m_db != nullptr && run->reportId > 0) {
        QString saveError;
        ReportRepository(m_db).saveQueryParams(run->reportId, run->period.start(),
                                               run->period.isCustomRange() ? run->period.span() : 0,
                                               &saveError);
    }
    if (!ok && !error.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("运行报表"), error);
    }
}

void ReportPage::finishRun(const ReportPeriod &period, const RunDiagnostics &diagnostics, bool ok)
{
    m_lastDiagnostics = diagnostics;
    m_hasRun = true;
    m_lastRunDate = period.start().date();
    m_ranAt = QDateTime::currentDateTime();
    m_showingArchive = false;
    // 运行结果写在单元格的运行字段里，不算设计修改；撤销记录的「之前」跟着换成带结果的这份。
    m_snapshot = m_document;
    refreshUi();
    fitColumns();
    emit runCompleted(ok);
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
    // 结论写在底部状态条：缺数几格、举一格，悬停状态条看全部；各格的试算值在单元格的悬停提示里。
    QStringList reasons;
    int values = 0;
    for (int r = 0; r < m_trial.rowCount(); ++r) {
        for (int c = 0; c < m_trial.colCount(); ++c) {
            const ReportCell &cell = m_trial.cellAt(r, c);
            if (cell.missing || cell.hasError) {
                reasons << tr("%1 %2").arg(cell.cellKey(), cell.runMessage);
            } else if (cell.cellType == kCellTypeSignal) {
                ++values;
            }
        }
    }
    const QString when = tr("试算 %1").arg(m_runDate->date().toString(QStringLiteral("yyyy-MM-dd")));
    if (!ok) {
        setDesignStatus(tr("%1没有算完：%2").arg(when, error != nullptr ? *error : QString()), true);
    } else if (reasons.isEmpty()) {
        setDesignStatus(tr("%1：%2 个信号格都取到数").arg(when).arg(values), false);
    } else {
        setDesignStatus(tr("%1：缺数 %2 格（*），如 %3").arg(when).arg(reasons.size()).arg(reasons.first()),
                        true);
        QStringList shown = reasons.mid(0, kSummaryReasons);
        if (reasons.size() > kSummaryReasons) {
            shown << tr("……另有 %1 格").arg(reasons.size() - kSummaryReasons);
        }
        m_runSummary->setToolTip(shown.join(QLatin1Char('\n')));
    }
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
    return ReportPrinter::print(m_document, !m_design, exportTitle(), printer, error);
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
    if (m_archiveList == nullptr) {
        return;
    }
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
        // 两行：周期，存档时间（到秒，同一分钟存两次也分得开）。左栏窄，一行放不下。
        QListWidgetItem *item = new QListWidgetItem(
            tr("%1\n存于 %2").arg(period, row.DATE_OPER.toString(QStringLiteral("MM-dd hh:mm:ss"))),
            m_archiveList);
        item->setData(kReportIdRole, row.ID);
        item->setToolTip(
            tr("%1，存于 %2，缺数 %3 格")
                .arg(period, row.DATE_OPER.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")))
                .arg(row.ERRCODE));
    }
}

bool ReportPage::openArchive(qint64 archiveId, QString *error)
{
    WEBREPORT row;
    if (!ReportArchive(m_db).loadArchive(archiveId, &row, error)) {
        return false;
    }
    const QString html = QString::fromUtf8(row.WEBFILE);
    if (!showArchiveGrid(html)) {
        m_archiveView->setHtml(html);
    }
    for (int i = 0; i < m_archiveList->count(); ++i) {
        if (m_archiveList->item(i)->data(kReportIdRole).toLongLong() == archiveId) {
            m_archiveList->setCurrentRow(i);
            break;
        }
    }
    m_archiveTitle = tr("%1 %2（存档）")
                         .arg(m_document.meta().REPORTNAME,
                              ReportPeriod(m_document.reportType(), row.DATE_BEGIN.date()).title());
    m_archiveNote = tr("这是 %1 存的档，缺数 %2 格；点左边的报表名回到运行结果。")
                        .arg(row.DATE_OPER.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss")))
                        .arg(row.ERRCODE);
    m_showingArchive = true;
    refreshUi();
    return true;
}

/*
 * 存档（WEBREPORT.WEBFILE，存的是 HTML）按格摆回网格，同运行结果一样带行号列号：用 QTextDocument
 * 解析，取第一张表的文字、对齐、字形、底色和合并；网格至少同报表一样大。存档里没有表格（旧系统
 * 写的别的内容）时返回 false。
 */
bool ReportPage::showArchiveGrid(const QString &html)
{
    QTextDocument document;
    document.setHtml(html);
    const QTextTable *table = firstTable(document);
    m_archiveModel->clear();
    m_archiveTable->clearSpans();
    if (table == nullptr) {
        return false;
    }
    m_archiveModel->setRowCount(qMax(table->rows(), m_model.rowCount()));
    m_archiveModel->setColumnCount(qMax(table->columns(), m_model.columnCount()));
    QStringList letters;
    for (int col = 0; col < m_archiveModel->columnCount(); ++col) {
        letters << ReportCell::colLetter(col);
    }
    m_archiveModel->setHorizontalHeaderLabels(letters);
    // 存档里用了大字号（标题）的行按最大的字加高，同运行结果的网格。
    QVector<int> rowHeights(m_archiveModel->rowCount(), rowHeightFor(m_archiveTable->font()));
    for (int row = 0; row < table->rows(); ++row) {
        for (int col = 0; col < table->columns(); ++col) {
            const QTextTableCell cell = table->cellAt(row, col);
            if (cell.row() != row || cell.column() != col) {
                continue; // 合并区里被盖住的格
            }
            QStandardItem *item = archiveItem(cell, m_archiveTable->font());
            m_archiveModel->setItem(row, col, item);
            if (cell.rowSpan() > 1 || cell.columnSpan() > 1) {
                m_archiveTable->setSpan(row, col, cell.rowSpan(), cell.columnSpan());
            }
            if (cell.rowSpan() == 1 && item->data(Qt::FontRole).isValid()) {
                rowHeights[row] = qMax(rowHeights.at(row), rowHeightFor(item->font()));
            }
        }
    }
    for (int row = 0; row < rowHeights.size(); ++row) {
        m_archiveTable->setRowHeight(row, rowHeights.at(row));
    }
    fitColumnWidths(m_archiveTable, m_document.columnWidths());
    return true;
}

bool ReportPage::showingArchive() const
{
    return m_showingArchive;
}

QString ReportPage::exportTitle() const
{
    if (!m_hasRun || m_design) {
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
    if (m_design) {
        m_heading->setText(m_isTemplate ? tr("%1（模板）").arg(m_document.meta().REPORTNAME)
                                        : m_document.meta().REPORTNAME);
        m_runSummary->setText(m_designStatus);
        if (m_designStatusAlarm) {
            ui::StatusColors::apply(m_runSummary, ui::StatusTone::Alarm, true);
        } else {
            ui::StatusColors::apply(m_runSummary, ui::StatusTone::Normal, true);
            ui::TextRoles::apply(m_runSummary, ui::TextRole::Hint);
        }
        return;
    }
    m_runSummary->setToolTip(QString());
    // 看存档时下面一行写存档时间和缺数。
    if (m_showingArchive) {
        m_heading->setText(m_archiveTitle);
        m_runSummary->setText(m_archiveNote);
        return;
    }
    // 离开存档时左边存档表的选中也一起去掉，免得看着像还在看存档。
    m_archiveList->clearSelection();
    m_archiveList->setCurrentItem(nullptr);
    m_heading->setText(exportTitle());
    if (m_runTicket != 0) {
        m_runSummary->setText(tr("正在运行……"));
        return;
    }
    if (!m_hasRun) {
        m_runSummary->setText(tr("选好日期后点「运行」（F5）。"));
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
        refreshUi();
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
        refreshUi();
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
        refreshUi();
    }
    return filled;
}

int ReportPage::clearSelectionBindings(const QRect &area)
{
    const int cleared = ReportSignalMapper::clearBindings(&m_document, area);
    if (cleared > 0) {
        m_model.refresh();
        recordEdit(tr("清空选区"));
        refreshUi();
    }
    return cleared;
}

bool ReportPage::insertLines(bool rows, int index, int count)
{
    if (!m_design || !m_editable
        || !(rows ? m_document.insertRows(index, count) : m_document.insertColumns(index, count))) {
        return false;
    }
    m_model.reload();
    syncTableSpans();
    fitRows();
    recordEdit(rows ? tr("插入行") : tr("插入列"));
    refreshUi();
    return true;
}

bool ReportPage::removeLines(bool rows, int index, int count)
{
    if (!m_design || !m_editable
        || !(rows ? m_document.removeRows(index, count) : m_document.removeColumns(index, count))) {
        return false;
    }
    m_model.reload();
    syncTableSpans();
    fitRows();
    recordEdit(rows ? tr("删除行") : tr("删除列"));
    refreshUi();
    return true;
}

bool ReportPage::copyCells(const QRect &area)
{
    if (!area.intersects(QRect(0, 0, m_document.colCount(), m_document.rowCount()))) {
        return false;
    }
    const ReportDocument block = m_document.copyArea(area);
    CellClip &clip = cellClip();
    clip.block = block;
    clip.origin = QPoint(qMax(0, area.left()), qMax(0, area.top()));
    clip.token = QUuid::createUuid().toByteArray();
    QStringList lines;
    for (int r = 0; r < block.rowCount(); ++r) {
        QStringList fields;
        for (int c = 0; c < block.colCount(); ++c) {
            const ReportCell &cell = block.cellAt(r, c);
            fields.append(cell.cellType == kCellTypeFormula ? cell.formula : cell.runDisplay());
        }
        lines.append(fields.join(QLatin1Char('\t')));
    }
    QMimeData *data = new QMimeData;
    data->setText(lines.join(QLatin1Char('\n')));
    data->setData(QLatin1String(kClipMime), clip.token);
    QApplication::clipboard()->setMimeData(data);
    return true;
}

bool ReportPage::cutCells(const QRect &area)
{
    if (!m_design || !m_editable || !copyCells(area)) {
        return false;
    }
    const QRect target =
        area.intersected(QRect(0, 0, m_document.colCount(), m_document.rowCount()));
    for (int r = target.top(); r <= target.bottom(); ++r) {
        for (int c = target.left(); c <= target.right(); ++c) {
            m_document.cellAt(r, c).clearKeepingStyle();
        }
    }
    m_model.refresh();
    recordEdit(tr("剪切"));
    refreshUi();
    return true;
}

bool ReportPage::pasteCells(int row, int col)
{
    if (!m_design || !m_editable) {
        return false;
    }
    const QMimeData *data = QApplication::clipboard()->mimeData();
    if (data == nullptr) {
        return false;
    }
    const CellClip &clip = cellClip();
    const bool ours = !clip.token.isEmpty() && data->data(QLatin1String(kClipMime)) == clip.token;
    ReportDocument block = ours ? clip.block : ReportDocument();
    const QPoint from = ours ? clip.origin : QPoint(col, row);
    if ((!ours && !textBlock(data->text(), &block))
        || m_document.pasteArea(block, from.y(), from.x(), row, col) == 0) {
        return false;
    }
    m_model.reload();
    syncTableSpans();
    fitRows();
    recordEdit(tr("粘贴"));
    refreshUi();
    return true;
}

bool ReportPage::mergeSelection(const QRect &area)
{
    if (!m_document.mergeCells(area)) {
        return false;
    }
    syncTableSpans();
    recordEdit(tr("合并单元格"));
    refreshUi();
    return true;
}

bool ReportPage::unmergeSelection(const QRect &area)
{
    if (!m_document.unmergeCells(area)) {
        return false;
    }
    syncTableSpans();
    recordEdit(tr("拆分单元格"));
    refreshUi();
    return true;
}

bool ReportPage::toggleQueryRangeCell(int row, int col)
{
    if (!m_document.contains(row, col)) {
        return false;
    }
    if (m_document.showQueryRange() && m_document.queryRangeCell() == QPoint(col, row)) {
        m_document.setShowQueryRange(false);
    } else {
        m_document.setQueryRangeCell(row, col);
        m_document.setShowQueryRange(true);
    }
    m_model.refresh();
    recordEdit(tr("改查询时段格"));
    refreshUi();
    return true;
}

bool ReportPage::refreshReportList(QString *error)
{
    m_reports.clear();
    // 编辑态没有清单，报表列在组态工具的导航里。
    if (m_reportTree == nullptr) {
        return true;
    }
    m_reportTree->clear();
    if (m_db == nullptr) {
        m_listHint->setText(tr("没有连接配置库。"));
        m_listHint->setVisible(true);
        return true;
    }
    ReportRepository repo(m_db);
    QList<ReportSite> sites;
    if (!repo.listReports(&m_reports, error) || !repo.listSites(&sites, error)) {
        m_listHint->setText(tr("读报表清单失败：%1").arg(*error));
        m_listHint->setVisible(true);
        return false;
    }
    // 同原报表工具的树：厂站 → 日报、月报、年报 → 报表；空的分组不显示。
    const QList<ReportSiteGroup> groups = groupReportsBySite(sites, m_reports);
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    for (int g = 0; g < groups.size(); ++g) {
        QTreeWidgetItem *site = new QTreeWidgetItem(m_reportTree);
        site->setText(0, groups.at(g).SITENAME);
        site->setFlags(Qt::ItemIsEnabled);
        for (int t = 0; t < 3; ++t) {
            QTreeWidgetItem *group = new QTreeWidgetItem(site);
            group->setText(0, reportTypeTitle(types[t]));
            group->setFlags(Qt::ItemIsEnabled);
            const QList<ReportSummary> &reports = groups.at(g).reports;
            for (int i = 0; i < reports.size(); ++i) {
                if (reports.at(i).REPORTTYPE != types[t]) {
                    continue;
                }
                QTreeWidgetItem *item = new QTreeWidgetItem(group);
                item->setText(0, reports.at(i).legacy
                                     ? tr("%1（旧版）").arg(reports.at(i).REPORTNAME)
                                     : reports.at(i).REPORTNAME);
                item->setData(0, kReportIdRole, reports.at(i).REPORTID);
                item->setToolTip(0, tr("编号 %1").arg(reports.at(i).REPORTID));
            }
            group->setHidden(group->childCount() == 0);
        }
        site->setHidden(groups.at(g).reports.isEmpty());
    }
    m_reportTree->expandAll();
    m_listHint->setText(tr("配置库里还没有报表。"));
    m_listHint->setVisible(m_reports.isEmpty());
    return true;
}

void ReportPage::filterReports(const QString &text)
{
    for (int s = 0; s < m_reportTree->topLevelItemCount(); ++s) {
        QTreeWidgetItem *site = m_reportTree->topLevelItem(s);
        bool siteShown = false;
        for (int g = 0; g < site->childCount(); ++g) {
            QTreeWidgetItem *group = site->child(g);
            bool any = false;
            for (int i = 0; i < group->childCount(); ++i) {
                const bool shown =
                    text.isEmpty() || group->child(i)->text(0).contains(text, Qt::CaseInsensitive);
                group->child(i)->setHidden(!shown);
                any = any || shown;
            }
            group->setHidden(!any);
            siteShown = siteShown || any;
        }
        site->setHidden(!siteShown);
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

void ReportPage::refreshUi()
{
    QWidget *archivePage = m_archiveModel->columnCount() > 0
                               ? static_cast<QWidget *>(m_archiveTable)
                               : static_cast<QWidget *>(m_archiveView);
    m_center->setCurrentWidget(m_showingArchive ? archivePage : m_table);
    // 看存档时打印、导出、存档对着的是运行结果，先不让点。
    for (int i = 0; i < m_runOutputs.size(); ++i) {
        m_runOutputs.at(i)->setEnabled(!m_showingArchive);
    }
    const bool editing = m_design && m_editable;
    m_table->setEditTriggers(editing ? QAbstractItemView::AllEditTriggers
                                     : QAbstractItemView::NoEditTriggers);
    if (m_design) {
        for (int i = 0; i < m_editors.size(); ++i) {
            m_editors.at(i)->setEnabled(m_editable);
        }
        // 模板不带信号关联，另存为模板也只对报表。
        m_pickButton->setEnabled(editing && !m_isTemplate);
        m_saveAsTemplateButton->setEnabled(editing && !m_isTemplate);
        bool blank = true;
        for (int row = 0; row < m_document.rowCount() && blank; ++row) {
            for (int col = 0; col < m_document.colCount(); ++col) {
                if (!m_document.cellAt(row, col).isBlank()) {
                    blank = false;
                    break;
                }
            }
        }
        m_sheetHint->setVisible(blank && editing);
    }
    refreshHeading();
    refreshDetail();
}

/* 右栏属性。选中多格时只留能一起改的两项（取值、小数位），改动用到选中的每个适用的格。 */
void ReportPage::refreshDetail()
{
    if (!m_design) {
        return;
    }
    const ReportCell *cell = currentCell();
    const int selected = m_table->selectionModel()->selectedIndexes().size();
    const bool batch = selected > 1;
    m_detailLock = true;
    refreshFormulaBar(cell, batch);
    m_cellBar->setEnabled(cell != nullptr);
    if (cell == nullptr) {
        // 没选格时只留「未选单元格」，不摆一排不能点的空框。
        m_detailCell->setText(tr("未选单元格"));
        QWidget *const rows[] = {m_typeRow,   m_signalLabel, m_valueTypeRow, m_decimalsRow,
                                 m_offsetRow, m_limitRow,    m_styleRow};
        for (QWidget *rowWidget : rows) {
            rowWidget->setVisible(false);
        }
        m_detailLock = false;
        return;
    }
    const int type = cell->cellType;
    m_detailCell->setText(batch ? tr("选中 %1 格").arg(selected) : cell->cellKey());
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
        field->setEnabled(m_editable);
    }
    m_detailLock = false;
}

/* 公式栏：文字、公式、数值格在这里改；信号格、时间格和多选时不在这里改，提示说明从哪里改。 */
void ReportPage::refreshFormulaBar(const ReportCell *cell, bool batch)
{
    const int type = cell != nullptr ? cell->cellType : kCellTypeText;
    const bool fixed = type == kCellTypeSignal || type == kCellTypeTimeLabel;
    m_contentEdit->setEnabled(cell != nullptr && m_editable && !batch && !fixed);
    if (cell == nullptr || batch) {
        m_contentEdit->clear();
    } else {
        m_contentEdit->setText(type == kCellTypeFormula ? cell->formula : cell->text);
    }
    if (batch) {
        m_contentEdit->setPlaceholderText(tr("选中了多个格，内容逐格改"));
    } else if (cell != nullptr && type == kCellTypeSignal) {
        m_contentEdit->setPlaceholderText(tr("信号格，换信号拖「数据」页签的信号到列上或用「信号关联…」"));
    } else if (cell != nullptr && type == kCellTypeTimeLabel) {
        m_contentEdit->setPlaceholderText(tr("时间格，换时段拖「数据」页签的时间项或用「时间关联…」"));
    } else {
        m_contentEdit->setPlaceholderText(contentHint());
    }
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

/* 列宽按内容量（查看时量结果，设计时量设计内容）；若工作簿保存了显式列宽则优先沿用。 */
void ReportPage::fitColumns()
{
    m_fittingColumns = true;
    fitColumnWidths(m_table, m_document.columnWidths());
    m_fittingColumns = false;
}

/* 格里用了大字号（模板的标题）的行按最大的字加高，其余 1.6 倍字高；合并到几行的格不算。 */
void ReportPage::fitRows()
{
    const int base = rowHeightFor(m_table->font());
    for (int row = 0; row < m_document.rowCount(); ++row) {
        int height = base;
        for (int col = 0; col < m_document.colCount(); ++col) {
            const ReportCell &cell = m_document.cellAt(row, col);
            if (cell.fontSize > 0 && m_document.spanAt(row, col).rowSpan <= 1) {
                QFont font = m_table->font();
                font.setPointSize(cell.fontSize);
                font.setBold(cell.bold);
                height = qMax(height, rowHeightFor(font));
            }
        }
        if (m_table->rowHeight(row) != height) {
            m_table->setRowHeight(row, height);
        }
    }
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
    refreshUi();
}

void ReportPage::onTypeChanged(int index)
{
    ReportCell *cell = currentCell();
    if (m_detailLock || index < 0 || !m_editable || cell == nullptr) {
        return;
    }
    cell->cellType = m_typeCombo->itemData(index).toInt();
    if (cell->cellType == kCellTypeFormula && cell->formula.isEmpty()) {
        cell->formula = cell->text.startsWith(QLatin1Char('=')) ? cell->text : QStringLiteral("=");
    }
    m_model.refresh();
    recordEdit(tr("改类型"));
    refreshUi();
}

void ReportPage::onContentEdited()
{
    const QModelIndex current = m_table->currentIndex();
    if (m_detailLock || !m_editable || !current.isValid()) {
        return;
    }
    m_model.setData(current, m_contentEdit->text(), Qt::EditRole);
}

void ReportPage::onValueTypeChanged(int index)
{
    if (m_detailLock || index < 0 || !m_editable) {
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
    if (m_detailLock || !m_editable || cell == nullptr || cell->cellType != kCellTypeSignal) {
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
    if (m_detailLock || !m_editable || cell == nullptr) {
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
    if (m_detailLock || !m_editable) {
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
    if (m_detailLock || !m_editable || cell == nullptr) {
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

void ReportPage::onReportActivated(qint64 reportId)
{
    if (reportId == m_document.meta().REPORTID) {
        if (m_showingArchive) {
            m_showingArchive = false;
            refreshUi();
        }
        return;
    }
    QString error;
    if (!openReport(reportId, &error)) {
        showNotice(this, QMessageBox::Warning, tr("打开报表"), error);
        return;
    }
    if (!error.isEmpty()) {
        showNotice(this, QMessageBox::Information, tr("打开报表"), error);
    }
    // 同原报表工具的运行程序：打开报表就召唤一次当前周期的数据（rpt-window.md 第 2.1 节）。
    if (m_role == Role::Viewer) {
        startRun();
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
    dialog.setLabelText(m_isTemplate ? tr("新模板的名称：") : tr("新报表的名称："));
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

void ReportPage::onSaveAsTemplateClicked()
{
    QInputDialog dialog(this);
    dialog.setWindowTitle(tr("另存为模板"));
    dialog.setLabelText(tr("模板的名称（信号关联不带进模板）："));
    dialog.setTextValue(tr("%1模板").arg(m_document.meta().REPORTNAME));
    dialog.setOkButtonText(tr("保存"));
    dialog.setCancelButtonText(tr("取消"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QString error;
    if (!saveAsTemplate(dialog.textValue(), nullptr, &error)) {
        showNotice(this, QMessageBox::Warning, tr("另存为模板失败"), error);
    }
}

/* 同原报表工具的运行程序：每次运行前从库里重读报表定义，组态工具里改完不用重开窗口。 */
void ReportPage::onRunClicked()
{
    const qint64 reportId = m_document.meta().REPORTID;
    if (m_db != nullptr && reportId > 0) {
        ReportDocument fresh;
        QString reloadError;
        if (ReportRepository(m_db).loadReport(reportId, &fresh, &reloadError)) {
            m_document = fresh;
            m_snapshot = fresh;
            m_model.reload();
            syncTableSpans();
            fitRows();
        }
    }
    startRun();
}

/* 运行态的「时段…」，同原工具召唤数据的查询时间设置：起始时分（日报）和时间区段。时间区段运行后
 * 记进 REPORTINFOU.OFFSETTIME，下次打开沿用。 */
void ReportPage::onQueryOptionsClicked()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("查询时段"));
    QFormLayout *form = new QFormLayout(&dialog);
    const int type = m_document.reportType();
    QTimeEdit *startTime = new QTimeEdit(m_queryStartTime, &dialog);
    startTime->setDisplayFormat(QStringLiteral("HH:mm"));
    startTime->setEnabled(type == kReportTypeDaily);
    QSpinBox *spanSpin = new QSpinBox(&dialog);
    spanSpin->setRange(0, type == kReportTypeMonthly ? 31 : (type == kReportTypeYearly ? 12 : 25));
    spanSpin->setSpecialValueText(tr("整个周期"));
    spanSpin->setSuffix(type == kReportTypeMonthly  ? tr(" 天")
                        : type == kReportTypeYearly ? tr(" 个月")
                                                    : tr(" 小时"));
    spanSpin->setValue(m_runSpan);
    form->addRow(tr("起始时分（日报）"), startTime);
    form->addRow(tr("时间区段"), spanSpin);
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
    m_runSpan = spanSpin->value();
}

/* 编辑态的「报表设置…」：网格大小，统计口径和整点分钟偏移，打印份数与自动打印（运行态的值班
 * 工作站按它自动打印上一期）。 */
void ReportPage::onReportSettingsClicked()
{
    QDialog dialog(this);
    dialog.setWindowTitle(tr("报表设置"));
    QFormLayout *form = new QFormLayout(&dialog);
    QSpinBox *rows = new QSpinBox(&dialog);
    rows->setRange(1, ReportDocument::kMaxRows);
    rows->setValue(m_document.rowCount());
    QSpinBox *cols = new QSpinBox(&dialog);
    cols->setRange(1, ReportDocument::kMaxCols);
    cols->setValue(m_document.colCount());
    QComboBox *statModeCombo = new QComboBox(&dialog);
    statModeCombo->addItem(tr("全部有效采样点（默认）"), kStatModeFullSamples);
    statModeCombo->addItem(tr("仅按 24 个整点值统计"), kStatModeHourlyClock);
    statModeCombo->setCurrentIndex(qMax(0, statModeCombo->findData(m_document.maxMinMode())));
    QSpinBox *minOffSpin = new QSpinBox(&dialog);
    minOffSpin->setRange(0, 59);
    minOffSpin->setValue(m_document.minutesOffset());
    minOffSpin->setEnabled(m_document.reportType() == kReportTypeDaily);
    QSpinBox *copies = new QSpinBox(&dialog);
    copies->setRange(1, 99);
    copies->setValue(m_document.printCopies());
    QCheckBox *automatic = new QCheckBox(tr("到时间自动打印上一期"), &dialog);
    automatic->setChecked(m_document.autoPrint());
    automatic->setToolTip(
        tr("日报每天、月报每月 1 日、年报每年 1 月 1 日到这个时间打印上一期，打完自动"
           "存档；由打开了自动打印的值班工作站负责。"));
    QTimeEdit *time = new QTimeEdit(m_document.printTime(), &dialog);
    time->setDisplayFormat(QStringLiteral("HH:mm"));
    time->setEnabled(automatic->isChecked());
    connect(automatic, &QCheckBox::toggled, time, &QWidget::setEnabled);
    form->addRow(tr("行数"), rows);
    form->addRow(tr("列数"), cols);
    form->addRow(tr("极值/均值口径"), statModeCombo);
    form->addRow(tr("整点分钟偏移（分）"), minOffSpin);
    form->addRow(tr("打印份数"), copies);
    form->addRow(QString(), automatic);
    form->addRow(tr("打印时间"), time);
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
    const bool resized =
        rows->value() != m_document.rowCount() || cols->value() != m_document.colCount();
    if (!resized && statModeCombo->currentData().toInt() == m_document.maxMinMode()
        && minOffSpin->value() == m_document.minutesOffset()
        && copies->value() == m_document.printCopies()
        && automatic->isChecked() == m_document.autoPrint()
        && time->time() == m_document.printTime()) {
        return;
    }
    m_document.resize(rows->value(), cols->value());
    m_document.setMaxMinMode(statModeCombo->currentData().toInt());
    m_document.setMinutesOffset(minOffSpin->value());
    m_document.setPrintCopies(copies->value());
    m_document.setAutoPrint(automatic->isChecked());
    m_document.setPrintTime(time->time());
    if (resized) {
        m_model.reload();
        syncTableSpans();
        fitRows();
    }
    recordEdit(tr("改报表设置"));
    refreshUi();
}

void ReportPage::onPickSignals()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("信号关联"), tr("先在表格里选一块区域。"));
        return;
    }
    QList<HTDAYSTORE> all;
    QString error;
    if (!registrations(&all, &error)) {
        showNotice(this, QMessageBox::Warning, tr("信号关联"), error);
        return;
    }
    if (all.isEmpty()) {
        showNotice(this, QMessageBox::Information, tr("信号关联"),
                   tr("还没有登记历史存储的信号。"));
        return;
    }
    // 标题写出选区，同原工具的信号关联对话框。
    SignalPickerDialog dialog(all, this, m_document.reportType());
    dialog.setWindowTitle(tr("信号关联 %1").arg(areaText(area)));
    if (dialog.exec() != QDialog::Accepted || !dialog.hasSignal()) {
        return;
    }
    // 同原工具（SigDialog）：选区有几列（纵向时间轴；横向是几行）就从选的信号起按所在设备的
    // 信号表往后取几个，一列（行）一个；信号不够时一个都不关联，不止一个时先列出来确认。
    const QRect target =
        area.intersected(QRect(0, 0, m_document.colCount(), m_document.rowCount()));
    const bool vertical = m_document.timeAxisOrientation() == kTimeAxisVertical;
    const int lanes = vertical ? target.width() : target.height();
    int available = 0;
    const QList<HTDAYSTORE> chosen = dialog.signalsFrom(lanes, &available);
    const HTDAYSTORE first = dialog.signal();
    if (chosen.size() < lanes) {
        showNotice(this, QMessageBox::Warning, tr("信号关联"),
                   tr("选中了 %1 %2，需要 %1 个信号；设备「%3」从「%4」往后只有 %5 个。")
                       .arg(lanes)
                       .arg(vertical ? tr("列") : tr("行"))
                       .arg(first.EQUIPNAME, first.SIGNAME)
                       .arg(available));
        return;
    }
    if (lanes > 1
        && !askConfirm(this, tr("信号关联"), signalPlan(target, vertical, chosen), tr("关联"))) {
        return;
    }
    mapStatSignals(target, chosen, dialog.statType(), dialog.startOffset(), dialog.decimals(),
                   dialog.hasLimits(), dialog.upLimit(), dialog.hasLimits(), dialog.lowLimit());
}

/* 时间关联，同原工具：选一列（竖排）或一行（横排），日报选小时或 15 分钟，设从第几个时段开始。 */
void ReportPage::onTimeAssociation()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("时间关联"), tr("先在表格里选一块区域。"));
        return;
    }
    const int type = m_document.reportType();
    QDialog dialog(this);
    dialog.setWindowTitle(tr("时间关联 %1").arg(areaText(area)));
    QFormLayout *form = new QFormLayout(&dialog);
    QComboBox *unit = new QComboBox(&dialog);
    unit->setObjectName(QStringLiteral("report.timeUnit"));
    unit->addItem(tr("小时"), false);
    unit->addItem(tr("15 分钟"), true);
    unit->setEnabled(type == kReportTypeDaily);
    QSpinBox *start = new QSpinBox(&dialog);
    start->setObjectName(QStringLiteral("report.timeStart"));
    start->setRange(0, type == kReportTypeMonthly ? 30 : type == kReportTypeYearly ? 11 : 95);
    start->setToolTip(tr("第一格是第几个时段，从 0 起"));
    form->addRow(tr("时间单位（日报）"), unit);
    form->addRow(tr("时间偏移量"), start);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("设置"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    form->addRow(buttons);
    connect(buttons, SIGNAL(accepted()), &dialog, SLOT(accept()));
    connect(buttons, SIGNAL(rejected()), &dialog, SLOT(reject()));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    fillTimeAxis(area, start->value(), unit->currentData().toBool());
}

void ReportPage::onTableMenu(const QPoint &pos)
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        return;
    }
    QMenu menu(this);
    QAction *cut = menu.addAction(tr("剪切"), [this, area]() { cutCells(area); });
    menu.addAction(tr("复制"), [this, area]() { copyCells(area); });
    QAction *paste =
        menu.addAction(tr("粘贴"), [this, area]() { pasteCells(area.top(), area.left()); });
    menu.addSeparator();
    QAction *insertRow = menu.addAction(tr("插入 %1 行").arg(area.height()), [this, area]() {
        insertLines(true, area.top(), area.height());
    });
    QAction *removeRow =
        menu.addAction(tr("删除第 %1～%2 行").arg(area.top() + 1).arg(area.bottom() + 1),
                       [this, area]() { removeLines(true, area.top(), area.height()); });
    QAction *insertCol = menu.addAction(tr("插入 %1 列").arg(area.width()), [this, area]() {
        insertLines(false, area.left(), area.width());
    });
    QAction *removeCol = menu.addAction(
        tr("删除 %1～%2 列")
            .arg(ReportCell::colLetter(area.left()), ReportCell::colLetter(area.right())),
        [this, area]() { removeLines(false, area.left(), area.width()); });
    const QList<QAction *> edits = QList<QAction *>() << cut << paste << insertRow << removeRow
                                                      << insertCol << removeCol;
    for (int i = 0; i < edits.size(); ++i) {
        edits.at(i)->setEnabled(m_editable);
    }
    menu.exec(m_table->viewport()->mapToGlobal(pos));
}

void ReportPage::onQueryRangeCell()
{
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid()) {
        showNotice(this, QMessageBox::Information, tr("查询时段格"), tr("先在表格里选一格。"));
        return;
    }
    toggleQueryRangeCell(current.row(), current.column());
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
    if (!ReportExporter::exportCsv(m_document, !m_design, path, &error)) {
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
    if (!ReportExporter::exportHtml(m_document, !m_design, exportTitle(), path, &error)) {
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
    if (!ReportExporter::exportPdf(m_document, !m_design, exportTitle(), path, &error)) {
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

void ReportPage::setDesignStatus(const QString &text, bool alarm)
{
    m_designStatus = text;
    m_designStatusAlarm = alarm;
    m_runSummary->setToolTip(QString());
    refreshHeading();
}

QString ReportPage::cellToolTip(int row, int col) const
{
    if (!m_document.contains(row, col)) {
        return QString();
    }
    QStringList lines;
    const QString design = m_model.data(m_model.index(row, col), Qt::ToolTipRole).toString();
    if (!design.isEmpty()) {
        lines << design;
    }
    if (m_hasTrial && m_trial.contains(row, col)) {
        const ReportCell &tried = m_trial.cellAt(row, col);
        if (tried.cellType == kCellTypeSignal || tried.cellType == kCellTypeFormula
            || tried.missing || tried.hasError) {
            lines << tr("试算：%1").arg(trialText(row, col));
        }
    }
    return lines.join(QLatin1Char('\n'));
}

bool ReportPage::eventFilter(QObject *watched, QEvent *event)
{
    const bool grid = m_design && watched == m_table->viewport();
    const bool header = m_design && watched == m_table->horizontalHeader()->viewport();
    if (!grid && !header) {
        return QWidget::eventFilter(watched, event);
    }
    switch (event->type()) {
    case QEvent::ToolTip: {
        if (!grid) {
            break;
        }
        const QHelpEvent *help = static_cast<QHelpEvent *>(event);
        const QModelIndex index = m_table->indexAt(help->pos());
        const QString tip = index.isValid() ? cellToolTip(index.row(), index.column()) : QString();
        if (tip.isEmpty()) {
            QToolTip::hideText();
        } else {
            QToolTip::showText(help->globalPos(), tip, m_table->viewport());
        }
        return true;
    }
    case QEvent::DragEnter:
    case QEvent::DragMove: {
        QDragMoveEvent *drag = static_cast<QDragMoveEvent *>(event);
        ReportDropPayload payload;
        int col = -1;
        int row = -1;
        if (!decodeDropPayload(drag->mimeData(), &payload)) {
            return false;
        }
        // 进来时先接住，之后经过不能放的地方再拒（光标变禁止，状态条写原因），离开时恢复。
        if (event->type() == QEvent::DragEnter) {
            drag->acceptProposedAction();
        }
        QString why;
        if (!dropTarget(watched, drag->pos(), &col, &row) || !canDropPayload(payload, &why)) {
            hideDropHighlight();
            m_runSummary->setText(why.isEmpty() ? tr("拖到网格的列头或格上") : why);
            ui::StatusColors::apply(m_runSummary, ui::StatusTone::Alarm, true);
            drag->ignore();
            return true;
        }
        const int span = payload.isTime ? 1 : dropColumnSpan(payload);
        showDropHighlight(col, span);
        m_runSummary->setText(
            payload.isTime
                ? tr("松开：%1 → %2 列").arg(sourceTimeTitle(payload.timeKind),
                                            ReportCell::colLetter(col))
                : span == 1
                      ? tr("松开：%1 → %2 列")
                            .arg(payload.signalList.first().SIGNAME, ReportCell::colLetter(col))
                      : tr("松开：%1 个信号 → %2～%3 列")
                            .arg(payload.signalList.size())
                            .arg(ReportCell::colLetter(col), ReportCell::colLetter(col + span - 1)));
        ui::StatusColors::apply(m_runSummary, ui::StatusTone::Normal, true);
        drag->setDropAction(Qt::CopyAction);
        drag->accept();
        return true;
    }
    case QEvent::DragLeave:
        hideDropHighlight();
        refreshHeading();
        return true;
    case QEvent::Drop: {
        QDropEvent *drop = static_cast<QDropEvent *>(event);
        hideDropHighlight();
        ReportDropPayload payload;
        int col = -1;
        int row = -1;
        QString message;
        if (decodeDropPayload(drop->mimeData(), &payload)
            && dropTarget(watched, drop->pos(), &col, &row)
            && dropPayload(payload, col, row, &message)) {
            drop->setDropAction(Qt::CopyAction);
            drop->accept();
        } else {
            setDesignStatus(message, true);
            drop->ignore();
        }
        return true;
    }
    default:
        break;
    }
    return QWidget::eventFilter(watched, event);
}

bool ReportPage::dropTarget(QObject *watched, const QPoint &viewPos, int *col, int *row) const
{
    QHeaderView *header = m_table->horizontalHeader();
    if (watched == header->viewport()) {
        *col = header->logicalIndexAt(viewPos.x());
        *row = -1;
    } else {
        *col = m_table->columnAt(viewPos.x());
        *row = m_table->rowAt(viewPos.y());
    }
    // 放在最后一列右边的空白处：从新的一列起。
    if (*col < 0 && viewPos.x() > 0) {
        *col = m_document.colCount();
    }
    return *col >= 0;
}

void ReportPage::showDropHighlight(int col, int span)
{
    if (m_dropHighlight == nullptr) {
        return;
    }
    QHeaderView *header = m_table->horizontalHeader();
    const int count = header->count();
    const int defaultWidth = header->defaultSectionSize();
    const int left = col < count ? header->sectionViewportPosition(col)
                                 : (count > 0 ? header->sectionViewportPosition(count - 1)
                                                    + header->sectionSize(count - 1)
                                              : 0);
    int width = 0;
    for (int c = col; c < col + qMax(1, span); ++c) {
        width += c < count ? header->sectionSize(c) : defaultWidth;
    }
    m_dropHighlight->setGeometry(left, 0, width, m_table->viewport()->height());
    m_dropHighlight->show();
    m_dropHighlight->raise();
}

void ReportPage::hideDropHighlight()
{
    if (m_dropHighlight != nullptr) {
        m_dropHighlight->hide();
    }
}

bool ReportPage::canDropPayload(const ReportDropPayload &payload, QString *why) const
{
    if (!m_design || !m_editable) {
        *why = tr("只读：登录维护角色后才能改报表");
        return false;
    }
    if (m_document.timeAxisOrientation() != kTimeAxisVertical) {
        *why = tr("时间轴横向的报表不按列拖放，用「时间关联…」「信号关联…」");
        return false;
    }
    if (payload.isTime) {
        const int type = sourceTimeReportType(payload.timeKind);
        if (type != 0 && type != m_document.reportType()) {
            const int matching = m_document.reportType() == kReportTypeMonthly ? SourceTimeDay
                                 : m_document.reportType() == kReportTypeYearly ? SourceTimeMonth
                                                                                : SourceTimeHour;
            *why = tr("这是%1，拖「%2」").arg(reportTypeTitle(m_document.reportType()),
                                             sourceTimeTitle(matching));
            return false;
        }
        return true;
    }
    if (m_isTemplate) {
        *why = tr("模板不带信号关联：时间项可以拖，信号要拖到用模板建的报表里");
        return false;
    }
    if (payload.signalList.isEmpty()) {
        *why = tr("没有选中信号");
        return false;
    }
    return true;
}

int ReportPage::dropColumnSpan(const ReportDropPayload &payload) const
{
    return payload.isTime ? 1 : qMax(1, payload.signalList.size());
}

bool ReportPage::timeAxis(int *column, int *first, int *count, int *startOffset, bool *quarter) const
{
    int bestCol = -1;
    int bestFirst = 0;
    int bestCount = 0;
    for (int col = 0; col < m_document.colCount(); ++col) {
        int run = 0;
        for (int row = 0; row <= m_document.rowCount(); ++row) {
            const bool time = row < m_document.rowCount()
                              && m_document.cellAt(row, col).cellType == kCellTypeTimeLabel;
            if (time) {
                ++run;
                continue;
            }
            if (run > bestCount) {
                bestCol = col;
                bestFirst = row - run;
                bestCount = run;
            }
            run = 0;
        }
    }
    if (bestCol < 0) {
        return false;
    }
    qint64 offset = m_document.cellAt(bestFirst, bestCol).offsetTime;
    const bool fifteen = offset >= kTimeOffset15MinBase;
    if (fifteen) {
        offset -= kTimeOffset15MinBase;
    }
    *column = bestCol;
    *first = bestFirst;
    *count = bestCount;
    *startOffset = static_cast<int>(offset);
    *quarter = fifteen;
    return true;
}

QHash<qint64, QString> ReportPage::signalUnits(const QList<HTDAYSTORE> &list) const
{
    QHash<qint64, QString> units;
    if (m_db == nullptr) {
        return units;
    }
    // 遥测在 RTANALOG（YCSIGNALID），遥脉在 RTPOWER（YMSIGNALID），单位 SIGUNITNAMEID →
    // STDVALUNIT.VALUNITNAME。查不到（点删了、没有量纲表）时空着，不算错。
    for (int i = 0; i < list.size(); ++i) {
        const HTDAYSTORE &item = list.at(i);
        const bool power = item.SIGTYPE == kSigTypePower;
        const QString sql =
            QStringLiteral("SELECT U.%1 FROM %2 P, %3 U WHERE P.%4 = U.%5 AND P.%6 = ?")
                .arg(dbName(QStringLiteral("VALUNITNAME")),
                     dbName(power ? QStringLiteral("RTPOWER") : QStringLiteral("RTANALOG")),
                     dbName(QStringLiteral("STDVALUNIT")), dbName(QStringLiteral("SIGUNITNAMEID")),
                     dbName(QStringLiteral("VALUNITID")),
                     dbName(power ? QStringLiteral("YMSIGNALID") : QStringLiteral("YCSIGNALID")));
        QList<DbRow> rows;
        QString error;
        if (m_db->queryRows(sql, QList<DbParam>() << DbParam::integerParam(item.SIGID), &rows, &error)
            && !rows.isEmpty()) {
            units.insert(item.ID, rows.first().at(0).text().trimmed());
        }
    }
    return units;
}

bool ReportPage::dropPayload(const ReportDropPayload &payload, int col, int row, QString *message)
{
    if (!canDropPayload(payload, message)) {
        return false;
    }
    if (col < 0 || col > m_document.colCount()) {
        *message = tr("落点不在网格里");
        return false;
    }
    const int rows = m_document.rowCount();
    const int cols = m_document.colCount();
    const int dataStart = qBound(0, m_document.meta().ROWDATA > 0
                                        ? static_cast<int>(m_document.meta().ROWDATA)
                                        : 1,
                                 rows);
    int axisCol = -1;
    int first = dataStart;
    int count = periodSlots(m_document.reportType());
    int startOffset = 0;
    bool quarter = false;
    const bool hasAxis = timeAxis(&axisCol, &first, &count, &startOffset, &quarter);
    // 表头：空的、不被合并盖住、不是时间或信号格的才写。
    const auto setHeader = [this](int r, int c, const QString &text) {
        if (r < 0 || !m_document.contains(r, c) || m_document.isCoveredByMerge(r, c)) {
            return;
        }
        ReportCell &cell = m_document.cellAt(r, c);
        if (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeTimeLabel) {
            return;
        }
        cell.cellType = kCellTypeText;
        cell.formula.clear();
        cell.text = text;
        if (cell.hAlign == 0) {
            cell.hAlign = 2; // 居中，同模板的表头
        }
    };

    if (payload.isTime && payload.timeKind == SourceTimeQueryRange) {
        const int target = row >= 0 ? row : 0;
        if (col >= cols) {
            m_document.resize(rows, col + 1);
        }
        m_document.setQueryRangeCell(target, col);
        m_document.setShowQueryRange(true);
        m_model.reload();
        syncTableSpans();
        fitRows();
        recordEdit(tr("拖入查询时段"));
        refreshUi();
        *message = tr("%1 设为查询时段格").arg(ReportCell::colLetter(col) + QString::number(target + 1));
        setDesignStatus(*message, false);
        return true;
    }

    if (payload.isTime) {
        const int periodCount = sourceTimeSlots(payload.timeKind);
        const int start = hasAxis ? first : dataStart;
        m_document.resize(qMax(rows, start + periodCount), qMax(cols, col + 1));
        ReportSignalMapper::fillTimeAxis(&m_document, QRect(col, start, 1, periodCount), 0,
                                         payload.timeKind == SourceTimeQuarter);
        if (start >= 1 && m_document.cellAt(start - 1, col).isBlank()) {
            setHeader(start - 1, col, tr("时间"));
        }
        m_model.reload();
        syncTableSpans();
        fitRows();
        recordEdit(tr("拖入时间"));
        refreshUi();
        fitColumns();
        *message = tr("%1 列第 %2～%3 行设为%4")
                       .arg(ReportCell::colLetter(col))
                       .arg(start + 1)
                       .arg(start + periodCount)
                       .arg(sourceTimeTitle(payload.timeKind));
        setDesignStatus(*message, false);
        return true;
    }

    // 信号：落在时间列上时从它右边一列起，免得把时间轴盖掉。
    int startCol = col;
    if (hasAxis && startCol == axisCol) {
        startCol += 1;
    }
    const int n = payload.signalList.size();
    m_document.resize(qMax(rows, first + count), qMax(cols, startCol + n));
    const QHash<qint64, QString> units = signalUnits(payload.signalList);
    const int nameRow = first >= 2 ? first - 2 : first - 1;
    const int unitRow = first >= 2 ? first - 1 : -1;
    for (int i = 0; i < n; ++i) {
        const HTDAYSTORE &signal = payload.signalList.at(i);
        const int c = startCol + i;
        const int statType = dropStatType(m_document.reportType(), static_cast<int>(signal.SIGTYPE),
                                          payload.valueChoice, quarter);
        ReportSignalMapper::applyStatBindings(&m_document, QRect(c, first, 1, count),
                                              QList<HTDAYSTORE>() << signal, statType, startOffset,
                                              payload.decimals);
        const QString name = signal.SIGNAME.isEmpty() ? tr("登记 %1").arg(signal.ID) : signal.SIGNAME;
        const QString unit = units.value(signal.ID);
        if (unitRow < 0) {
            setHeader(nameRow, c, unit.isEmpty() ? name : tr("%1（%2）").arg(name, unit));
        } else {
            setHeader(nameRow, c, name);
            if (!unit.isEmpty()) {
                setHeader(unitRow, c, unit);
            }
        }
    }
    m_model.reload();
    syncTableSpans();
    fitRows();
    recordEdit(n > 1 ? tr("拖入 %1 个信号").arg(n) : tr("拖入信号"));
    refreshUi();
    fitColumns();
    *message = tr("%1 个信号关联到 %2～%3 列第 %4～%5 行，%6")
                   .arg(n)
                   .arg(ReportCell::colLetter(startCol), ReportCell::colLetter(startCol + n - 1))
                   .arg(first + 1)
                   .arg(first + count)
                   .arg(statTypeTitle(dropStatType(m_document.reportType(),
                                                   static_cast<int>(payload.signalList.first().SIGTYPE),
                                                   payload.valueChoice, quarter)));
    setDesignStatus(*message, false);
    return true;
}

int ReportPage::setColumnStatType(int col, int statType)
{
    if (!m_design || !m_editable || col < 0 || col >= m_document.colCount()
        || !isStatCellType(statType)) {
        return 0;
    }
    int changed = 0;
    for (int r = 0; r < m_document.rowCount(); ++r) {
        ReportCell &cell = m_document.cellAt(r, col);
        if (cell.cellType != kCellTypeSignal
            || !statTypesFor(m_document.reportType(), cell.sigType).contains(statType)) {
            continue;
        }
        cell.statType = statType;
        cell.valueType = legacyValueTypeFromStat(statType);
        ++changed;
    }
    if (changed > 0) {
        m_model.refresh();
        recordEdit(tr("改整列统计类型"));
        refreshUi();
    }
    return changed;
}

int ReportPage::setColumnDecimals(int col, int decimals)
{
    if (!m_design || !m_editable || col < 0 || col >= m_document.colCount()) {
        return 0;
    }
    int changed = 0;
    for (int r = 0; r < m_document.rowCount(); ++r) {
        ReportCell &cell = m_document.cellAt(r, col);
        if (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeFormula
            || cell.cellType == kCellTypeStaticNumber) {
            cell.decimalPlaces = qBound(0, decimals, 10);
            ++changed;
        }
    }
    if (changed > 0) {
        m_model.refresh();
        recordEdit(tr("改整列小数位"));
        refreshUi();
    }
    return changed;
}

int ReportPage::clearColumnBindings(int col)
{
    if (!m_design || !m_editable || col < 0 || col >= m_document.colCount()) {
        return 0;
    }
    int changed = 0;
    for (int r = 0; r < m_document.rowCount(); ++r) {
        ReportCell &cell = m_document.cellAt(r, col);
        if (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeTimeLabel) {
            cell.clearKeepingStyle();
            ++changed;
        }
    }
    if (changed > 0) {
        m_model.refresh();
        recordEdit(tr("清除整列关联"));
        refreshUi();
    }
    return changed;
}

/* 列头右键：整列统计类型（按这一列第一个信号格的类别列本周期的统计码）、小数位、清除整列关联、
 * 插入、删除列。 */
void ReportPage::showColumnMenu(const QPoint &pos)
{
    const int col = m_table->horizontalHeader()->logicalIndexAt(pos);
    if (col < 0 || col >= m_document.colCount()) {
        return;
    }
    const QString letter = ReportCell::colLetter(col);
    int sigType = 0;
    for (int r = 0; r < m_document.rowCount() && sigType == 0; ++r) {
        const ReportCell &cell = m_document.cellAt(r, col);
        if (cell.cellType == kCellTypeSignal) {
            sigType = cell.sigType > 0 ? cell.sigType : kSigTypeAnalog;
        }
    }
    QMenu menu(this);
    menu.setObjectName(QStringLiteral("report.columnMenu"));
    QMenu *stats = menu.addMenu(tr("%1 列统计类型").arg(letter));
    const QList<int> codes = statTypesFor(m_document.reportType(), sigType);
    for (int i = 0; i < codes.size(); ++i) {
        const int code = codes.at(i);
        stats->addAction(statTypeTitle(code), [this, col, code]() { setColumnStatType(col, code); });
    }
    stats->setEnabled(m_editable && sigType != 0);
    QAction *decimals = menu.addAction(tr("%1 列小数位…").arg(letter), [this, col, letter]() {
        bool ok = false;
        const int value = QInputDialog::getInt(this, tr("整列小数位"), tr("%1 列小数位").arg(letter),
                                               2, 0, 10, 1, &ok);
        if (ok) {
            setColumnDecimals(col, value);
        }
    });
    QAction *clear =
        menu.addAction(tr("清除 %1 列关联").arg(letter), [this, col]() { clearColumnBindings(col); });
    menu.addSeparator();
    QAction *insert = menu.addAction(tr("在 %1 列前插入一列").arg(letter),
                                     [this, col]() { insertLines(false, col, 1); });
    QAction *remove =
        menu.addAction(tr("删除 %1 列").arg(letter), [this, col]() { removeLines(false, col, 1); });
    const QList<QAction *> edits = QList<QAction *>() << decimals << clear << insert << remove;
    for (int i = 0; i < edits.size(); ++i) {
        edits.at(i)->setEnabled(m_editable);
    }
    menu.exec(m_table->horizontalHeader()->viewport()->mapToGlobal(pos));
}

ReportPage *createReportPage(ReportPage::Role role, QWidget *parent, arp::db::Database *db)
{
    ReportPage *page = new ReportPage(role, parent);
    page->setDatabase(db);
    return page;
}

} // namespace report
} // namespace arp
