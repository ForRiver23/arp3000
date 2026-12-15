#include "arp/realtime/page.h"

#include "binding_model.h"

#include "arp/db/database.h"
#include "arp/realtime/live_data_source.h"
#include "arp/realtime/point_catalog_data.h"
#include "arp/realtime/point_check_model.h"
#include "arp/realtime/table_model.h"
#include "arp/ui/tool_bar.h"
#include "arp/ui/widgets.h"
#include "live_refresh.h"
#include "point_catalog.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QHideEvent>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSet>
#include <QSettings>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSortFilterProxyModel>
#include <QStatusBar>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace arp {
namespace realtime {

namespace {

const int kMargin = 4;
// 人工操作与调试遥控结果最多等这么久（毫秒）；超过了提示到操作记录里查。
const qint64 kResultWaitMs = 12000;

enum CheckMenuActionCode {
    kMenuManualSet = 1,
    kMenuManualClear = 2,
    kMenuBlock = 3,
    kMenuUnblock = 4,
    kMenuMarkDone = 101,
    kMenuUnmarkDone = 102,
    kMenuQuickClose = 111,
    kMenuQuickOpen = 112,
    kMenuQuickToggle = 113,
    kMenuCtrlExecClose = 201,
    kMenuCtrlExecTrip = 202,
    kMenuCtrlSelectClose = 203,
    kMenuCtrlSelectTrip = 204,
    kMenuCtrlCancel = 205,
    kMenuCtrlStop = 206,
    kMenuRegStepUp = 211,
    kMenuRegStepDown = 212,
    kMenuRegSetpoint = 213
};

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

QString debugOperLabel(bool isRegulate, qint64 controlType, qint64 operType, double settingValue)
{
    if (operType == 2) {
        return QObject::tr("急停");
    }
    if (isRegulate) {
        if (controlType == 7) {
            return operType == 1 ? QObject::tr("升档") : QObject::tr("降档");
        }
        return QObject::tr("设点 %1").arg(settingValue);
    }
    return operType == 1 ? QObject::tr("合闸") : QObject::tr("分闸");
}

QString formatDebugOutcomeText(const QString &actionLabel, const realtime::DebugControlOutcome &out)
{
    QString phase;
    if (out.controlStep == 1) {
        phase = QObject::tr("选择");
    } else if (out.controlStep == 3) {
        phase = QObject::tr("撤销");
    } else {
        phase = QObject::tr("执行");
    }
    if (out.resultCode == 0) {
        return QObject::tr("%1%2成功").arg(actionLabel, phase);
    }
    if (!out.reason.isEmpty()) {
        return QObject::tr("%1%2失败：%3").arg(actionLabel, phase, out.reason);
    }
    if (out.resultCode == 2) {
        return QObject::tr("%1%2超时").arg(actionLabel, phase);
    }
    if (out.resultCode == 3) {
        return QObject::tr("%1%2失败：未选择").arg(actionLabel, phase);
    }
    return QObject::tr("%1%2被拒绝").arg(actionLabel, phase);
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
            const int state =
                states_->value(sourceModel()->data(id, Qt::DisplayRole).toLongLong(), 0);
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
    // 监视页列宽按内容，最后一列不拉满，列少时表格右边留空（用户 2026-11-17）；列多时横向滚动。
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    view->horizontalHeader()->setTextElideMode(Qt::ElideNone);
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    view->horizontalHeader()->setMinimumHeight(view->fontMetrics().height() + 8);
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 6);
}

int lastVisibleColumnOf(QTableView *view)
{
    if (view == 0 || view->horizontalHeader() == 0) {
        return -1;
    }
    QHeaderView *header = view->horizontalHeader();
    for (int visual = header->count() - 1; visual >= 0; --visual) {
        const int logical = header->logicalIndex(visual);
        if (!view->isColumnHidden(logical)) {
            return logical;
        }
    }
    return -1;
}

// 监视表列宽自适应：对中间动态列（时标、实时值、品质、名称等）预留合理下限，防止未接实时数据前被压成窄缝；
// 同时保持最后一个可见列严格按当前内容与表头定宽（满足 lastColumnFitsContent 约定）。
void fitMonitorColumns(QTableView *view)
{
    if (view == 0 || view->model() == 0) {
        return;
    }
    view->resizeColumnsToContents();
    const QFontMetrics headerMetrics(view->horizontalHeader()->font());
    const QFontMetrics cellMetrics(view->font());
    const int lastVisible = lastVisibleColumnOf(view);
    const int timeFloor =
        cellMetrics.horizontalAdvance(QStringLiteral("2026-12-14 00:00:00")) + 24;
    const int statusFloor =
        cellMetrics.horizontalAdvance(QStringLiteral("无效, 人工置数")) + 22;
    const int valueFloor =
        cellMetrics.horizontalAdvance(QStringLiteral("00000.000 千瓦时")) + 20;
    const int nameFloor =
        cellMetrics.horizontalAdvance(QStringLiteral("示例厂站一号间隔断路器信号")) + 24;

    for (int column = 0; column < view->model()->columnCount(); ++column) {
        if (view->isColumnHidden(column)) {
            continue;
        }
        const QString headerText =
            view->model()->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
        const int headerFloor = headerMetrics.horizontalAdvance(headerText) + 28;
        int width = qMax(view->columnWidth(column), headerFloor);
        if (column != lastVisible) {
            const QString colName =
                view->model()->headerData(column, Qt::Horizontal, Qt::UserRole).toString();
            if (colName == QLatin1String("CURRENTTIMETAG") || colName == QLatin1String("STARTTIME")
                || colName == QLatin1String("ENDTIME")) {
                width = qMax(width, timeFloor);
            } else if (colName == QLatin1String("STATUS")
                       || colName == QLatin1String("BREAKLIMIT")) {
                width = qMax(width, statusFloor);
            } else if (colName == QLatin1String("REALVALUE")
                       || colName == QLatin1String("SETTINGVALUE")
                       || colName == QLatin1String("CUMULATEVALUE")) {
                width = qMax(width, valueFloor);
            } else if (colName == QLatin1String("YCSIGNALNAME")
                       || colName == QLatin1String("YXSIGNALNAME")
                       || colName == QLatin1String("YMSIGNALNAME")
                       || colName == QLatin1String("CTRLSIGNALNAME")
                       || colName == QLatin1String("SIGNALNAME")
                       || colName == QLatin1String("EVENTNAME")) {
                width = qMax(nameFloor, width + 12);
            }
        }
        view->setColumnWidth(column, width);
    }
}

// 调试对点表列宽自适应：各功能列按典型工程宽度保底，信号名称随当前装置/通道自适应，备注列自动铺满右侧余量。
void fitCheckTableColumns(QTableView *view)
{
    if (view == 0 || view->model() == 0) {
        return;
    }
    QHeaderView *header = view->horizontalHeader();
    const bool wasStretch = header->stretchLastSection();
    header->setStretchLastSection(false);
    view->resizeColumnsToContents();

    const QFontMetrics headerMetrics(header->font());
    const QFontMetrics cellMetrics(view->font());
    const int floors[PointCheckModel::ColumnCount] = {
        qMax(headerMetrics.horizontalAdvance(QObject::tr("类别")) + 28,
             cellMetrics.horizontalAdvance(QStringLiteral("遥测")) + 28),
        qMax(headerMetrics.horizontalAdvance(QObject::tr("转发点号")) + 28,
             cellMetrics.horizontalAdvance(QStringLiteral("24577/24578")) + 22),
        cellMetrics.horizontalAdvance(QString(16, QChar(0x6D4B))) + 28,
        cellMetrics.horizontalAdvance(QStringLiteral("合闸执行成功（位置：合）")) + 24,
        cellMetrics.horizontalAdvance(QStringLiteral("无效, 人工置数")) + 24,
        cellMetrics.horizontalAdvance(QStringLiteral("2026-12-14 00:00:00")) + 24,
        qMax(headerMetrics.horizontalAdvance(QObject::tr("已对")) + 36,
             cellMetrics.horizontalAdvance(QStringLiteral("未对")) + 44),
        cellMetrics.horizontalAdvance(QString(12, QChar(0x6D4B))) + 28
    };

    for (int col = 0; col < PointCheckModel::ColumnCount && col < view->model()->columnCount();
         ++col) {
        const QString title =
            view->model()->headerData(col, Qt::Horizontal, Qt::DisplayRole).toString();
        const int headerNeed = headerMetrics.horizontalAdvance(title) + 28;
        const int w = qMax(qMax(view->columnWidth(col) + 12, headerNeed), floors[col]);
        view->setColumnWidth(col, w);
    }
    header->setMinimumSectionSize(headerMetrics.horizontalAdvance(QObject::tr("已对")) + 24);
    header->setStretchLastSection(wasStretch);
}

QVBoxLayout *pageLayout(QWidget *page)
{
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    return layout;
}

} // namespace

