#include "maint_window.h"

#include "backup_panel.h"
#include "export_panel.h"
#include "import_panel.h"

#include "model.h"
#include "schema.h"
#include "style.h"
#include "worker.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"

#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace dbmaint {

namespace {

/* 六项在页栈里的位置，同 pageKeys() 的顺序。 */
enum PageIndex { PageImport, PageExport, PageUpgrade, PageBackup, PageCleanup, PageHistory };

struct UpgradePage {
    QWidget *root;
    QLabel *sysId;
    QLineEdit *cfgVersion;
    QDateTimeEdit *updateTime;
    QLabel *version;
    QLabel *modifyFlag;
    QLabel *dbTime;
    QLabel *modifyResult;
    QLabel *dbId;
    QPushButton *reload;
    QPushButton *writeCfg;
    QWidget *progressRow;
    QProgressBar *progress;
    QLabel *result;
    QString sysIdText;

    UpgradePage()
        : root(0)
        , sysId(0)
        , cfgVersion(0)
        , updateTime(0)
        , version(0)
        , modifyFlag(0)
        , dbTime(0)
        , modifyResult(0)
        , dbId(0)
        , reload(0)
        , writeCfg(0)
        , progressRow(0)
        , progress(0)
        , result(0) {
    }
};

struct CleanupPage {
    QWidget *root;
    QLineEdit *years;
    QPushButton *writeYears;
    QPushButton *preview;
    QPushButton *commit;
    QLabel *cutoff;
    CleanupModel *model;
    QTableView *view;
    QWidget *progressRow;
    QProgressBar *progress;
    QLabel *result;
    QString sysId;

    CleanupPage()
        : root(0)
        , years(0)
        , writeYears(0)
        , preview(0)
        , commit(0)
        , cutoff(0)
        , model(0)
        , view(0)
        , progressRow(0)
        , progress(0)
        , result(0) {
    }
};

struct HistoryPage {
    QWidget *root;
    QComboBox *table;
    QPushButton *reload;
    GridModel *model;
    QTableView *view;
    QLabel *count;
    QWidget *progressRow;
    QProgressBar *progress;
    QLabel *result;

