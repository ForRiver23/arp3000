#include "arp/report/report_page.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_exporter.h"
#include "arp/report/report_repository.h"
#include "arp/report/report_run_engine.h"
#include "arp/report/report_signal_mapper.h"
#include "arp/ui/icons.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSplitter>
#include <QStandardItemModel>
#include <QTableView>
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
    if (files.isEmpty()) {
        return QString();
    }
    return files.first();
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

void stackControl(QVBoxLayout *layout, QWidget *widget)
{
    widget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(widget);
}

} // namespace

ReportPage::ReportPage(QWidget *parent)
    : QWidget(parent)
    , m_callbacks(0)
    , m_editMode(true)
    , m_detailLock(false)
    , m_navLock(false)
{
    setObjectName(QString::fromUtf8("ReportPage"));
    m_document.meta().REPORTID = 1;
    m_document.meta().REPORTNAME = QString::fromUtf8("示例日报");
    m_document.meta().REPORTTYPE = kReportTypeDaily;
    m_model.setDocument(&m_document);
    m_model.setMode(ReportGridModel::EditMode);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(4);

    QWidget *toolbar = new QWidget(this);
    toolbar->setObjectName(QString::fromUtf8("ReportToolbar"));
    QHBoxLayout *bar = new QHBoxLayout(toolbar);
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(4);

    m_periodCombo = new QComboBox(toolbar);
    m_periodCombo->addItem(tr("日报"), kReportTypeDaily);
    m_periodCombo->addItem(tr("月报"), kReportTypeMonthly);
    m_periodCombo->addItem(tr("年报"), kReportTypeYearly);
    // 宽度按选项文字量，不写死像素：字号和缩放变了也放得下（不给文字控件设固定宽度）。
    m_periodCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);

    m_axisCombo = new QComboBox(toolbar);
    m_axisCombo->addItem(tr("时间轴横向"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("时间轴纵向"), kTimeAxisVertical);
    m_axisCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);

    m_dateGroup = new QWidget(toolbar);
    QHBoxLayout *dateLayout = new QHBoxLayout(m_dateGroup);
    dateLayout->setContentsMargins(0, 0, 0, 0);
    dateLayout->setSpacing(4);
    dateLayout->addWidget(new QLabel(tr("日期"), m_dateGroup));
    m_runDate = new QDateEdit(QDate::currentDate(), m_dateGroup);
    m_runDate->setCalendarPopup(true);
    m_runDate->setDisplayFormat(QString::fromUtf8("yyyy-MM-dd"));
    dateLayout->addWidget(m_runDate);

    m_saveButton = new QPushButton(tr("保存"), toolbar);
    m_runButton = new QPushButton(tr("运行"), toolbar);
    QToolButton *exportButton = new QToolButton(toolbar);
    exportButton->setObjectName(QString::fromUtf8("ReportExport"));
    exportButton->setText(tr("导出"));
    exportButton->setIcon(ui::Icons::icon(ui::IconKind::Export));
    exportButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    exportButton->setPopupMode(QToolButton::InstantPopup);
    QMenu *exportMenu = new QMenu(exportButton);
    exportMenu->addAction(tr("CSV"), this, SLOT(onExportCsv()));
    exportMenu->addAction(tr("HTML"), this, SLOT(onExportHtml()));
    exportMenu->addAction(tr("打印"), this, SLOT(onPrintClicked()));
    exportButton->setMenu(exportMenu);

    bar->addWidget(new QLabel(tr("周期"), toolbar));
    bar->addWidget(m_periodCombo);
    bar->addWidget(new QLabel(tr("布局"), toolbar));
    bar->addWidget(m_axisCombo);
    bar->addWidget(m_dateGroup);
    bar->addWidget(m_runButton);
    bar->addWidget(m_saveButton);
    bar->addWidget(exportButton);
    bar->addStretch(1);
    layout->addWidget(toolbar);

    QWidget *sideBody = new QWidget(this);
    sideBody->setObjectName(QString::fromUtf8("ReportSideBody"));
    QVBoxLayout *sideLayout = new QVBoxLayout(sideBody);
    sideLayout->setContentsMargins(4, 4, 4, 4);
    sideLayout->setSpacing(4);

    m_modeCaption = new QLabel(tr("当前：编辑"), sideBody);
    m_modeCaption->setObjectName(QString::fromUtf8("ReportModeCaption"));
    ui::TextRoles::apply(m_modeCaption, ui::TextRole::Title);
    sideLayout->addWidget(m_modeCaption);

    QWidget *modeRow = new QWidget(sideBody);
    QHBoxLayout *modeLayout = new QHBoxLayout(modeRow);
    modeLayout->setContentsMargins(0, 0, 0, 0);
    modeLayout->setSpacing(4);
    m_editModeButton = new QPushButton(tr("编辑"), modeRow);
    m_runModeButton = new QPushButton(tr("运行"), modeRow);
    m_editModeButton->setObjectName(QString::fromUtf8("ReportMode"));
    m_runModeButton->setObjectName(QString::fromUtf8("ReportMode"));
    m_editModeButton->setCheckable(true);
    m_runModeButton->setCheckable(true);
    const int modeHeight = m_editModeButton->fontMetrics().height() + 6;
    m_editModeButton->setMinimumHeight(modeHeight);
    m_runModeButton->setMinimumHeight(modeHeight);
    modeLayout->addWidget(m_editModeButton, 1);
    modeLayout->addWidget(m_runModeButton, 1);
    sideLayout->addWidget(modeRow);

    sideLayout->addWidget(new QLabel(tr("模板"), sideBody));
    m_navView = new QTableView(sideBody);
    m_navView->setObjectName(QString::fromUtf8("ReportNav"));
    QStandardItemModel *navModel = new QStandardItemModel(0, 2, m_navView);
    navModel->setHeaderData(0, Qt::Horizontal, tr("序号"));
    navModel->setHeaderData(1, Qt::Horizontal, tr("名称"));
    const int templateTypes[] = {kReportTypeDaily, kReportTypeMonthly, kReportTypeYearly};
    const QString templateNames[] = {tr("日报"), tr("月报"), tr("年报")};
    for (int i = 0; i < 3; ++i) {
        QStandardItem *numberItem = new QStandardItem(QString::number(i + 1));
        numberItem->setData(templateTypes[i], Qt::UserRole);
        numberItem->setEditable(false);
        QStandardItem *nameItem = new QStandardItem(templateNames[i]);
        nameItem->setEditable(false);
        navModel->appendRow(QList<QStandardItem *>() << numberItem << nameItem);
    }
    m_navView->setModel(navModel);
    m_navView->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_navView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_navView->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_navView->verticalHeader()->setVisible(false);
    m_navView->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_navView->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_navView->horizontalHeader()->setStretchLastSection(true);
    m_navView->verticalHeader()->setDefaultSectionSize(m_navView->fontMetrics().height() + 6);
    m_navView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    sideLayout->addWidget(m_navView, 1);

    QWidget *center = new QWidget(this);
    QVBoxLayout *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(4);
    m_sheetHint = new QLabel(tr("空表。输入文字，以 = 开头写公式。"), center);
    m_sheetHint->setObjectName(QString::fromUtf8("ReportEmpty"));
    ui::TextRoles::apply(m_sheetHint, ui::TextRole::Hint);
    m_sheetHint->setWordWrap(false);
    m_sheetHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    centerLayout->addWidget(m_sheetHint);

    m_table = new QTableView(center);
    m_table->setObjectName(QString::fromUtf8("ReportTable"));
    m_table->setModel(&m_model);
    m_table->setAlternatingRowColors(true);
    m_table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setDefaultSectionSize(88);
    m_table->horizontalHeader()->setMinimumSectionSize(72);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_table->setMinimumWidth(200);
    const int rowHeight = m_table->fontMetrics().height() + 6;
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(rowHeight);
    m_table->verticalHeader()->setMinimumSectionSize(rowHeight);
    centerLayout->addWidget(m_table, 1);

    QWidget *detailBody = new QWidget(this);
    detailBody->setObjectName(QString::fromUtf8("ReportDetailBody"));
    QVBoxLayout *detailLayout = new QVBoxLayout(detailBody);
    detailLayout->setContentsMargins(4, 4, 4, 4);
    detailLayout->setSpacing(4);
    detailLayout->addWidget(new QLabel(tr("属性"), detailBody));
    m_emptyHint = new QLabel(tr("未选择单元格。"), detailBody);
    m_emptyHint->setObjectName(QString::fromUtf8("ReportEmpty"));
    ui::TextRoles::apply(m_emptyHint, ui::TextRole::Hint);
    m_emptyHint->setWordWrap(false);
    detailLayout->addWidget(m_emptyHint);

    m_propertyPanel = new QWidget(detailBody);
    QVBoxLayout *propertyLayout = new QVBoxLayout(m_propertyPanel);
    propertyLayout->setContentsMargins(0, 0, 0, 0);
    propertyLayout->setSpacing(4);
    m_detailCell = new QLabel(m_propertyPanel);
    m_detailCell->setWordWrap(true);
    m_typeCombo = new QComboBox(m_propertyPanel);
    m_typeCombo->addItem(tr("文本"), kCellTypeText);
    m_typeCombo->addItem(tr("公式"), kCellTypeFormula);
    m_typeCombo->addItem(tr("信号"), kCellTypeSignal);
    m_typeCombo->addItem(tr("时间"), kCellTypeTimeLabel);
    m_typeCombo->addItem(tr("数值"), kCellTypeStaticNumber);
    m_contentEdit = new QLineEdit(m_propertyPanel);
    m_runValueLabel = new QLabel(m_propertyPanel);
    m_runValueLabel->setWordWrap(true);
    propertyLayout->addWidget(m_detailCell);
    propertyLayout->addWidget(new QLabel(tr("类型："), m_propertyPanel));
    propertyLayout->addWidget(m_typeCombo);
    propertyLayout->addWidget(new QLabel(tr("内容："), m_propertyPanel));
    propertyLayout->addWidget(m_contentEdit);
    propertyLayout->addWidget(new QLabel(tr("运行显示："), m_propertyPanel));
    propertyLayout->addWidget(m_runValueLabel);
    detailLayout->addWidget(m_propertyPanel);
    detailLayout->addWidget(new QLabel(tr("设置"), detailBody));
    QPushButton *loadButton = new QPushButton(tr("从数据库加载"), detailBody);
    m_mapButton = new QPushButton(tr("将信号映射到选区"), detailBody);
    loadButton->setObjectName(QString::fromUtf8("ReportSecondary"));
    m_mapButton->setObjectName(QString::fromUtf8("ReportSecondary"));
    stackControl(detailLayout, loadButton);
    stackControl(detailLayout, m_mapButton);
    detailLayout->addStretch(1);

    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QString::fromUtf8("ReportSplit"));
    split->setChildrenCollapsible(false);
    split->setHandleWidth(4);
    split->addWidget(makeColumn(sideBody, QString::fromUtf8("ReportSide"), 160, 260));
    split->addWidget(center);
    split->addWidget(makeColumn(detailBody, QString::fromUtf8("ReportDetail"), 200, 320));
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setSizes(QList<int>() << 180 << 640 << 220);
    layout->addWidget(split, 1);

    connect(m_editModeButton, SIGNAL(clicked()), this, SLOT(setEditMode()));
    connect(m_runModeButton, SIGNAL(clicked()), this, SLOT(setRunMode()));
    connect(m_periodCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPeriodTypeChanged(int)));
    connect(m_axisCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTimeAxisChanged(int)));
    connect(m_mapButton, SIGNAL(clicked()), this, SLOT(onApplySignalMapping()));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(m_runButton, SIGNAL(clicked()), this, SLOT(onRunClicked()));
    connect(loadButton, SIGNAL(clicked()), this, SLOT(onLoadSample()));
    connect(m_typeCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTypeChanged(int)));
    connect(m_contentEdit, SIGNAL(editingFinished()), this, SLOT(onContentEdited()));
    connect(m_table->selectionModel(), SIGNAL(currentChanged(QModelIndex,QModelIndex)),
            this, SLOT(onCurrentCellChanged()));
    connect(m_navView->selectionModel(), SIGNAL(currentRowChanged(QModelIndex,QModelIndex)),
            this, SLOT(onNavChanged(QModelIndex)));
    m_navView->selectRow(0);

    refreshModeUi();
}

