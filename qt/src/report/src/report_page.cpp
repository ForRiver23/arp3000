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
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include "signal_picker_dialog.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDateEdit>
#include <QFileDialog>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPageSetupDialog>
#include <QPrintDialog>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSpinBox>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTableView>
#include <QTimeEdit>
#include <QToolButton>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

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

QScrollArea *makeColumn(QWidget *body, const QString &objectName, int minimumWidth, int maximumWidth)
{
    QScrollArea *scroll = new QScrollArea;
    scroll->setObjectName(objectName);
    scroll->setWidget(body);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setMinimumWidth(minimumWidth);
    scroll->setMaximumWidth(maximumWidth);
    scroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    return scroll;
}

/* 一行「标签 + 控件」，放在属性栏里。 */
QWidget *labeledRow(const QString &text, QWidget *field, QLabel **labelOut = nullptr)
{
    QWidget *row = new QWidget;
    QHBoxLayout *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    QLabel *label = new QLabel(text, row);
    layout->addWidget(label);
    layout->addWidget(field, 1);
    if (labelOut != nullptr) {
        *labelOut = label;
    }
    return row;
}

QToolButton *toolButton(const QString &text, ui::IconKind icon, QWidget *parent)
{
    QToolButton *button = new QToolButton(parent);
    button->setText(text);
    button->setIcon(ui::Icons::icon(icon));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    return button;
}

} // namespace

ReportPage::ReportPage(QWidget *parent)
    : QWidget(parent)
    , m_db(nullptr)
    , m_settings(nullptr)
    , m_modified(false)
    , m_hasRun(false)
    , m_editMode(true)
    , m_detailLock(false)
{
    setObjectName(QStringLiteral("ReportPage"));
    m_document = ReportDocument::startingLayout(kReportTypeDaily, tr("新建日报"));
    m_model.setDocument(&m_document);
    m_model.setMode(ReportGridModel::EditMode);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);
    buildToolbar();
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
    QWidget *toolbar = new QWidget(this);
    toolbar->setObjectName(QStringLiteral("ReportToolbar"));
    QHBoxLayout *bar = new QHBoxLayout(toolbar);
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(4);

    QToolButton *newButton = toolButton(tr("新建"), ui::IconKind::New, toolbar);
    newButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *newMenu = new QMenu(newButton);
    const int types[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    for (int i = 0; i < 3; ++i) {
        QAction *action = newMenu->addAction(reportTypeTitle(types[i]), this, SLOT(onNewTriggered()));
        action->setData(types[i]);
    }
    newButton->setMenu(newMenu);

    m_nameEdit = new QLineEdit(toolbar);
    m_nameEdit->setPlaceholderText(tr("报表名称"));
    m_periodCombo = new QComboBox(toolbar);
    for (int i = 0; i < 3; ++i) {
        m_periodCombo->addItem(reportTypeTitle(types[i]), types[i]);
    }
    m_periodCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_axisCombo = new QComboBox(toolbar);
    m_axisCombo->addItem(tr("时间轴横向"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("时间轴纵向"), kTimeAxisVertical);
    m_axisCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);

    m_designGroup = new QWidget(toolbar);
    QHBoxLayout *designLayout = new QHBoxLayout(m_designGroup);
    designLayout->setContentsMargins(0, 0, 0, 0);
    designLayout->setSpacing(4);
    designLayout->addWidget(newButton);
    designLayout->addWidget(m_nameEdit, 1);
    designLayout->addWidget(new QLabel(tr("周期"), m_designGroup));
    designLayout->addWidget(m_periodCombo);
    designLayout->addWidget(new QLabel(tr("布局"), m_designGroup));
    designLayout->addWidget(m_axisCombo);

    m_dateGroup = new QWidget(toolbar);
    QHBoxLayout *dateLayout = new QHBoxLayout(m_dateGroup);
    dateLayout->setContentsMargins(0, 0, 0, 0);
    dateLayout->setSpacing(4);
    dateLayout->addWidget(new QLabel(tr("日期"), m_dateGroup));
    m_runDate = new QDateEdit(QDate::currentDate(), m_dateGroup);
    m_runDate->setCalendarPopup(true);
    dateLayout->addWidget(m_runDate);

    m_runButton = new QPushButton(tr("运行"), toolbar);
    m_saveButton = new QPushButton(tr("保存"), toolbar);
    QToolButton *saveAsButton = toolButton(tr("另存为"), ui::IconKind::Save, toolbar);
    QToolButton *deleteButton = toolButton(tr("删除"), ui::IconKind::Delete, toolbar);
    QToolButton *exportButton = toolButton(tr("导出"), ui::IconKind::Export, toolbar);
    exportButton->setObjectName(QStringLiteral("ReportExport"));
    exportButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *exportMenu = new QMenu(exportButton);
    exportMenu->addAction(tr("CSV"), this, SLOT(onExportCsv()));
    exportMenu->addAction(tr("HTML"), this, SLOT(onExportHtml()));
    exportMenu->addAction(tr("PDF（用于打印）"), this, SLOT(onExportPdf()));
    exportMenu->addSeparator();
    exportMenu->addAction(tr("存档到配置库"), this, SLOT(onArchiveClicked()));
    exportButton->setMenu(exportMenu);
    QToolButton *printButton = toolButton(tr("打印"), ui::IconKind::Print, toolbar);
    printButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *printMenu = new QMenu(printButton);
    printMenu->addAction(tr("打印预览…"), this, SLOT(onPrintPreview()));
    printMenu->addAction(tr("打印…"), this, SLOT(onPrintClicked()));
    printMenu->addAction(tr("页面设置…"), this, SLOT(onPageSetup()));
    printMenu->addSeparator();
    printMenu->addAction(tr("份数与自动打印…"), this, SLOT(onPrintSettings()));
    printButton->setMenu(printMenu);
    m_designButtons = new QWidget(toolbar);
    QHBoxLayout *designButtons = new QHBoxLayout(m_designButtons);
    designButtons->setContentsMargins(0, 0, 0, 0);
    designButtons->setSpacing(4);
    designButtons->addWidget(m_saveButton);
    designButtons->addWidget(saveAsButton);
    designButtons->addWidget(deleteButton);

    bar->addWidget(m_designGroup, 1);
    bar->addWidget(m_dateGroup);
    bar->addWidget(m_runButton);
    bar->addWidget(m_designButtons);
    bar->addWidget(exportButton);
    bar->addWidget(printButton);
    static_cast<QVBoxLayout *>(layout())->addWidget(toolbar);

    connect(m_nameEdit, SIGNAL(editingFinished()), this, SLOT(onNameEdited()));
    connect(m_periodCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPeriodTypeChanged(int)));
    connect(m_axisCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTimeAxisChanged(int)));
    connect(m_runButton, SIGNAL(clicked()), this, SLOT(onRunClicked()));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(saveAsButton, SIGNAL(clicked()), this, SLOT(onSaveAsClicked()));
    connect(deleteButton, SIGNAL(clicked()), this, SLOT(onDeleteClicked()));
}

