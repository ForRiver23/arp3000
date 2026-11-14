#include "dbmaint_window.h"

#include "backup_panel.h"
#include "export_panel.h"
#include "import_panel.h"

#include "dbmaint_model.h"
#include "dbmaint_schema.h"
#include "dbmaint_style.h"
#include "dbmaint_text.h"
#include "dbmaint_worker.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include <QComboBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QFileDialog>
#include <QFont>
#include <QFrame>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSplitter>
#include <QStackedWidget>
#include <QTableView>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace dbmaint {

namespace {

struct UpgradePage {
    QWidget *root;
    QLabel *sysId;
    QLineEdit *cfgVersion;
    QDateTimeEdit *updateTime;
    QLabel *version;
    QLineEdit *modifyFlag;
    QDateTimeEdit *dbTime;
    QLineEdit *modifyResult;
    QLabel *dbId;
    QPushButton *reload;
    QPushButton *writeCfg;
    QPushButton *writeDb;
    QProgressBar *progress;
    QLabel *result;
    QString sysIdText;
    QString dbIdText;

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
        , writeDb(0)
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
    QProgressBar *progress;
    QLabel *result;

    HistoryPage()
        : root(0)
        , table(0)
        , reload(0)
        , model(0)
        , view(0)
        , count(0)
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

void fillCombo(QComboBox *box, int role)
{
    const QVector<const TableSpec *> tables = tablesWithRole(role);
    for (int i = 0; i < tables.size(); ++i) {
        box->addItem(tableTitle(*tables.at(i)), QString::fromLatin1(tables.at(i)->sqlName));
    }
    box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    box->setMinimumContentsLength(8);
}

QDateTimeEdit *makeTimeEdit(QWidget *parent)
{
    QDateTimeEdit *edit = new QDateTimeEdit(parent);
    edit->setDisplayFormat(QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
    edit->setCalendarPopup(true);
    edit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    return edit;
}

} // namespace

struct DbMaintWindow::Pages {
    QTreeWidget *tree;
    QSplitter *splitter;
    QStackedWidget *stack;
    QLabel *sessionStatus;
    QLineEdit *iniPath;
    QPushButton *useMemory;
    QPushButton *openLibrary;
    QPushButton *browseIni;
    QPushButton *cancel;
    QPushButton *toggleNav;
    int navWidth;
    bool navCollapsed;
    ImportPanel *importPanel;
    ExportPanel *exportPanel;
    UpgradePage upgradePage;
    BackupPanel *backupPanel;
    CleanupPage cleanupPage;
    HistoryPage historyPage;
    QList<QWidget *> actions;

    Pages()
        : tree(0)
        , splitter(0)
        , stack(0)
        , sessionStatus(0)
        , iniPath(0)
        , useMemory(0)
        , openLibrary(0)
        , browseIni(0)
        , cancel(0)
        , toggleNav(0)
        , navWidth(0)
        , navCollapsed(false)
        , importPanel(0)
        , exportPanel(0)
        , backupPanel(0) {
    }

    /* 配置库导入、导出和备份恢复（第 0、1、3 页）用自己的进度框，不走这里。 */
    QProgressBar *progressBar(int page) const
    {
        if (page == 2) {
            return upgradePage.progress;
        }
        if (page == 4) {
            return cleanupPage.progress;
        }
        if (page == 5) {
            return historyPage.progress;
        }
        return 0;
    }

