#include "arp/realtime/realtime_page.h"

#include "binding_model.h"

#include "arp/db/database.h"
#include "arp/realtime/live_data_source.h"
#include "arp/realtime/point_catalog_data.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "live_refresh.h"
#include "point_catalog.h"
#include "arp/realtime/point_check_model.h"
#include "arp/realtime/realtime_table_model.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLocale>
#include <QStatusBar>
#include <QToolBar>
#include <QFrame>
#include <QHeaderView>
#include <QHideEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace arp {

namespace {

const int kMargin = 4;
// 人工操作结果最多等这么久（毫秒）；超过了提示到操作记录里查。
const qint64 kResultWaitMs = 10000;

// 人工操作的点表类型：遥测 1、遥信 2、遥脉 3；其余页不能人工操作，返回 0。
int manualTypeOf(TableKind kind)
{
    if (kind == TableKind::Analog) {
        return 1;
    }
    if (kind == TableKind::Digital) {
        return 2;
    }
    if (kind == TableKind::Power) {
        return 3;
    }
    return 0;
}

const char *manualIdColumn(TableKind kind)
{
    if (kind == TableKind::Analog) {
        return "YCSIGNALID";
    }
    if (kind == TableKind::Digital) {
        return "YXSIGNALID";
    }
    return "YMSIGNALID";
}

const char *manualNameColumn(TableKind kind)
{
    if (kind == TableKind::Analog) {
        return "YCSIGNALNAME";
    }
    if (kind == TableKind::Digital) {
        return "YXSIGNALNAME";
    }
    return "YMSIGNALNAME";
}

// 人工操作的动作（ManualAction）：1 置数、2 取消置数、3 封锁、4 解除封锁。
QString actionTitle(int action)
{
    if (action == 1) {
        return QObject::tr("人工置数");
    }
    if (action == 2) {
        return QObject::tr("取消置数");
    }
    if (action == 3) {
        return QObject::tr("封锁");
    }
    return QObject::tr("解除封锁");
}

// 按人工状态过滤：正常运行态（includeSet_=false）只保留已封锁行；调试对点态同时保留置数与封锁行。
class ManualFilterProxy : public QSortFilterProxyModel {
public:
    explicit ManualFilterProxy(QObject *parent)
        : QSortFilterProxyModel(parent),
          manualOnly_(false),
          includeSet_(false),
          states_(0),
          idColumn_(-1)
    {
    }

    void setManualSource(const QHash<qint64, int> *states, int idColumn)
    {
        states_ = states;
        idColumn_ = idColumn;
    }

    void setManualOnly(bool on)
    {
        manualOnly_ = on;
        invalidateFilter();
    }

    void setIncludeSet(bool includeSet)
    {
        if (includeSet_ == includeSet) {
            return;
        }
        includeSet_ = includeSet;
        if (manualOnly_) {
            invalidateFilter();
        }
    }

    // 人工状态变了，重新过滤。
    void reapply()
    {
        invalidateFilter();
    }

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override
    {
        if (manualOnly_ && states_ != 0 && idColumn_ >= 0) {
            const QModelIndex id = sourceModel()->index(sourceRow, idColumn_, sourceParent);
            const int state = states_->value(sourceModel()->data(id, Qt::DisplayRole).toLongLong(), 0);
            if (includeSet_ ? (state == 0) : (state != 2)) {
                return false;
            }
        }
        return QSortFilterProxyModel::filterAcceptsRow(sourceRow, sourceParent);
    }

private:
    bool manualOnly_;
    bool includeSet_;
    const QHash<qint64, int> *states_;
    int idColumn_;
};

void configureTable(QTableView *view)
{
    view->setAlternatingRowColors(true);
    view->setSelectionBehavior(QAbstractItemView::SelectRows);
    view->setSelectionMode(QAbstractItemView::SingleSelection);
    view->setEditTriggers(QAbstractItemView::NoEditTriggers);
    view->setWordWrap(false);
    view->setTextElideMode(Qt::ElideNone);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    view->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    view->setMinimumWidth(0);
    view->setMinimumHeight(0);
    view->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    view->setSortingEnabled(true);
    if (QSortFilterProxyModel *proxy = qobject_cast<QSortFilterProxyModel *>(view->model())) {
        proxy->sort(-1, Qt::AscendingOrder);
    }
    view->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    // 列宽按内容，最后一列不拉满，列少时表格右边留空（用户 2026-11-17）；列多时横向滚动。
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    view->horizontalHeader()->setTextElideMode(Qt::ElideNone);
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    view->horizontalHeader()->setMinimumHeight(view->fontMetrics().height() + 8);
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 6);
}

void fitColumns(QTableView *view)
{
    if (view == 0 || view->model() == 0) {
        return;
    }
    view->resizeColumnsToContents();
    const QFontMetrics metrics(view->horizontalHeader()->font());
    for (int column = 0; column < view->model()->columnCount(); ++column) {
        const QString text = view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
        const int width = metrics.horizontalAdvance(text) + 28;
        if (view->columnWidth(column) < width) {
            view->setColumnWidth(column, width);
        }
    }
}

QVBoxLayout *pageLayout(QWidget *page)
{
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    return layout;
}

} // namespace

