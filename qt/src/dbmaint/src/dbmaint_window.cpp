#include "dbmaint_window.h"

#include "backup_panel.h"
#include "export_panel.h"
#include "import_panel.h"

#include "dbmaint_model.h"
#include "dbmaint_schema.h"
#include "dbmaint_style.h"
#include "dbmaint_worker.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"

#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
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
    DbMaintStyle::polish(layout);
    *bar = makeProgress(row);
    *cancel = DbMaintStyle::button(DbMaintWindow::tr("取消"), false, row);
    layout->addWidget(*bar, 1);
    layout->addWidget(*cancel);
    row->setMaximumWidth(DbMaintStyle::columnWidth());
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
    DbMaintStyle::polish(row);
    for (int i = 0; i < buttons.size(); ++i) {
        row->addWidget(buttons.at(i));
    }
    row->addStretch(1);
    return row;
}

} // namespace

struct DbMaintWindow::Pages {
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

DbMaintWindow::DbMaintWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_pages(new Pages)
    , m_worker(0)
    , m_session(0)
    , m_started(false)
    , m_busy(false)
    , m_busyPage(-1) {
    setWindowTitle(tr("数据库维护"));
    const int line = fontMetrics().height();
    setMinimumSize(line * 16, line * 10);
    buildUi();
}

DbMaintWindow::~DbMaintWindow()
{
    if (m_started) {
        m_thread.quit();
        m_thread.wait();
        delete m_worker;
        m_worker = 0;
    }
    delete m_pages;
    m_pages = 0;
}

QStringList DbMaintWindow::pageKeys()
{
    return QStringList() << QStringLiteral("import") << QStringLiteral("export") << QStringLiteral("upgrade")
                         << QStringLiteral("backup") << QStringLiteral("cleanup") << QStringLiteral("history");
}

QStringList DbMaintWindow::pageTitles()
{
    return QStringList() << tr("配置库导入") << tr("配置库导出") << tr("版本升级") << tr("备份恢复")
                         << tr("历史清理") << tr("历史记录");
}

void DbMaintWindow::setSession(Session *session)
{
    m_session = session;
}

void DbMaintWindow::setDatabase(arp::db::Database *database)
{
    m_pages->importPanel->setDatabase(database);
    m_pages->exportPanel->setDatabase(database);
    m_pages->backupPanel->setDatabase(database);
}

void DbMaintWindow::setOperatorName(const QString &name)
{
    m_operatorName = name;
}

void DbMaintWindow::setEditable(bool editable)
{
    m_editable = editable;
    updateActionStates();
}

void DbMaintWindow::start()
{
    if (m_started) {
        return;
    }
    m_worker = new TaskWorker(&m_cancel);
    m_worker->setSession(m_session);
    connect(this, &DbMaintWindow::requestLoadUpgrade, m_worker, &TaskWorker::reloadUpgrade, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestWriteCfg, m_worker, &TaskWorker::writeCfg, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestPreviewCleanup, m_worker, &TaskWorker::previewCleanup, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestCommitCleanup, m_worker, &TaskWorker::commitCleanup, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestWriteRetention, m_worker, &TaskWorker::writeRetention, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestLoadHistory, m_worker, &TaskWorker::loadHistory, Qt::QueuedConnection);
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
        const QDateTime updated = QDateTime::fromString(fields.value(3), QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
        if (updated.isValid()) {
            m_pages->upgradePage.updateTime->setDateTime(updated);
        }
        m_pages->upgradePage.version->setText(hasSys ? fields.value(4) : tr("未读取"));
        m_pages->upgradePage.sysId->setText(hasSys ? tr("编号 %1").arg(fields.value(1)) : tr("没有系统信息行"));
        const bool hasDb = fields.value(6) == QLatin1String("1");
        m_pages->upgradePage.modifyFlag->setText(fields.value(8));
        const QDateTime dbTime = QDateTime::fromString(fields.value(9), QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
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
                    row.selectable = selectable.value(i) == QLatin1String("1");
                    row.checked = row.selectable && row.deleteCount > 0;
                    rows.append(row);
                }
                m_pages->cleanupPage.model->setRows(rows);
            });
    m_worker->moveToThread(&m_thread);
    m_thread.start();
    m_started = true;
}