void ReportPage::buildSide()
{
    QWidget *sideBody = new QWidget(this);
    sideBody->setObjectName(QStringLiteral("ReportSideBody"));
    QVBoxLayout *sideLayout = new QVBoxLayout(sideBody);
    sideLayout->setContentsMargins(4, 4, 4, 4);
    sideLayout->setSpacing(4);

    m_modeCaption = new QLabel(sideBody);
    m_modeCaption->setObjectName(QStringLiteral("ReportModeCaption"));
    ui::TextRoles::apply(m_modeCaption, ui::TextRole::Title);
    sideLayout->addWidget(m_modeCaption);
    QWidget *modeRow = new QWidget(sideBody);
    QHBoxLayout *modeLayout = new QHBoxLayout(modeRow);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(4);
    m_editModeButton = new QPushButton(tr("编辑"), modeRow);
    m_runModeButton = new QPushButton(tr("运行"), modeRow);
    m_editModeButton->setCheckable(true);
    m_runModeButton->setCheckable(true);
    modeLayout->addWidget(m_editModeButton, 1);
    modeLayout->addWidget(m_runModeButton, 1);
    sideLayout->addWidget(modeRow);

    QWidget *listHeader = new QWidget(sideBody);
    QHBoxLayout *listHeaderLayout = new QHBoxLayout(listHeader);
    listHeaderLayout->setContentsMargins(0, 0, 0, 0);
    listHeaderLayout->addWidget(new QLabel(tr("报表"), listHeader), 1);
    QToolButton *reloadButton = new QToolButton(listHeader);
    reloadButton->setIcon(ui::Icons::icon(ui::IconKind::Reload));
    reloadButton->setToolTip(tr("刷新清单"));
    listHeaderLayout->addWidget(reloadButton);
    sideLayout->addWidget(listHeader);
    m_listHint = new QLabel(tr("没有连接配置库。"), sideBody);
    ui::TextRoles::apply(m_listHint, ui::TextRole::Hint);
    m_listHint->setWordWrap(true);
    sideLayout->addWidget(m_listHint);
    m_listView = new QTableView(sideBody);
    m_listView->setObjectName(QStringLiteral("ReportNav"));
    m_listModel = new QStandardItemModel(0, 3, m_listView);
    m_listModel->setHorizontalHeaderLabels(QStringList() << tr("编号") << tr("名称") << tr("周期"));
    m_listView->setModel(m_listModel);
    m_listView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_listView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_listView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_listView->verticalHeader()->setVisible(false);
    m_listView->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_listView->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_listView->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    sideLayout->addWidget(m_listView, 1);

    QWidget *center = new QWidget(this);
    QVBoxLayout *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(4);
    m_sheetHint = new QLabel(tr("空表。输入文字，以 = 开头写公式；选一块区域后在右边铺信号或时间。"), center);
    ui::TextRoles::apply(m_sheetHint, ui::TextRole::Hint);
    m_sheetHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    centerLayout->addWidget(m_sheetHint);
    m_table = new QTableView(center);
    m_table->setObjectName(QStringLiteral("ReportTable"));
    m_table->setModel(&m_model);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    const int rowHeight = m_table->fontMetrics().height() + 6;
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(rowHeight);
    centerLayout->addWidget(m_table, 1);

    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("ReportSplit"));
    split->setChildrenCollapsible(false);
    split->addWidget(makeColumn(sideBody, QStringLiteral("ReportSide"), 160, 300));
    split->addWidget(center);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    static_cast<QVBoxLayout *>(layout())->addWidget(split, 1);

    connect(m_editModeButton, SIGNAL(clicked()), this, SLOT(setEditMode()));
    connect(m_runModeButton, SIGNAL(clicked()), this, SLOT(setRunMode()));
    connect(reloadButton, SIGNAL(clicked()), this, SLOT(onRefreshList()));
    connect(m_listView, SIGNAL(activated(QModelIndex)), this, SLOT(onReportActivated(QModelIndex)));
    connect(m_table->selectionModel(), SIGNAL(currentChanged(QModelIndex,QModelIndex)), this,
            SLOT(onCurrentCellChanged()));
    connect(&m_model, SIGNAL(cellEdited(int,int)), this, SLOT(onCellEdited()));
}

