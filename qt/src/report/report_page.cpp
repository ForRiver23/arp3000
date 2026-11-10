#include "report_page.h"

#include "report_constants.h"
#include "report_engine.h"
#include "report_export.h"
#include "report_mapper.h"
#include "report_repository.h"
#include "report_theme.h"

#include <QComboBox>
#include <QDateEdit>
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

ReportPage::ReportPage(QWidget *parent)
    : QWidget(parent)
    , m_callbacks(0)
    , m_editMode(true)
{
    setObjectName(QString::fromUtf8("ReportPage"));
    m_document.meta().REPORTID = 1;
    m_document.meta().REPORTNAME = QString::fromUtf8("SampleDailyReport");
    m_document.meta().REPORTTYPE = kReportTypeDaily;
    m_model.setDocument(&m_document);
    m_model.setMode(ReportGridModel::EditMode);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(6);

    m_toolbar = new QToolBar(this);
    m_periodCombo = new QComboBox(m_toolbar);
    m_periodCombo->addItem(tr("Daily report"), kReportTypeDaily);
    m_periodCombo->addItem(tr("Monthly report"), kReportTypeMonthly);
    m_periodCombo->addItem(tr("Yearly report"), kReportTypeYearly);

    m_axisCombo = new QComboBox(m_toolbar);
    m_axisCombo->addItem(tr("Time axis horizontal"), kTimeAxisHorizontal);
    m_axisCombo->addItem(tr("Time axis vertical"), kTimeAxisVertical);

    m_runDate = new QDateEdit(QDate::currentDate(), m_toolbar);
    m_runDate->setCalendarPopup(true);
    m_runDate->setDisplayFormat(QString::fromUtf8("yyyy-MM-dd"));
    m_runDate->setVisible(false);

    m_saveButton = new QPushButton(tr("Save to database"), m_toolbar);
    m_runButton = new QPushButton(tr("Run report"), m_toolbar);
    QPushButton *mapButton = new QPushButton(tr("Map signals to selection"), m_toolbar);
    QPushButton *exportCsvButton = new QPushButton(tr("Export CSV"), m_toolbar);
    QPushButton *exportHtmlButton = new QPushButton(tr("Export HTML"), m_toolbar);
    QPushButton *printButton = new QPushButton(tr("Print"), m_toolbar);
    QPushButton *loadButton = new QPushButton(tr("Load from database"), m_toolbar);

    m_toolbar->addWidget(new QLabel(tr("Period:"), m_toolbar));
    m_toolbar->addWidget(m_periodCombo);
    m_toolbar->addWidget(new QLabel(tr("Layout:"), m_toolbar));
    m_toolbar->addWidget(m_axisCombo);
    m_toolbar->addWidget(new QLabel(tr("Run date:"), m_toolbar));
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
        QMessageBox::warning(this, tr("Map signals"), tr("Select a rectangular cell area first."));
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
    bool ok = false;
    const int count = QInputDialog::getInt(this, tr("Map signals"), tr("Number of signals to map in order:"), area.width() * area.height(), 1,
                                           area.width() * area.height(), 1, &ok);
    if (!ok) {
        return;
    }
    QVector<SignalBinding> bindings;
    for (int i = 0; i < count; ++i) {
        SignalBinding binding;
        binding.signalId = 1000 + i;
        binding.sigType = kSigTypeAnalog;
        binding.valueType = kValueTypeAvg;
        binding.linkId = 0;
        binding.signalName = tr("Signal %1").arg(i + 1);
        bindings.append(binding);
    }
    const bool rowMajor = true;
    const int mapped = ReportSignalMapper::applyBindings(&m_document, area, bindings, rowMajor);
    m_model.refresh();
    QMessageBox::information(this, tr("Map signals"), tr("Mapped %1 cells. Review before save.").arg(mapped));
}

bool ReportPage::confirmSave() const
{
    const QMessageBox::StandardButton btn =
        QMessageBox::question(const_cast<ReportPage *>(this), tr("Confirm save"),
                              tr("Write report definition and cells back through operate/db?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    return btn == QMessageBox::Yes;
}

void ReportPage::onSaveClicked()
{
    if (!confirmSave()) {
        return;
    }
    ReportRepository repo(m_callbacks);
    QString error;
    if (!repo.saveReport(m_document, &error)) {
        QMessageBox::warning(this, tr("Save failed"), error);
        return;
    }
    emit saveRequested();
    QMessageBox::information(this, tr("Save"), tr("Report saved."));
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
        QMessageBox::warning(this, tr("Run report"), error);
    }
}

void ReportPage::onExportCsv()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export CSV"), QString(), tr("CSV (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!ReportExporter::exportCsv(m_document, !m_editMode, path, &error)) {
        QMessageBox::warning(this, tr("Export CSV"), error);
    }
}

void ReportPage::onExportHtml()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export HTML"), QString(), tr("HTML (*.html)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!ReportExporter::exportHtml(m_document, !m_editMode, path, &error)) {
        QMessageBox::warning(this, tr("Export HTML"), error);
    }
}

void ReportPage::onPrintClicked()
{
    QString error;
    if (!ReportExporter::printViaHtmlPreview(m_document, !m_editMode, this, &error)) {
        QMessageBox::warning(this, tr("Print"), error);
    }
}

void ReportPage::onLoadSample()
{
    if (m_callbacks == 0) {
        QMessageBox::information(this, tr("Load"), tr("No database callbacks; using in-memory layout."));
        return;
    }
    ReportRepository repo(m_callbacks);
    QString error;
    if (!repo.loadReport(m_document.meta().REPORTID, &m_document, &error)) {
        QMessageBox::warning(this, tr("Load failed"), error);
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
