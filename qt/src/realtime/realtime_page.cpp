#include "realtime_page.h"

#include "binding_model.h"

#include "arp/ui/tool_bar.h"
#include "realtime_table_model.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QDateTime>
#include <QLocale>
#include <QStatusBar>
#include <QToolBar>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSettings>
#include <QScrollArea>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace arp {

namespace {

const int kMargin = 4;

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
    // 最后一个可见列拉满表格宽度，列少时右边不留空白；列多时仍可横向滚动。
    view->horizontalHeader()->setStretchLastSection(true);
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
        const int width = metrics.boundingRect(text).width() + 28;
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
      settings_(settings)
{
    if (settings_ == 0) {
        settings_ = new QSettings(QStringLiteral("arp3000"), QStringLiteral("realtime"), this);
    }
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
        tab.proxy = new QSortFilterProxyModel(this);
        tab.proxy->setSourceModel(tab.model);
        tab.proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
        tab.proxy->setFilterKeyColumn(-1);
        tab.proxy->setSortRole(Qt::UserRole);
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
    }

    tabs_->addTab(makePlainTab(0), tr(tableSpecAt(0).tabTitle));
    tabs_->addTab(makePlainTab(1), tr(tableSpecAt(1).tabTitle));
    tabs_->addTab(makePlainTab(2), tr(tableSpecAt(2).tabTitle));
    tabs_->addTab(makePlainTab(3), tr(tableSpecAt(3).tabTitle));
    tabs_->addTab(makeCalculationTab(4), tr(tableSpecAt(4).tabTitle));
    tabs_->addTab(makePlainTab(5), tr(tableSpecAt(5).tabTitle));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    layout->addWidget(tabs_, 1);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
        QTimer::singleShot(0, this, [this]() { this->tightenStrip(this->bindingView_, 5, 1); });
    });

    timer_->setInterval(1000);
    connect(timer_, &QTimer::timeout, store_, &MemoryStore::pump);
}

int RealtimePage::tabCount() const
{
    return tabs_->count();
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

QString RealtimePage::tableName(int index) const
{
    return QString::fromLatin1(tableSpecAt(index).tableName);
}

int RealtimePage::columnCount(int index) const
{
    return tab_.at(index).model->columnCount();
}

QString RealtimePage::columnName(int index, int column) const
{
    return tab_.at(index).model->headerData(column, Qt::Horizontal, Qt::UserRole).toString();
}

QString RealtimePage::columnHeader(int index, int column) const
{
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

void RealtimePage::setFilter(int index, const QString &text)
{
    tab_.at(index).proxy->setFilterFixedString(text);
    // 计算量页下方的信号绑定随同一个筛选词过滤。
    if (tab_.at(index).kind == TableKind::Calculation && bindingProxy_ != 0) {
        bindingProxy_->setFilterFixedString(text);
        tightenStrip(bindingView_, 5, 1);
    }
}

int RealtimePage::visibleRowCount(int index) const
{
    return tab_.at(index).proxy->rowCount();
}

int RealtimePage::sourceRowCount(int index) const
{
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
    connect(reload, &QAction::triggered, page_->store(), &MemoryStore::pump);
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
    // 筛选词作用于全部页签：换页后仍按同一个词过滤。
    connect(filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (int index = 0; index < page_->tabCount(); ++index) {
            page_->setFilter(index, text);
        }
    });

    // 状态栏：左边是实时库来源，右边是日期、时间和星期。
    QLabel *source = new QLabel(tr("数据来源：示例数据"), this);
    source->setObjectName(QStringLiteral("realtimeSource"));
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

    setWindowTitle(tr("实时数据"));
    setObjectName(QStringLiteral("realtimeWindow"));
    resize(1280, 800);
}

RealtimePage *RealtimeWindow::page() const
{
    return page_;
}

} // namespace arp