Page::Page(QWidget *parent, QSettings *settings)
    : QWidget(parent),
      store_(new MemoryStore(this)),
      tabs_(new QTabWidget(this)),
      timer_(new QTimer(this)),
      bindingView_(0),
      bindingProxy_(0),
      pumpEnabled_(true),
      columnsFitted_(false),
      liveColumnsFitted_(false),
      fitTries_(0),
      settings_(settings),
      manualPort_(0),
      debugControlPort_(0),
      debugControlMark_(0),
      debugMarkInitialized_(false),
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
      scopeBox_(0),
      targetLabel_(0),
      deviceBox_(0),
      categoryBox_(0),
      doneFilterBox_(0),
      checkProgress_(0)
{
    if (settings_ == 0) {
        settings_ = new QSettings(QStringLiteral("arp3000"), QStringLiteral("realtime"), this);
    }
    pollTimer_->setInterval(200);
    connect(pollTimer_, &QTimer::timeout, this, [this]() {
        this->pollManualResults();
        this->pollDebugControlResults();
    });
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
        tab.model = new TableModel(store_, tab.kind, this);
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
        tab.view->setObjectName(
            QStringLiteral("table_%1").arg(QString::fromLatin1(tableSpecAt(index).tableName)));
        configureTable(tab.view);
        connect(store_, &MemoryStore::rowUpdated, tab.model, &TableModel::onRowUpdated);
        if (isMonitorTable(tab.kind)) {
            applyColumnVisibility(index);
            tab.view->horizontalHeader()->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tab.view->horizontalHeader(), &QHeaderView::customContextMenuRequested, this,
                    [this, index](const QPoint &pos) { this->showColumnMenu(index, pos); });
        }
        const int type = manualTypeOf(tab.kind);
        if (type != 0) {
            tab.model->setManualStates(&manual_[type]);
            proxy->setManualSource(&manual_[type],
                                   columnIndex(tab.kind, manualIdColumn(tab.kind)));
            tab.view->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tab.view, &QTableView::customContextMenuRequested, this,
                    [this, index](const QPoint &pos) { this->showRowMenu(index, pos); });
        } else if (tab.kind == TableKind::Control) {
            tab.view->setContextMenuPolicy(Qt::CustomContextMenu);
            connect(tab.view, &QTableView::customContextMenuRequested, this,
                    [this](const QPoint &pos) { this->showControlTabMenu(pos); });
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
        if (index == tab_.size()) {
            this->fitPointCheckColumns();
        }
        QTimer::singleShot(0, this, [this]() { this->tightenStrip(this->bindingView_, 5, 1); });
    });

    timer_->setInterval(1000);
    connect(timer_, &QTimer::timeout, this, &Page::tick);
    updateSource();
}

// 每秒一次：接了配置库或实时库时读断面和新的越限记录，否则推进样例队列；然后读人工状态。
void Page::tick()
{
    if (fromDb_ || fromCatalogData_ || live_ != 0) {
        refreshLive();
    } else {
        store_->pump();
    }
    refreshManual();
}

bool Page::loadCatalog(db::Database *db, QString *error)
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
    liveColumnsFitted_ = false;
    if (ok) {
        refreshLive();
    }
    fitAllTableColumns();
    updateSource();
    if (!ok && error != 0) {
        *error = reason;
    }
    return ok;
}

bool Page::loadCatalogData(const realtime::PointCatalogData &data,
                                   const QString &sourceLabel)
{
    auto setCell = [](TableKind kind, QVector<QVariant> *row, const char *col,
                      const QVariant &val) {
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
    catalog.commissioning.setpoints = data.setpoints;
    catalog.commissioning.dispatchChannels = data.dispatchChannels;
    catalog.commissioning.dispatchPoints = data.dispatchPoints;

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
        setCell(TableKind::Control, &row, "TRIPPOINTID", static_cast<qlonglong>(c.tripPointId));
        setCell(TableKind::Control, &row, "STOPPOINTID", static_cast<qlonglong>(c.stopPointId));
        setCell(TableKind::Control, &row, "CONTROLTYPE", static_cast<qlonglong>(c.controlType));
        setCell(TableKind::Control, &row, "YKALLOWSTOP", static_cast<qlonglong>(c.ykAllowStop));
        setCell(TableKind::Control, &row, "SETTINGVALUE", c.settingValue);
        setCell(TableKind::Control, &row, "CLOSEDESCRIPTION", c.closeDescription);
        setCell(TableKind::Control, &row, "TRIPDESCRIPTION", c.tripDescription);
        controls.append(row);
    }
    catalog.tables[static_cast<int>(TableKind::Analog)] = analogs;
    catalog.tables[static_cast<int>(TableKind::Digital)] = digitals;
    catalog.tables[static_cast<int>(TableKind::Power)] = powers;
    catalog.tables[static_cast<int>(TableKind::Control)] = controls;
    realtime::applyPointCatalog(catalog, store_);
    store_->replaceTable(TableKind::BreakLimit, TableRows());
    lastBreakLimitId_ = realtime::kNoBreakLimit;
    liveColumnsFitted_ = false;
    refreshLive();
    fitAllTableColumns();
    updateSource();
    return true;
}

void Page::setLiveSource(realtime::LiveDataSource *live)
{
    live_ = live;
    liveColumnsFitted_ = false;
    refreshLive();
}

void Page::refreshLive()
{
    if (live_ != 0) {
        realtime::refreshLiveValues(*live_, store_);
        if (!liveColumnsFitted_ && live_->connected() && isVisible()) {
            liveColumnsFitted_ = true;
            fitAllTableColumns();
        }
    }
    pollBreakLimits();
    updateSource();
}

// 越限记录按 LOCALID 增量读：有新记录时放到最前，超过保留条数的旧记录丢掉。读不出来时下次再读。
void Page::pollBreakLimits()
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

void Page::reload()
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
    fitAllTableColumns();
}

QString Page::sourceText() const
{
    return source_;
}

void Page::updateSource()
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

int Page::tabCount() const
{
    return tabs_->count();
}

int Page::tableTabCount() const
{
    return tab_.size();
}

bool Page::pointCheckVisible() const
{
    return pointCheckVisible_;
}

void Page::setPointCheckVisible(bool visible)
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
        fitPointCheckColumns();
    } else if (!visible && idx >= 0) {
        tabs_->removeTab(idx);
        checkPage_->hide();
    }
}

PointCheckModel *Page::pointCheck() const
{
    return check_;
}

/* 按当前的排序列和次序把这一页重排一次（代理不随值自动重排，见构造函数）；没按列排序时不动。 */
void Page::resortTab(int index)
{
    if (index == tab_.size() && checkProxy_ != 0) {
        if (checkProxy_->sortColumn() >= 0) {
            checkProxy_->sort(checkProxy_->sortColumn(), checkProxy_->sortOrder());
        }
        return;
    }
    if (index < 0 || index >= tab_.size()) {
        return;
    }
    QSortFilterProxyModel *proxy = tab_.at(index).proxy;
    if (proxy->sortColumn() >= 0) {
        proxy->sort(proxy->sortColumn(), proxy->sortOrder());
    }
}

void Page::setCurrentTab(int index)
{
    tabs_->setCurrentIndex(index);
}

int Page::currentTab() const
{
    return tabs_->currentIndex();
}