void ReportPage::buildDetail()
{
    QWidget *detailBody = new QWidget(this);
    detailBody->setObjectName(QStringLiteral("ReportDetailBody"));
    QVBoxLayout *detailLayout = new QVBoxLayout(detailBody);
    detailLayout->setContentsMargins(4, 4, 4, 4);
    detailLayout->setSpacing(4);
    detailLayout->addWidget(new QLabel(tr("属性"), detailBody));
    m_emptyHint = new QLabel(tr("未选择单元格。"), detailBody);
    ui::TextRoles::apply(m_emptyHint, ui::TextRole::Hint);
    detailLayout->addWidget(m_emptyHint);

    m_propertyPanel = new QWidget(detailBody);
    QVBoxLayout *propertyLayout = new QVBoxLayout(m_propertyPanel);
    propertyLayout->setContentsMargins(0, 0, 0, 0);
    propertyLayout->setSpacing(4);
    m_detailCell = new QLabel(m_propertyPanel);
    propertyLayout->addWidget(m_detailCell);
    m_typeCombo = new QComboBox(m_propertyPanel);
    const int types[] = {kCellTypeText, kCellTypeFormula, kCellTypeSignal, kCellTypeTimeLabel,
                         kCellTypeStaticNumber};
    const QString typeNames[] = {tr("文本"), tr("公式"), tr("信号"), tr("时间"), tr("数值")};
    for (int i = 0; i < 5; ++i) {
        m_typeCombo->addItem(typeNames[i], types[i]);
    }
    propertyLayout->addWidget(labeledRow(tr("类型"), m_typeCombo));
    m_contentEdit = new QLineEdit(m_propertyPanel);
    propertyLayout->addWidget(labeledRow(tr("内容"), m_contentEdit));
    m_signalLabel = new QLabel(m_propertyPanel);
    m_signalLabel->setWordWrap(true);
    propertyLayout->addWidget(m_signalLabel);
    m_valueTypeCombo = new QComboBox(m_propertyPanel);
    const int valueTypes[] = {kValueTypeRealtime, kValueTypeMax, kValueTypeMin, kValueTypeAvg, kValueTypeSum,
                              kValueTypeCurvePoint};
    for (int i = 0; i < 6; ++i) {
        m_valueTypeCombo->addItem(valueTypeTitle(valueTypes[i]), valueTypes[i]);
    }
    m_valueTypeRow = labeledRow(tr("取值"), m_valueTypeCombo);
    propertyLayout->addWidget(m_valueTypeRow);
    m_decimalsSpin = new QSpinBox(m_propertyPanel);
    m_decimalsSpin->setRange(0, 10);
    m_decimalsRow = labeledRow(tr("小数位"), m_decimalsSpin);
    propertyLayout->addWidget(m_decimalsRow);
    m_offsetSpin = new QSpinBox(m_propertyPanel);
    m_offsetSpin->setRange(-100000, 100000);
    m_offsetRow = labeledRow(tr("偏移"), m_offsetSpin, &m_offsetLabel);
    propertyLayout->addWidget(m_offsetRow);
    m_runValueLabel = new QLabel(m_propertyPanel);
    m_runValueLabel->setWordWrap(true);
    propertyLayout->addWidget(labeledRow(tr("运行"), m_runValueLabel));
    detailLayout->addWidget(m_propertyPanel);

    QPushButton *pickButton = new QPushButton(tr("选信号铺到选区…"), detailBody);
    QPushButton *timeButton = new QPushButton(tr("选区设为时间轴"), detailBody);
    detailLayout->addWidget(pickButton);
    detailLayout->addWidget(timeButton);
    detailLayout->addStretch(1);

    QSplitter *split = findChild<QSplitter *>(QStringLiteral("ReportSplit"));
    split->addWidget(makeColumn(detailBody, QStringLiteral("ReportDetail"), 200, 340));
    split->setStretchFactor(2, 0);

    connect(m_typeCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTypeChanged(int)));
    connect(m_contentEdit, SIGNAL(editingFinished()), this, SLOT(onContentEdited()));
    connect(m_valueTypeCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onValueTypeChanged(int)));
    connect(m_decimalsSpin, SIGNAL(valueChanged(int)), this, SLOT(onDecimalsChanged(int)));
    connect(m_offsetSpin, SIGNAL(valueChanged(int)), this, SLOT(onOffsetChanged(int)));
    connect(pickButton, SIGNAL(clicked()), this, SLOT(onPickSignals()));
    connect(timeButton, SIGNAL(clicked()), this, SLOT(onFillTimeAxis()));
}