void ReportPage::setDbCallbacks(const ReportDbCallbacks *callbacks)
{
    m_callbacks = callbacks;
}

ReportDocument *ReportPage::document()
{
    return &m_document;
}

const ReportDocument *ReportPage::document() const
{
    return &m_document;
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
    m_saveButton->setVisible(m_editMode);
    m_mapButton->setVisible(m_editMode);
    m_axisCombo->setEnabled(m_editMode);
    m_periodCombo->setEnabled(m_editMode);
    m_navView->setEnabled(m_editMode);
    m_dateGroup->setVisible(!m_editMode);
    // 当前模式下的主操作：编辑时是保存，运行时是运行（arp_ui 的统一按钮角色）。
    ui::CommandButton::applyRole(m_saveButton, m_editMode ? ui::CommandRole::Primary : ui::CommandRole::Secondary);
    ui::CommandButton::applyRole(m_runButton, m_editMode ? ui::CommandRole::Secondary : ui::CommandRole::Primary);
    m_table->setEditTriggers(m_editMode ? QAbstractItemView::AllEditTriggers
                                        : QAbstractItemView::NoEditTriggers);
    bool blank = true;
    for (int row = 0; row < m_document.rowCount() && blank; ++row) {
        for (int col = 0; col < m_document.colCount(); ++col) {
            const ReportCell cell = m_document.cellAt(row, col);
            if (cell.cellType != kCellTypeText || !cell.text.isEmpty() || !cell.formula.isEmpty()) {
                blank = false;
                break;
            }
        }
    }
    m_sheetHint->setVisible(blank);
    refreshDetail();
}

