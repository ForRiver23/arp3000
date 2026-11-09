#include "realtime_page.h"

#include "binding_model.h"
#include "command_trace_model.h"
#include "realtime_style.h"
#include "realtime_table_model.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QItemSelectionModel>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace arp {

namespace {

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
    view->setMinimumHeight(120);
    view->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    view->setSortingEnabled(true);
    if (QSortFilterProxyModel *proxy = qobject_cast<QSortFilterProxyModel *>(view->model())) {
        proxy->sort(-1, Qt::AscendingOrder);
    }
    view->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    view->horizontalHeader()->setStretchLastSection(false);
    view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    view->horizontalHeader()->setTextElideMode(Qt::ElideNone);
    view->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    view->horizontalHeader()->setMinimumHeight(view->fontMetrics().height() + 12);
    view->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    view->verticalHeader()->setDefaultSectionSize(view->fontMetrics().height() + 10);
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

QScrollArea *scrollRow(QWidget *row)
{
    QScrollArea *area = new QScrollArea;
    area->setWidget(row);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const int textHeight = row->fontMetrics().height() + 16;
    const int barHeight = area->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    area->setMinimumHeight(textHeight + barHeight);
    return area;
}

QLineEdit *addFilter(QHBoxLayout *layout, QWidget *parent)
{
    QLabel *label = new QLabel(QObject::tr("过滤"), parent);
    QLineEdit *edit = new QLineEdit(parent);
    edit->setPlaceholderText(QObject::tr("输入标识或名称"));
    edit->setClearButtonEnabled(true);
    const int minWidth = edit->fontMetrics().boundingRect(edit->placeholderText()).width() + 36;
    edit->setMinimumWidth(minWidth);
    layout->addWidget(label);
    layout->addWidget(edit, 1);
    return edit;
}

QLabel *makeHint(const QString &text, QWidget *parent)
{
    QLabel *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return label;
}

QWidget *legendChip(const QColor &color, const QString &text, QWidget *parent)
{
    QWidget *row = new QWidget(parent);
    QHBoxLayout *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 8, 0);
    layout->setSpacing(6);
    QLabel *chip = new QLabel(row);
    chip->setObjectName(QStringLiteral("colorChip"));
    chip->setFixedSize(14, 14);
    chip->setStyleSheet(QStringLiteral("background:%1; border:1px solid #9aa6b2;").arg(color.name()));
    layout->addWidget(chip);
    layout->addWidget(new QLabel(text, row));
    return row;
}

} // namespace