void ReportPage::setDatabase(arp::db::Database *db)
{
    m_db = db;
    QString error;
    refreshReportList(&error);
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

void ReportPage::replaceDocument(const ReportDocument &document, bool modified)
{
    m_document = document;
    m_hasRun = false;
    m_model.reload();
    setEditMode();
    syncHeader();
    setModified(modified);
    emit titleChanged();
    refreshModeUi();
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
    m_detailLock = false;
}

void ReportPage::newReport(int reportType)
{
    replaceDocument(ReportDocument::startingLayout(reportType, tr("新建%1").arg(reportTypeTitle(reportType))),
                    true);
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
    setModified(false);
    QString listError;
    refreshReportList(&listError);
    emit reportSaved(m_document.meta().REPORTID);
    return true;
}

bool ReportPage::saveReportAs(const QString &name, QString *error)
{
    ReportRepository repo(m_db);
    if (!repo.saveReportAs(&m_document, name, error)) {
        return false;
    }
    syncHeader();
    setModified(false);
    emit titleChanged();
    QString listError;
    refreshReportList(&listError);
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

bool ReportPage::runReport(const QDate &date, QString *error)
{
    m_runDate->setDate(date);
    ReportRunEngine engine(&m_document, m_db);
    const bool ok = engine.run(date, error);
    m_hasRun = true;
    m_lastRunDate = date;
    setRunMode();
    emit runCompleted(ok);
    return ok;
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
    return archive.archiveRun(m_document, ReportPeriod(m_document.reportType(), m_lastRunDate), archiveId, error);
}

QString ReportPage::exportTitle() const
{
    if (!m_hasRun || m_editMode) {
        return m_document.meta().REPORTNAME;
    }
    return tr("%1 %2").arg(m_document.meta().REPORTNAME,
                           ReportPeriod(m_document.reportType(), m_lastRunDate).title());
}

int ReportPage::mapSignals(const QRect &area, const QList<HTDAYSTORE> &registrations, int valueType)
{
    const int mapped = ReportSignalMapper::applyBindings(&m_document, area, registrations, valueType);
    if (mapped > 0) {
        m_model.refresh();
        setModified(true);
        refreshModeUi();
    }
    return mapped;
}

int ReportPage::fillTimeAxis(const QRect &area)
{
    const int filled = ReportSignalMapper::fillTimeAxis(&m_document, area);
    if (filled > 0) {
        m_model.refresh();
        setModified(true);
        refreshModeUi();
    }
    return filled;
}

bool ReportPage::refreshReportList(QString *error)
{
    m_reports.clear();
    m_listModel->removeRows(0, m_listModel->rowCount());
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
    for (int i = 0; i < m_reports.size(); ++i) {
        const ReportSummary &summary = m_reports.at(i);
        QList<QStandardItem *> row;
        row << new QStandardItem(QString::number(summary.REPORTID))
            << new QStandardItem(summary.legacy ? tr("%1（旧版）").arg(summary.REPORTNAME) : summary.REPORTNAME)
            << new QStandardItem(reportTypeTitle(static_cast<int>(summary.REPORTTYPE)));
        row.first()->setData(summary.REPORTID, Qt::UserRole);
        m_listModel->appendRow(row);
    }
    m_listHint->setText(tr("配置库里还没有报表。"));
    m_listHint->setVisible(m_reports.isEmpty());
    return true;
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

void ReportPage::setEditMode()
{
    m_editMode = true;
    m_model.setMode(ReportGridModel::EditMode);
    refreshModeUi();
}

void ReportPage::setRunMode()
{
    m_editMode = false;
    m_model.setMode(ReportGridModel::RunMode);
    refreshModeUi();
}

void ReportPage::refreshModeUi()
{
    m_editModeButton->setChecked(m_editMode);
    m_runModeButton->setChecked(!m_editMode);
    m_modeCaption->setText(m_editMode ? tr("当前：编辑") : tr("当前：运行"));
    m_designGroup->setEnabled(m_editMode);
    m_designButtons->setVisible(m_editMode);
    // 当前模式下的主操作：编辑时是保存，运行时是运行（arp_ui 的统一按钮角色）。
    ui::CommandButton::applyRole(m_saveButton, m_editMode ? ui::CommandRole::Primary : ui::CommandRole::Secondary);
    ui::CommandButton::applyRole(m_runButton, m_editMode ? ui::CommandRole::Secondary : ui::CommandRole::Primary);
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
    m_sheetHint->setVisible(blank);
    refreshDetail();
}

void ReportPage::refreshDetail()
{
    const ReportCell *cell = currentCell();
    m_emptyHint->setVisible(cell == nullptr);
    m_propertyPanel->setVisible(cell != nullptr);
    if (cell == nullptr) {
        return;
    }
    m_detailLock = true;
    const int type = cell->cellType;
    m_detailCell->setText(tr("单元格 %1").arg(cell->cellKey()));
    m_typeCombo->setCurrentIndex(qMax(0, m_typeCombo->findData(type)));
    m_contentEdit->setText(type == kCellTypeFormula ? cell->formula : cell->text);
    m_contentEdit->setEnabled(type != kCellTypeSignal && type != kCellTypeTimeLabel);
    m_signalLabel->setVisible(type == kCellTypeSignal);
    m_signalLabel->setText(tr("%1（登记 %2，信号 %3）").arg(cell->signalName).arg(cell->linkId).arg(cell->signalId));
    m_valueTypeRow->setVisible(type == kCellTypeSignal);
    m_valueTypeCombo->setCurrentIndex(qMax(0, m_valueTypeCombo->findData(cell->valueType)));
    m_decimalsRow->setVisible(type == kCellTypeSignal || type == kCellTypeFormula || type == kCellTypeStaticNumber);
    m_decimalsSpin->setValue(cell->decimalPlaces);
    m_offsetRow->setVisible(type == kCellTypeSignal || type == kCellTypeTimeLabel);
    m_offsetLabel->setText(type == kCellTypeTimeLabel ? tr("时段偏移") : tr("附加偏移"));
    m_offsetSpin->setValue(static_cast<int>(cell->offsetTime));
    for (QWidget *field : QList<QWidget *>() << m_typeCombo << m_valueTypeCombo << m_decimalsSpin << m_offsetSpin) {
        field->setEnabled(m_editMode);
    }
    m_contentEdit->setReadOnly(!m_editMode);
    const QString shown = cell->runDisplay();
    QString runText = shown.isEmpty() ? tr("空") : shown;
    if (!cell->runMessage.isEmpty()) {
        runText += tr("（%1）").arg(cell->runMessage);
    }
    m_runValueLabel->setText(runText);
    ui::StatusColors::apply(m_runValueLabel, ui::StatusTone::Alarm, cell->missing || cell->hasError);
    m_detailLock = false;
}

void ReportPage::onCurrentCellChanged()
{
    refreshDetail();
}

void ReportPage::onCellEdited()
{
    setModified(true);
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
    setModified(true);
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
    ReportCell *cell = currentCell();
    if (m_detailLock || index < 0 || cell == nullptr) {
        return;
    }
    cell->valueType = m_valueTypeCombo->itemData(index).toInt();
    m_model.refresh();
    setModified(true);
}

void ReportPage::onDecimalsChanged(int value)
{
    ReportCell *cell = currentCell();
    if (m_detailLock || cell == nullptr) {
        return;
    }
    cell->decimalPlaces = value;
    setModified(true);
}

void ReportPage::onOffsetChanged(int value)
{
    ReportCell *cell = currentCell();
    if (m_detailLock || cell == nullptr) {
        return;
    }
    cell->offsetTime = value;
    m_model.refresh();
    setModified(true);
}

void ReportPage::onNameEdited()
{
    if (m_detailLock || m_nameEdit->text() == m_document.meta().REPORTNAME) {
        return;
    }
    m_document.meta().REPORTNAME = m_nameEdit->text();
    setModified(true);
    emit titleChanged();
}

void ReportPage::onPeriodTypeChanged(int index)
{
    if (m_detailLock || index < 0) {
        return;
    }
    m_document.meta().REPORTTYPE = m_periodCombo->itemData(index).toInt();
    syncHeader();
    m_model.refresh();
    setModified(true);
}

void ReportPage::onTimeAxisChanged(int index)
{
    if (m_detailLock || index < 0) {
        return;
    }
    m_document.setTimeAxisOrientation(m_axisCombo->itemData(index).toInt());
    setModified(true);
}

void ReportPage::onNewTriggered()
{
    QAction *action = qobject_cast<QAction *>(sender());
    if (action == nullptr || !confirmDiscard()) {
        return;
    }
    newReport(action->data().toInt());
}

void ReportPage::onReportActivated(const QModelIndex &index)
{
    if (!index.isValid() || !confirmDiscard()) {
        return;
    }
    const qint64 reportId = m_listModel->item(index.row(), 0)->data(Qt::UserRole).toLongLong();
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
    box.setText(tr("从配置库删除「%1」及其全部单元格？").arg(m_document.meta().REPORTNAME));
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
    QString error;
    if (!runReport(m_runDate->date(), &error) && !error.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("运行报表"), error);
    }
}

void ReportPage::onPickSignals()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("选信号"), tr("先在表格里选一块区域。"));
        return;
    }
    QList<HTDAYSTORE> all;
    QString error;
    if (!registrations(&all, &error)) {
        showNotice(this, QMessageBox::Warning, tr("选信号"), error);
        return;
    }
    if (all.isEmpty()) {
        showNotice(this, QMessageBox::Information, tr("选信号"), tr("还没有登记历史存储的信号。"));
        return;
    }
    SignalPickerDialog dialog(all, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    mapSignals(area, dialog.selected(), dialog.valueType());
}

void ReportPage::onFillTimeAxis()
{
    const QRect area = selectedArea();
    if (!area.isValid()) {
        showNotice(this, QMessageBox::Information, tr("时间轴"), tr("先在表格里选一块区域。"));
        return;
    }
    fillTimeAxis(area);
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
    showNotice(this, QMessageBox::Information, tr("存档"), tr("运行结果已存档，存档编号 %1。").arg(archiveId));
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
    QLabel *hint = new QLabel(tr("日报每天、月报每月 1 日、年报每年 1 月 1 日到这个时间打印上一期，"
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
        setModified(true);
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
