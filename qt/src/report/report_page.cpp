#include "report_page.h"

#include "report_constants.h"
#include "report_engine.h"
#include "report_export.h"
#include "report_mapper.h"
#include "report_repository.h"
#include "report_theme.h"

#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QFileDialog>
#include <QFrame>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSizePolicy>
#include <QSplitter>
#include <QTableView>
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

QString cellTypeName(int cellType)
{
    switch (cellType) {
    case kCellTypeFormula:
        return QObject::tr("公式");
    case kCellTypeSignal:
        return QObject::tr("信号");
    case kCellTypeTimeLabel:
        return QObject::tr("时间");
    case kCellTypeStaticNumber:
        return QObject::tr("数值");
    case kCellTypeText:
    default:
        return QObject::tr("文本");
    }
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
    scroll->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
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
{
    setObjectName(QString::fromUtf8("ReportPage"));
    m_document.meta().REPORTID = 1;
    m_document.meta().REPORTNAME = QString::fromUtf8("示例日报");
    m_document.meta().REPORTTYPE = kReportTypeDaily;
    m_model.setDocument(&m_document);
    m_model.setMode(ReportGridModel::EditMode);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(2, 2, 2, 2);
    layout->setSpacing(0);

    QWidget *sideBody = new QWidget(this);
    sideBody->setObjectName(QString::fromUtf8("ReportSideBody"));
    QVBoxLayout *sideLayout = new QVBoxLayout(sideBody);
    sideLayout->setContentsMargins(4, 4, 4, 4);
    sideLayout->setSpacing(4);
    sideLayout->addWidget(new QLabel(tr("操作"), sideBody));

    m_periodCombo = new QComboBox(sideBody);
    m_periodCombo->addItem(tr("日报"), kReportTypeDaily);
    m_periodCombo->addItem(tr("月报"), kReportTypeMonthly);
    m_periodCombo->addItem(tr("年报"), kReportTypeYearly);

    m_axisCombo = new QComboBox(sideBody);
    m_axisCombo->addItem(tr("时间轴横向"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("时间轴纵向"), kTimeAxisVertical);

    m_dateLabel = new QLabel(tr("运行日期："), sideBody);
    m_runDate = new QDateEdit(QDate::currentDate(), sideBody);
    m_runDate->setCalendarPopup(true);
    m_runDate->setDisplayFormat(QString::fromUtf8("yyyy-MM-dd"));

    QPushButton *loadButton = new QPushButton(tr("从数据库加载"), sideBody);
    m_mapButton = new QPushButton(tr("将信号映射到选区"), sideBody);
    m_saveButton = new QPushButton(tr("保存到数据库"), sideBody);
    m_runButton = new QPushButton(tr("运行报表"), sideBody);
    QPushButton *exportCsvButton = new QPushButton(tr("导出 CSV"), sideBody);
    QPushButton *exportHtmlButton = new QPushButton(tr("导出 HTML"), sideBody);
    QPushButton *printButton = new QPushButton(tr("打印"), sideBody);

    sideLayout->addWidget(new QLabel(tr("周期："), sideBody));
    stackControl(sideLayout, m_periodCombo);
    sideLayout->addWidget(new QLabel(tr("布局："), sideBody));
    stackControl(sideLayout, m_axisCombo);
    sideLayout->addWidget(m_dateLabel);
    stackControl(sideLayout, m_runDate);
    stackControl(sideLayout, loadButton);
    stackControl(sideLayout, m_mapButton);
    stackControl(sideLayout, m_saveButton);
    stackControl(sideLayout, m_runButton);
    stackControl(sideLayout, exportCsvButton);
    stackControl(sideLayout, exportHtmlButton);
    stackControl(sideLayout, printButton);
    sideLayout->addStretch(1);

    m_table = new QTableView(this);
    m_table->setObjectName(QString::fromUtf8("ReportTable"));
    m_table->setModel(&m_model);
    m_table->setAlternatingRowColors(true);
    m_table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setStretchLastSection(false);
    m_table->horizontalHeader()->setDefaultSectionSize(88);
    m_table->horizontalHeader()->setMinimumSectionSize(72);
    m_table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_table->setMinimumWidth(280);

    QWidget *detailBody = new QWidget(this);
    detailBody->setObjectName(QString::fromUtf8("ReportDetailBody"));
    QVBoxLayout *detailLayout = new QVBoxLayout(detailBody);
    detailLayout->setContentsMargins(4, 4, 4, 4);
    detailLayout->setSpacing(4);
    m_detailCell = new QLabel(tr("未选择单元格"), detailBody);
    m_detailKind = new QLabel(tr("类型："), detailBody);
    m_detailBody = new QLabel(tr("内容："), detailBody);
    m_detailRun = new QLabel(tr("运行显示："), detailBody);
    m_detailCell->setWordWrap(true);
    m_detailKind->setWordWrap(true);
    m_detailBody->setWordWrap(true);
    m_detailRun->setWordWrap(true);
    detailLayout->addWidget(new QLabel(tr("单元格"), detailBody));
    detailLayout->addWidget(m_detailCell);
    detailLayout->addWidget(m_detailKind);
    detailLayout->addWidget(m_detailBody);
    detailLayout->addWidget(m_detailRun);
    detailLayout->addStretch(1);

    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QString::fromUtf8("ReportSplit"));
    split->setChildrenCollapsible(false);
    split->setHandleWidth(4);
    split->addWidget(makeColumn(sideBody, QString::fromUtf8("ReportSide"), 168, 220));
    split->addWidget(m_table);
    split->addWidget(makeColumn(detailBody, QString::fromUtf8("ReportDetail"), 168, 220));
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    split->setSizes(QList<int>() << 188 << 640 << 188);

    QScrollArea *pageScroll = new QScrollArea(this);
    pageScroll->setObjectName(QString::fromUtf8("ReportPageScroll"));
    pageScroll->setWidget(split);
    pageScroll->setWidgetResizable(true);
    pageScroll->setFrameShape(QFrame::NoFrame);
    pageScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    pageScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    layout->addWidget(pageScroll, 1);

    connect(m_periodCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPeriodTypeChanged(int)));
    connect(m_axisCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTimeAxisChanged(int)));
    connect(m_mapButton, SIGNAL(clicked()), this, SLOT(onApplySignalMapping()));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(m_runButton, SIGNAL(clicked()), this, SLOT(onRunClicked()));
    connect(exportCsvButton, SIGNAL(clicked()), this, SLOT(onExportCsv()));
    connect(exportHtmlButton, SIGNAL(clicked()), this, SLOT(onExportHtml()));
    connect(printButton, SIGNAL(clicked()), this, SLOT(onPrintClicked()));
    connect(loadButton, SIGNAL(clicked()), this, SLOT(onLoadSample()));
    connect(m_table->selectionModel(), SIGNAL(currentChanged(QModelIndex,QModelIndex)),
            this, SLOT(onCurrentCellChanged()));

    applyStudioReportStyle(this);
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
    m_saveButton->setVisible(m_editMode);
    m_mapButton->setVisible(m_editMode);
    m_axisCombo->setEnabled(m_editMode);
    m_periodCombo->setEnabled(m_editMode);
    m_dateLabel->setVisible(!m_editMode);
    m_runDate->setVisible(!m_editMode);
    m_table->setEditTriggers(m_editMode ? QAbstractItemView::AllEditTriggers
                                        : QAbstractItemView::NoEditTriggers);
    refreshDetail();
}