RealtimePage::RealtimePage(QWidget *parent)
    : QWidget(parent),
      store_(new MemoryStore(this)),
      tabs_(new QTabWidget(this)),
      statusLabel_(new QLabel(this)),
      timer_(new QTimer(this)),
      actionBox_(0),
      selectButton_(0),
      executeButton_(0),
      cancelButton_(0),
      commandHint_(0),
      commandView_(0),
      controlSplit_(0),
      calcSplit_(0),
      pumpEnabled_(true),
      columnsFitted_(false),
      fitTries_(0)
{
    setObjectName(QStringLiteral("realtimePage"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    tabs_->setObjectName(QStringLiteral("realtimeTabs"));
    tabs_->tabBar()->setExpanding(false);
    tabs_->tabBar()->setElideMode(Qt::ElideNone);
    tabs_->tabBar()->setUsesScrollButtons(true);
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
        tab.filter = 0;
        connect(store_, &MemoryStore::rowUpdated, tab.model, &RealtimeTableModel::onRowUpdated);
    }

    const QString analogHint = tr("实时值、质量状态和越限标志来自遥测队列。限值仍使用 RTANALOG 已有列。");
    const QString digitalHint = tr("实时值来自遥信队列和 SOE 队列。");
    const QString powerHint = tr("遥脉不在遥测、遥信、SOE、命令四队列内，这里显示内存快照。");
    const QString breakHint = tr("越限告警只列出 HTBREAKLIMITLOG。");

    tabs_->addTab(makePlainTab(tab_[0], analogHint), tr(tableSpecAt(0).tabTitle));
    tabs_->addTab(makePlainTab(tab_[1], digitalHint), tr(tableSpecAt(1).tabTitle));
    tabs_->addTab(makePlainTab(tab_[2], powerHint), tr(tableSpecAt(2).tabTitle));
    tabs_->addTab(makeControlTab(tab_[3]), tr(tableSpecAt(3).tabTitle));
    tabs_->addTab(makeCalculationTab(tab_[4]), tr(tableSpecAt(4).tabTitle));
    tabs_->addTab(makePlainTab(tab_[5], breakHint), tr(tableSpecAt(5).tabTitle));

    statusLabel_->setObjectName(QStringLiteral("statusLabel"));
    statusLabel_->setWordWrap(true);
    statusLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);

    QWidget *legend = new QWidget(this);
    QHBoxLayout *legendLayout = new QHBoxLayout(legend);
    legendLayout->setContentsMargins(0, 0, 0, 0);
    legendLayout->addWidget(legendChip(realtimeNormalBackground(), tr("正常"), legend));
    legendLayout->addWidget(legendChip(realtimeAlarmBackground(), tr("告警"), legend));
    legendLayout->addStretch(1);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    layout->addWidget(tabs_, 1);
    layout->addWidget(statusLabel_);
    layout->addWidget(scrollRow(legend));

    timer_->setInterval(1000);
    connect(timer_, &QTimer::timeout, store_, &MemoryStore::pump);
    connect(store_, &MemoryStore::queuesChanged, this, &RealtimePage::refreshQueues);
    refreshQueues();
    selectFirstControlRow();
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

void RealtimePage::setFilter(int index, const QString &text)
{
    tab_.at(index).filter->setText(text);
}

int RealtimePage::visibleRowCount(int index) const
{
    return tab_.at(index).proxy->rowCount();
}

int RealtimePage::sourceRowCount(int index) const
{
    return tab_.at(index).model->rowCount();
}

bool RealtimePage::selectFirstControlRow()
{
    if (tab_.size() <= 3 || tab_.at(3).proxy == 0 || tab_.at(3).proxy->rowCount() <= 0) {
        return false;
    }
    setCurrentTab(3);
    const QModelIndex index = tab_.at(3).proxy->index(0, 0);
    tab_.at(3).view->setCurrentIndex(index);
    tab_.at(3).view->selectRow(0);
    refreshActions();
    if (commandHint_ != 0) {
        commandHint_->setText(tr("已选中遥控。执行仍归 scada。"));
    }
    return true;
}

bool RealtimePage::submitCurrentCommand(CommandStep step)
{
    return submitStep(step);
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

void RealtimePage::refreshQueues()
{
    const QueueStats stats = store_->stats();
    const QString yc = tr("遥测队列 %1/%2，丢弃 %3")
                           .arg(stats.ycDepth)
                           .arg(stats.cap)
                           .arg(stats.ycDropped);
    const QString yx = tr("遥信队列 %1/%2，丢弃 %3")
                           .arg(stats.yxDepth)
                           .arg(stats.cap)
                           .arg(stats.yxDropped);
    const QString soe = tr("SOE 队列 %1/%2，丢弃 %3")
                            .arg(stats.soeDepth)
                            .arg(stats.cap)
                            .arg(stats.soeDropped);
    const QString command = tr("命令队列 %1/%2，丢弃 %3")
                                .arg(stats.commandDepth)
                                .arg(stats.cap)
                                .arg(stats.commandDropped);
    QString last = tr("无");
    if (stats.hasLastSoe) {
        last = tr("遥信 %1，值 %2，毫秒 %3")
                   .arg(stats.lastSoeId)
                   .arg(stats.lastSoeValue)
                   .arg(stats.lastSoeMsec);
    }
    statusLabel_->setText(tr("内存桩。%1。%2。%3。%4。最近 SOE：%5")
                              .arg(yc)
                              .arg(yx)
                              .arg(soe)
                              .arg(command)
                              .arg(last));
}

void RealtimePage::refreshActions()
{
    if (actionBox_ == 0) {
        return;
    }
    actionBox_->blockSignals(true);
    actionBox_->clear();
    const QModelIndex current = tab_.at(3).view->currentIndex();
    const bool selected = current.isValid();
    selectButton_->setEnabled(selected);
    executeButton_->setEnabled(selected);
    cancelButton_->setEnabled(selected);
    if (!selected) {
        actionBox_->blockSignals(false);
        return;
    }
    const int row = tab_.at(3).proxy->mapToSource(current).row();
    QString closeText = store_->cellByName(TableKind::Control, row, "CLOSEDESCRIPTION").toString();
    QString tripText = store_->cellByName(TableKind::Control, row, "TRIPDESCRIPTION").toString();
    if (closeText.isEmpty()) {
        closeText = tr("合闸");
    }
    if (tripText.isEmpty()) {
        tripText = tr("分闸");
    }
    actionBox_->addItem(closeText);
    actionBox_->addItem(tripText);
    if (store_->cellByName(TableKind::Control, row, "YKALLOWSTOP").toLongLong() != 0) {
        actionBox_->addItem(tr("急停"));
    }
    actionBox_->blockSignals(false);
}

void RealtimePage::onSelect()
{
    submitStep(CommandStep::Select);
}

void RealtimePage::onExecute()
{
    submitStep(CommandStep::Execute);
}

void RealtimePage::onCancel()
{
    submitStep(CommandStep::Cancel);
}

void RealtimePage::onCommandTraceChanged()
{
    if (commandView_ == 0 || commandView_->model() == 0) {
        return;
    }
    fitColumns(commandView_);
    const int rows = commandView_->model()->rowCount();
    if (rows > 0) {
        commandView_->scrollTo(commandView_->model()->index(rows - 1, 0));
    }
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
        fitColumns(views.at(i));
    }
    if (controlSplit_ != 0 && controlSplit_->height() > 0) {
        const int height = controlSplit_->height();
        const int top = height * 65 / 100;
        QList<int> sizes;
        sizes << top << (height - top);
        controlSplit_->setSizes(sizes);
    }
    if (calcSplit_ != 0 && calcSplit_->height() > 0) {
        const int height = calcSplit_->height();
        const int top = height * 55 / 100;
        QList<int> sizes;
        sizes << top << (height - top);
        calcSplit_->setSizes(sizes);
    }
}

QWidget *RealtimePage::makePlainTab(const Tab &tab, const QString &hint)
{
    QWidget *page = new QWidget(tabs_);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    QLabel *caption = makeHint(tr("表 %1").arg(QString::fromLatin1(tableSpec(tab.kind).tableName)), page);
    layout->addWidget(caption);
    layout->addWidget(makeHint(hint, page));

    QWidget *row = new QWidget(page);
    QHBoxLayout *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    QLineEdit *edit = addFilter(rowLayout, row);
    const_cast<Tab &>(tab_[int(tab.kind)]).filter = edit;
    connect(edit, &QLineEdit::textChanged, tab.proxy, &QSortFilterProxyModel::setFilterFixedString);
    layout->addWidget(scrollRow(row));
    layout->addWidget(tab.view, 1);
    return page;
}

QWidget *RealtimePage::makeControlTab(const Tab &tab)
{
    QWidget *page = new QWidget(tabs_);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    layout->addWidget(makeHint(tr("表 %1").arg(QStringLiteral("RTCONTROL")), page));
    layout->addWidget(makeHint(tr("列表来自 RTCONTROL。选择、执行、撤销只进入命令队列，不在此执行。"), page));

    QWidget *row = new QWidget(page);
    QHBoxLayout *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    QLineEdit *edit = addFilter(rowLayout, row);
    const_cast<Tab &>(tab_[3]).filter = edit;
    connect(edit, &QLineEdit::textChanged, tab.proxy, &QSortFilterProxyModel::setFilterFixedString);
    layout->addWidget(scrollRow(row));

    QWidget *bottom = new QWidget(page);
    QVBoxLayout *bottomLayout = new QVBoxLayout(bottom);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(8);

    QWidget *ops = new QWidget(bottom);
    QHBoxLayout *opsLayout = new QHBoxLayout(ops);
    opsLayout->setContentsMargins(0, 0, 0, 0);
    opsLayout->addWidget(new QLabel(tr("操作"), ops));
    actionBox_ = new QComboBox(ops);
    actionBox_->setObjectName(QStringLiteral("actionBox"));
    actionBox_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    selectButton_ = new QPushButton(tr("选择"), ops);
    executeButton_ = new QPushButton(tr("执行"), ops);
    cancelButton_ = new QPushButton(tr("撤销"), ops);
    selectButton_->setObjectName(QStringLiteral("selectButton"));
    executeButton_->setObjectName(QStringLiteral("executeButton"));
    cancelButton_->setObjectName(QStringLiteral("cancelButton"));
    opsLayout->addWidget(actionBox_);
    opsLayout->addWidget(selectButton_);
    opsLayout->addWidget(executeButton_);
    opsLayout->addWidget(cancelButton_);
    opsLayout->addStretch(1);
    bottomLayout->addWidget(scrollRow(ops));

    commandHint_ = makeHint(tr("未选择遥控。"), bottom);
    commandHint_->setObjectName(QStringLiteral("commandHint"));
    bottomLayout->addWidget(commandHint_);
    bottomLayout->addWidget(makeHint(tr("命令队列（内存桩）"), bottom));

    CommandTraceModel *traceModel = new CommandTraceModel(store_, this);
    commandView_ = new QTableView(bottom);
    commandView_->setObjectName(QStringLiteral("commandView"));
    commandView_->setModel(traceModel);
    configureTable(commandView_);
    commandView_->setSortingEnabled(false);
    bottomLayout->addWidget(commandView_, 1);

    controlSplit_ = new QSplitter(Qt::Vertical, page);
    controlSplit_->setChildrenCollapsible(false);
    controlSplit_->addWidget(tab.view);
    controlSplit_->addWidget(bottom);
    controlSplit_->setStretchFactor(0, 3);
    controlSplit_->setStretchFactor(1, 2);
    layout->addWidget(controlSplit_, 1);

    connect(selectButton_, &QPushButton::clicked, this, &RealtimePage::onSelect);
    connect(executeButton_, &QPushButton::clicked, this, &RealtimePage::onExecute);
    connect(cancelButton_, &QPushButton::clicked, this, &RealtimePage::onCancel);
    connect(tab.view->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &RealtimePage::refreshActions);
    connect(store_, &MemoryStore::commandTraceChanged, traceModel, &CommandTraceModel::onChanged);
    connect(store_, &MemoryStore::commandTraceChanged, this, &RealtimePage::onCommandTraceChanged);
    return page;
}

QWidget *RealtimePage::makeCalculationTab(const Tab &tab)
{
    QWidget *page = new QWidget(tabs_);
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(8);
    layout->addWidget(makeHint(tr("表 %1").arg(QStringLiteral("RTCALCULATION")), page));
    layout->addWidget(makeHint(tr("只列出计算量和信号上的 CALCID。表达式显示是否已配置，不在此求值。"), page));

    QWidget *top = new QWidget(page);
    QVBoxLayout *topLayout = new QVBoxLayout(top);
    topLayout->setContentsMargins(0, 0, 0, 0);
    topLayout->setSpacing(8);
    QWidget *row = new QWidget(top);
    QHBoxLayout *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    QLineEdit *edit = addFilter(rowLayout, row);
    const_cast<Tab &>(tab_[4]).filter = edit;
    connect(edit, &QLineEdit::textChanged, tab.proxy, &QSortFilterProxyModel::setFilterFixedString);
    topLayout->addWidget(scrollRow(row));
    topLayout->addWidget(tab.view, 1);

    BindingModel *bindingModel = new BindingModel(store_, this);
    QSortFilterProxyModel *bindingProxy = new QSortFilterProxyModel(this);
    bindingProxy->setSourceModel(bindingModel);
    bindingProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    bindingProxy->setFilterKeyColumn(-1);
    QTableView *bindingView = new QTableView(page);
    bindingView->setObjectName(QStringLiteral("bindingView"));
    bindingView->setModel(bindingProxy);
    configureTable(bindingView);

    QWidget *bottom = new QWidget(page);
    QVBoxLayout *bottomLayout = new QVBoxLayout(bottom);
    bottomLayout->setContentsMargins(0, 0, 0, 0);
    bottomLayout->setSpacing(8);
    bottomLayout->addWidget(makeHint(tr("信号绑定"), bottom));
    QWidget *bindingRow = new QWidget(bottom);
    QHBoxLayout *bindingRowLayout = new QHBoxLayout(bindingRow);
    bindingRowLayout->setContentsMargins(0, 0, 0, 0);
    QLineEdit *bindingEdit = addFilter(bindingRowLayout, bindingRow);
    connect(bindingEdit, &QLineEdit::textChanged, bindingProxy, &QSortFilterProxyModel::setFilterFixedString);
    bottomLayout->addWidget(scrollRow(bindingRow));
    bottomLayout->addWidget(bindingView, 1);

    calcSplit_ = new QSplitter(Qt::Vertical, page);
    calcSplit_->setChildrenCollapsible(false);
    calcSplit_->addWidget(top);
    calcSplit_->addWidget(bottom);
    calcSplit_->setStretchFactor(0, 1);
    calcSplit_->setStretchFactor(1, 1);
    layout->addWidget(calcSplit_, 1);
    return page;
}

bool RealtimePage::submitStep(CommandStep step)
{
    const QModelIndex current = tab_.at(3).view->currentIndex();
    if (!current.isValid()) {
        commandHint_->setText(tr("先选中一条遥控。"));
        return false;
    }
    const int row = tab_.at(3).proxy->mapToSource(current).row();
    const bool accepted = store_->submitCommand(row, step, actionBox_->currentText());
    if (accepted) {
        commandHint_->setText(tr("已进入命令队列，未执行。"));
    } else {
        commandHint_->setText(tr("命令队列已满，未再入队。"));
    }
    return accepted;
}

RealtimeWindow::RealtimeWindow(QWidget *parent)
    : QMainWindow(parent),
      page_(new RealtimePage(this))
{
    QScrollArea *area = new QScrollArea(this);
    area->setObjectName(QStringLiteral("realtimeScroll"));
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setWidget(page_);
    setCentralWidget(area);
    setWindowTitle(tr("实时数据"));
    setObjectName(QStringLiteral("realtimeWindow"));
    resize(1280, 800);
}

RealtimePage *RealtimeWindow::page() const
{
    return page_;
}

} // namespace arp