QString Page::tabTitle(int index) const
{
    return tabs_->tabText(index);
}

// 对点页不对应一张表，表名为空；列数、表头取对点模型的。
QString Page::tableName(int index) const
{
    if (index >= tab_.size()) {
        return QString();
    }
    return QString::fromLatin1(tableSpecAt(index).tableName);
}

int Page::columnCount(int index) const
{
    if (index >= tab_.size()) {
        return check_->columnCount();
    }
    return tab_.at(index).model->columnCount();
}

QString Page::columnName(int index, int column) const
{
    if (index >= tab_.size()) {
        return QString();
    }
    return tab_.at(index).model->headerData(column, Qt::Horizontal, Qt::UserRole).toString();
}

QString Page::columnHeader(int index, int column) const
{
    if (index >= tab_.size()) {
        return check_->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
    }
    return tab_.at(index).model->headerData(column, Qt::Horizontal, Qt::DisplayRole).toString();
}

// 监视页的列默认只显示一部分，其余列隐藏；用户在表头右键勾选的结果记在 QSettings 里。
bool Page::columnVisible(int index, int column) const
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

void Page::setColumnVisible(int index, int column, bool visible)
{
    const char *name = tableSpecAt(index).columns[column].name;
    const QString key =
        QStringLiteral("columns/%1/%2")
            .arg(QString::fromLatin1(tableSpecAt(index).tableName), QString::fromLatin1(name));
    settings_->setValue(key, visible);
    tab_.at(index).view->setColumnHidden(column, !visible);
    fitMonitorColumns(tab_.at(index).view);
}

void Page::applyColumnVisibility(int index)
{
    QTableView *view = tab_.at(index).view;
    for (int column = 0; column < view->model()->columnCount(); ++column) {
        view->setColumnHidden(column, !columnVisible(index, column));
    }
}

void Page::showColumnMenu(int index, const QPoint &pos)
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

void Page::setManualPort(realtime::ManualPort *port)
{
    manualPort_ = port;
    refreshManual();
}

void Page::setDebugControlPort(realtime::DebugControlPort *port)
{
    if (debugControlPort_ != port) {
        pendingControls_.clear();
        if (pending_.isEmpty() && pollTimer_ != nullptr) {
            pollTimer_->stop();
        }
    }
    debugControlPort_ = port;
    debugMarkInitialized_ = false;
    if (debugControlPort_ != nullptr) {
        debugControlMark_ = debugControlPort_->mark();
        debugMarkInitialized_ = true;
    }
}

bool Page::manualSetEnabled() const
{
    return manualSetEnabled_;
}

void Page::setManualSetEnabled(bool enabled)
{
    if (manualSetEnabled_ == enabled) {
        return;
    }
    manualSetEnabled_ = enabled;
    for (int index = 0; index < tab_.size(); ++index) {
        static_cast<ManualFilterProxy *>(tab_.at(index).proxy)->setIncludeSet(enabled);
        if (manualTypeOf(tab_.at(index).kind) != 0) {
            tab_.at(index).view->setSelectionMode(enabled ? QAbstractItemView::ExtendedSelection
                                                          : QAbstractItemView::SingleSelection);
        }
    }
    emit manualSetEnabledChanged(enabled);
}

void Page::setManualOnly(bool on)
{
    for (int index = 0; index < tab_.size(); ++index) {
        static_cast<ManualFilterProxy *>(tab_.at(index).proxy)->setManualOnly(on);
    }
}

// 每秒（与存数同一个定时器）读一次人工状态；有变化的页重画，筛选与对点品质随之更新。
void Page::refreshManual()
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

int Page::tabIndexOf(TableKind kind) const
{
    for (int index = 0; index < tab_.size(); ++index) {
        if (tab_.at(index).kind == kind) {
            return index;
        }
    }
    return -1;
}