    QLabel *resultLabel(int page) const
    {
        if (page == 2) {
            return upgradePage.result;
        }
        if (page == 4) {
            return cleanupPage.result;
        }
        if (page == 5) {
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
    , m_splitApplied(false)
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

void DbMaintWindow::start()
{
    if (m_started) {
        return;
    }
    m_worker = new TaskWorker(&m_cancel);
    m_worker->setSession(m_session);
    connect(this, &DbMaintWindow::requestLoadUpgrade, m_worker, &TaskWorker::reloadUpgrade, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestWriteCfg, m_worker, &TaskWorker::writeCfg, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestWriteDb, m_worker, &TaskWorker::writeDb, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestPreviewCleanup, m_worker, &TaskWorker::previewCleanup, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestCommitCleanup, m_worker, &TaskWorker::commitCleanup, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestWriteRetention, m_worker, &TaskWorker::writeRetention, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestLoadHistory, m_worker, &TaskWorker::loadHistory, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestOpenLibrary, m_worker, &TaskWorker::openLibrary, Qt::QueuedConnection);
    connect(this, &DbMaintWindow::requestUseMemory, m_worker, &TaskWorker::useMemory, Qt::QueuedConnection);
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
        if (token == QLatin1String(taskid::kOpenLibrary) || token == QLatin1String(taskid::kUseMemory)) {
            m_pages->sessionStatus->setText(message);
        }
        if (token == QLatin1String(taskid::kRetention) && ok) {
            m_pages->finishProgress(m_busyPage, true);
            setBusy(false, m_busyPage);
            emit requestPreviewCleanup();
            setBusy(true, 4);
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
        m_pages->upgradePage.dbIdText = fields.value(7);
        m_pages->upgradePage.modifyFlag->setText(fields.value(8));
        const QDateTime dbTime = QDateTime::fromString(fields.value(9), QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
        if (dbTime.isValid()) {
            m_pages->upgradePage.dbTime->setDateTime(dbTime);
        }
        m_pages->upgradePage.modifyResult->setText(fields.value(10));
        m_pages->upgradePage.dbId->setText(hasDb ? tr("编号 %1").arg(fields.value(7))
                                                 : tr("没有改库版本记录"));
        m_pages->cleanupPage.sysId = fields.value(1);
        if (!fields.value(5).isEmpty()) {
            m_pages->cleanupPage.years->setText(fields.value(5));
        }
    });
    connect(m_worker, &TaskWorker::cleanupReady, this,
            [this](const QString &years, const QString &cutoff, const QString &blockReason, const QString &canDelete,
                   const QStringList &titles, const QStringList &tables, const QStringList &notes,
                   const QStringList &totals, const QStringList &deletes, const QStringList &selectable) {
                Q_UNUSED(blockReason);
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
    QTreeWidgetItem *item = m_pages->tree->topLevelItem(index);
    if (item != 0) {
        m_pages->tree->blockSignals(true);
        m_pages->tree->setCurrentItem(item);
        m_pages->tree->blockSignals(false);
    }
    armPage(index);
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
    for (int i = 0; i < m_pages->actions.size(); ++i) {
        m_pages->actions.at(i)->setEnabled(!busy);
    }
    m_pages->cancel->setEnabled(busy);
    m_pages->importPanel->setBusy(busy);
    m_pages->exportPanel->setBusy(busy);
    m_pages->backupPanel->setBusy(busy);
    if (busy) {
        QProgressBar *bar = m_pages->progressBar(page);
        if (bar != 0) {
            bar->setValue(0);
            bar->setFormat(tr("正在执行"));
        }
    }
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

bool DbMaintWindow::confirmAction(const QString &title, const QString &text)
{
    QMessageBox box(QMessageBox::Question, title, text, QMessageBox::Yes | QMessageBox::No, this);
    box.setButtonText(QMessageBox::Yes, tr("确认"));
    box.setButtonText(QMessageBox::No, tr("取消"));
    return box.exec() == QMessageBox::Yes;
}

void DbMaintWindow::armPage(int index)
{
    if (!m_started || m_busy) {
        emit settled();
        return;
    }
    if (index == 2) {
        setBusy(true, 2);
        emit requestLoadUpgrade();
        return;
    }
    if (index == 3) {
        m_pages->backupPanel->refresh();
    }
    if (index == 4) {
        setBusy(true, 4);
        emit requestPreviewCleanup();
        return;
    }
    if (index == 5) {
        setBusy(true, 5);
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

void DbMaintWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    if (!m_splitApplied) {
        applySplit();
        m_splitApplied = true;
    }
}

void DbMaintWindow::applySplit()
{
    if (m_pages == 0 || m_pages->splitter == 0 || m_pages->tree == 0 || m_pages->navCollapsed) {
        return;
    }
    m_pages->tree->setMinimumWidth(m_pages->navWidth);
    m_pages->tree->setMaximumWidth(m_pages->navWidth);
    const int total = m_pages->splitter->width();
    int mainWidth = total - m_pages->navWidth - m_pages->splitter->handleWidth();
    if (mainWidth < 1) {
        mainWidth = 1;
    }
    QList<int> sizes;
    sizes << m_pages->navWidth << mainWidth;
    m_pages->splitter->setSizes(sizes);
}

void DbMaintWindow::toggleNavigation()
{
    if (m_pages == 0 || m_pages->splitter == 0 || m_pages->tree == 0 || m_pages->toggleNav == 0) {
        return;
    }
    m_pages->navCollapsed = !m_pages->navCollapsed;
    QList<int> sizes = m_pages->splitter->sizes();
    if (sizes.size() < 2) {
        return;
    }
    if (m_pages->navCollapsed) {
        m_pages->tree->setMinimumWidth(0);
        m_pages->tree->setMaximumWidth(0);
        sizes[1] = sizes.at(0) + sizes.at(1);
        sizes[0] = 0;
        m_pages->toggleNav->setText(tr("展开导航"));
    } else {
        m_pages->tree->setMaximumWidth(m_pages->navWidth);
        m_pages->tree->setMinimumWidth(m_pages->navWidth);
        const int nav = m_pages->navWidth;
        if (sizes.at(1) > nav) {
            sizes[1] = sizes.at(1) - nav;
        }
        sizes[0] = nav;
        m_pages->toggleNav->setText(tr("折叠导航"));
    }
    m_pages->splitter->setSizes(sizes);
}

void DbMaintWindow::buildUi()
{
    QWidget *root = new QWidget();
    root->setObjectName(QString::fromLatin1("arpDbmaintRoot"));
    QVBoxLayout *rootLayout = new QVBoxLayout(root);
    DbMaintStyle::polish(rootLayout);

    QHBoxLayout *sessionRow = new QHBoxLayout();
    DbMaintStyle::polish(sessionRow);
    m_pages->useMemory = DbMaintStyle::button(tr("示例数据"), false, root);
    m_pages->iniPath = new QLineEdit(root);
    m_pages->iniPath->setPlaceholderText(tr("连接配置文件，口令不写在文件里"));
    m_pages->iniPath->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_pages->browseIni = DbMaintStyle::button(tr("浏览"), false, root);
    m_pages->openLibrary = DbMaintStyle::button(tr("打开驱动"), true, root);
    m_pages->cancel = DbMaintStyle::button(tr("取消"), false, root);
    m_pages->cancel->setEnabled(false);
    m_pages->toggleNav = DbMaintStyle::button(tr("折叠导航"), false, root);
    sessionRow->addWidget(m_pages->useMemory);
    sessionRow->addWidget(m_pages->iniPath, 1);
    sessionRow->addWidget(m_pages->browseIni);
    sessionRow->addWidget(m_pages->openLibrary);
    sessionRow->addWidget(m_pages->toggleNav);
    sessionRow->addWidget(m_pages->cancel);
    rootLayout->addLayout(sessionRow);
    m_pages->sessionStatus = DbMaintStyle::hint(tr("当前使用示例数据，不写库。"), root);
    rootLayout->addWidget(m_pages->sessionStatus);

    m_pages->splitter = new QSplitter(Qt::Horizontal, root);
    m_pages->splitter->setChildrenCollapsible(true);
    m_pages->splitter->setHandleWidth(DbMaintStyle::gap() + 2);
    m_pages->tree = new QTreeWidget(m_pages->splitter);
    m_pages->tree->setHeaderHidden(true);
    m_pages->tree->setIndentation(8);
    m_pages->tree->setTextElideMode(Qt::ElideNone);
    m_pages->tree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_pages->tree->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    QStringList nav;
    nav << tr("配置库导入") << tr("配置库导出") << tr("版本升级") << tr("备份恢复") << tr("历史清理")
        << tr("历史记录");
    int navWidth = 0;
    const QFontMetrics navMetrics(m_pages->tree->font());
    for (int i = 0; i < nav.size(); ++i) {
        QTreeWidgetItem *item = new QTreeWidgetItem(m_pages->tree);
        item->setText(0, nav.at(i));
        const int width = DbMaintStyle::textWidth(nav.at(i));
        if (width > navWidth) {
            navWidth = width;
        }
    }
    const int navPad = m_pages->tree->indentation() + m_pages->tree->frameWidth() * 2 + navMetrics.averageCharWidth();
    m_pages->navWidth = navWidth + navPad;
    m_pages->tree->setMinimumWidth(m_pages->navWidth);
    m_pages->tree->setMaximumWidth(m_pages->navWidth);
    m_pages->stack = new QStackedWidget(m_pages->splitter);
    m_pages->stack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_pages->splitter->addWidget(m_pages->tree);
    m_pages->splitter->addWidget(m_pages->stack);
    m_pages->splitter->setStretchFactor(0, 0);
    m_pages->splitter->setStretchFactor(1, 1);
    m_pages->splitter->setCollapsible(0, true);
    m_pages->splitter->setCollapsible(1, false);
    rootLayout->addWidget(m_pages->splitter, 1);

    QScrollArea *shell = new QScrollArea(this);
    shell->setObjectName(QString::fromLatin1("arpDbmaintShell"));
    shell->setWidgetResizable(true);
    shell->setFrameShape(QFrame::NoFrame);
    shell->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    shell->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    shell->setWidget(root);
    setCentralWidget(shell);

    /* 导入、导出、备份恢复三页由各自的面板实现，操作在界面线程里跑，期间弹模态进度框。 */
    m_pages->importPanel = new ImportPanel();
    m_pages->exportPanel = new ExportPanel();
    m_pages->stack->addWidget(wrapPage(m_pages->importPanel));
    m_pages->stack->addWidget(wrapPage(m_pages->exportPanel));

    UpgradePage &upgrade = m_pages->upgradePage;
    upgrade.root = new QWidget();
    QVBoxLayout *upgradeLayout = new QVBoxLayout(upgrade.root);
    DbMaintStyle::polish(upgradeLayout);
    upgradeLayout->addWidget(DbMaintStyle::title(tr("版本升级"), upgrade.root));
    upgradeLayout->addWidget(
        DbMaintStyle::hint(tr("只更新配置版本和更新时间，以及改库版本。"), upgrade.root));
    QFormLayout *cfgForm = new QFormLayout();
    DbMaintStyle::polish(cfgForm);
    cfgForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    upgrade.sysId = new QLabel(tr("尚未读取"), upgrade.root);
    upgrade.sysId->setWordWrap(true);
    upgrade.cfgVersion = new QLineEdit(upgrade.root);
    upgrade.updateTime = makeTimeEdit(upgrade.root);
    upgrade.version = new QLabel(tr("未读取"), upgrade.root);
    upgrade.version->setWordWrap(true);
    cfgForm->addRow(tr("系统信息"), upgrade.sysId);
    cfgForm->addRow(tr("配置版本"), upgrade.cfgVersion);
    cfgForm->addRow(tr("更新时间"), upgrade.updateTime);
    cfgForm->addRow(tr("版本号"), upgrade.version);
    upgradeLayout->addLayout(cfgForm);
    QFormLayout *dbForm = new QFormLayout();
    DbMaintStyle::polish(dbForm);
    dbForm->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
    upgrade.dbId = new QLabel(tr("尚未读取"), upgrade.root);
    upgrade.dbId->setWordWrap(true);
    upgrade.modifyFlag = new QLineEdit(upgrade.root);
    upgrade.dbTime = makeTimeEdit(upgrade.root);
    upgrade.modifyResult = new QLineEdit(upgrade.root);
    dbForm->addRow(tr("改库版本"), upgrade.dbId);
    dbForm->addRow(tr("修改标志"), upgrade.modifyFlag);
    dbForm->addRow(tr("库版本时间"), upgrade.dbTime);
    dbForm->addRow(tr("修改结果"), upgrade.modifyResult);
    upgradeLayout->addLayout(dbForm);
    QHBoxLayout *upgradeButtons = new QHBoxLayout();
    DbMaintStyle::polish(upgradeButtons);
    upgrade.reload = DbMaintStyle::button(tr("刷新"), false, upgrade.root);
    upgrade.writeCfg = DbMaintStyle::button(tr("写回配置版本"), true, upgrade.root);
    upgrade.writeDb = DbMaintStyle::button(tr("写回改库版本"), true, upgrade.root);
    upgradeButtons->addWidget(upgrade.reload);
    upgradeButtons->addWidget(upgrade.writeCfg);
    upgradeButtons->addWidget(upgrade.writeDb);
    upgradeButtons->addStretch(1);
    upgradeLayout->addLayout(upgradeButtons);
    upgrade.progress = makeProgress(upgrade.root);
    upgrade.result = DbMaintStyle::result(upgrade.root);
    upgradeLayout->addWidget(upgrade.progress);
    upgradeLayout->addWidget(upgrade.result);
    upgradeLayout->addStretch(1);
    m_pages->stack->addWidget(wrapPage(upgrade.root));
    m_pages->actions.append(upgrade.reload);
    m_pages->actions.append(upgrade.writeCfg);
    m_pages->actions.append(upgrade.writeDb);
    connect(upgrade.reload, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        setBusy(true, 2);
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
        if (!confirmAction(tr("确认写回配置版本"), tr("只更新配置版本和更新时间。"))) {
            return;
        }
        setBusy(true, 2);
        emit requestWriteCfg(m_pages->upgradePage.sysIdText,
                             m_pages->upgradePage.cfgVersion->text().trimmed(),
                             m_pages->upgradePage.updateTime->dateTime().toString(
                                 QString::fromLatin1("yyyy-MM-dd HH:mm:ss")));
    });
    connect(upgrade.writeDb, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        if (m_pages->upgradePage.dbIdText.isEmpty()) {
            showResult(m_pages->upgradePage.result, false, tr("没有可写回的改库版本"));
            return;
        }
        if (!confirmAction(tr("确认写回改库版本"), tr("只更新改库版本。"))) {
            return;
        }
        setBusy(true, 2);
        emit requestWriteDb(m_pages->upgradePage.dbIdText,
                            m_pages->upgradePage.modifyFlag->text().trimmed(),
                            m_pages->upgradePage.dbTime->dateTime().toString(
                                QString::fromLatin1("yyyy-MM-dd HH:mm:ss")),
                            m_pages->upgradePage.modifyResult->text().trimmed());
    });

    m_pages->backupPanel = new BackupPanel();
    m_pages->stack->addWidget(wrapPage(m_pages->backupPanel));

    CleanupPage &cleanup = m_pages->cleanupPage;
    cleanup.root = new QWidget();
    QVBoxLayout *cleanupLayout = new QVBoxLayout(cleanup.root);
    DbMaintStyle::polish(cleanupLayout);
    cleanupLayout->addWidget(DbMaintStyle::title(tr("历史清理"), cleanup.root));
    cleanupLayout->addWidget(DbMaintStyle::hint(
        tr("按系统信息里的历史数据保存年数预览。日存储数据、已结束挂牌、保存历史为 0 的修改索引，以及其他已有历史表才会进入删除。日存储定义只预览。在线改库记录不在这里删除。"),
        cleanup.root));
    QHBoxLayout *yearRow = new QHBoxLayout();
    DbMaintStyle::polish(yearRow);
    cleanup.years = new QLineEdit(cleanup.root);
    cleanup.years->setPlaceholderText(tr("历史数据保存年数"));
    cleanup.writeYears = DbMaintStyle::button(tr("写回保存年限"), false, cleanup.root);
    cleanup.preview = DbMaintStyle::button(tr("预览待清理"), false, cleanup.root);
    cleanup.commit = DbMaintStyle::button(tr("确认清理"), true, cleanup.root);
    yearRow->addWidget(cleanup.years, 1);
    yearRow->addWidget(cleanup.writeYears);
    yearRow->addWidget(cleanup.preview);
    yearRow->addWidget(cleanup.commit);
    cleanupLayout->addLayout(yearRow);
    cleanup.cutoff = DbMaintStyle::hint(tr("尚未预览"), cleanup.root);
    cleanupLayout->addWidget(cleanup.cutoff);
    cleanup.model = new CleanupModel(cleanup.root);
    cleanup.view = new QTableView(cleanup.root);
    cleanup.view->setModel(cleanup.model);
    DbMaintStyle::prepareView(cleanup.view);
    cleanupLayout->addWidget(cleanup.view, 1);
    cleanup.progress = makeProgress(cleanup.root);
    cleanup.result = DbMaintStyle::result(cleanup.root);
    cleanupLayout->addWidget(cleanup.progress);
    cleanupLayout->addWidget(cleanup.result);
    m_pages->stack->addWidget(wrapPage(cleanup.root));
    m_pages->actions.append(cleanup.writeYears);
    m_pages->actions.append(cleanup.preview);
    m_pages->actions.append(cleanup.commit);
    connect(cleanup.preview, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        setBusy(true, 4);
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
        if (!confirmAction(tr("确认写回保存年限"),
                           tr("只更新历史数据保存年数。写回后需要重新预览。"))) {
            return;
        }
        setBusy(true, 4);
        emit requestWriteRetention(m_pages->cleanupPage.sysId, m_pages->cleanupPage.years->text().trimmed());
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
                           tr("将按最近一次预览的条件清理 %1 张表。请先看清待清理行数。").arg(tables.size()))) {
            return;
        }
        setBusy(true, 4);
        emit requestCommitCleanup(tables);
    });

    HistoryPage &history = m_pages->historyPage;
    history.root = new QWidget();
    QVBoxLayout *historyLayout = new QVBoxLayout(history.root);
    DbMaintStyle::polish(historyLayout);
    historyLayout->addWidget(DbMaintStyle::title(tr("历史记录"), history.root));
    historyLayout->addWidget(DbMaintStyle::hint(tr("只查看历史记录：修改、登录、操作、退出、日存储、挂牌和变"
                                         "位。在线改库记录只查看，不按年限删除。"),
                                      history.root));
    QHBoxLayout *historyRow = new QHBoxLayout();
    DbMaintStyle::polish(historyRow);
    history.table = new QComboBox(history.root);
    history.table->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    fillCombo(history.table, TableRoleHistory);
    history.reload = DbMaintStyle::button(tr("刷新"), false, history.root);
    historyRow->addWidget(history.table, 1);
    historyRow->addWidget(history.reload);
    historyLayout->addLayout(historyRow);
    history.model = new GridModel(history.root);
    history.view = new QTableView(history.root);
    history.view->setModel(history.model);
    DbMaintStyle::prepareView(history.view);
    historyLayout->addWidget(history.view, 1);
    fillConfigHeaders(history.model, currentConfigTable(history.table));
    history.count = DbMaintStyle::hint(tr("尚未读取"), history.root);
    history.progress = makeProgress(history.root);
    history.result = DbMaintStyle::result(history.root);
    historyLayout->addWidget(history.count);
    historyLayout->addWidget(history.progress);
    historyLayout->addWidget(history.result);
    m_pages->stack->addWidget(wrapPage(history.root));
    m_pages->actions.append(history.reload);
    connect(history.table, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int) {
                fillConfigHeaders(m_pages->historyPage.model, currentConfigTable(m_pages->historyPage.table));
                m_pages->historyPage.count->setText(tr("尚未读取"));
            });
    connect(history.reload, &QPushButton::clicked, this, [this]() {
        if (m_busy) {
            return;
        }
        setBusy(true, 5);
        emit requestLoadHistory(currentConfigTable(m_pages->historyPage.table));
    });

    m_pages->actions.append(m_pages->useMemory);
    m_pages->actions.append(m_pages->openLibrary);
    m_pages->actions.append(m_pages->browseIni);
    connect(m_pages->tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *current, QTreeWidgetItem *) {
        if (current == 0 || m_pages->tree->signalsBlocked()) {
            return;
        }
        const int index = m_pages->tree->indexOfTopLevelItem(current);
        m_pages->stack->setCurrentIndex(index);
        armPage(index);
    });
    connect(m_pages->useMemory, &QPushButton::clicked, this, [this]() {
        if (m_busy || !m_started) {
            return;
        }
        setBusy(true, m_pages->stack->currentIndex());
        emit requestUseMemory();
    });
    connect(m_pages->openLibrary, &QPushButton::clicked, this, [this]() {
        if (m_busy || !m_started) {
            return;
        }
        setBusy(true, m_pages->stack->currentIndex());
        emit requestOpenLibrary(m_pages->iniPath->text());
    });
    connect(m_pages->browseIni, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, tr("选择连接配置"), QString(), tr("配置文件 (*.ini)"));
        if (!path.isEmpty()) {
            m_pages->iniPath->setText(path);
        }
    });
    connect(m_pages->cancel, &QPushButton::clicked, this, [this]() {
        m_cancel.storeRelease(1);
    });
    connect(m_pages->toggleNav, &QPushButton::clicked, this, [this]() {
        toggleNavigation();
    });
    m_pages->tree->setCurrentItem(m_pages->tree->topLevelItem(0));
}

} // namespace dbmaint
} // namespace arp