RealtimePage::RealtimePage(QWidget *parent, QSettings *settings)
    : QWidget(parent),
      store_(new MemoryStore(this)),
      tabs_(new QTabWidget(this)),
      timer_(new QTimer(this)),
      bindingView_(0),
      bindingProxy_(0),
      pumpEnabled_(true),
      columnsFitted_(false),
      fitTries_(0),
      settings_(settings),
      manualPort_(0),
      manualSetEnabled_(false),
      pollTimer_(new QTimer(this)),
      db_(0),
      live_(0),
      fromDb_(false),
      fromCatalogData_(false),
      catalogSourceLabel_(),
      catalogFailed_(false),
      lastBreakLimitId_(realtime::kNoBreakLimit),
      checkPage_(0),
      pointCheckVisible_(false),
      check_(0),
      checkProxy_(0),
      checkView_(0),
      deviceBox_(0),
      checkProgress_(0)
{
    if (settings_ == 0) {
        settings_ = new QSettings(QStringLiteral("arp3000"), QStringLiteral("realtime"), this);
    }
    pollTimer_->setInterval(300);
    connect(pollTimer_, &QTimer::timeout, this, &RealtimePage::pollManualResults);
    setObjectName(QStringLiteral("realtimePage"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    tabs_->setObjectName(QStringLiteral("realtimeTabs"));
    tabs_->setDocumentMode(false);
    // 页签在底部，同 NS3000 实时库浏览（遥测、遥信……一排在表格下面）。
    tabs_->setTabPosition(QTabWidget::South);
    tabs_->tabBar()->setExpanding(false);
    tabs_->tabBar()->setElideMode(Qt::ElideNone);
    tabs_->tabBar()->setUsesScrollButtons(true);
    tabs_->tabBar()->setDrawBase(true);
    tabs_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    tab_.resize(tableCount());
    for (int index = 0; index < tableCount(); ++index) {
        Tab &tab = tab_[index];
        tab.kind = tableSpecAt(index).kind;
        tab.model = new RealtimeTableModel(store_, tab.kind, this);
        ManualFilterProxy *proxy = new ManualFilterProxy(this);
        tab.proxy = proxy;
        tab.proxy->setSourceModel(tab.model);
        tab.proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
        tab.proxy->setFilterKeyColumn(-1);
        tab.proxy->setSortRole(Qt::UserRole);
        // 值每秒在变：不随值的变化自动重排、重筛（按当前值、时间排序时行会一直跳，右键置数容易点错行，
        // 大表也卡）。点表头、改筛选词、切页签时排一次（resortTab）。
        tab.proxy->setDynamicSortFilter(false);
        tab.view = new QTableView(this);
        tab.view->setModel(tab.proxy);
        tab.view->setObjectName(QStringLiteral("table_%1").arg(QString::fromLatin1(tableSpecAt(index).tableName)));
        configureTable(tab.view);
        connect(store_, &MemoryStore::rowUpdated, tab.model, &RealtimeTableModel::onRowUpdated);
        if (isMonitorTable(tab.kind)) {
            applyColumnVisibility(index);
            tab.view->horizontalHeader()->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tab.view->horizontalHeader(), &QHeaderView::customContextMenuRequested, this,
                    [this, index](const QPoint &pos) { this->showColumnMenu(index, pos); });
        }
        const int type = manualTypeOf(tab.kind);
        if (type != 0) {
            tab.model->setManualStates(&manual_[type]);
            proxy->setManualSource(&manual_[type], columnIndex(tab.kind, manualIdColumn(tab.kind)));
            tab.view->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tab.view, &QTableView::customContextMenuRequested, this,
                    [this, index](const QPoint &pos) { this->showRowMenu(index, pos); });
        }
    }

    tabs_->addTab(makePlainTab(0), tr(tableSpecAt(0).tabTitle));
    tabs_->addTab(makePlainTab(1), tr(tableSpecAt(1).tabTitle));
    tabs_->addTab(makePlainTab(2), tr(tableSpecAt(2).tabTitle));
    tabs_->addTab(makePlainTab(3), tr(tableSpecAt(3).tabTitle));
    tabs_->addTab(makeCalculationTab(4), tr(tableSpecAt(4).tabTitle));
    tabs_->addTab(makePlainTab(5), tr(tableSpecAt(5).tabTitle));
    // 对点属于调试阶段功能，默认不对普通运行用户开放；由调试工具入口调用 setPointCheckVisible(true) 启用。
    checkPage_ = makeCheckTab();
    checkPage_->hide();

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    layout->addWidget(tabs_, 1);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int index) {
        resortTab(index);
        QTimer::singleShot(0, this, [this]() { this->tightenStrip(this->bindingView_, 5, 1); });
    });

    timer_->setInterval(1000);
    connect(timer_, &QTimer::timeout, this, &RealtimePage::tick);
    updateSource();
}

// 每秒一次：接了配置库或实时库时读断面和新的越限记录，否则推进样例队列；然后读人工状态。
void RealtimePage::tick()
{
    if (fromDb_ || fromCatalogData_ || live_ != 0) {
        refreshLive();
    } else {
        store_->pump();
    }
    refreshManual();
}

bool RealtimePage::loadCatalog(db::Database *db, QString *error)
{
    db_ = db;
    fromDb_ = true;
    fromCatalogData_ = false;
    catalogSourceLabel_.clear();
    realtime::PointCatalog catalog;
    TableRows breaks;
    QString reason;
    const bool ok = db != 0 && db->isOpen() && realtime::loadPointCatalog(*db, &catalog, &reason)
                    && realtime::loadBreakLimits(*db, realtime::kNoBreakLimit,
                                                 realtime::kBreakLimitKeep, &breaks, &reason);
    if (!ok && reason.isEmpty()) {
        reason = tr("配置库没有打开");
    }
    // 装不进来就清空，不留样例行冒充现场数据。对点记录与样例分开记。
    catalogFailed_ = !ok;
    check_->setSettingsGroup(QStringLiteral("pointCheck"));
    realtime::applyPointCatalog(catalog, store_);
    store_->replaceTable(TableKind::BreakLimit, breaks);
    lastBreakLimitId_ = realtime::kNoBreakLimit;
    const int localId = columnIndex(TableKind::BreakLimit, "LOCALID");
    for (int row = 0; row < breaks.size(); ++row) {
        lastBreakLimitId_ = qMax(lastBreakLimitId_, breaks.at(row).at(localId).toLongLong());
    }
    if (ok) {
        refreshLive();
    }
    updateSource();
    if (!ok && error != 0) {
        *error = reason;
    }
    return ok;
}