void ReportPage::onCurrentCellChanged()
{
    refreshDetail();
}

void ReportPage::refreshDetail()
{
    if (m_detailCell == 0 || m_emptyHint == 0 || m_propertyPanel == 0) {
        return;
    }
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid()) {
        m_emptyHint->setVisible(true);
        m_propertyPanel->setVisible(false);
        return;
    }
    m_emptyHint->setVisible(false);
    m_propertyPanel->setVisible(true);
    const ReportCell cell = m_document.cellAt(current.row(), current.column());
    const QString content = cell.cellType == kCellTypeFormula ? cell.formula : cell.text;
    const QString shown = cell.runDisplay();
    const bool alarm = cell.missing || cell.hasError || shown == QString::fromLatin1(kMissingDisplay);
    m_detailLock = true;
    m_typeCombo->blockSignals(true);
    m_contentEdit->blockSignals(true);
    m_detailCell->setText(tr("单元格 %1").arg(cell.cellKey()));
    const int typeIndex = m_typeCombo->findData(cell.cellType);
    m_typeCombo->setCurrentIndex(typeIndex < 0 ? 0 : typeIndex);
    m_typeCombo->setEnabled(m_editMode);
    m_contentEdit->setText(content);
    m_contentEdit->setReadOnly(!m_editMode);
    QString runText = shown.isEmpty() ? tr("空") : shown;
    if (!cell.runMessage.isEmpty()) {
        runText += tr("（%1）").arg(cell.runMessage);
    }
    m_runValueLabel->setText(runText);
    ui::StatusColors::apply(m_runValueLabel, ui::StatusTone::Alarm, alarm);
    m_typeCombo->blockSignals(false);
    m_contentEdit->blockSignals(false);
    m_detailLock = false;
}

