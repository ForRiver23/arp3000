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
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableView>
#include <QToolBar>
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
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_toolbar = new QToolBar(this);
    m_periodCombo = new QComboBox(m_toolbar);
    m_periodCombo->addItem(tr("日报"), kReportTypeDaily);
    m_periodCombo->addItem(tr("月报"), kReportTypeMonthly);
    m_periodCombo->addItem(tr("年报"), kReportTypeYearly);

    m_axisCombo = new QComboBox(m_toolbar);
    m_axisCombo->addItem(tr("时间轴横向"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("时间轴纵向"), kTimeAxisVertical);

    m_runDate = new QDateEdit(QDate::currentDate(), m_toolbar);
    m_runDate->setCalendarPopup(true);
    m_runDate->setDisplayFormat(QString::fromUtf8("yyyy-MM-dd"));
    m_runDate->setVisible(false);

    m_saveButton = new QPushButton(tr("保存到数据库"), m_toolbar);
    m_runButton = new QPushButton(tr("运行报表"), m_toolbar);
    QPushButton *mapButton = new QPushButton(tr("将信号映射到选区"), m_toolbar);
    QPushButton *exportCsvButton = new QPushButton(tr("导出 CSV"), m_toolbar);
    QPushButton *exportHtmlButton = new QPushButton(tr("导出 HTML"), m_toolbar);
    QPushButton *printButton = new QPushButton(tr("打印"), m_toolbar);
    QPushButton *loadButton = new QPushButton(tr("从数据库加载"), m_toolbar);

    m_toolbar->addWidget(new QLabel(tr("周期："), m_toolbar));
    m_toolbar->addWidget(m_periodCombo);
    m_toolbar->addWidget(new QLabel(tr("布局："), m_toolbar));
    m_toolbar->addWidget(m_axisCombo);
    m_toolbar->addWidget(new QLabel(tr("运行日期："), m_toolbar));
    m_toolbar->addWidget(m_runDate);
    m_toolbar->addWidget(loadButton);
    m_toolbar->addWidget(mapButton);
    m_toolbar->addWidget(m_saveButton);
    m_toolbar->addWidget(m_runButton);
    m_toolbar->addWidget(exportCsvButton);
    m_toolbar->addWidget(exportHtmlButton);
    m_toolbar->addWidget(printButton);
    layout->addWidget(m_toolbar);

    m_table = new QTableView(this);
    m_table->setModel(&m_model);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setAlternatingRowColors(true);
    layout->addWidget(m_table, 1);

    connect(m_periodCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onPeriodTypeChanged(int)));
    connect(m_axisCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTimeAxisChanged(int)));
    connect(mapButton, SIGNAL(clicked()), this, SLOT(onApplySignalMapping()));
    connect(m_saveButton, SIGNAL(clicked()), this, SLOT(onSaveClicked()));
    connect(m_runButton, SIGNAL(clicked()), this, SLOT(onRunClicked()));
    connect(exportCsvButton, SIGNAL(clicked()), this, SLOT(onExportCsv()));
    connect(exportHtmlButton, SIGNAL(clicked()), this, SLOT(onExportHtml()));
    connect(printButton, SIGNAL(clicked()), this, SLOT(onPrintClicked()));
    connect(loadButton, SIGNAL(clicked()), this, SLOT(onLoadSample()));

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
    m_axisCombo->setEnabled(m_editMode);
    m_periodCombo->setEnabled(m_editMode);
    m_runDate->setVisible(!m_editMode);
    m_table->setEditTriggers(m_editMode ? QAbstractItemView::AllEditTriggers
                                        : QAbstractItemView::NoEditTriggers);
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
}

ReportPage *createReportPage(QWidget *parent, const ReportDbCallbacks *callbacks)
{
    ReportPage *page = new ReportPage(parent);
    page->setDbCallbacks(callbacks);
    return page;
}

} // namespace report
} // namespace arp