bool RealtimePage::loadCatalogData(const realtime::PointCatalogData &data,
                                   const QString &sourceLabel)
{
    auto setCell = [](TableKind kind, QVector<QVariant> *row, const char *col, const QVariant &val) {
        const int idx = columnIndex(kind, col);
        if (idx >= 0 && idx < row->size()) {
            (*row)[idx] = val;
        }
    };
    db_ = 0;
    fromDb_ = false;
    fromCatalogData_ = true;
    catalogSourceLabel_ = sourceLabel;
    catalogFailed_ = false;
    check_->setSettingsGroup(QStringLiteral("pointCheck"));

    realtime::PointCatalog catalog;
    catalog.names = data.names;
    TableRows analogs;
    analogs.reserve(data.analogs.size());
    for (int i = 0; i < data.analogs.size(); ++i) {
        const realtime::CatalogAnalog &a = data.analogs.at(i);
        QVector<QVariant> row = MemoryStore::blankRow(TableKind::Analog);
        setCell(TableKind::Analog, &row, "YCSIGNALID", static_cast<qlonglong>(a.signalId));
        setCell(TableKind::Analog, &row, "YCSIGNALNAME", a.signalName);
        setCell(TableKind::Analog, &row, "SITEID", static_cast<qlonglong>(a.siteId));
        setCell(TableKind::Analog, &row, "BAYID", static_cast<qlonglong>(a.bayId));
        setCell(TableKind::Analog, &row, "UNITID", static_cast<qlonglong>(a.unitId));
        setCell(TableKind::Analog, &row, "POINTID", static_cast<qlonglong>(a.pointId));
        setCell(TableKind::Analog, &row, "SIGUNITNAMEID", static_cast<qlonglong>(a.valUnitId));
        setCell(TableKind::Analog, &row, "ALARMTOP", a.alarmTop);
        setCell(TableKind::Analog, &row, "ALARMBOTTOM", a.alarmBottom);
        setCell(TableKind::Analog, &row, "SCALE", a.scale);
        setCell(TableKind::Analog, &row, "SCOPE", a.scope);
        analogs.append(row);
    }
    TableRows digitals;
    digitals.reserve(data.digitals.size());
    for (int i = 0; i < data.digitals.size(); ++i) {
        const realtime::CatalogDigital &d = data.digitals.at(i);
        QVector<QVariant> row = MemoryStore::blankRow(TableKind::Digital);
        setCell(TableKind::Digital, &row, "YXSIGNALID", static_cast<qlonglong>(d.signalId));
        setCell(TableKind::Digital, &row, "YXSIGNALNAME", d.signalName);
        setCell(TableKind::Digital, &row, "SITEID", static_cast<qlonglong>(d.siteId));
        setCell(TableKind::Digital, &row, "BAYID", static_cast<qlonglong>(d.bayId));
        setCell(TableKind::Digital, &row, "UNITID", static_cast<qlonglong>(d.unitId));
        setCell(TableKind::Digital, &row, "POINTID", static_cast<qlonglong>(d.pointId));
        digitals.append(row);
    }
    TableRows powers;
    powers.reserve(data.powers.size());
    for (int i = 0; i < data.powers.size(); ++i) {
        const realtime::CatalogPower &p = data.powers.at(i);
        QVector<QVariant> row = MemoryStore::blankRow(TableKind::Power);
        setCell(TableKind::Power, &row, "YMSIGNALID", static_cast<qlonglong>(p.signalId));
        setCell(TableKind::Power, &row, "YMSIGNALNAME", p.signalName);
        setCell(TableKind::Power, &row, "SITEID", static_cast<qlonglong>(p.siteId));
        setCell(TableKind::Power, &row, "BAYID", static_cast<qlonglong>(p.bayId));
        setCell(TableKind::Power, &row, "UNITID", static_cast<qlonglong>(p.unitId));
        setCell(TableKind::Power, &row, "POINTID", static_cast<qlonglong>(p.pointId));
        powers.append(row);
    }
    TableRows controls;
    controls.reserve(data.controls.size());
    for (int i = 0; i < data.controls.size(); ++i) {
        const realtime::CatalogControl &c = data.controls.at(i);
        QVector<QVariant> row = MemoryStore::blankRow(TableKind::Control);
        setCell(TableKind::Control, &row, "CTRLSIGNALID", static_cast<qlonglong>(c.signalId));
        setCell(TableKind::Control, &row, "CTRLSIGNALNAME", c.signalName);
        setCell(TableKind::Control, &row, "SITEID", static_cast<qlonglong>(c.siteId));
        setCell(TableKind::Control, &row, "BAYID", static_cast<qlonglong>(c.bayId));
        setCell(TableKind::Control, &row, "UNITID", static_cast<qlonglong>(c.unitId));
        setCell(TableKind::Control, &row, "CLOSEPOINTID", static_cast<qlonglong>(c.closePointId));
        setCell(TableKind::Control, &row, "CONTROLTYPE", static_cast<qlonglong>(c.controlType));
        controls.append(row);
    }
    catalog.tables[static_cast<int>(TableKind::Analog)] = analogs;
    catalog.tables[static_cast<int>(TableKind::Digital)] = digitals;
    catalog.tables[static_cast<int>(TableKind::Power)] = powers;
    catalog.tables[static_cast<int>(TableKind::Control)] = controls;
    realtime::applyPointCatalog(catalog, store_);
    store_->replaceTable(TableKind::BreakLimit, TableRows());
    lastBreakLimitId_ = realtime::kNoBreakLimit;
    refreshLive();
    updateSource();
    return true;
}

void RealtimePage::setLiveSource(realtime::LiveDataSource *live)
{
    live_ = live;
    refreshLive();
}

void RealtimePage::refreshLive()
{
    if (live_ != 0) {
        realtime::refreshLiveValues(*live_, store_);
    }
    pollBreakLimits();
    updateSource();
}