void ReportPage::onTypeChanged(int index)
{
    if (m_detailLock || index < 0 || !m_editMode) {
        return;
    }
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid()) {
        return;
    }
    ReportCell &cell = m_document.cellAt(current.row(), current.column());
    cell.cellType = m_typeCombo->itemData(index).toInt();
    if (cell.cellType == kCellTypeFormula && cell.formula.isEmpty()) {
        cell.formula = cell.text.startsWith(QLatin1Char('=')) ? cell.text : QString::fromLatin1("=");
    }
    m_model.refresh();
    refreshDetail();
}

void ReportPage::onContentEdited()
{
    if (m_detailLock || !m_editMode) {
        return;
    }
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid()) {
        return;
    }
    m_model.setData(current, m_contentEdit->text(), Qt::EditRole);
    refreshModeUi();
}

void ReportPage::onPeriodTypeChanged(int index)
{
    if (index < 0) {
        return;
    }
    m_document.meta().REPORTTYPE = m_periodCombo->itemData(index).toInt();
    if (m_navLock || m_navView == 0 || m_navView->model() == 0) {
        return;
    }
    const int type = m_periodCombo->itemData(index).toInt();
    for (int row = 0; row < m_navView->model()->rowCount(); ++row) {
        if (m_navView->model()->index(row, 0).data(Qt::UserRole).toInt() != type) {
            continue;
        }
        m_navLock = true;
        m_navView->selectRow(row);
        m_navLock = false;
        break;
    }
}

void ReportPage::onNavChanged(const QModelIndex &current)
{
    if (m_navLock || !current.isValid() || m_navView->model() == 0) {
        return;
    }
    const int type = m_navView->model()->index(current.row(), 0).data(Qt::UserRole).toInt();
    const int comboIndex = m_periodCombo->findData(type);
    if (comboIndex < 0 || comboIndex == m_periodCombo->currentIndex()) {
        return;
    }
    m_navLock = true;
    m_periodCombo->setCurrentIndex(comboIndex);
    m_navLock = false;
}

void ReportPage::onTimeAxisChanged(int index)
{
    if (index < 0) {
        return;
    }
    m_document.setTimeAxisOrientation(m_axisCombo->itemData(index).toInt());
}