    HistoryPage()
        : root(0)
        , table(0)
        , reload(0)
        , model(0)
        , view(0)
        , count(0)
        , progressRow(0)
        , progress(0)
        , result(0) {
    }
};

QProgressBar *makeProgress(QWidget *parent)
{
    QProgressBar *bar = new QProgressBar(parent);
    bar->setRange(0, 100);
    bar->setValue(0);
    bar->setTextVisible(true);
    bar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return bar;
}

/* 后台任务的进度：进度条和「取消」一行，只在任务进行时显示（空闲时一直摆着 0% 的进度条没有用）。 */
QWidget *makeProgressRow(QWidget *parent, QProgressBar **bar, QPushButton **cancel)
{
    QWidget *row = new QWidget(parent);
    QHBoxLayout *layout = new QHBoxLayout(row);
    Style::polish(layout);
    *bar = makeProgress(row);
    *cancel = Style::button(MaintWindow::tr("取消"), false, row);
    layout->addWidget(*bar, 1);
    layout->addWidget(*cancel);
    row->setMaximumWidth(Style::columnWidth());
    row->setVisible(false);
    return row;
}

void fillCombo(QComboBox *box, int role)
{
    const QVector<const TableSpec *> tables = tablesWithRole(role);
    for (int i = 0; i < tables.size(); ++i) {
        box->addItem(tableTitle(*tables.at(i)), QString::fromLatin1(tables.at(i)->sqlName));
    }
    // 下拉框按最长的表名定宽，跟在「记录」后面，不拉满一行。
    box->setSizeAdjustPolicy(QComboBox::AdjustToContents);
}

QDateTimeEdit *makeTimeEdit(QWidget *parent)
{
    QDateTimeEdit *edit = new QDateTimeEdit(parent);
    edit->setDisplayFormat(QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
    edit->setCalendarPopup(true);
    return edit;
}

/* 只看不改的值：普通文字（可以选中复制），不做成灰掉的输入框。 */
QLabel *readOnlyValue(const QString &text, QWidget *parent)
{
    QLabel *label = new QLabel(text, parent);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

/* 一行按钮，靠左。 */
QHBoxLayout *buttonRow(const QList<QPushButton *> &buttons)
{
    QHBoxLayout *row = new QHBoxLayout();
    Style::polish(row);
    for (int i = 0; i < buttons.size(); ++i) {
        row->addWidget(buttons.at(i));
    }
    row->addStretch(1);
    return row;
}

} // namespace

struct MaintWindow::Pages {
    QStackedWidget *stack;
    ImportPanel *importPanel;
    ExportPanel *exportPanel;
    UpgradePage upgradePage;
    BackupPanel *backupPanel;
    CleanupPage cleanupPage;
    HistoryPage historyPage;

    Pages()
        : stack(0)
        , importPanel(0)
        , exportPanel(0)
        , backupPanel(0) {
    }

    /* 配置库导入、导出和备份恢复用自己的进度框，不走这里。 */
    QProgressBar *progressBar(int page) const
    {
        if (page == PageUpgrade) {
            return upgradePage.progress;
        }
        if (page == PageCleanup) {
            return cleanupPage.progress;
        }
        if (page == PageHistory) {
            return historyPage.progress;
        }
        return 0;
    }

    QWidget *progressRow(int page) const
    {
        if (page == PageUpgrade) {
            return upgradePage.progressRow;
        }
        if (page == PageCleanup) {
            return cleanupPage.progressRow;
        }
        if (page == PageHistory) {
            return historyPage.progressRow;
        }
        return 0;
    }

    QLabel *resultLabel(int page) const
    {
        if (page == PageUpgrade) {
            return upgradePage.result;
        }
        if (page == PageCleanup) {
            return cleanupPage.result;
        }
        if (page == PageHistory) {
            return historyPage.result;
        }
        return 0;
    }

    void finishProgress(int page, bool ok)
    {
        QProgressBar *bar = progressBar(page);
        if (bar == 0) {
            return;
        }
        bar->setFormat(QStringLiteral("%p%"));
        bar->setValue(ok ? 100 : 0);
    }
};

MaintWindow::MaintWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_pages(new Pages)
    , m_worker(0)
    , m_session(0)
    , m_database(nullptr)
    , m_pendingDatabase(nullptr)
    , m_hasPendingDatabase(false)
    , m_hasWorkerConfig(false)
    , m_singleThreadWorker(false)
    , m_workerThreaded(false)
    , m_started(false)
    , m_busy(false)
    , m_archiveBusy(false)
    , m_editable(true)
    , m_busyPage(-1) {
    setWindowTitle(tr("数据库维护"));
    const int line = fontMetrics().height();
    setMinimumSize(line * 16, line * 10);
    buildUi();
}

MaintWindow::~MaintWindow()
{
    if (m_pages != 0) {
        if (m_pages->importPanel != 0) {
            m_pages->importPanel->cancelActiveOperation();
        }
        if (m_pages->exportPanel != 0) {
            m_pages->exportPanel->cancelActiveOperation();
        }
        if (m_pages->backupPanel != 0) {
            m_pages->backupPanel->cancelActiveOperation();
        }
    }
    stopWorker();
    delete m_pages;
    m_pages = 0;
}

QStringList MaintWindow::pageKeys()
{
    return QStringList() << QStringLiteral("import") << QStringLiteral("export") << QStringLiteral("upgrade")
                         << QStringLiteral("backup") << QStringLiteral("cleanup") << QStringLiteral("history");
}

QStringList MaintWindow::pageTitles()
{
    return QStringList() << tr("配置库导入") << tr("配置库导出") << tr("版本升级") << tr("备份恢复")
                         << tr("历史清理") << tr("历史记录");
}

void MaintWindow::setSession(Session *session)
{
    m_session = session;
    syncWorkerSource();
}

void MaintWindow::setDatabase(arp::db::Database *database)
{
    if (m_archiveBusy) {
        m_pendingDatabase = database;
        m_hasPendingDatabase = true;
        if (database != m_database && m_pages != 0) {
            m_pages->importPanel->cancelActiveOperation();
            m_pages->exportPanel->cancelActiveOperation();
            m_pages->backupPanel->cancelActiveOperation();
        }
        return;
    }
    applyDatabase(database);
}

void MaintWindow::applyDatabase(arp::db::Database *database)
{
    m_database = database;
    m_pages->importPanel->setDatabase(database);
    m_pages->exportPanel->setDatabase(database);
    m_pages->backupPanel->setDatabase(database);
    syncWorkerSource();
}

void MaintWindow::syncWorkerSource()
{
    arp::db::Database *db = m_database;
    if (db == nullptr && m_session != nullptr) {
        db = m_session->database();
    }
    Session *workerSession = m_session;
    arp::db::DatabaseConfig config;
    if (db != nullptr) {
        if (extractDatabaseConfig(db, &config) && !isSqliteMemoryDatabase(config)) {
            /* 真实库与文件 SQLite：工作线程按配置独立开关连接，绝不与界面共享 QSqlDatabase。 */
            m_hasWorkerConfig = true;
            m_workerConfig = config;
            m_singleThreadWorker = false;
            m_borrowedSession.reset();
            workerSession = nullptr;
        } else {
            /* 单连接 SQLite 内存库无法经克隆配置共享数据，保持工作对象在当前线程串行执行。 */
            m_hasWorkerConfig = false;
            m_workerConfig = arp::db::DatabaseConfig();
            m_singleThreadWorker = true;
            if (m_session != nullptr && m_session->database() == db) {
                m_borrowedSession.reset();
                workerSession = m_session;
            } else {
                m_borrowedSession.reset(new BorrowedDatabaseSession(db));
                workerSession = m_borrowedSession.get();
            }
        }
    } else {
        m_borrowedSession.reset();
        m_hasWorkerConfig = false;
        m_workerConfig = arp::db::DatabaseConfig();
        m_singleThreadWorker = false;
    }
    if (m_worker != 0) {
        if (m_started && !m_busy && m_workerThreaded != !m_singleThreadWorker) {
            stopWorker();
            startWorker();
            return;
        }
        if (m_hasWorkerConfig) {
            m_worker->setDatabaseConfig(m_workerConfig);
            m_worker->setSession(nullptr);
        } else {
            m_worker->clearDatabaseConfig();
            m_worker->setSession(workerSession);
        }
    }
}

void MaintWindow::setOperatorName(const QString &name)
{
    m_operatorName = name;
}

void MaintWindow::setEditable(bool editable)
{
    m_editable = editable;
    updateActionStates();
}

bool MaintWindow::isBusy() const
{
    return m_busy || m_archiveBusy;
}

bool MaintWindow::isArchiveBusy() const
{
    return m_archiveBusy;
}

void MaintWindow::closeEvent(QCloseEvent *event)
{
    if (m_archiveBusy) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MaintWindow::onArchiveBusyChanged(bool)
{
    const bool wasBusy = isBusy();
    const bool wasArchiveBusy = m_archiveBusy;
    m_archiveBusy = m_pages != 0
                    && (m_pages->importPanel->isRunning() || m_pages->exportPanel->isRunning()
                        || m_pages->backupPanel->isRunning());
    if (!m_archiveBusy && m_hasPendingDatabase) {
        arp::db::Database *pending = m_pendingDatabase;
        m_pendingDatabase = nullptr;
        m_hasPendingDatabase = false;
        applyDatabase(pending);
    }
    updateActionStates();
    if (m_archiveBusy != wasArchiveBusy) {
        emit archiveBusyChanged(m_archiveBusy);
    }
    if (isBusy() != wasBusy) {
        emit busyChanged(isBusy());
    }
}

void MaintWindow::stopWorker()
{
    if (!m_started) {
        return;
    }
    m_cancel.storeRelease(1);
    if (m_workerThreaded) {
        m_thread.quit();
        m_thread.wait();
    }
    delete m_worker;
    m_worker = 0;
    m_workerThreaded = false;
    m_started = false;
}

void MaintWindow::start()
{
    if (m_started) {
        return;
    }
    startWorker();
}

void MaintWindow::startWorker()
{
    m_worker = new TaskWorker(&m_cancel);
    if (m_hasWorkerConfig) {
        m_worker->setDatabaseConfig(m_workerConfig);
    } else {
        m_worker->setSession(m_borrowedSession ? m_borrowedSession.get() : m_session);
    }
    connect(this, &MaintWindow::requestLoadUpgrade, m_worker, &TaskWorker::reloadUpgrade, Qt::QueuedConnection);
    connect(this, &MaintWindow::requestWriteCfg, m_worker, &TaskWorker::writeCfg, Qt::QueuedConnection);
    connect(this, &MaintWindow::requestPreviewCleanup, m_worker, &TaskWorker::previewCleanup, Qt::QueuedConnection);
    connect(this, &MaintWindow::requestCommitCleanup, m_worker, &TaskWorker::commitCleanup, Qt::QueuedConnection);
    connect(this, &MaintWindow::requestWriteRetention, m_worker, &TaskWorker::writeRetention, Qt::QueuedConnection);
    connect(this, &MaintWindow::requestLoadHistory, m_worker, &TaskWorker::loadHistory, Qt::QueuedConnection);
    connect(m_worker, &TaskWorker::taskProgress, this, [this](int done, int total, const QString &text) {
        QProgressBar *bar = m_pages->progressBar(m_busyPage);
        if (bar == 0) {
            return;
        }
        const int percent = total <= 0 ? 0 : (done * 100) / total;
        bar->setValue(percent);
        bar->setFormat(text);
    });
    connect(m_worker, &TaskWorker::taskFailed, this, [this](const QString &token, const QString &error) {
        Q_UNUSED(token);
        QLabel *label = m_pages->resultLabel(m_busyPage);
        showResult(label, false, error);
        m_pages->finishProgress(m_busyPage, false);
        setBusy(false, m_busyPage);
        emit settled();
    });
    connect(m_worker, &TaskWorker::taskMessage, this, [this](const QString &token, bool ok, const QString &message) {
        QLabel *label = m_pages->resultLabel(m_busyPage);
        showResult(label, ok, message);
        if (token == QLatin1String(taskid::kRetention) && ok) {
            m_pages->finishProgress(m_busyPage, true);
            setBusy(false, m_busyPage);
            emit requestPreviewCleanup();
            setBusy(true, PageCleanup);
            return;
        }
        m_pages->finishProgress(m_busyPage, ok);
        setBusy(false, m_busyPage);
        emit settled();
    });
    connect(m_worker, &TaskWorker::tableReady, this,
            [this](const QString &token, const QStringList &columns, const QVector<QStringList> &rows, int total) {
                GridModel *model = 0;
                QString table;
                QLabel *count = 0;
                if (token == QLatin1String(taskid::kHistory)) {
                    model = m_pages->historyPage.model;
                    table = currentConfigTable(m_pages->historyPage.table);
                    count = m_pages->historyPage.count;
                }
                if (model == 0) {
                    return;
                }
                const TableSpec *spec = findTable(table);
                QStringList headers;
                for (int i = 0; i < columns.size(); ++i) {
                    const ColumnSpec *column = spec == 0 ? 0 : findColumn(*spec, columns.at(i));
                    QString header = column == 0 ? tr("字段") : columnHeader(*column);
                    if (header.compare(columns.at(i), Qt::CaseInsensitive) == 0) {
                        header = tr("字段");
                    }
                    headers.append(header);
                }
                model->setGrid(columns, headers, rows);
                if (count != 0) {
                    if (total > rows.size()) {
                        count->setText(tr("显示前 %1 行，共 %2 行").arg(rows.size()).arg(total));
                    } else {
                        count->setText(tr("共 %1 行").arg(total));
                    }
                }
            });
    connect(m_worker, &TaskWorker::upgradeReady, this, [this](const QStringList &fields) {
        const bool hasSys = fields.value(0) == QLatin1String("1");
        m_pages->upgradePage.sysIdText = fields.value(1);
        m_pages->upgradePage.cfgVersion->setText(fields.value(2));
        QDateTime updated = QDateTime::fromString(fields.value(3), QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
        if (!updated.isValid()) {
            updated = QDateTime::fromString(fields.value(3), Qt::ISODate);
        }
        if (updated.isValid()) {
            m_pages->upgradePage.updateTime->setDateTime(updated);
        }
        m_pages->upgradePage.version->setText(hasSys ? fields.value(4) : tr("未读取"));
        m_pages->upgradePage.sysId->setText(hasSys ? tr("编号 %1").arg(fields.value(1)) : tr("没有系统信息行"));
        const bool hasDb = fields.value(6) == QLatin1String("1");
        m_pages->upgradePage.modifyFlag->setText(fields.value(8));
        QDateTime dbTime = QDateTime::fromString(fields.value(9), QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
        if (!dbTime.isValid()) {
            dbTime = QDateTime::fromString(fields.value(9), Qt::ISODate);
        }
        m_pages->upgradePage.dbTime->setText(
            dbTime.isValid() ? dbTime.toString(QString::fromLatin1("yyyy-MM-dd HH:mm:ss")) : QString());
        m_pages->upgradePage.modifyResult->setText(fields.value(10));
        m_pages->upgradePage.dbId->setText(hasDb ? tr("编号 %1").arg(fields.value(7))
                                                 : tr("没有改库版本记录"));
        m_pages->cleanupPage.sysId = fields.value(1);
        if (!fields.value(5).isEmpty()) {
            m_pages->cleanupPage.years->setText(fields.value(5));
        }
    });
    connect(m_worker, &TaskWorker::cleanupReady, this,
            [this](const QString &sysId, const QString &years, const QString &cutoff,
                   const QString &blockReason, const QString &canDelete, const QStringList &titles,
                   const QStringList &tables, const QStringList &notes, const QStringList &totals,
                   const QStringList &deletes, const QStringList &selectable) {
                Q_UNUSED(blockReason);
                if (!sysId.isEmpty()) {
                    m_pages->cleanupPage.sysId = sysId;
                }
                if (!years.isEmpty()) {
                    m_pages->cleanupPage.years->setText(years);
                }
                if (canDelete == QLatin1String("1")) {
                    m_pages->cleanupPage.cutoff->setText(tr("早于 %1 的记录可以清理").arg(cutoff));
                } else {
                    m_pages->cleanupPage.cutoff->setText(tr("当前不按年限删除"));
                }
                QVector<CleanupModel::Row> rows;
                const int count = titles.size();
                for (int i = 0; i < count; ++i) {
                    CleanupModel::Row row;
                    row.title = titles.value(i);
                    row.table = tables.value(i);
                    row.note = notes.value(i);
                    row.totalCount = totals.value(i).toInt();
                    row.deleteCount = deletes.value(i).toInt();
                    const bool protectedTable =
                        row.table.compare(QLatin1String("CFGMODIFYINDEXLOG"), Qt::CaseInsensitive) == 0
                        || row.table.compare(QLatin1String("RTMODIFYONLINE"), Qt::CaseInsensitive) == 0
                        || row.table.compare(QLatin1String("CFGMODIFYLOG"), Qt::CaseInsensitive) == 0
                        || row.table.compare(QLatin1String("DBMODIFYVERSION"), Qt::CaseInsensitive) == 0;
                    row.selectable = !protectedTable && selectable.value(i) == QLatin1String("1");
                    row.checked = row.selectable && row.deleteCount > 0;
                    rows.append(row);
                }
                m_pages->cleanupPage.model->setRows(rows);
            });
    if (!m_singleThreadWorker) {
        m_worker->moveToThread(&m_thread);
        m_thread.start();
        m_workerThreaded = true;
    } else {
        m_workerThreaded = false;
    }
    m_started = true;
}

void MaintWindow::selectPage(int index)
{
    if (m_archiveBusy || m_pages == 0 || m_pages->stack == 0) {
        return;
    }
    if (index < 0 || index >= m_pages->stack->count()) {
        return;
    }
    m_pages->stack->setCurrentIndex(index);
    armPage(index);
}

bool MaintWindow::selectPage(const QString &key)
{
    if (m_archiveBusy) {
        return false;
    }
    const int index = pageKeys().indexOf(key);
    if (index < 0) {
        return false;
    }
    selectPage(index);
    return true;
}

int MaintWindow::currentPage() const
{
    return m_pages->stack->currentIndex();
}

void MaintWindow::showResult(QLabel *label, bool ok, const QString &text)
{
    if (label == 0) {
        return;
    }
    label->setText(text);
    const bool warning = text.contains(tr("暂不可用")) || text.contains(tr("不会删除")) ||
                         text.contains(tr("未配置")) || text.contains(tr("已取消"));
    if (!ok && !warning) {
        ui::StatusColors::apply(label, ui::StatusTone::Alarm);
    } else if (warning) {
        ui::StatusColors::apply(label, ui::StatusTone::LowAlarm);
    } else {
        ui::StatusColors::apply(label, ui::StatusTone::Normal);
    }
}

void MaintWindow::setBusy(bool busy, int page)
{
    const bool wasBusy = isBusy();
    m_busy = busy;
    m_busyPage = page;
    updateActionStates();
    QWidget *row = m_pages->progressRow(page);
    if (row != 0) {
        row->setVisible(busy);
    }
    if (busy) {
        QProgressBar *bar = m_pages->progressBar(page);
        if (bar != 0) {
            bar->setValue(0);
            bar->setFormat(tr("正在执行"));
        }
    }
    if (isBusy() != wasBusy) {
        emit busyChanged(isBusy());
    }
}

void MaintWindow::updateActionStates()
{
    const bool busy = isBusy();
    const bool idle = !busy;
    const bool writable = idle && m_editable;
    m_pages->importPanel->setBusy(busy);
    m_pages->importPanel->setEditable(m_editable);
    m_pages->exportPanel->setBusy(busy);
    m_pages->backupPanel->setBusy(busy);
    m_pages->backupPanel->setEditable(m_editable);
    m_pages->upgradePage.reload->setEnabled(idle);
    m_pages->upgradePage.writeCfg->setEnabled(writable);
    m_pages->upgradePage.cfgVersion->setReadOnly(!m_editable);
    m_pages->upgradePage.updateTime->setReadOnly(!m_editable);
    m_pages->cleanupPage.preview->setEnabled(idle);
    m_pages->cleanupPage.writeYears->setEnabled(writable);
    m_pages->cleanupPage.commit->setEnabled(writable);
    m_pages->cleanupPage.years->setReadOnly(!m_editable);
    m_pages->historyPage.table->setEnabled(idle);
    m_pages->historyPage.reload->setEnabled(idle);
}

void MaintWindow::fillConfigHeaders(GridModel *model, const QString &table)
{
    const TableSpec *spec = findTable(table);
    if (model == 0 || spec == 0) {
        return;
    }
    QStringList keys;
    QStringList headers;
    for (int i = 0; i < spec->columnCount; ++i) {
        keys.append(QString::fromLatin1(spec->columns[i].sqlName));
        QString header = columnHeader(spec->columns[i]);
        if (header.compare(keys.at(i), Qt::CaseInsensitive) == 0) {
            header = tr("字段");
        }
        headers.append(header);
    }
    model->setGrid(keys, headers, QVector<QStringList>());
}

QString MaintWindow::currentConfigTable(QComboBox *box) const
{
    if (box == 0) {
        return QString();
    }
    return box->currentData().toString();
}

/* 写回、清理这类改了就收不回的操作：按钮写动作本身，缺省按钮是取消（同导入、恢复）。 */
bool MaintWindow::confirmAction(const QString &title, const QString &text, const QString &action)
{
    return ui::Notice::confirmAction(this, title, text, action);
}

void MaintWindow::armPage(int index)
{
    if (!m_started || isBusy()) {
        emit settled();
        return;
    }
    if (index == PageUpgrade) {
        setBusy(true, PageUpgrade);
        emit requestLoadUpgrade();
        return;
    }
    if (index == PageBackup) {
        m_pages->backupPanel->refresh();
    }
    if (index == PageCleanup) {
        setBusy(true, PageCleanup);
        emit requestPreviewCleanup();
        return;
    }
    if (index == PageHistory) {
        setBusy(true, PageHistory);
        emit requestLoadHistory(currentConfigTable(m_pages->historyPage.table));
        return;
    }
    emit settled();
}

class PageScroll : public QScrollArea {
public:
    explicit PageScroll(QWidget *parent = 0)
        : QScrollArea(parent) {
    }

protected:
    void resizeEvent(QResizeEvent *event)
    {
        QScrollArea::resizeEvent(event);
        QWidget *inner = widget();
        if (inner == 0 || inner->layout() == 0 || viewport() == 0) {
            return;
        }
        const QSize minimum = inner->layout()->minimumSize();
        int needed = minimum.height();
        const int wrapped = inner->layout()->heightForWidth(viewport()->width());
        if (wrapped > needed) {
            needed = wrapped;
        }
        if (needed > 0 && inner->minimumHeight() != needed) {
            inner->setMinimumHeight(needed);
        }
    }
};

/* 每一项各自一个滚动区：窗口矮时只滚这一项，外面不再套一层滚动。 */
QScrollArea *wrapPage(QWidget *page)
{
    page->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    PageScroll *area = new PageScroll();
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    area->setWidget(page);
    return area;
}

void MaintWindow::buildUi()
{
    m_pages->stack = new QStackedWidget(this);
    m_pages->stack->setObjectName(QString::fromLatin1("dbmaint.pages"));
    setCentralWidget(m_pages->stack);

    /* 导入、导出、备份恢复三页由各自的面板实现，操作在界面线程里跑，期间弹模态进度框。 */
    m_pages->importPanel = new ImportPanel();
    m_pages->exportPanel = new ExportPanel();
    m_pages->stack->addWidget(wrapPage(m_pages->importPanel));
    m_pages->stack->addWidget(wrapPage(m_pages->exportPanel));
    buildUpgradePage();
    m_pages->backupPanel = new BackupPanel();
    m_pages->stack->addWidget(wrapPage(m_pages->backupPanel));
    buildCleanupPage();
    buildHistoryPage();
    connect(m_pages->importPanel, &ImportPanel::busyChanged, this,
            &MaintWindow::onArchiveBusyChanged);
    connect(m_pages->exportPanel, &ExportPanel::busyChanged, this,
            &MaintWindow::onArchiveBusyChanged);
    connect(m_pages->backupPanel, &BackupPanel::busyChanged, this,
            &MaintWindow::onArchiveBusyChanged);
    m_pages->stack->setCurrentIndex(PageImport);
    updateActionStates();
}

void MaintWindow::buildUpgradePage()
{
    UpgradePage &upgrade = m_pages->upgradePage;
    upgrade.root = new QWidget();
    QVBoxLayout *layout = Style::page(upgrade.root);
    layout->addWidget(Style::title(tr("版本升级"), upgrade.root));
    layout->addWidget(
        Style::hint(tr("只更新配置版本和更新时间。改库版本在保存组态时自动记录，这里只看不改。"),
                           upgrade.root));
    QFormLayout *cfgForm = new QFormLayout();
    Style::polish(cfgForm);
    upgrade.sysId = readOnlyValue(tr("尚未读取"), upgrade.root);
    upgrade.cfgVersion = new QLineEdit(upgrade.root);
    upgrade.updateTime = makeTimeEdit(upgrade.root);
    upgrade.version = readOnlyValue(tr("未读取"), upgrade.root);
    cfgForm->addRow(tr("系统信息"), upgrade.sysId);
    cfgForm->addRow(tr("配置版本"), upgrade.cfgVersion);
    cfgForm->addRow(tr("更新时间"), upgrade.updateTime);
    cfgForm->addRow(tr("版本号"), upgrade.version);
    layout->addWidget(Style::column(cfgForm, upgrade.root));
    upgrade.writeCfg = Style::button(tr("写回配置版本"), true, upgrade.root);
    upgrade.reload = Style::button(tr("刷新"), false, upgrade.root);
    layout->addLayout(buttonRow(QList<QPushButton *>() << upgrade.writeCfg << upgrade.reload));

    // 改库版本只读：值是普通文字，和上面能改的输入框分开。
    layout->addSpacing(Style::gap() * 2);
    layout->addWidget(Style::title(tr("改库记录（只读）"), upgrade.root));
    QFormLayout *dbForm = new QFormLayout();
    Style::polish(dbForm);
    upgrade.dbId = readOnlyValue(tr("尚未读取"), upgrade.root);
    upgrade.modifyFlag = readOnlyValue(QString(), upgrade.root);
    upgrade.dbTime = readOnlyValue(QString(), upgrade.root);
    upgrade.modifyResult = readOnlyValue(QString(), upgrade.root);
    dbForm->addRow(tr("改库版本"), upgrade.dbId);
    dbForm->addRow(tr("修改标志"), upgrade.modifyFlag);
    dbForm->addRow(tr("库版本时间"), upgrade.dbTime);
    dbForm->addRow(tr("修改结果"), upgrade.modifyResult);
    layout->addWidget(Style::column(dbForm, upgrade.root));
    QPushButton *cancel = 0;
    upgrade.progressRow = makeProgressRow(upgrade.root, &upgrade.progress, &cancel);
    upgrade.result = Style::result(upgrade.root);
    layout->addWidget(upgrade.progressRow);
    layout->addWidget(upgrade.result);
    layout->addStretch(1);
    m_pages->stack->addWidget(wrapPage(upgrade.root));
    connect(cancel, &QPushButton::clicked, this, [this]() { m_cancel.storeRelease(1); });
    connect(upgrade.reload, &QPushButton::clicked, this, [this]() {
        if (isBusy()) {
            return;
        }
        setBusy(true, PageUpgrade);
        emit requestLoadUpgrade();
    });
    connect(upgrade.writeCfg, &QPushButton::clicked, this, [this]() {
        if (isBusy() || !m_editable) {
            return;
        }
        if (m_pages->upgradePage.sysIdText.isEmpty()) {
            showResult(m_pages->upgradePage.result, false, tr("没有可写回的系统信息"));
            return;
        }
        QPointer<MaintWindow> self(this);
        if (!confirmAction(tr("确认写回配置版本"), tr("只更新配置版本和更新时间。"), tr("写回"))) {
            return;
        }
        if (self.isNull() || isBusy() || !m_editable) {
            return;
        }
        setBusy(true, PageUpgrade);
        emit requestWriteCfg(m_pages->upgradePage.sysIdText,
                             m_pages->upgradePage.cfgVersion->text().trimmed(),
                             m_pages->upgradePage.updateTime->dateTime().toString(
                                 QString::fromLatin1("yyyy-MM-dd HH:mm:ss")),
                             m_operatorName);
    });
}

void MaintWindow::buildCleanupPage()
{
    CleanupPage &cleanup = m_pages->cleanupPage;
    cleanup.root = new QWidget();
    QVBoxLayout *layout = Style::page(cleanup.root);
    layout->addWidget(Style::title(tr("历史清理"), cleanup.root));
    layout->addWidget(Style::hint(
        tr("按系统信息里的历史数据保存年数预览。日存储数据、已结束挂牌以及其他已有历史表才会进入删除。日存储定义只预览。修改索引和在线改库记录涉及改库版本链，不在这里删除。"),
        cleanup.root));
    QFormLayout *form = new QFormLayout();
    Style::polish(form);
    cleanup.years = new QLineEdit(cleanup.root);
    cleanup.years->setPlaceholderText(tr("年数"));
    // 年数只有一两位：输入框按自己的宽，不拉满一栏。
    cleanup.years->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    cleanup.writeYears = Style::button(tr("写回保存年限"), false, cleanup.root);
    QHBoxLayout *yearRow = new QHBoxLayout();
    Style::polish(yearRow);
    yearRow->addWidget(cleanup.years);
    yearRow->addWidget(cleanup.writeYears);
    yearRow->addStretch(1);
    form->addRow(tr("保存年数"), yearRow);
    cleanup.cutoff = readOnlyValue(tr("尚未预览"), cleanup.root);
    form->addRow(tr("清理范围"), cleanup.cutoff);
    layout->addWidget(Style::column(form, cleanup.root));
    cleanup.preview = Style::button(tr("预览待清理"), false, cleanup.root);
    cleanup.commit = Style::button(tr("清理"), true, cleanup.root);
    layout->addLayout(buttonRow(QList<QPushButton *>() << cleanup.preview << cleanup.commit));
    cleanup.model = new CleanupModel(cleanup.root);
    cleanup.view = new QTableView(cleanup.root);
    cleanup.view->setModel(cleanup.model);
    Style::prepareView(cleanup.view);
    layout->addWidget(cleanup.view, 1);
    QPushButton *cancel = 0;
    cleanup.progressRow = makeProgressRow(cleanup.root, &cleanup.progress, &cancel);
    cleanup.result = Style::result(cleanup.root);
    layout->addWidget(cleanup.progressRow);
    layout->addWidget(cleanup.result);
    m_pages->stack->addWidget(wrapPage(cleanup.root));
    connect(cancel, &QPushButton::clicked, this, [this]() { m_cancel.storeRelease(1); });
    connect(cleanup.preview, &QPushButton::clicked, this, [this]() {
        if (isBusy()) {
            return;
        }
        setBusy(true, PageCleanup);
        emit requestPreviewCleanup();
    });
    connect(cleanup.writeYears, &QPushButton::clicked, this, [this]() {
        if (isBusy() || !m_editable) {
            return;
        }
        if (m_pages->cleanupPage.sysId.isEmpty()) {
            showResult(m_pages->cleanupPage.result, false, tr("没有可写回的系统信息，请先打开版本页读取"));
            return;
        }
        QPointer<MaintWindow> self(this);
        if (!confirmAction(tr("确认写回保存年限"), tr("只更新历史数据保存年数。写回后需要重新预览。"),
                           tr("写回"))) {
            return;
        }
        if (self.isNull() || isBusy() || !m_editable) {
            return;
        }
        setBusy(true, PageCleanup);
        emit requestWriteRetention(m_pages->cleanupPage.sysId, m_pages->cleanupPage.years->text().trimmed(),
                                   m_operatorName);
    });
    connect(cleanup.commit, &QPushButton::clicked, this, [this]() {
        if (isBusy() || !m_editable) {
            return;
        }
        const QStringList tables = m_pages->cleanupPage.model->checkedTables();
        if (tables.isEmpty()) {
            showResult(m_pages->cleanupPage.result, false, tr("没有勾选要清理的历史数据"));
            return;
        }
        QPointer<MaintWindow> self(this);
        if (!confirmAction(tr("确认清理"),
                           tr("将按最近一次预览的条件清理 %1 张表。请先看清待清理行数。").arg(tables.size()),
                           tr("清理"))) {
            return;
        }
        if (self.isNull() || isBusy() || !m_editable) {
            return;
        }
        setBusy(true, PageCleanup);
        emit requestCommitCleanup(tables);
    });
}

void MaintWindow::buildHistoryPage()
{
    HistoryPage &history = m_pages->historyPage;
    history.root = new QWidget();
    QVBoxLayout *layout = Style::page(history.root);
    layout->addWidget(Style::title(tr("历史记录"), history.root));
    layout->addWidget(Style::hint(tr("只查看历史记录：修改、登录、操作、退出、日存储、挂牌和变"
                                            "位。修改索引和在线改库记录只查看，不按年限删除。"),
                                         history.root));
    QFormLayout *form = new QFormLayout();
    Style::polish(form);
    history.table = new QComboBox(history.root);
    fillCombo(history.table, TableRoleHistory);
    history.reload = Style::button(tr("刷新"), false, history.root);
    QHBoxLayout *tableRow = new QHBoxLayout();
    Style::polish(tableRow);
    tableRow->addWidget(history.table);
    tableRow->addWidget(history.reload);
    tableRow->addStretch(1);
    form->addRow(tr("记录"), tableRow);
    layout->addWidget(Style::column(form, history.root));
    history.model = new GridModel(history.root);
    history.view = new QTableView(history.root);
    history.view->setModel(history.model);
    Style::prepareView(history.view);
    layout->addWidget(history.view, 1);
    fillConfigHeaders(history.model, currentConfigTable(history.table));
    history.count = Style::hint(tr("尚未读取"), history.root);
    QPushButton *cancel = 0;
    history.progressRow = makeProgressRow(history.root, &history.progress, &cancel);
    history.result = Style::result(history.root);
    layout->addWidget(history.count);
    layout->addWidget(history.progressRow);
    layout->addWidget(history.result);
    m_pages->stack->addWidget(wrapPage(history.root));
    connect(cancel, &QPushButton::clicked, this, [this]() { m_cancel.storeRelease(1); });
    connect(history.table, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) {
                const QString table = currentConfigTable(m_pages->historyPage.table);
                fillConfigHeaders(m_pages->historyPage.model, table);
                if (m_started && !isBusy() && currentPage() == PageHistory) {
                    setBusy(true, PageHistory);
                    emit requestLoadHistory(table);
                } else {
                    m_pages->historyPage.count->setText(tr("尚未读取"));
                }
            });
    connect(history.reload, &QPushButton::clicked, this, [this]() {
        if (isBusy()) {
            return;
        }
        setBusy(true, PageHistory);
        emit requestLoadHistory(currentConfigTable(m_pages->historyPage.table));
    });
}

} // namespace dbmaint
} // namespace arp