// 越限记录按 LOCALID 增量读：有新记录时放到最前，超过保留条数的旧记录丢掉。读不出来时下次再读。
void RealtimePage::pollBreakLimits()
{
    if (!fromDb_ || catalogFailed_ || db_ == 0 || !db_->isOpen()) {
        return;
    }
    TableRows fresh;
    QString error;
    if (!realtime::loadBreakLimits(*db_, lastBreakLimitId_, realtime::kBreakLimitKeep, &fresh,
                                   &error)
        || fresh.isEmpty()) {
        return;
    }
    const int localId = columnIndex(TableKind::BreakLimit, "LOCALID");
    for (int row = 0; row < fresh.size(); ++row) {
        lastBreakLimitId_ = qMax(lastBreakLimitId_, fresh.at(row).at(localId).toLongLong());
    }
    TableRows rows = fresh + store_->table(TableKind::BreakLimit);
    if (rows.size() > realtime::kBreakLimitKeep) {
        rows.resize(realtime::kBreakLimitKeep);
    }
    store_->replaceTable(TableKind::BreakLimit, rows);
}

void RealtimePage::reload()
{
    if (fromDb_) {
        QString error;
        loadCatalog(db_, &error);
        refreshManual();
        return;
    }
    if (live_ != 0) {
        refreshLive();
    } else {
        store_->pump();
    }
    refreshManual();
}

QString RealtimePage::sourceText() const
{
    return source_;
}

void RealtimePage::updateSource()
{
    QString text;
    if (catalogFailed_) {
        text = tr("点表没有装入，请检查配置库连接");
    } else if (live_ != 0) {
        text = live_->connected() ? tr("数据来源：实时库") : tr("实时数据中断");
    } else if (fromDb_) {
        text = tr("数据来源：配置库，没有实时数据");
    } else if (fromCatalogData_) {
        text = catalogSourceLabel_.isEmpty() ? tr("数据来源：前置配置包，没有实时数据")
                                             : catalogSourceLabel_;
    } else {
        text = tr("数据来源：示例数据");
    }
    if (text != source_) {
        source_ = text;
        emit sourceChanged(text);
    }
}

int RealtimePage::tabCount() const
{
    return tabs_->count();
}

int RealtimePage::tableTabCount() const
{
    return tab_.size();
}

bool RealtimePage::pointCheckVisible() const
{
    return pointCheckVisible_;
}

void RealtimePage::setPointCheckVisible(bool visible)
{
    if (pointCheckVisible_ == visible) {
        return;
    }
    pointCheckVisible_ = visible;
    if (checkPage_ == 0) {
        return;
    }
    const int idx = tabs_->indexOf(checkPage_);
    if (visible && idx < 0) {
        tabs_->addTab(checkPage_, tr("对点"));
        checkPage_->show();
        fitColumns(checkView_);
    } else if (!visible && idx >= 0) {
        tabs_->removeTab(idx);
        checkPage_->hide();
    }
}

PointCheckModel *RealtimePage::pointCheck() const
{
    return check_;
}

/* 按当前的排序列和次序把这一页重排一次（代理不随值自动重排，见构造函数）；没按列排序时不动。 */
void RealtimePage::resortTab(int index)
{
    if (index < 0 || index >= tab_.size()) {
        return;
    }
    QSortFilterProxyModel *proxy = tab_.at(index).proxy;
    if (proxy->sortColumn() >= 0) {
        proxy->sort(proxy->sortColumn(), proxy->sortOrder());
    }
}

void RealtimePage::setCurrentTab(int index)
{
    tabs_->setCurrentIndex(index);
}

int RealtimePage::currentTab() const
{
    return tabs_->currentIndex();
}

QString RealtimePage::tabTitle(int index) const
{
    return tabs_->tabText(index);
}

// 对点页不对应一张表，表名为空；列数、表头取对点模型的。
QString RealtimePage::tableName(int index) const
{
    if (index >= tab_.size()) {
        return QString();
    }
    return QString::fromLatin1(tableSpecAt(index).tableName);
}

int RealtimePage::columnCount(int index) const
{
    if (index >= tab_.size()) {
        return check_->columnCount();
    }
    return tab_.at(index).model->columnCount();
}

QString RealtimePage::columnName(int index, int column) const
{
    if (index >= tab_.size()) {
        return QString();
    }
    return tab_.at(index).model->headerData(column, Qt::Horizontal, Qt::UserRole).toString();
}

QString RealtimePage::columnHeader(int index, int column) const
{
    if (index >= tab_.size()) {
        return check_->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
    }
    return tab_.at(index).model->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
}

// 监视页的列默认只显示一部分，其余列隐藏；用户在表头右键勾选的结果记在 QSettings 里。
bool RealtimePage::columnVisible(int index, int column) const
{
    const TableKind kind = tab_.at(index).kind;
    const char *name = tableSpecAt(index).columns[column].name;
    if (!isMonitorTable(kind)) {
        return true;
    }
    const QString key =
        QStringLiteral("columns/%1/%2")
            .arg(QString::fromLatin1(tableSpecAt(index).tableName), QString::fromLatin1(name));
    return settings_->value(key, defaultVisibleColumn(kind, name)).toBool();
}

void RealtimePage::setColumnVisible(int index, int column, bool visible)
{
    const char *name = tableSpecAt(index).columns[column].name;
    const QString key =
        QStringLiteral("columns/%1/%2")
            .arg(QString::fromLatin1(tableSpecAt(index).tableName), QString::fromLatin1(name));
    settings_->setValue(key, visible);
    tab_.at(index).view->setColumnHidden(column, !visible);
}

void RealtimePage::applyColumnVisibility(int index)
{
    QTableView *view = tab_.at(index).view;
    for (int column = 0; column < view->model()->columnCount(); ++column) {
        view->setColumnHidden(column, !columnVisible(index, column));
    }
}