void DbMaintWindow::selectPage(int index)
{
    if (m_pages == 0 || m_pages->stack == 0) {
        return;
    }
    if (index < 0 || index >= m_pages->stack->count()) {
        return;
    }
    m_pages->stack->setCurrentIndex(index);
    armPage(index);
}

bool DbMaintWindow::selectPage(const QString &key)
{
    const int index = pageKeys().indexOf(key);
    if (index < 0) {
        return false;
    }
    selectPage(index);
    return true;
}

int DbMaintWindow::currentPage() const
{
    return m_pages->stack->currentIndex();
}

void DbMaintWindow::showResult(QLabel *label, bool ok, const QString &text)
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

void DbMaintWindow::setBusy(bool busy, int page)
{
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
}

void DbMaintWindow::updateActionStates()
{
    const bool idle = !m_busy;
    const bool writable = idle && m_editable;
    m_pages->importPanel->setBusy(m_busy);
    m_pages->importPanel->setEditable(m_editable);
    m_pages->exportPanel->setBusy(m_busy);
    m_pages->backupPanel->setBusy(m_busy);
    m_pages->backupPanel->setEditable(m_editable);
    m_pages->upgradePage.reload->setEnabled(idle);
    m_pages->upgradePage.writeCfg->setEnabled(writable);
    m_pages->upgradePage.cfgVersion->setReadOnly(!m_editable);
    m_pages->upgradePage.updateTime->setReadOnly(!m_editable);
    m_pages->cleanupPage.preview->setEnabled(idle);
    m_pages->cleanupPage.writeYears->setEnabled(writable);
    m_pages->cleanupPage.commit->setEnabled(writable);
    m_pages->cleanupPage.years->setReadOnly(!m_editable);
    m_pages->historyPage.reload->setEnabled(idle);
}

void DbMaintWindow::fillConfigHeaders(GridModel *model, const QString &table)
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

QString DbMaintWindow::currentConfigTable(QComboBox *box) const
{
    if (box == 0) {
        return QString();
    }
    return box->currentData().toString();
}

/* 写回、清理这类改了就收不回的操作：按钮写动作本身，缺省按钮是取消（同导入、恢复）。 */
bool DbMaintWindow::confirmAction(const QString &title, const QString &text, const QString &action)
{
    return ui::Notice::confirmAction(this, title, text, action);
}