QMenu *Page::makeRowMenu(int index, int row)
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
    // 正常运行态仅保留封锁/解除封锁；调试对点窗口开启 manualSetEnabled_ 后展示快捷置数与人工置数。
    if (manualSetEnabled_) {
        if (kind == TableKind::Digital) {
            QAction *quickClose = menu->addAction(tr("置合 (1)"));
            quickClose->setData(kMenuQuickClose);
            quickClose->setEnabled(can);
            quickClose->setObjectName(QStringLiteral("manual.quickClose"));

            QAction *quickOpen = menu->addAction(tr("置分 (0)"));
            quickOpen->setData(kMenuQuickOpen);
            quickOpen->setEnabled(can);
            quickOpen->setObjectName(QStringLiteral("manual.quickOpen"));

            QAction *quickToggle = menu->addAction(tr("翻转遥信（合↔分）"));
            quickToggle->setData(kMenuQuickToggle);
            quickToggle->setEnabled(can);
            quickToggle->setObjectName(QStringLiteral("manual.quickToggle"));
            menu->addSeparator();
        }
        const int setActions[] = {1, 2};
        const bool setEnabled[] = {can, can && state != 0};
        for (int i = 0; i < 2; ++i) {
            const QString title = setActions[i] == 1
                                      ? actionTitle(1) + QStringLiteral("…")
                                      : actionTitle(setActions[i]);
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

QMenu *Page::makeCheckRowMenu(int checkRow)
{
    QMenu *menu = new QMenu(this);
    if (check_ == 0 || checkRow < 0 || checkRow >= check_->rowCount()) {
        return menu;
    }

    QList<int> selRows = selectedCheckSourceRows();
    if (!selRows.contains(checkRow)) {
        selRows.clear();
        selRows.append(checkRow);
    }
    const int selCount = selRows.size();

    QAction *markDone =
        menu->addAction(selCount > 1 ? tr("标记选中项已对（%1 项）").arg(selCount)
                                     : tr("标记已对"));
    markDone->setData(kMenuMarkDone);
    markDone->setObjectName(QStringLiteral("check.markDone"));

    QAction *unmarkDone =
        menu->addAction(selCount > 1 ? tr("取消选中项已对（%1 项）").arg(selCount)
                                     : tr("取消已对"));
    unmarkDone->setData(kMenuUnmarkDone);
    unmarkDone->setObjectName(QStringLiteral("check.unmarkDone"));

    TableKind monKind = TableKind::Analog;
    int sourceRow = -1;
    if (check_->rowTarget(checkRow, &monKind, &sourceRow)) {
        const int tabIndex = tabIndexOf(monKind);
        if (tabIndex >= 0) {
            menu->addSeparator();
            QMenu *sub = makeRowMenu(tabIndex, sourceRow);
            const QList<QAction *> subActions = sub->actions();
            for (int i = 0; i < subActions.size(); ++i) {
                QAction *src = subActions.at(i);
                if (src->isSeparator()) {
                    menu->addSeparator();
                    continue;
                }
                QAction *cloned = menu->addAction(src->text());
                cloned->setData(src->data());
                cloned->setEnabled(src->isEnabled());
                cloned->setObjectName(src->objectName());
            }
            delete sub;
        }
        return menu;
    }

    PointCheckModel::ControlEntryInfo ctrl;
    if (check_->rowControlInfo(checkRow, &ctrl)) {
        menu->addSeparator();
        QString why;
        const bool can = manualSetEnabled_ && debugControlPort_ != 0
                         && debugControlPort_->canControl(&why);
        if (!manualSetEnabled_) {
            why = tr("正常运行态不支持调试发令");
        } else if (debugControlPort_ == 0) {
            why = tr("未接入实时库控制通道");
        }
        if (!can && !why.isEmpty()) {
            QAction *reason = menu->addAction(why);
            reason->setEnabled(false);
            reason->setObjectName(QStringLiteral("ctrl.reason"));
        }

        if (!ctrl.isRegulate) {
            const QString closeTitle =
                ctrl.closeDesc.isEmpty() ? tr("遥控试合（预置→执行）")
                                         : tr("遥控%1（预置→执行）").arg(ctrl.closeDesc);
            const QString tripTitle =
                ctrl.tripDesc.isEmpty() ? tr("遥控试分（预置→执行）")
                                        : tr("遥控%1（预置→执行）").arg(ctrl.tripDesc);

            QAction *execClose = menu->addAction(closeTitle);
            execClose->setData(kMenuCtrlExecClose);
            execClose->setEnabled(can);
            execClose->setObjectName(QStringLiteral("ctrl.execClose"));

            QAction *execTrip = menu->addAction(tripTitle);
            execTrip->setData(kMenuCtrlExecTrip);
            execTrip->setEnabled(can);
            execTrip->setObjectName(QStringLiteral("ctrl.execTrip"));

            menu->addSeparator();
            QAction *selClose = menu->addAction(tr("仅预置选择（合）"));
            selClose->setData(kMenuCtrlSelectClose);
            selClose->setEnabled(can);
            selClose->setObjectName(QStringLiteral("ctrl.selectClose"));

            QAction *selTrip = menu->addAction(tr("仅预置选择（分）"));
            selTrip->setData(kMenuCtrlSelectTrip);
            selTrip->setEnabled(can);
            selTrip->setObjectName(QStringLiteral("ctrl.selectTrip"));

            QAction *cancelAct = menu->addAction(tr("撤销选择"));
            cancelAct->setData(kMenuCtrlCancel);
            cancelAct->setEnabled(can);
            cancelAct->setObjectName(QStringLiteral("ctrl.cancel"));

            if (ctrl.allowStop) {
                menu->addSeparator();
                QAction *stopAct = menu->addAction(tr("遥控急停"));
                stopAct->setData(kMenuCtrlStop);
                stopAct->setEnabled(can);
                stopAct->setObjectName(QStringLiteral("ctrl.stop"));
            }
        } else if (ctrl.controlType == 7) {
            QAction *stepUp = menu->addAction(tr("遥调升档（预置→执行）"));
            stepUp->setData(kMenuRegStepUp);
            stepUp->setEnabled(can);
            stepUp->setObjectName(QStringLiteral("ctrl.stepUp"));

            QAction *stepDown = menu->addAction(tr("遥调降档（预置→执行）"));
            stepDown->setData(kMenuRegStepDown);
            stepDown->setEnabled(can);
            stepDown->setObjectName(QStringLiteral("ctrl.stepDown"));

            if (ctrl.allowStop) {
                menu->addSeparator();
                QAction *stopAct = menu->addAction(tr("遥调急停"));
                stopAct->setData(kMenuCtrlStop);
                stopAct->setEnabled(can);
                stopAct->setObjectName(QStringLiteral("ctrl.stop"));
            }
        } else {
            QAction *setAct = menu->addAction(tr("遥调设点下发…"));
            setAct->setData(kMenuRegSetpoint);
            setAct->setEnabled(can);
            setAct->setObjectName(QStringLiteral("ctrl.setpoint"));
        }
    }
    return menu;
}

void Page::showRowMenu(int index, const QPoint &pos)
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
    if (action == 0) {
        return;
    }
    if (action == kMenuQuickClose) {
        runManual(index, row, 1, 1.0);
        return;
    }
    if (action == kMenuQuickOpen) {
        runManual(index, row, 1, 0.0);
        return;
    }
    if (action == kMenuQuickToggle) {
        const qint64 cur = store_->cellByName(TableKind::Digital, row, "REALVALUE").toLongLong();
        runManual(index, row, 1, cur == 1 ? 0.0 : 1.0);
        return;
    }
    if (manualSetEnabled_ && (action == 2 || action == 3 || action == 4)
        && view->selectionModel() != 0) {
        const QModelIndexList selected = view->selectionModel()->selectedRows();
        if (selected.size() > 1) {
            QList<QPair<int, int> > targets;
            for (int i = 0; i < selected.size(); ++i) {
                targets.append(qMakePair(index, tab_.at(index).proxy->mapToSource(selected.at(i)).row()));
            }
            performBatchManual(targets, action);
            return;
        }
    }
    performManual(index, row, action);
}

void Page::showControlTabMenu(const QPoint &pos)
{
    if (!manualSetEnabled_) {
        return;
    }
    const int ctrlTabIdx = tabIndexOf(TableKind::Control);
    if (ctrlTabIdx < 0) {
        return;
    }
    QTableView *view = tab_.at(ctrlTabIdx).view;
    const QModelIndex at = view->indexAt(pos);
    if (!at.isValid()) {
        return;
    }
    const int sourceRow = tab_.at(ctrlTabIdx).proxy->mapToSource(at).row();
    const qint64 ctrlType =
        store_->cellByName(TableKind::Control, sourceRow, "CONTROLTYPE").toLongLong();
    const bool isReg = (ctrlType >= 4 && ctrlType <= 7);
    const bool allowStop =
        store_->cellByName(TableKind::Control, sourceRow, "YKALLOWSTOP").toLongLong() != 0
        || store_->cellByName(TableKind::Control, sourceRow, "STOPPOINTID").toLongLong() > 0;
    const QString name =
        store_->cellByName(TableKind::Control, sourceRow, "CTRLSIGNALNAME").toString();

    QMenu menu(this);
    QString why;
    const bool can = debugControlPort_ != 0 && debugControlPort_->canControl(&why);
    if (debugControlPort_ == 0) {
        why = tr("未接入实时库控制通道");
    }
    if (!can && !why.isEmpty()) {
        QAction *reason = menu.addAction(why);
        reason->setEnabled(false);
    }
    if (!isReg) {
        QAction *c = menu.addAction(tr("遥控试合（预置→执行）"));
        c->setData(kMenuCtrlExecClose);
        c->setEnabled(can);
        QAction *t = menu.addAction(tr("遥控试分（预置→执行）"));
        t->setData(kMenuCtrlExecTrip);
        t->setEnabled(can);
        if (allowStop) {
            QAction *s = menu.addAction(tr("遥控急停"));
            s->setData(kMenuCtrlStop);
            s->setEnabled(can);
        }
    } else if (ctrlType == 7) {
        QAction *u = menu.addAction(tr("遥调升档（预置→执行）"));
        u->setData(kMenuRegStepUp);
        u->setEnabled(can);
        QAction *d = menu.addAction(tr("遥调降档（预置→执行）"));
        d->setData(kMenuRegStepDown);
        d->setEnabled(can);
    } else {
        QAction *sp = menu.addAction(tr("遥调设点下发…"));
        sp->setData(kMenuRegSetpoint);
        sp->setEnabled(can);
    }

    QAction *picked = menu.exec(view->viewport()->mapToGlobal(pos));
    const int code = picked != 0 ? picked->data().toInt() : 0;
    if (code == kMenuCtrlExecClose || code == kMenuRegStepUp) {
        sendControlTableRowCommand(sourceRow, 1, 0.0, 0);
    } else if (code == kMenuCtrlExecTrip || code == kMenuRegStepDown) {
        sendControlTableRowCommand(sourceRow, 0, 0.0, 0);
    } else if (code == kMenuCtrlStop) {
        sendControlTableRowCommand(sourceRow, 2, 0.0, 0);
    } else if (code == kMenuRegSetpoint) {
        const double defVal =
            store_->cellByName(TableKind::Control, sourceRow, "SETTINGVALUE").toDouble();
        double minVal = -1.0e12;
        double maxVal = 1.0e12;
        int decimals = 3;
        if (ctrlType == 4) {
            minVal = -1.0;
            maxVal = 0.999969;
            decimals = 5;
        } else if (ctrlType == 5) {
            minVal = -32768.0;
            maxVal = 32767.0;
            decimals = 0;
        }
        bool ok = false;
        const double val = QInputDialog::getDouble(
            this, tr("遥调设点下发"), tr("%1 的目标设定值：").arg(name), defVal, minVal, maxVal,
            decimals, &ok);
        if (ok) {
            sendControlTableRowCommand(sourceRow, 1, ctrlType == 5 ? std::floor(val + 0.5) : val,
                                       0);
        }
    }
}

QList<int> Page::selectedCheckSourceRows() const
{
    QList<int> out;
    if (checkView_ == 0 || checkProxy_ == 0 || checkView_->selectionModel() == 0) {
        return out;
    }
    QSet<int> seen;
    const QModelIndexList indexes = checkView_->selectionModel()->selectedIndexes();
    for (int i = 0; i < indexes.size(); ++i) {
        const QModelIndex src = checkProxy_->mapToSource(indexes.at(i));
        if (src.isValid() && !seen.contains(src.row())) {
            seen.insert(src.row());
            out.append(src.row());
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

int Page::markSelectedPointsChecked(bool checked)
{
    if (check_ == 0) {
        return 0;
    }
    const QList<int> rows = selectedCheckSourceRows();
    if (rows.isEmpty()) {
        emit operationFinished(tr("请先在表格中选择需要标记的信号（支持 Ctrl / Shift 多选）"));
        return 0;
    }
    const int changed = check_->setRowsChecked(rows, checked);
    emit operationFinished(
        checked ? tr("已将选中的 %1 项标记为「已对」").arg(rows.size())
                : tr("已取消选中 %1 项的「已对」标记").arg(rows.size()));
    return changed;
}

void Page::showCheckRowMenu(const QPoint &pos)
{
    if (checkView_ == 0 || checkProxy_ == 0 || check_ == 0) {
        return;
    }
    const QModelIndex at = checkView_->indexAt(pos);
    if (!at.isValid()) {
        return;
    }
    const int checkRow = checkProxy_->mapToSource(at).row();
    QList<int> selRows = selectedCheckSourceRows();
    if (!selRows.contains(checkRow)) {
        selRows.clear();
        selRows.append(checkRow);
    }

    QMenu *menu = makeCheckRowMenu(checkRow);
    QAction *picked = menu->exec(checkView_->viewport()->mapToGlobal(pos));
    const int action = picked != 0 ? picked->data().toInt() : 0;
    delete menu;
    if (action == 0) {
        return;
    }

    if (action == kMenuMarkDone) {
        check_->setRowsChecked(selRows, true);
        emit operationFinished(tr("已标记 %1 项为「已对」").arg(selRows.size()));
        return;
    }
    if (action == kMenuUnmarkDone) {
        check_->setRowsChecked(selRows, false);
        emit operationFinished(tr("已取消 %1 项的「已对」标记").arg(selRows.size()));
        return;
    }

    TableKind monKind = TableKind::Analog;
    int sourceRow = -1;
    if (check_->rowTarget(checkRow, &monKind, &sourceRow)) {
        const int tabIndex = tabIndexOf(monKind);
        if (tabIndex < 0) {
            return;
        }
        if (action == kMenuQuickClose) {
            runManual(tabIndex, sourceRow, 1, 1.0);
            return;
        }
        if (action == kMenuQuickOpen) {
            runManual(tabIndex, sourceRow, 1, 0.0);
            return;
        }
        if (action == kMenuQuickToggle) {
            const qint64 cur =
                store_->cellByName(TableKind::Digital, sourceRow, "REALVALUE").toLongLong();
            runManual(tabIndex, sourceRow, 1, cur == 1 ? 0.0 : 1.0);
            return;
        }
        if ((action == 2 || action == 3 || action == 4) && selRows.size() > 1) {
            QList<QPair<int, int> > targets;
            for (int i = 0; i < selRows.size(); ++i) {
                TableKind k = TableKind::Analog;
                int sRow = -1;
                if (check_->rowTarget(selRows.at(i), &k, &sRow)) {
                    const int tIdx = tabIndexOf(k);
                    if (tIdx >= 0) {
                        targets.append(qMakePair(tIdx, sRow));
                    }
                }
            }
            if (targets.size() > 1) {
                performBatchManual(targets, action);
                return;
            }
        }
        performManual(tabIndex, sourceRow, action);
        return;
    }

    if (action == kMenuCtrlExecClose || action == kMenuRegStepUp) {
        runDebugControl(checkRow, 1, 0.0, 0);
    } else if (action == kMenuCtrlExecTrip || action == kMenuRegStepDown) {
        runDebugControl(checkRow, 0, 0.0, 0);
    } else if (action == kMenuCtrlSelectClose) {
        runDebugControl(checkRow, 1, 0.0, 1);
    } else if (action == kMenuCtrlSelectTrip) {
        runDebugControl(checkRow, 0, 0.0, 1);
    } else if (action == kMenuCtrlCancel) {
        runDebugControl(checkRow, 1, 0.0, 3);
    } else if (action == kMenuCtrlStop) {
        runDebugControl(checkRow, 2, 0.0, 0);
    } else if (action == kMenuRegSetpoint) {
        promptSetpointAndSend(checkRow);
    }
}

void Page::promptSetpointAndSend(int checkRow)
{
    PointCheckModel::ControlEntryInfo ctrl;
    if (check_ == 0 || !check_->rowControlInfo(checkRow, &ctrl)) {
        return;
    }
    double minVal = -1.0e12;
    double maxVal = 1.0e12;
    int decimals = 3;
    if (ctrl.controlType == 4) {
        minVal = -1.0;
        maxVal = 0.999969;
        decimals = 5;
    } else if (ctrl.controlType == 5) {
        minVal = -32768.0;
        maxVal = 32767.0;
        decimals = 0;
    }
    bool ok = false;
    const double raw = QInputDialog::getDouble(
        this, tr("遥调设点下发"), tr("%1 的目标设定值：").arg(ctrl.signalName), ctrl.defaultValue,
        minVal, maxVal, decimals, &ok);
    if (!ok) {
        return;
    }
    const double val = ctrl.controlType == 5 ? std::floor(raw + 0.5) : raw;
    runDebugControl(checkRow, 1, val, 0);
}

bool Page::runDebugControl(int checkRow, qint64 operType, double settingValue, int stepMode)
{
    PointCheckModel::ControlEntryInfo ctrl;
    if (check_ == 0 || !check_->rowControlInfo(checkRow, &ctrl)) {
        return false;
    }
    return dispatchDebugControlRequest(ctrl.targetKind, ctrl.signalId, ctrl.controlType,
                                       ctrl.signalName, operType, settingValue, stepMode);
}

bool Page::sendControlTableRowCommand(int controlSourceRow, qint64 operType,
                                              double settingValue, int stepMode)
{
    if (controlSourceRow < 0 || controlSourceRow >= store_->rowCount(TableKind::Control)) {
        return false;
    }
    const qint64 signalId =
        store_->cellByName(TableKind::Control, controlSourceRow, "CTRLSIGNALID").toLongLong();
    const qint64 controlType =
        store_->cellByName(TableKind::Control, controlSourceRow, "CONTROLTYPE").toLongLong();
    const QString signalName =
        store_->cellByName(TableKind::Control, controlSourceRow, "CTRLSIGNALNAME").toString();
    return dispatchDebugControlRequest(0, signalId, controlType, signalName, operType,
                                       settingValue, stepMode);
}

bool Page::dispatchDebugControlRequest(int targetKind, qint64 signalId, qint64 controlType,
                                               const QString &signalName, qint64 operType,
                                               double settingValue, int stepMode)
{
    if (!manualSetEnabled_) {
        emit operationFinished(
            tr("%1：正常运行态不支持调试遥控/遥调，请在「调试工具 → 调试对点」中操作")
                .arg(signalName));
        return false;
    }
    if (debugControlPort_ == 0) {
        emit operationFinished(tr("%1：未接入实时库控制通道").arg(signalName));
        return false;
    }
    QString why;
    if (!debugControlPort_->canControl(&why)) {
        emit operationFinished(tr("%1：%2").arg(signalName, why));
        return false;
    }
    if (!debugMarkInitialized_) {
        debugControlMark_ = debugControlPort_->mark();
        debugMarkInitialized_ = true;
    }

    const bool isRegulate = (targetKind == 1) || (controlType >= 4 && controlType <= 7);
    const QString actionLabel =
        debugOperLabel(isRegulate, controlType, operType, settingValue);

    realtime::DebugControlRequest req;
    req.targetKind = targetKind;
    req.signalId = signalId;
    req.controlType = targetKind == 1 ? 6 : controlType;
    req.operType = operType;
    req.settingValue = settingValue;
    // stepMode: 0 预置并自动执行，1 仅预置选择，2 仅执行，3 撤销选择
    req.controlStep = (stepMode == 0) ? 1 : stepMode;

    qint64 requestId = 0;
    QString error;
    if (!debugControlPort_->send(req, &requestId, &error)) {
        const QString failMsg = tr("%1下发失败：%2").arg(actionLabel, error);
        if (check_ != 0) {
            check_->setControlFeedback(targetKind, signalId, failMsg);
        }
        emit operationFinished(tr("%1：%2").arg(signalName, failMsg));
        return false;
    }

    PendingDebugControl pending;
    pending.requestId = requestId;
    pending.targetKind = targetKind;
    pending.signalId = signalId;
    pending.controlType = req.controlType;
    pending.operType = operType;
    pending.settingValue = settingValue;
    pending.controlStep = req.controlStep;
    pending.autoExecute = (stepMode == 0);
    pending.name = signalName;
    pending.actionLabel = actionLabel;
    pending.started = QDateTime::currentMSecsSinceEpoch();
    pendingControls_.append(pending);

    if (check_ != 0) {
        const QString progressText =
            req.controlStep == 1 ? tr("正在%1选择…").arg(actionLabel)
                                 : (req.controlStep == 3 ? tr("正在撤销…")
                                                         : tr("正在%1执行…").arg(actionLabel));
        check_->setControlFeedback(targetKind, signalId, progressText);
    }
    pollTimer_->start();
    return true;
}

// 置数要输入值：遥测、遥脉输入数值，遥信选合、分、不定；取消、封锁、解除封锁先确认。
void Page::performManual(int index, int row, int action)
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

void Page::performBatchManual(const QList<QPair<int, int> > &targets, int action)
{
    if (targets.isEmpty()) {
        return;
    }
    if (!manualSetEnabled_ && (action == 1 || action == 2)) {
        return;
    }
    const QString question =
        tr("确认对选中的 %1 个信号批量执行「%2」？").arg(targets.size()).arg(actionTitle(action));
    if (QMessageBox::question(this, actionTitle(action), question,
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
        != QMessageBox::Yes) {
        return;
    }
    for (int i = 0; i < targets.size(); ++i) {
        runManual(targets.at(i).first, targets.at(i).second, action, 0.0);
    }
}

void Page::runManual(int index, int row, int action, double value)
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

void Page::pollManualResults()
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
    if (pending_.isEmpty() && pendingControls_.isEmpty()) {
        pollTimer_->stop();
    }
}

void Page::pollDebugControlResults()
{
    if (debugControlPort_ == 0 || pendingControls_.isEmpty()) {
        if (pending_.isEmpty() && pendingControls_.isEmpty()) {
            pollTimer_->stop();
        }
        return;
    }
    QSet<qint64> lostIds;
    bool lostZeroId = false;
    for (int pass = 0; pass < 2 && !pendingControls_.isEmpty(); ++pass) {
        QSet<qint64> prePollIds;
        bool hadPrePollZeroId = false;
        for (int i = 0; i < pendingControls_.size(); ++i) {
            if (pendingControls_.at(i).requestId > 0) {
                prePollIds.insert(pendingControls_.at(i).requestId);
            } else {
                hadPrePollZeroId = true;
            }
        }
        bool passLost = false;
        const QList<realtime::DebugControlOutcome> outcomes =
            debugControlPort_->resultsSince(&debugControlMark_, &passLost);
        if (passLost) {
            lostIds.unite(prePollIds);
            lostZeroId = lostZeroId || hadPrePollZeroId;
        }
        if (outcomes.isEmpty()) {
            break;
        }
        bool chainedExecute = false;
        for (int o = 0; o < outcomes.size(); ++o) {
            const realtime::DebugControlOutcome &out = outcomes.at(o);
            int matchedIdx = -1;
            for (int i = 0; i < pendingControls_.size(); ++i) {
                const PendingDebugControl &p = pendingControls_.at(i);
                if ((out.requestId > 0 && p.requestId == out.requestId)
                    || (out.requestId == 0 && p.targetKind == out.targetKind
                        && p.signalId == out.signalId)) {
                    matchedIdx = i;
                    break;
                }
            }
            if (matchedIdx < 0) {
                continue;
            }
            PendingDebugControl matched = pendingControls_.takeAt(matchedIdx);
            lostIds.remove(matched.requestId);
            const QString statusText = formatDebugOutcomeText(matched.actionLabel, out);
            if (out.resultCode == 0 && out.controlStep == 1 && matched.autoExecute) {
                const auto sendBestEffortCancel = [this, &matched]() {
                    realtime::DebugControlRequest cancelReq;
                    cancelReq.targetKind = matched.targetKind;
                    cancelReq.signalId = matched.signalId;
                    cancelReq.controlType = matched.controlType;
                    cancelReq.operType = matched.operType;
                    cancelReq.settingValue = matched.settingValue;
                    cancelReq.controlStep = 3;
                    qint64 cancelId = 0;
                    QString cancelErr;
                    debugControlPort_->send(cancelReq, &cancelId, &cancelErr);
                };
                if (!manualSetEnabled_) {
                    sendBestEffortCancel();
                    const QString disabledText =
                        tr("%1选择通过，但调试人工操作已关闭，已撤销预置").arg(matched.actionLabel);
                    if (check_ != nullptr) {
                        check_->setControlFeedback(matched.targetKind, matched.signalId,
                                                   disabledText);
                    }
                    emit operationFinished(tr("%1：%2").arg(matched.name, disabledText));
                    continue;
                }
                // 预置选择通过后自动衔接发送执行阶段
                realtime::DebugControlRequest execReq;
                execReq.targetKind = matched.targetKind;
                execReq.signalId = matched.signalId;
                execReq.controlType = matched.controlType;
                execReq.operType = matched.operType;
                execReq.settingValue = matched.settingValue;
                execReq.controlStep = 2;
                qint64 execId = 0;
                QString execErr;
                if (debugControlPort_->send(execReq, &execId, &execErr)) {
                    matched.requestId = execId;
                    matched.controlStep = 2;
                    matched.autoExecute = false;
                    matched.started = QDateTime::currentMSecsSinceEpoch();
                    pendingControls_.append(matched);
                    chainedExecute = true;
                    if (check_ != nullptr) {
                        check_->setControlFeedback(
                            matched.targetKind, matched.signalId,
                            tr("%1选择通过，正在执行…").arg(matched.actionLabel));
                    }
                    continue;
                }
                sendBestEffortCancel();
                const QString sendFail =
                    tr("%1执行下发失败：%2").arg(matched.actionLabel, execErr);
                if (check_ != nullptr) {
                    check_->setControlFeedback(matched.targetKind, matched.signalId, sendFail);
                }
                emit operationFinished(tr("%1：%2").arg(matched.name, sendFail));
                continue;
            }

            if (check_ != nullptr) {
                check_->setControlFeedback(matched.targetKind, matched.signalId, statusText);
            }
            emit operationFinished(tr("%1：%2").arg(matched.name, statusText));
            refreshLive();
        }
        if (!chainedExecute) {
            break;
        }
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = pendingControls_.size() - 1; i >= 0; --i) {
        const PendingDebugControl &p = pendingControls_.at(i);
        const bool itemLost =
            (p.requestId > 0 ? lostIds.contains(p.requestId) : lostZeroId);
        if (itemLost || (now - p.started > kResultWaitMs)) {
            const QString timeoutText = tr("%1等待返校结果超时").arg(p.actionLabel);
            if (check_ != nullptr) {
                check_->setControlFeedback(p.targetKind, p.signalId, timeoutText);
            }
            emit operationFinished(tr("%1：%2").arg(p.name, timeoutText));
            pendingControls_.removeAt(i);
        }
    }
    if (pending_.isEmpty() && pendingControls_.isEmpty()) {
        pollTimer_->stop();
    }
}

void Page::setFilter(int index, const QString &text)
{
    if (index >= tab_.size()) {
        checkProxy_->setFilterFixedString(text);
        resortTab(index);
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

int Page::visibleRowCount(int index) const
{
    if (index >= tab_.size()) {
        return checkProxy_->rowCount();
    }
    return tab_.at(index).proxy->rowCount();
}

int Page::sourceRowCount(int index) const
{
    if (index >= tab_.size()) {
        return check_->rowCount();
    }
    return tab_.at(index).model->rowCount();
}

void Page::setPumpEnabled(bool enabled)
{
    pumpEnabled_ = enabled;
    if (!enabled) {
        timer_->stop();
    } else if (isVisible()) {
        timer_->start();
    }
}

MemoryStore *Page::store() const
{
    return store_;
}

QTableView *Page::tableView(int index) const
{
    if (index >= tab_.size()) {
        return checkView_;
    }
    return tab_.at(index).view;
}

void Page::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (pumpEnabled_ && !timer_->isActive()) {
        timer_->start();
    }
    QTimer::singleShot(0, this, [this]() { this->fitAfterShow(); });
}

void Page::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // 窗口隐藏后停止 1 秒整表轮询，避免在后台空耗 CPU 与 RTDB 带宽。
    timer_->stop();
}

bool Page::eventFilter(QObject *watched, QEvent *event)
{
    if (checkView_ != 0 && watched == checkView_->viewport()) {
        if (event->type() == QEvent::MouseButtonDblClick) {
            QMouseEvent *me = static_cast<QMouseEvent *>(event);
            const QModelIndex idx = checkView_->indexAt(me->pos());
            if (idx.isValid() && idx.column() == PointCheckModel::ColumnDone) {
                return true;
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            QMouseEvent *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton && checkProxy_ != 0 && check_ != 0) {
                const QModelIndex proxyIndex = checkView_->indexAt(me->pos());
                if (proxyIndex.isValid() && proxyIndex.column() == PointCheckModel::ColumnDone) {
                    const QModelIndex src = checkProxy_->mapToSource(proxyIndex);
                    if (src.isValid()) {
                        const QList<int> selRows = selectedCheckSourceRows();
                        const bool targetState = !check_->isRowChecked(src.row());
                        if (selRows.size() > 1 && selRows.contains(src.row())) {
                            check_->setRowsChecked(selRows, targetState);
                        } else {
                            QList<int> single;
                            single.append(src.row());
                            check_->setRowsChecked(single, targetState);
                        }
                        return true;
                    }
                }
            }
        }
    }
    if (watched == checkView_ && event->type() == QEvent::KeyPress) {
        QKeyEvent *ke = static_cast<QKeyEvent *>(event);
        if (ke->key() == Qt::Key_Space && check_ != 0) {
            const QList<int> rows = selectedCheckSourceRows();
            if (!rows.isEmpty()) {
                bool allDone = true;
                for (int i = 0; i < rows.size(); ++i) {
                    if (!check_->isRowChecked(rows.at(i))) {
                        allDone = false;
                        break;
                    }
                }
                check_->setRowsChecked(rows, !allDone);
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void Page::fitAllTableColumns()
{
    for (int i = 0; i < tab_.size(); ++i) {
        applyRowHeight(tab_.at(i).view);
        fitMonitorColumns(tab_.at(i).view);
    }
    if (bindingView_ != 0) {
        applyRowHeight(bindingView_);
        fitMonitorColumns(bindingView_);
        tightenStrip(bindingView_, 5, 1);
    }
    fitPointCheckColumns();
}

void Page::fitPointCheckColumns()
{
    if (checkView_ == 0) {
        return;
    }
    applyRowHeight(checkView_);
    fitCheckTableColumns(checkView_);
}

void Page::fitAfterShow()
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
    fitAllTableColumns();
}

void Page::applyRowHeight(QTableView *view)
{
    if (view == 0) {
        return;
    }
    const int rowHeight = view->fontMetrics().height() + 6;
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(rowHeight);
}

void Page::tightenStrip(QTableView *view, int maxRows, int minRows)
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

QWidget *Page::makePlainTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    pageLayout(page)->addWidget(tab_.at(index).view);
    return page;
}

QWidget *Page::makeCalculationTab(int index)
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

// 对点页：上方工具栏支持按装置/按调度转发通道切换、按四遥类别与已对状态筛选、批量标记/取消已对与导出 CSV；
// 表格支持 Ctrl/Shift 多选、空格键与整格点击勾选「已对」、右键快捷置数翻转及遥控/遥调试发令。
QWidget *Page::makeCheckTab()
{
    QList<TableModel *> tables;
    tables << tab_.at(0).model << tab_.at(1).model << tab_.at(2).model;
    check_ = new PointCheckModel(store_, tables, settings_, this);
    check_->setSettingsGroup(QStringLiteral("pointCheckSample"));
    checkProxy_ = new QSortFilterProxyModel(this);
    checkProxy_->setSourceModel(check_);
    checkProxy_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    checkProxy_->setFilterKeyColumn(-1);
    checkProxy_->setSortRole(Qt::UserRole);
    checkProxy_->setDynamicSortFilter(false);

    QWidget *page = new QWidget(tabs_);
    QVBoxLayout *layout = pageLayout(page);
    QHBoxLayout *bar = new QHBoxLayout;
    bar->setContentsMargins(0, 0, 0, 0);
    bar->setSpacing(kMargin * 2);

    bar->addWidget(new QLabel(tr("视角"), page));
    scopeBox_ = new QComboBox(page);
    scopeBox_->setObjectName(QStringLiteral("checkScope"));
    scopeBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    scopeBox_->addItem(tr("按装置"), static_cast<int>(PointCheckModel::ScopeDevice));
    scopeBox_->addItem(tr("按调度转发"), static_cast<int>(PointCheckModel::ScopeDispatch));
    scopeBox_->addItem(tr("全站汇总"), static_cast<int>(PointCheckModel::ScopeAllDevices));
    bar->addWidget(scopeBox_);

    targetLabel_ = new QLabel(tr("装置"), page);
    targetLabel_->setObjectName(QStringLiteral("checkTargetLabel"));
    bar->addWidget(targetLabel_);
    deviceBox_ = new QComboBox(page);
    deviceBox_->setObjectName(QStringLiteral("checkDevice"));
    deviceBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    bar->addWidget(deviceBox_);

    bar->addWidget(new QLabel(tr("类别"), page));
    categoryBox_ = new QComboBox(page);
    categoryBox_->setObjectName(QStringLiteral("checkCategory"));
    categoryBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    categoryBox_->addItem(tr("全部四遥"), static_cast<int>(PointCheckModel::CategoryAll));
    categoryBox_->addItem(tr("遥测"), static_cast<int>(PointCheckModel::CategoryAnalog));
    categoryBox_->addItem(tr("遥信"), static_cast<int>(PointCheckModel::CategoryDigital));
    categoryBox_->addItem(tr("遥脉"), static_cast<int>(PointCheckModel::CategoryPower));
    categoryBox_->addItem(tr("遥控"), static_cast<int>(PointCheckModel::CategoryControl));
    categoryBox_->addItem(tr("遥调"), static_cast<int>(PointCheckModel::CategoryRegulate));
    bar->addWidget(categoryBox_);

    bar->addWidget(new QLabel(tr("状态"), page));
    doneFilterBox_ = new QComboBox(page);
    doneFilterBox_->setObjectName(QStringLiteral("checkDoneFilter"));
    doneFilterBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    doneFilterBox_->addItem(tr("全部"), static_cast<int>(PointCheckModel::DoneAll));
    doneFilterBox_->addItem(tr("未对"), static_cast<int>(PointCheckModel::DoneUnchecked));
    doneFilterBox_->addItem(tr("已对"), static_cast<int>(PointCheckModel::DoneChecked));
    bar->addWidget(doneFilterBox_);

    checkProgress_ = new QLabel(page);
    checkProgress_->setObjectName(QStringLiteral("checkProgress"));
    bar->addWidget(checkProgress_);
    bar->addStretch(1);

    ui::CommandButton *markDoneBtn =
        new ui::CommandButton(tr("标记已对"), ui::CommandRole::Secondary, page);
    markDoneBtn->setObjectName(QStringLiteral("checkMarkDone"));
    bar->addWidget(markDoneBtn);

    ui::CommandButton *unmarkDoneBtn =
        new ui::CommandButton(tr("取消已对"), ui::CommandRole::Secondary, page);
    unmarkDoneBtn->setObjectName(QStringLiteral("checkUnmarkDone"));
    bar->addWidget(unmarkDoneBtn);

    ui::CommandButton *exportButton =
        new ui::CommandButton(tr("导出…"), ui::CommandRole::Secondary, page);
    exportButton->setObjectName(QStringLiteral("checkExport"));
    bar->addWidget(exportButton);
    layout->addLayout(bar);

    checkView_ = new QTableView(page);
    checkView_->setObjectName(QStringLiteral("table_pointCheck"));
    checkView_->setModel(checkProxy_);
    configureTable(checkView_);
    checkView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    checkView_->horizontalHeader()->setStretchLastSection(true);
    checkView_->setEditTriggers(QAbstractItemView::DoubleClicked
                                | QAbstractItemView::EditKeyPressed);
    checkView_->setContextMenuPolicy(Qt::CustomContextMenu);
    checkView_->installEventFilter(this);
    checkView_->viewport()->installEventFilter(this);
    connect(checkView_, &QTableView::customContextMenuRequested, this,
            [this](const QPoint &pos) { this->showCheckRowMenu(pos); });
    layout->addWidget(checkView_, 1);

    connect(scopeBox_, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int at) {
                if (at >= 0) {
                    check_->setScopeMode(
                        static_cast<PointCheckModel::ScopeMode>(scopeBox_->itemData(at).toInt()));
                    fillDevices();
                    fitPointCheckColumns();
                }
            });
    connect(deviceBox_, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int at) {
                if (at < 0) {
                    return;
                }
                const qint64 id = deviceBox_->itemData(at).toLongLong();
                if (check_->scopeMode() == PointCheckModel::ScopeDispatch) {
                    check_->setDispatchChannel(id);
                } else if (check_->scopeMode() == PointCheckModel::ScopeDevice) {
                    check_->setDevice(id);
                }
                fitPointCheckColumns();
            });
    connect(categoryBox_, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int at) {
                if (at >= 0) {
                    check_->setCategoryFilter(static_cast<PointCheckModel::CategoryFilter>(
                        categoryBox_->itemData(at).toInt()));
                    fitPointCheckColumns();
                }
            });
    connect(doneFilterBox_, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
            this, [this](int at) {
                if (at >= 0) {
                    check_->setDoneFilter(static_cast<PointCheckModel::DoneFilter>(
                        doneFilterBox_->itemData(at).toInt()));
                }
            });
    connect(markDoneBtn, &QPushButton::clicked, this,
            [this]() { this->markSelectedPointsChecked(true); });
    connect(unmarkDoneBtn, &QPushButton::clicked, this,
            [this]() { this->markSelectedPointsChecked(false); });
    connect(check_, &PointCheckModel::devicesChanged, this, &Page::fillDevices);
    connect(check_, &PointCheckModel::progressChanged, this, &Page::showCheckProgress);
    connect(exportButton, &QPushButton::clicked, this, &Page::exportPointCheck);
    fillDevices();
    showCheckProgress();
    return page;
}

// 装置/通道下拉框随视角与点表同步。
void Page::fillDevices()
{
    const QSignalBlocker block(deviceBox_);
    deviceBox_->clear();
    if (check_->scopeMode() == PointCheckModel::ScopeDispatch) {
        if (targetLabel_ != 0) {
            targetLabel_->setText(tr("通道"));
        }
        deviceBox_->setEnabled(true);
        const QList<qint64> channels = check_->dispatchChannels();
        for (int i = 0; i < channels.size(); ++i) {
            deviceBox_->addItem(check_->dispatchChannelTitle(channels.at(i)), channels.at(i));
        }
        deviceBox_->setCurrentIndex(deviceBox_->findData(check_->dispatchChannel()));
    } else if (check_->scopeMode() == PointCheckModel::ScopeAllDevices) {
        if (targetLabel_ != 0) {
            targetLabel_->setText(tr("范围"));
        }
        deviceBox_->addItem(tr("全部装置"), static_cast<qlonglong>(-1));
        deviceBox_->setCurrentIndex(0);
        deviceBox_->setEnabled(false);
    } else {
        if (targetLabel_ != 0) {
            targetLabel_->setText(tr("装置"));
        }
        deviceBox_->setEnabled(true);
        const QList<qint64> units = check_->devices();
        for (int i = 0; i < units.size(); ++i) {
            deviceBox_->addItem(check_->deviceTitle(units.at(i)), units.at(i));
        }
        deviceBox_->setCurrentIndex(deviceBox_->findData(check_->device()));
    }
    deviceBox_->updateGeometry();
}

void Page::showCheckProgress()
{
    checkProgress_->setText(
        tr("已对 %1 / %2").arg(check_->checkedCount()).arg(check_->rowCount()));
}

// 导出当前视图的对点表。上次导出的目录记在本机设置里。
void Page::exportPointCheck()
{
    if (check_->rowCount() == 0) {
        ui::Notice::information(this, tr("导出对点表"), tr("当前视图没有可导出的信号"));
        return;
    }
    const QString key = QStringLiteral("pointCheck/exportDir");
    QString scopeTitle;
    if (check_->scopeMode() == PointCheckModel::ScopeDispatch) {
        scopeTitle = check_->dispatchChannelTitle(check_->dispatchChannel());
    } else if (check_->scopeMode() == PointCheckModel::ScopeAllDevices) {
        scopeTitle = tr("全站四遥");
    } else {
        scopeTitle = check_->deviceTitle(check_->device());
    }
    QString safeScope = scopeTitle;
    const QString forbidden = QStringLiteral("/\\:*?\"<>|");
    for (int i = 0; i < safeScope.size(); ++i) {
        if (forbidden.contains(safeScope.at(i)) || safeScope.at(i).unicode() < 32) {
            safeScope[i] = QLatin1Char('_');
        }
    }
    const QString name = tr("%1-对点-%2.csv")
                             .arg(safeScope.trimmed().isEmpty() ? tr("对点表") : safeScope.trimmed(),
                                  QDate::currentDate().toString(QStringLiteral("yyyyMMdd")));
    const QString dir = settings_->value(key, QDir::homePath()).toString();
    const QString path = QFileDialog::getSaveFileName(
        this, tr("导出对点表"), QDir(dir).filePath(name), tr("逗号分隔文件 (*.csv)"));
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

Window::Window(QWidget *parent, QSettings *settings)
    : QMainWindow(parent), page_(new Page(this, settings))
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
    connect(reload, &QAction::triggered, page_, &Page::reload);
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
    connect(page_, &Page::manualSetEnabledChanged, this, syncManualOnlyLabel);
    connect(manualOnly, &QAction::toggled, this, [this](bool on) { page_->setManualOnly(on); });

    // 状态栏：左边是实时库来源，右边是日期、时间和星期。
    QLabel *source = new QLabel(page_->sourceText(), this);
    source->setObjectName(QStringLiteral("realtimeSource"));
    connect(page_, &Page::sourceChanged, source, &QLabel::setText);
    QLabel *clock = new QLabel(this);
    clock->setObjectName(QStringLiteral("realtimeClock"));
    statusBar()->addWidget(source, 1);
    statusBar()->addPermanentWidget(clock);
    const auto showTime = [clock]() {
        clock->setText(
            QLocale(QLocale::Chinese, QLocale::China)
                .toString(QDateTime::currentDateTime(),
                          QStringLiteral("yyyy-MM-dd HH:mm:ss dddd")));
    };
    QTimer *tick = new QTimer(this);
    tick->setInterval(1000);
    connect(tick, &QTimer::timeout, clock, showTime);
    tick->start();
    showTime();

    // 人工操作与调试遥控结果留在状态栏十秒。
    connect(page_, &Page::operationFinished, this,
            [this](const QString &text) { statusBar()->showMessage(text, 10000); });

    setWindowTitle(tr("实时数据"));
    setObjectName(QStringLiteral("realtimeWindow"));
    resize(1280, 800);
}

Page *Window::page() const
{
    return page_;
}

} // namespace realtime
} // namespace arp