void RealtimePage::showColumnMenu(int index, const QPoint &pos)
{
    QTableView *view = tab_.at(index).view;
    QMenu menu(this);
    const int count = tab_.at(index).model->columnCount();
    for (int column = 0; column < count; ++column) {
        QAction *action = menu.addAction(columnHeader(index, column));
        action->setCheckable(true);
        action->setChecked(columnVisible(index, column));
        action->setData(column);
    }
    QAction *picked = menu.exec(view->horizontalHeader()->mapToGlobal(pos));
    if (picked == 0) {
        return;
    }
    const int column = picked->data().toInt();
    if (!picked->isChecked()) {
        // 至少留一列，免得表格一列都没有。
        int shown = 0;
        for (int other = 0; other < count; ++other) {
            shown += columnVisible(index, other) ? 1 : 0;
        }
        if (shown <= 1) {
            return;
        }
    }
    setColumnVisible(index, column, picked->isChecked());
}

void RealtimePage::setManualPort(realtime::ManualPort *port)
{
    manualPort_ = port;
    refreshManual();
}

bool RealtimePage::manualSetEnabled() const
{
    return manualSetEnabled_;
}

void RealtimePage::setManualSetEnabled(bool enabled)
{
    if (manualSetEnabled_ == enabled) {
        return;
    }
    manualSetEnabled_ = enabled;
    for (int index = 0; index < tab_.size(); ++index) {
        static_cast<ManualFilterProxy *>(tab_.at(index).proxy)->setIncludeSet(enabled);
    }
    emit manualSetEnabledChanged(enabled);
}

void RealtimePage::setManualOnly(bool on)
{
    for (int index = 0; index < tab_.size(); ++index) {
        static_cast<ManualFilterProxy *>(tab_.at(index).proxy)->setManualOnly(on);
    }
}

// 每秒（与存数同一个定时器）读一次人工状态；有变化的页重画，筛选与对点品质随之更新。
void RealtimePage::refreshManual()
{
    if (manualPort_ == 0) {
        return;
    }
    bool anyChanged = false;
    for (int type = 1; type <= 3; ++type) {
        QHash<qint64, int> next;
        manualPort_->manualStates(type, &next);
        if (next == manual_[type]) {
            continue;
        }
        manual_[type] = next;
        anyChanged = true;
        for (int index = 0; index < tab_.size(); ++index) {
            if (manualTypeOf(tab_.at(index).kind) == type) {
                tab_.at(index).model->refreshManual();
                static_cast<ManualFilterProxy *>(tab_.at(index).proxy)->reapply();
            }
        }
    }
    if (anyChanged && check_ != 0) {
        check_->refreshQuality();
    }
}

int RealtimePage::tabIndexOf(TableKind kind) const
{
    for (int index = 0; index < tab_.size(); ++index) {
        if (tab_.at(index).kind == kind) {
            return index;
        }
    }
    return -1;
}

QMenu *RealtimePage::makeRowMenu(int index, int row)
{
    QMenu *menu = new QMenu(this);
    const TableKind kind = tab_.at(index).kind;
    const int type = manualTypeOf(kind);
    if (type == 0) {
        return menu;
    }
    QString why;
    const bool can = manualPort_ != 0 && manualPort_->canOperate(&why);
    if (manualPort_ == 0) {
        why = tr("未接入实时库");
    }
    if (!can) {
        QAction *reason = menu->addAction(why);
        reason->setEnabled(false);
        reason->setObjectName(QStringLiteral("manual.reason"));
    }
    const qint64 id = store_->cellByName(kind, row, manualIdColumn(kind)).toLongLong();
    const int state = manual_[type].value(id, 0);
    // 正常运行态仅保留封锁/解除封锁；调试对点窗口开启 manualSetEnabled_ 后再展示人工置数与取消置数。
    if (manualSetEnabled_) {
        const int setActions[] = {1, 2};
        const bool setEnabled[] = {can, can && state != 0};
        for (int i = 0; i < 2; ++i) {
            const QString title =
                setActions[i] == 1 ? actionTitle(1) + QStringLiteral("…") : actionTitle(setActions[i]);
            QAction *item = menu->addAction(title);
            item->setData(setActions[i]);
            item->setEnabled(setEnabled[i]);
            item->setObjectName(QStringLiteral("manual.%1").arg(setActions[i]));
        }
        menu->addSeparator();
    }
    const int blockActions[] = {3, 4};
    const bool blockEnabled[] = {can && state != 2, can && state == 2};
    for (int i = 0; i < 2; ++i) {
        QAction *item = menu->addAction(actionTitle(blockActions[i]));
        item->setData(blockActions[i]);
        item->setEnabled(blockEnabled[i]);
        item->setObjectName(QStringLiteral("manual.%1").arg(blockActions[i]));
    }
    return menu;
}

QMenu *RealtimePage::makeCheckRowMenu(int checkRow)
{
    TableKind kind = TableKind::Analog;
    int sourceRow = -1;
    if (check_ == 0 || !check_->rowTarget(checkRow, &kind, &sourceRow)) {
        return new QMenu(this);
    }
    const int tabIndex = tabIndexOf(kind);
    if (tabIndex < 0) {
        return new QMenu(this);
    }
    return makeRowMenu(tabIndex, sourceRow);
}

void RealtimePage::showRowMenu(int index, const QPoint &pos)
{
    QTableView *view = tab_.at(index).view;
    const QModelIndex at = view->indexAt(pos);
    if (!at.isValid()) {
        return;
    }
    const int row = tab_.at(index).proxy->mapToSource(at).row();
    QMenu *menu = makeRowMenu(index, row);
    QAction *picked = menu->exec(view->viewport()->mapToGlobal(pos));
    const int action = picked != 0 ? picked->data().toInt() : 0;
    delete menu;
    if (action != 0) {
        performManual(index, row, action);
    }
}