void DbMaintWindow::armPage(int index)
{
    if (!m_started || m_busy) {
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

void DbMaintWindow::buildUi()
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
    m_pages->stack->setCurrentIndex(PageImport);
    updateActionStates();
}

void DbMaintWindow::buildUpgradePage()
{
    UpgradePage &upgrade = m_pages->upgradePage;
    upgrade.root = new QWidget();
    QVBoxLayout *layout = DbMaintStyle::page(upgrade.root);
    layout->addWidget(DbMaintStyle::title(tr("版本升级"), upgrade.root));
    layout->addWidget(
        DbMaintStyle::hint(tr("只更新配置版本和更新时间。改库版本在保存组态时自动记录，这里只看不改。"),
                           upgrade.root));
    QFormLayout *cfgForm = new QFormLayout();
    DbMaintStyle::polish(cfgForm);
    upgrade.sysId = readOnlyValue(tr("尚未读取"), upgrade.root);
    upgrade.cfgVersion = new QLineEdit(upgrade.root);
    upgrade.updateTime = makeTimeEdit(upgrade.root);
    upgrade.version = readOnlyValue(tr("未读取"), upgrade.root);
    cfgForm->addRow(tr("系统信息"), upgrade.sysId);
    cfgForm->addRow(tr("配置版本"), upgrade.cfgVersion);
    cfgForm->addRow(tr("更新时间"), upgrade.updateTime);
    cfgForm->addRow(tr("版本号"), upgrade.version);
    layout->addWidget(DbMaintStyle::column(cfgForm, upgrade.root));
    upgrade.writeCfg = DbMaintStyle::button(tr("写回配置版本"), true, upgrade.root);
    upgrade.reload = DbMaintStyle::button(tr("刷新"), false, upgrade.root);
    layout->addLayout(buttonRow(QList<QPushButton *>() << upgrade.writeCfg << upgrade.reload));

    // 改库版本只读：值是普通文字，和上面能改的输入框分开。
    layout->addSpacing(DbMaintStyle::gap() * 2);
    layout->addWidget(DbMaintStyle::title(tr("改库记录（只读）"), upgrade.root));
    QFormLayout *dbForm = new QFormLayout();
    DbMaintStyle::polish(dbForm);
    upgrade.dbId = readOnlyValue(tr("尚未读取"), upgrade.root);
    upgrade.modifyFlag = readOnlyValue(QString(), upgrade.root);
    upgrade.dbTime = readOnlyValue(QString(), upgrade.root);
    upgrade.modifyResult = readOnlyValue(QString(), upgrade.root);
    dbForm->addRow(tr("改库版本"), upgrade.dbId);
    dbForm->addRow(tr("修改标志"), upgrade.modifyFlag);
    dbForm->addRow(tr("库版本时间"), upgrade.dbTime);
    dbForm->addRow(tr("修改结果"), upgrade.modifyResult);
    layout->addWidget(DbMaintStyle::column(dbForm, upgrade.root));
    QPushButton *cancel = 0;
    upgrade.progressRow = makeProgressRow(upgrade.root, &upgrade.progress, &cancel);
    upgrade.result = DbMaintStyle::result(upgrade.root);
    layout->addWidget(upgrade.progressRow);
    layout->addWidget(upgrade.result);
    layout->addStretch(1);
    m_pages->stack->addWidget(wrapPage(upgrade.root));
    connect(cancel, &QPushButton::clicked, this, [this]() { m_cancel.storeRelease(1); });
    connect(upgrade.reload, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        setBusy(true, PageUpgrade);
        emit requestLoadUpgrade();
    });
    connect(upgrade.writeCfg, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        if (m_pages->upgradePage.sysIdText.isEmpty()) {
            showResult(m_pages->upgradePage.result, false, tr("没有可写回的系统信息"));
            return;
        }
        if (!confirmAction(tr("确认写回配置版本"), tr("只更新配置版本和更新时间。"), tr("写回"))) {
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

void DbMaintWindow::buildCleanupPage()
{
    CleanupPage &cleanup = m_pages->cleanupPage;
    cleanup.root = new QWidget();
    QVBoxLayout *layout = DbMaintStyle::page(cleanup.root);
    layout->addWidget(DbMaintStyle::title(tr("历史清理"), cleanup.root));
    layout->addWidget(DbMaintStyle::hint(
        tr("按系统信息里的历史数据保存年数预览。日存储数据、已结束挂牌、保存历史为 0 的修改索引，以及其他已有历史表才会进入删除。日存储定义只预览。在线改库记录不在这里删除。"),
        cleanup.root));
    QFormLayout *form = new QFormLayout();
    DbMaintStyle::polish(form);
    cleanup.years = new QLineEdit(cleanup.root);
    cleanup.years->setPlaceholderText(tr("年数"));
    // 年数只有一两位：输入框按自己的宽，不拉满一栏。
    cleanup.years->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    cleanup.writeYears = DbMaintStyle::button(tr("写回保存年限"), false, cleanup.root);
    QHBoxLayout *yearRow = new QHBoxLayout();
    DbMaintStyle::polish(yearRow);
    yearRow->addWidget(cleanup.years);
    yearRow->addWidget(cleanup.writeYears);
    yearRow->addStretch(1);
    form->addRow(tr("保存年数"), yearRow);
    cleanup.cutoff = readOnlyValue(tr("尚未预览"), cleanup.root);
    form->addRow(tr("清理范围"), cleanup.cutoff);
    layout->addWidget(DbMaintStyle::column(form, cleanup.root));
    cleanup.preview = DbMaintStyle::button(tr("预览待清理"), false, cleanup.root);
    cleanup.commit = DbMaintStyle::button(tr("清理"), true, cleanup.root);
    layout->addLayout(buttonRow(QList<QPushButton *>() << cleanup.preview << cleanup.commit));
    cleanup.model = new CleanupModel(cleanup.root);
    cleanup.view = new QTableView(cleanup.root);
    cleanup.view->setModel(cleanup.model);
    DbMaintStyle::prepareView(cleanup.view);
    layout->addWidget(cleanup.view, 1);
    QPushButton *cancel = 0;
    cleanup.progressRow = makeProgressRow(cleanup.root, &cleanup.progress, &cancel);
    cleanup.result = DbMaintStyle::result(cleanup.root);
    layout->addWidget(cleanup.progressRow);
    layout->addWidget(cleanup.result);
    m_pages->stack->addWidget(wrapPage(cleanup.root));
    connect(cancel, &QPushButton::clicked, this, [this]() { m_cancel.storeRelease(1); });
    connect(cleanup.preview, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        setBusy(true, PageCleanup);
        emit requestPreviewCleanup();
    });
    connect(cleanup.writeYears, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        if (m_pages->cleanupPage.sysId.isEmpty()) {
            showResult(m_pages->cleanupPage.result, false, tr("没有可写回的系统信息，请先打开版本页读取"));
            return;
        }
        if (!confirmAction(tr("确认写回保存年限"), tr("只更新历史数据保存年数。写回后需要重新预览。"),
                           tr("写回"))) {
            return;
        }
        setBusy(true, PageCleanup);
        emit requestWriteRetention(m_pages->cleanupPage.sysId, m_pages->cleanupPage.years->text().trimmed(),
                                   m_operatorName);
    });
    connect(cleanup.commit, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        const QStringList tables = m_pages->cleanupPage.model->checkedTables();
        if (tables.isEmpty()) {
            showResult(m_pages->cleanupPage.result, false, tr("没有勾选要清理的历史数据"));
            return;
        }
        if (!confirmAction(tr("确认清理"),
                           tr("将按最近一次预览的条件清理 %1 张表。请先看清待清理行数。").arg(tables.size()),
                           tr("清理"))) {
            return;
        }
        setBusy(true, PageCleanup);
        emit requestCommitCleanup(tables);
    });
}

