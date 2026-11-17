#include "dbcfg_browse_widget.h"
#include "dbcfg_write_worker.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include <QComboBox>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QProgressDialog>
#include <QPushButton>
#include <QTableView>
#include <QThread>
#include <QVBoxLayout>

namespace arp {
namespace dbcfg {

DbcfgBrowseWidget::DbcfgBrowseWidget(QWidget *parent)
    : QWidget(parent)
    , m_backend(0)
    , m_writeThread(0)
    , m_writeWorker(0)
    , m_progress(0) {
    buildUi();
}

void DbcfgBrowseWidget::buildUi()
{
    QLabel *title = new QLabel(tr("数据浏览"), this);
    ui::TextRoles::apply(title, ui::TextRole::Title);

    m_backendLabel = new QLabel(this);
    ui::TextRoles::apply(m_backendLabel, ui::TextRole::Hint);

    m_tableCombo = new QComboBox(this);
    m_tableCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_tableCombo->setMinimumContentsLength(8);

    m_refreshButton = new QPushButton(tr("刷新"), this);
    m_writeButton = new QPushButton(tr("写回数据库"), this);
    ui::CommandButton::applyRole(m_writeButton, ui::CommandRole::Primary);

    QHBoxLayout *toolbar = new QHBoxLayout();
    toolbar->setContentsMargins(0, 0, 0, 0);
    toolbar->setSpacing(2);
    toolbar->addWidget(new QLabel(tr("表"), this));
    toolbar->addWidget(m_tableCombo, 1);
    toolbar->addWidget(m_refreshButton);
    toolbar->addWidget(m_writeButton);

    m_tableView = new QTableView(this);
    m_tableView->setModel(&m_model);
    m_tableView->setAlternatingRowColors(true);
    m_tableView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_tableView->setMinimumSize(0, 0);
    m_tableView->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
    m_tableView->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    m_tableView->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // 列宽按内容（加载后 DataTable::fitColumns），最后一列不拉满，表格右边多出来的宽度留空。
    m_tableView->horizontalHeader()->setStretchLastSection(false);

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addWidget(title);
    root->addWidget(m_backendLabel);
    root->addLayout(toolbar);
    root->addWidget(m_tableView, 1);

    connect(m_tableCombo, SIGNAL(currentIndexChanged(int)), this, SLOT(onTableChanged(int)));
    connect(m_refreshButton, SIGNAL(clicked()), this, SLOT(onRefreshClicked()));
    connect(m_writeButton, SIGNAL(clicked()), this, SLOT(onWriteClicked()));
}

void DbcfgBrowseWidget::setBackend(DbCfgBackend *backend)
{
    m_backend = backend;
    if (m_backend == 0) {
        m_backendLabel->setText(tr("后端：未连接"));
        return;
    }
    m_backendLabel->setText(tr("后端：%1").arg(m_backend->displayName()));
}

bool DbcfgBrowseWidget::loadSchemaCatalog()
{
    QString error;
    const QString path = m_catalog.defaultSqlPath();
    if (!m_catalog.loadFromOracleStructureSql(path, &error)) {
        showError(error);
        return false;
    }

    m_tableCombo->clear();
    const QStringList tables = m_catalog.tableNames();
    for (int i = 0; i < tables.size(); ++i) {
        m_tableCombo->addItem(tables.at(i), tables.at(i));
    }
    emit statusMessage(tr("已加载 %1 张表。").arg(tables.size()));
    if (m_tableCombo->count() > 0) {
        reloadCurrentTable();
    }
    return true;
}

void DbcfgBrowseWidget::onTableChanged(int index)
{
    Q_UNUSED(index);
    reloadCurrentTable();
}

void DbcfgBrowseWidget::reloadCurrentTable()
{
    if (m_backend == 0 || m_tableCombo->currentIndex() < 0) {
        return;
    }
    const QString tableName = m_tableCombo->currentData().toString();
    SchemaTable schema;
    if (!m_catalog.tableByName(tableName, &schema)) {
        showError(tr("无法解析表结构：%1").arg(tableName));
        return;
    }

    DbTablePage page;
    QString error;
    if (!m_backend->fetchTablePage(tableName, 0, 200, &page, &error)) {
        showError(error.isEmpty() ? tr("读取表数据失败。") : error);
        return;
    }
    m_model.resetPage(schema, page);
    ui::DataTable::fitColumns(m_tableView);
    emit statusMessage(tr("已加载表 %1（%2 行）。").arg(tableName).arg(page.rows.size()));
}

void DbcfgBrowseWidget::refreshTable()
{
    reloadCurrentTable();
}

void DbcfgBrowseWidget::onRefreshClicked()
{
    reloadCurrentTable();
}

void DbcfgBrowseWidget::onWriteClicked()
{
    if (m_backend == 0) {
        showError(tr("数据库后端未就绪。"));
        return;
    }
    if (m_tableCombo->currentIndex() < 0) {
        return;
    }
    if (m_writeThread != 0) {
        return;
    }

    const QString tableName = m_tableCombo->currentData().toString();
    const QStringList columns = m_model.columnNames();
    const QVector<QStringList> rows = m_model.rowsSnapshot();

    m_progress = new QProgressDialog(tr("正在写回数据库…"), tr("取消"), 0, 100, this);
    m_progress->setWindowModality(Qt::WindowModal);
    m_progress->setMinimumDuration(0);
    m_progress->setValue(0);

    m_writeThread = new QThread(this);
    m_writeWorker = new DbcfgWriteWorker();
    m_writeWorker->setBackend(m_backend);
    m_writeWorker->setPayload(tableName, columns, rows);
    m_writeWorker->moveToThread(m_writeThread);

    connect(m_writeThread, SIGNAL(started()), m_writeWorker, SLOT(run()));
    connect(m_writeWorker, SIGNAL(progressChanged(int,QString)),
            this, SLOT(onWriteProgress(int,QString)));
    connect(m_writeWorker, SIGNAL(finished(bool,QString)),
            this, SLOT(onWriteFinished(bool,QString)));
    connect(m_writeWorker, SIGNAL(finished(bool,QString)), m_writeThread, SLOT(quit()));
    connect(m_writeThread, SIGNAL(finished()), m_writeWorker, SLOT(deleteLater()));
    connect(m_writeThread, SIGNAL(finished()), m_writeThread, SLOT(deleteLater()));

    m_writeThread->start();
}

void DbcfgBrowseWidget::onWriteProgress(int percent, const QString &message)
{
    if (m_progress != 0) {
        m_progress->setValue(percent);
        m_progress->setLabelText(message);
    }
}

void DbcfgBrowseWidget::onWriteFinished(bool success, const QString &message)
{
    if (m_progress != 0) {
        m_progress->setValue(100);
        m_progress->close();
        m_progress->deleteLater();
        m_progress = 0;
    }
    m_writeThread = 0;
    m_writeWorker = 0;

    if (success) {
        emit statusMessage(message);
    } else {
        showError(message);
    }
}

void DbcfgBrowseWidget::teardownWriteThread()
{
    if (m_writeThread != 0) {
        m_writeThread->quit();
        m_writeThread->wait(3000);
    }
}

void DbcfgBrowseWidget::showError(const QString &message)
{
    QMessageBox::warning(this, tr("数据浏览"), message);
}

} // namespace dbcfg
} // namespace arp