void RealtimePage::showCheckRowMenu(const QPoint &pos)
{
    if (checkView_ == 0 || checkProxy_ == 0 || check_ == 0) {
        return;
    }
    const QModelIndex at = checkView_->indexAt(pos);
    if (!at.isValid()) {
        return;
    }
    const int checkRow = checkProxy_->mapToSource(at).row();
    TableKind kind = TableKind::Analog;
    int sourceRow = -1;
    if (!check_->rowTarget(checkRow, &kind, &sourceRow)) {
        return;
    }
    const int tabIndex = tabIndexOf(kind);
    if (tabIndex < 0) {
        return;
    }
    QMenu *menu = makeRowMenu(tabIndex, sourceRow);
    QAction *picked = menu->exec(checkView_->viewport()->mapToGlobal(pos));
    const int action = picked != 0 ? picked->data().toInt() : 0;
    delete menu;
    if (action != 0) {
        performManual(tabIndex, sourceRow, action);
    }
}

// 置数要输入值：遥测、遥脉输入数值，遥信选合、分、不定；取消、封锁、解除封锁先确认。
void RealtimePage::performManual(int index, int row, int action)
{
    if (!manualSetEnabled_ && (action == 1 || action == 2)) {
        return;
    }
    const TableKind kind = tab_.at(index).kind;
    const QString name = store_->cellByName(kind, row, manualNameColumn(kind)).toString();
    double value = 0;
    if (action == 1 && kind == TableKind::Digital) {
        const QStringList items = QStringList() << tr("合") << tr("分") << tr("不定");
        const qint64 state = store_->cellByName(kind, row, "REALVALUE").toLongLong();
        const int current = state == 1 ? 0 : (state == 0 ? 1 : 2);
        bool ok = false;
        const QString picked = QInputDialog::getItem(
            this, actionTitle(1), tr("%1 置为：").arg(name), items, current, false, &ok);
        if (!ok) {
            return;
        }
        const int choice = items.indexOf(picked);
        value = choice == 0 ? 1 : (choice == 1 ? 0 : 2);
    } else if (action == 1) {
        bool ok = false;
        value = QInputDialog::getDouble(this, actionTitle(1), tr("%1 的置数值：").arg(name),
                                        store_->cellByName(kind, row, "REALVALUE").toDouble(),
                                        -1.0e12, 1.0e12, 3, &ok);
        if (!ok) {
            return;
        }
    } else {
        const QString question = tr("确认对 %1 执行「%2」？").arg(name, actionTitle(action));
        if (QMessageBox::question(this, actionTitle(action), question,
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
            != QMessageBox::Yes) {
            return;
        }
    }
    runManual(index, row, action, value);
}

void RealtimePage::runManual(int index, int row, int action, double value)
{
    const TableKind kind = tab_.at(index).kind;
    const int type = manualTypeOf(kind);
    if (type == 0 || manualPort_ == 0) {
        return;
    }
    const QString name = store_->cellByName(kind, row, manualNameColumn(kind)).toString();
    if (!manualSetEnabled_ && (action == 1 || action == 2)) {
        emit operationFinished(
            tr("%1：正常运行态不支持人工置数，请在「调试工具 → 调试对点」中操作").arg(name));
        return;
    }
    QString why;
    if (!manualPort_->canOperate(&why)) {
        emit operationFinished(tr("%1：%2").arg(name, why));
        return;
    }
    const qint64 id = store_->cellByName(kind, row, manualIdColumn(kind)).toLongLong();
    QString error;
    PendingOperation pending;
    pending.mark = manualPort_->operationMark();
    pending.action = action;
    pending.pointType = type;
    pending.pointId = id;
    pending.name = name;
    pending.started = QDateTime::currentMSecsSinceEpoch();
    if (!manualPort_->send(action, type, id, value, &error)) {
        emit operationFinished(
            tr("%1：%2没有进入实时库：%3").arg(name, actionTitle(action), error));
        return;
    }
    pending_.append(pending);
    pollTimer_->start();
}

void RealtimePage::pollManualResults()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = pending_.size() - 1; i >= 0; --i) {
        const PendingOperation pending = pending_.at(i);
        QString result;
        if (manualPort_ != 0
            && manualPort_->resultSince(pending.mark, pending.action, pending.pointType,
                                        pending.pointId, &result)) {
            if (result == QStringLiteral("成功")) {
                emit operationFinished(
                    tr("%1：%2成功").arg(pending.name, actionTitle(pending.action)));
            } else {
                emit operationFinished(
                    tr("%1：%2被拒绝：%3").arg(pending.name, actionTitle(pending.action), result));
            }
            pending_.removeAt(i);
            refreshManual();
        } else if (now - pending.started > kResultWaitMs) {
            emit operationFinished(
                tr("%1：没有收到操作结果，请在操作记录里查看").arg(pending.name));
            pending_.removeAt(i);
        }
    }
    if (pending_.isEmpty()) {
        pollTimer_->stop();
    }
}

void RealtimePage::setFilter(int index, const QString &text)
{
    if (index >= tab_.size()) {
        checkProxy_->setFilterFixedString(text);
        return;
    }
    tab_.at(index).proxy->setFilterFixedString(text);
    resortTab(index);
    // 计算量页下方的信号绑定随同一个筛选词过滤。
    if (tab_.at(index).kind == TableKind::Calculation && bindingProxy_ != 0) {
        bindingProxy_->setFilterFixedString(text);
        tightenStrip(bindingView_, 5, 1);
    }
}

int RealtimePage::visibleRowCount(int index) const
{
    if (index >= tab_.size()) {
        return checkProxy_->rowCount();
    }
    return tab_.at(index).proxy->rowCount();
}

int RealtimePage::sourceRowCount(int index) const
{
    if (index >= tab_.size()) {
        return check_->rowCount();
    }
    return tab_.at(index).model->rowCount();
}

void RealtimePage::setPumpEnabled(bool enabled)
{
    pumpEnabled_ = enabled;
    if (!enabled) {
        timer_->stop();
    } else if (isVisible()) {
        timer_->start();
    }
}

MemoryStore *RealtimePage::store() const
{
    return store_;
}

QTableView *RealtimePage::tableView(int index) const
{
    if (index >= tab_.size()) {
        return checkView_;
    }
    return tab_.at(index).view;
}

void RealtimePage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (pumpEnabled_ && !timer_->isActive()) {
        timer_->start();
    }
    QTimer::singleShot(0, this, [this]() { this->fitAfterShow(); });
}