void ReportPage::onApplySignalMapping()
{
    const QModelIndexList indexes = m_table->selectionModel()->selectedIndexes();
    if (indexes.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("映射信号"), tr("请先选择一块矩形单元格区域。"));
        return;
    }
    int top = indexes.first().row();
    int bottom = top;
    int left = indexes.first().column();
    int right = left;
    for (int i = 0; i < indexes.size(); ++i) {
        const QModelIndex idx = indexes.at(i);
        if (idx.row() < top) {
            top = idx.row();
        }
        if (idx.row() > bottom) {
            bottom = idx.row();
        }
        if (idx.column() < left) {
            left = idx.column();
        }
        if (idx.column() > right) {
            right = idx.column();
        }
    }
    const QRect area(left, top, right - left + 1, bottom - top + 1);
    QInputDialog dialog(this);
    dialog.setWindowTitle(tr("映射信号"));
    dialog.setLabelText(tr("按顺序映射的信号个数："));
    dialog.setInputMode(QInputDialog::IntInput);
    dialog.setIntRange(1, area.width() * area.height());
    dialog.setIntValue(area.width() * area.height());
    dialog.setIntStep(1);
    dialog.setOkButtonText(tr("确定"));
    dialog.setCancelButtonText(tr("取消"));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    const int count = dialog.intValue();
    QVector<SignalBinding> bindings;
    for (int i = 0; i < count; ++i) {
        SignalBinding binding;
        binding.signalId = 1000 + i;
        binding.sigType = kSigTypeAnalog;
        binding.valueType = kValueTypeAvg;
        binding.linkId = 0;
        binding.signalName = tr("信号 %1").arg(i + 1);
        bindings.append(binding);
    }
    const bool rowMajor = true;
    const int mapped = ReportSignalMapper::applyBindings(&m_document, area, bindings, rowMajor);
    m_model.refresh();
    refreshDetail();
    showNotice(this, QMessageBox::Information, tr("映射信号"),
               tr("已映射 %1 个单元格。保存前请先核对。").arg(mapped));
}

bool ReportPage::confirmSave() const
{
    QMessageBox box(const_cast<ReportPage *>(this));
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("确认保存"));
    box.setText(tr("是否通过 operate/db 写回报表定义和单元格？"));
    box.setStandardButtons(QMessageBox::Yes | QMessageBox::No);
    box.setButtonText(QMessageBox::Yes, tr("是"));
    box.setButtonText(QMessageBox::No, tr("否"));
    box.setDefaultButton(QMessageBox::No);
    return box.exec() == QMessageBox::Yes;
}

void ReportPage::onSaveClicked()
{
    if (!confirmSave()) {
        return;
    }
    ReportRepository repo(m_callbacks);
    QString error;
    if (!repo.saveReport(m_document, &error)) {
        showNotice(this, QMessageBox::Warning, tr("保存失败"), error);
        return;
    }
    emit saveRequested();
    showNotice(this, QMessageBox::Information, tr("保存"), tr("报表已保存。"));
}

void ReportPage::onRunClicked()
{
    setRunMode();
    ReportRunEngine engine(&m_document, m_callbacks);
    QString error;
    const bool ok = engine.runForDate(m_runDate->date(), &error);
    m_model.refresh();
    refreshDetail();
    emit runCompleted(ok);
    if (!ok && !error.isEmpty()) {
        showNotice(this, QMessageBox::Warning, tr("运行报表"), error);
    }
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
    if (!ReportExporter::exportHtml(m_document, !m_editMode, path, &error)) {
        showNotice(this, QMessageBox::Warning, tr("导出 HTML"), error);
    }
}

void ReportPage::onPrintClicked()
{
    QString error;
    if (!ReportExporter::printViaHtmlPreview(m_document, !m_editMode, this, &error)) {
        showNotice(this, QMessageBox::Warning, tr("打印"), error);
    }
}

void ReportPage::onLoadSample()
{
    if (m_callbacks == 0) {
        showNotice(this, QMessageBox::Information, tr("加载"), tr("未注册数据库回调，使用内存布局。"));
        return;
    }
    ReportRepository repo(m_callbacks);
    QString error;
    if (!repo.loadReport(m_document.meta().REPORTID, &m_document, &error)) {
        showNotice(this, QMessageBox::Warning, tr("加载失败"), error);
        return;
    }
    m_model.refresh();
    refreshDetail();
}

ReportPage *createReportPage(QWidget *parent, const ReportDbCallbacks *callbacks)
{
    ReportPage *page = new ReportPage(parent);
    page->setDbCallbacks(callbacks);
    return page;
}

} // namespace report
} // namespace arp