void ReportPage::onCurrentCellChanged()
{
    refreshDetail();
}

void ReportPage::refreshDetail()
{
    if (m_detailCell == 0) {
        return;
    }
    const QModelIndex current = m_table->currentIndex();
    if (!current.isValid()) {
        m_detailCell->setText(tr("未选择单元格"));
        m_detailKind->setText(tr("类型："));
        m_detailBody->setText(tr("内容："));
        m_detailRun->setText(tr("运行显示："));
        return;
    }
    const ReportCell cell = m_document.cellAt(current.row(), current.column());
    const QString content = cell.cellType == kCellTypeFormula ? cell.formula : cell.text;
    const QString shown = cell.runDisplay();
    m_detailCell->setText(tr("单元格 %1").arg(cell.cellKey()));
    m_detailKind->setText(tr("类型：%1").arg(cellTypeName(cell.cellType)));
    m_detailBody->setText(tr("内容：%1").arg(content.isEmpty() ? tr("空") : content));
    m_detailRun->setText(tr("运行显示：%1").arg(shown.isEmpty() ? tr("空") : shown));
}

void ReportPage::onPeriodTypeChanged(int index)
{
    if (index < 0) {
        return;
    }
    m_document.meta().REPORTTYPE = m_periodCombo->itemData(index).toInt();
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