void RealtimePage::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // 窗口隐藏后停止 1 秒整表轮询，避免在后台空耗 CPU 与 RTDB 带宽。
    timer_->stop();
}

void RealtimePage::fitAfterShow()
{
    if (width() < 50 || height() < 50) {
        if (fitTries_ < 5) {
            ++fitTries_;
            QTimer::singleShot(0, this, [this]() { this->fitAfterShow(); });
        }
        return;
    }
    if (columnsFitted_) {
        return;
    }
    columnsFitted_ = true;
    const QList<QTableView *> views = findChildren<QTableView *>();
    for (int i = 0; i < views.size(); ++i) {
        applyRowHeight(views.at(i));
        fitColumns(views.at(i));
    }
    tightenStrip(bindingView_, 5, 1);
}

void RealtimePage::applyRowHeight(QTableView *view)
{
    if (view == 0) {
        return;
    }
    const int rowHeight = view->fontMetrics().height() + 6;
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(rowHeight);
}

void RealtimePage::tightenStrip(QTableView *view, int maxRows, int minRows)
{
    if (view == 0 || view->model() == 0) {
        return;
    }
    applyRowHeight(view);
    const int rows = qBound(minRows, view->model()->rowCount(), maxRows);
    const int header = qMax(view->horizontalHeader()->sizeHint().height(),
                            view->fontMetrics().height() + 8);
    const int rowHeight = view->fontMetrics().height() + 6;
    const int bar = view->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int frame = view->frameWidth() * 2;
    const int height = header + rowHeight * rows + bar + frame + 2;
    view->setMinimumHeight(height);
    view->setMaximumHeight(height);
}

QWidget *RealtimePage::makePlainTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    pageLayout(page)->addWidget(tab_.at(index).view);
    return page;
}

QWidget *RealtimePage::makeCalculationTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    BindingModel *bindingModel = new BindingModel(store_, this);
    bindingProxy_ = new QSortFilterProxyModel(this);
    bindingProxy_->setSourceModel(bindingModel);
    bindingProxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    bindingProxy_->setFilterKeyColumn(-1);

    QVBoxLayout *layout = pageLayout(page);
    layout->addWidget(tab_.at(index).view, 1);
    layout->addWidget(new QLabel(tr("信号绑定"), page));
    bindingView_ = new QTableView(page);
    bindingView_->setObjectName(QStringLiteral("bindingView"));
    bindingView_->setModel(bindingProxy_);
    configureTable(bindingView_);
    layout->addWidget(bindingView_, 0);
    return page;
}

// 对点页：上面一行是装置、进度和导出，下面是这个装置的点。「已对」点格子里的勾，备注双击填写。
QWidget *RealtimePage::makeCheckTab()
{
    QList<RealtimeTableModel *> tables;
    tables << tab_.at(0).model << tab_.at(1).model << tab_.at(2).model;
    check_ = new PointCheckModel(store_, tables, settings_, this);
    check_->setSettingsGroup(QStringLiteral("pointCheckSample"));
    checkProxy_ = new QSortFilterProxyModel(this);
    checkProxy_->setSourceModel(check_);
    checkProxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    checkProxy_->setFilterKeyColumn(-1);
    checkProxy_->setSortRole(Qt::UserRole);

    QWidget *page = new QWidget(tabs_);
    QVBoxLayout *layout = pageLayout(page);
    QHBoxLayout *bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(kMargin);
    bar->addWidget(new QLabel(tr("装置"), page));
    deviceBox_ = new QComboBox(page);
    deviceBox_->setObjectName(QStringLiteral("checkDevice"));
    deviceBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    bar->addWidget(deviceBox_);
    checkProgress_ = new QLabel(page);
    checkProgress_->setObjectName(QStringLiteral("checkProgress"));
    bar->addWidget(checkProgress_);
    bar->addStretch(1);
    ui::CommandButton *exportButton =
        new ui::CommandButton(tr("导出…"), ui::CommandRole::Secondary, page);
    exportButton->setObjectName(QStringLiteral("checkExport"));
    bar->addWidget(exportButton);
    layout->addLayout(bar);

    checkView_ = new QTableView(page);
    checkView_->setObjectName(QStringLiteral("table_pointCheck"));
    checkView_->setModel(checkProxy_);
    configureTable(checkView_);
    checkView_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    checkView_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(checkView_, &QTableView::customContextMenuRequested, this,
            [this](const QPoint &pos) { this->showCheckRowMenu(pos); });
    layout->addWidget(checkView_, 1);

    connect(deviceBox_, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            [this](int at) {
                if (at >= 0) {
                    check_->setDevice(deviceBox_->itemData(at).toLongLong());
                }
            });
    connect(check_, &PointCheckModel::devicesChanged, this, &RealtimePage::fillDevices);
    connect(check_, &PointCheckModel::progressChanged, this, &RealtimePage::showCheckProgress);
    connect(exportButton, &QPushButton::clicked, this, &RealtimePage::exportPointCheck);
    fillDevices();
    showCheckProgress();
    return page;
}

// 装置下拉框跟点表走：换表后重新列，选中项跟着对点模型当前的装置。
void RealtimePage::fillDevices()
{
    const QSignalBlocker block(deviceBox_);
    deviceBox_->clear();
    const QList<qint64> units = check_->devices();
    for (int i = 0; i < units.size(); ++i) {
        deviceBox_->addItem(check_->deviceTitle(units.at(i)), units.at(i));
    }
    deviceBox_->setCurrentIndex(deviceBox_->findData(check_->device()));
}

void RealtimePage::showCheckProgress()
{
    checkProgress_->setText(
        tr("已对 %1 / %2").arg(check_->checkedCount()).arg(check_->rowCount()));
}