void DbMaintWindow::buildHistoryPage()
{
    HistoryPage &history = m_pages->historyPage;
    history.root = new QWidget();
    QVBoxLayout *layout = DbMaintStyle::page(history.root);
    layout->addWidget(DbMaintStyle::title(tr("历史记录"), history.root));
    layout->addWidget(DbMaintStyle::hint(tr("只查看历史记录：修改、登录、操作、退出、日存储、挂牌和变"
                                            "位。在线改库记录只查看，不按年限删除。"),
                                         history.root));
    QFormLayout *form = new QFormLayout();
    DbMaintStyle::polish(form);
    history.table = new QComboBox(history.root);
    fillCombo(history.table, TableRoleHistory);
    history.reload = DbMaintStyle::button(tr("刷新"), false, history.root);
    QHBoxLayout *tableRow = new QHBoxLayout();
    DbMaintStyle::polish(tableRow);
    tableRow->addWidget(history.table);
    tableRow->addWidget(history.reload);
    tableRow->addStretch(1);
    form->addRow(tr("记录"), tableRow);
    layout->addWidget(DbMaintStyle::column(form, history.root));
    history.model = new GridModel(history.root);
    history.view = new QTableView(history.root);
    history.view->setModel(history.model);
    DbMaintStyle::prepareView(history.view);
    layout->addWidget(history.view, 1);
    fillConfigHeaders(history.model, currentConfigTable(history.table));
    history.count = DbMaintStyle::hint(tr("尚未读取"), history.root);
    QPushButton *cancel = 0;
    history.progressRow = makeProgressRow(history.root, &history.progress, &cancel);
    history.result = DbMaintStyle::result(history.root);
    layout->addWidget(history.count);
    layout->addWidget(history.progressRow);
    layout->addWidget(history.result);
    m_pages->stack->addWidget(wrapPage(history.root));
    connect(cancel, &QPushButton::clicked, this, [this]() { m_cancel.storeRelease(1); });
    connect(history.table, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) {
                const QString table = currentConfigTable(m_pages->historyPage.table);
                fillConfigHeaders(m_pages->historyPage.model, table);
                if (m_started && !m_busy && currentPage() == PageHistory) {
                    setBusy(true, PageHistory);
                    emit requestLoadHistory(table);
                } else {
                    m_pages->historyPage.count->setText(tr("尚未读取"));
                }
            });
    connect(history.reload, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        setBusy(true, PageHistory);
        emit requestLoadHistory(currentConfigTable(m_pages->historyPage.table));
    });
}

} // namespace dbmaint
} // namespace arp