// 导出当前装置的对点表。上次导出的目录记在本机设置里。
void RealtimePage::exportPointCheck()
{
    if (check_->rowCount() == 0) {
        ui::Notice::information(this, tr("导出对点表"), tr("这个装置没有点"));
        return;
    }
    const QString key = QStringLiteral("pointCheck/exportDir");
    const QString name = tr("%1-对点-%2.csv")
                             .arg(check_->deviceTitle(check_->device()),
                                  QDate::currentDate().toString(QStringLiteral("yyyyMMdd")));
    const QString dir = settings_->value(key, QDir::homePath()).toString();
    const QString path = QFileDialog::getSaveFileName(this, tr("导出对点表"),
                                                      QDir(dir).filePath(name),
                                                      tr("逗号分隔文件 (*.csv)"));
    if (path.isEmpty()) {
        return;
    }
    settings_->setValue(key, QFileInfo(path).absolutePath());
    QString error;
    if (!check_->exportCsv(path, &error)) {
        ui::Notice::warning(this, tr("导出对点表"), error);
        return;
    }
    emit operationFinished(tr("对点表已导出：%1").arg(QDir::toNativeSeparators(path)));
}

RealtimeWindow::RealtimeWindow(QWidget *parent, QSettings *settings)
    : QMainWindow(parent), page_(new RealtimePage(this, settings))
{
    QScrollArea *area = new QScrollArea(this);
    area->setObjectName(QStringLiteral("realtimeScroll"));
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setWidget(page_);
    setCentralWidget(area);

    // 工具条同 NS3000：重载、四遥、保护、系统，后面是按名称或标识筛选。
    ui::ToolBar *bar = new ui::ToolBar(tr("实时数据"), QStringLiteral("realtimeToolBar"), this);
    addToolBar(bar);
    bar->setMovable(false);
    QAction *reload = bar->addCommand(tr("重载"), ui::IconKind::Reload);
    reload->setObjectName(QStringLiteral("realtimeReload"));
    connect(reload, &QAction::triggered, page_, &RealtimePage::reload);
    QActionGroup *kinds = new QActionGroup(this);
    const QStringList kindTitles = QStringList() << tr("四遥") << tr("保护") << tr("系统");
    for (int i = 0; i < kindTitles.size(); ++i) {
        QAction *kind = bar->addAction(kindTitles.at(i));
        kind->setCheckable(true);
        kind->setChecked(i == 0);
        kind->setEnabled(i == 0);
        if (i != 0) {
            kind->setToolTip(tr("保护信息和系统信息暂不在此窗口显示"));
        }
        kinds->addAction(kind);
    }
    bar->addSeparator();
    bar->addWidget(new QLabel(tr("筛选"), bar));
    QLineEdit *filter = new QLineEdit(bar);
    filter->setObjectName(QStringLiteral("realtimeFilter"));
    filter->setPlaceholderText(tr("厂站、间隔、设备或信号名称"));
    filter->setClearButtonEnabled(true);
    filter->setMinimumWidth(filter->fontMetrics().averageCharWidth() * 30);
    bar->addWidget(filter);
    // 筛选词作用于全部页签（含调试对点页）：交互输入 200ms 去抖，回车立即生效，避免大点表逐键重扫。
    QTimer *filterTimer = new QTimer(this);
    filterTimer->setSingleShot(true);
    filterTimer->setInterval(200);
    const auto applyFilter = [this, filter]() {
        const QString text = filter->text();
        for (int index = 0; index <= page_->tableTabCount(); ++index) {
            page_->setFilter(index, text);
        }
    };
    connect(filterTimer, &QTimer::timeout, this, applyFilter);
    connect(filter, &QLineEdit::textChanged, this,
            [filterTimer](const QString &) { filterTimer->start(); });
    connect(filter, &QLineEdit::returnPressed, this, [filterTimer, applyFilter]() {
        filterTimer->stop();
        applyFilter();
    });

    // 正常运行态仅筛封锁点；调试对点开启人工置数入口后同步切为「只看置数/封锁点」。
    QAction *manualOnly = bar->addAction(tr("只看封锁点"));
    manualOnly->setObjectName(QStringLiteral("realtimeManualOnly"));
    manualOnly->setCheckable(true);
    const auto syncManualOnlyLabel = [manualOnly](bool enabled) {
        manualOnly->setText(enabled ? tr("只看置数/封锁点") : tr("只看封锁点"));
        manualOnly->setToolTip(enabled ? tr("只显示人工置数或已封锁的点")
                                       : tr("只显示已封锁的点"));
    };
    syncManualOnlyLabel(page_->manualSetEnabled());
    connect(page_, &RealtimePage::manualSetEnabledChanged, this, syncManualOnlyLabel);
    connect(manualOnly, &QAction::toggled, this, [this](bool on) { page_->setManualOnly(on); });

    // 状态栏：左边是实时库来源，右边是日期、时间和星期。
    QLabel *source = new QLabel(page_->sourceText(), this);
    source->setObjectName(QStringLiteral("realtimeSource"));
    connect(page_, &RealtimePage::sourceChanged, source, &QLabel::setText);
    QLabel *clock = new QLabel(this);
    clock->setObjectName(QStringLiteral("realtimeClock"));
    statusBar()->addWidget(source, 1);
    statusBar()->addPermanentWidget(clock);
    const auto showTime = [clock]() {
        clock->setText(QLocale(QLocale::Chinese, QLocale::China)
                           .toString(QDateTime::currentDateTime(), QStringLiteral("yyyy-MM-dd HH:mm:ss dddd")));
    };
    QTimer *tick = new QTimer(this);
    tick->setInterval(1000);
    connect(tick, &QTimer::timeout, clock, showTime);
    tick->start();
    showTime();

    // 人工操作的结果留在状态栏十秒。
    connect(page_, &RealtimePage::operationFinished, this,
            [this](const QString &text) { statusBar()->showMessage(text, 10000); });

    setWindowTitle(tr("实时数据"));
    setObjectName(QStringLiteral("realtimeWindow"));
    resize(1280, 800);
}

RealtimePage *RealtimeWindow::page() const
{
    return page_;
}

} // namespace arp
