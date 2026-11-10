#include "realtime_page.h"

#include "binding_model.h"
#include "command_trace_model.h"
#include "realtime_style.h"

#include "arp/ui/widgets.h"
#include "realtime_table_model.h"

#include <QAbstractItemView>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QLocale>
#include <QStatusBar>
#include <QToolBar>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QItemSelectionModel>
#include <QPalette>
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

const int kMargin = 4;
const int kLeftMin = 160;
const int kLeftMax = 260;
const int kRightMin = 200;
const int kRightMax = 320;
const int kCenterMin = 240;

void configureTable(QTableView *view)
{
    styleRealtimeTable(view);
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
        const int width = metrics.boundingRect(text).width() + 28;
        if (view->columnWidth(column) < width) {
            view->setColumnWidth(column, width);
        }
    }
}

QLabel *makeHint(const QString &text, QWidget *parent)
{
    // 侧栏在 QScrollArea 里，普通换行 QLabel 会被压扁；WrapLabel 按换行后的高度撑开。
    return new arp::ui::WrapLabel(text, parent);
}

QWidget *markLine(const QString &mark, const QString &text, QWidget *parent)
{
    QWidget *row = new QWidget(parent);
    QHBoxLayout *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kMargin);
    QLabel *shape = new QLabel(mark, row);
    shape->setObjectName(QStringLiteral("legendShape"));
    QLabel *label = new QLabel(text, row);
    label->setObjectName(QStringLiteral("legendText"));
    layout->addWidget(shape);
    layout->addWidget(label, 1);
    return row;
}

QVBoxLayout *pageLayout(QWidget *page)
{
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    return layout;
}

} // namespace

RealtimePage::RealtimePage(QWidget *parent)
    : QWidget(parent),
      store_(new MemoryStore(this)),
      tabs_(new QTabWidget(this)),
      timer_(new QTimer(this)),
      actionBox_(0),
      selectButton_(0),
      executeButton_(0),
      cancelButton_(0),
      commandHint_(0),
      commandView_(0),
      bindingView_(0),
      pumpEnabled_(true),
      columnsFitted_(false),
      fitTries_(0)
{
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
        tab.filter = 0;
        connect(store_, &MemoryStore::rowUpdated, tab.model, &RealtimeTableModel::onRowUpdated);
    }

    const QString analogHint = tr("查看实时值、品质和越限。");
    const QString digitalHint = tr("查看遥信实时值和变位。");
    const QString powerHint = tr("查看遥脉实时值。");
    const QString breakHint = tr("查看越限记录，区分越上限和超下限。");

    tabs_->addTab(makePlainTab(0, analogHint), tr(tableSpecAt(0).tabTitle));
    tabs_->addTab(makePlainTab(1, digitalHint), tr(tableSpecAt(1).tabTitle));
    tabs_->addTab(makePlainTab(2, powerHint), tr(tableSpecAt(2).tabTitle));
    tabs_->addTab(makeControlTab(3), tr(tableSpecAt(3).tabTitle));
    tabs_->addTab(makeCalculationTab(4), tr(tableSpecAt(4).tabTitle));
    tabs_->addTab(makePlainTab(5, breakHint), tr(tableSpecAt(5).tabTitle));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    layout->addWidget(tabs_, 1);
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
        QTimer::singleShot(0, this, [this]() {
            this->refreshQueues();
            this->tightenStrip(this->bindingView_, 5, 1);
            this->tightenStrip(this->commandView_, 4, 2);
        });
    });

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
        commandHint_->setText(tr("已选中遥控。选择、执行和撤销只记入命令队列。"));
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
    const QString yc = tr("遥测 %1/%2，丢弃 %3")
                           .arg(stats.ycDepth)
                           .arg(stats.cap)
                           .arg(stats.ycDropped);
    const QString yx = tr("遥信 %1/%2，丢弃 %3")
                           .arg(stats.yxDepth)
                           .arg(stats.cap)
                           .arg(stats.yxDropped);
    const QString soe = tr("事件顺序 %1/%2，丢弃 %3")
                            .arg(stats.soeDepth)
                            .arg(stats.cap)
                            .arg(stats.soeDropped);
    const QString command = tr("命令 %1/%2，丢弃 %3")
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
    const QStringList lines = QStringList()
        << yc
        << yx
        << soe
        << command
        << tr("最近事件：%1").arg(last);
    for (int i = 0; i < queueLabels_.size(); ++i) {
        QLabel *label = queueLabels_.at(i);
        label->setText(lines.at(i % lines.size()));
        if (label->wordWrap() && label->width() > 20) {
            label->setMinimumHeight(label->heightForWidth(label->width()));
        }
    }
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
    tightenStrip(commandView_, 4, 2);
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
        applyRowHeight(views.at(i));
        fitColumns(views.at(i));
    }
    polishSplitters();
    refreshQueues();
    tightenStrip(bindingView_, 5, 1);
    tightenStrip(commandView_, 4, 2);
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

void RealtimePage::polishSplitters()
{
    const QList<QSplitter *> splits = findChildren<QSplitter *>(QStringLiteral("realtimeSplit"));
    for (int i = 0; i < splits.size(); ++i) {
        QSplitter *split = splits.at(i);
        split->setHandleWidth(kMargin);
        split->setStretchFactor(0, 0);
        split->setStretchFactor(1, 1);
        split->setStretchFactor(2, 0);
        const int width = qMax(split->width(), kLeftMin + kCenterMin + kRightMin + kMargin * 2);
        int center = width - 200 - 240 - split->handleWidth() * 2;
        if (center < kCenterMin) {
            center = kCenterMin;
        }
        QList<int> sizes;
        sizes << 200 << center << 240;
        split->setSizes(sizes);
    }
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

QScrollArea *RealtimePage::makeColumn(QWidget *parent, int minWidth, int maxWidth, const QString &objectName, QVBoxLayout **layout)
{
    QWidget *body = new QWidget(parent);
    body->setObjectName(objectName + QStringLiteral("Body"));
    QPalette palette = body->palette();
    palette.setColor(QPalette::Window, QColor(255, 255, 255));
    palette.setColor(QPalette::WindowText, QColor(0, 0, 0));
    palette.setColor(QPalette::Base, QColor(255, 255, 255));
    palette.setColor(QPalette::Text, QColor(0, 0, 0));
    palette.setColor(QPalette::Button, QColor(255, 255, 255));
    palette.setColor(QPalette::ButtonText, QColor(0, 0, 0));
    body->setAutoFillBackground(true);
    body->setPalette(palette);
    *layout = new QVBoxLayout(body);
    (*layout)->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    (*layout)->setSpacing(kMargin);

    QScrollArea *area = new QScrollArea(parent);
    area->setObjectName(objectName);
    area->setWidget(body);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setMinimumWidth(minWidth);
    area->setMaximumWidth(maxWidth);
    area->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    area->setAutoFillBackground(true);
    area->setPalette(palette);
    return area;
}

QSplitter *RealtimePage::assembleColumns(QWidget *page, QWidget *center, QVBoxLayout **leftLayout, QVBoxLayout **rightLayout)
{
    QScrollArea *left = makeColumn(page, kLeftMin, kLeftMax, QStringLiteral("realtimeRailLeft"), leftLayout);
    QScrollArea *right = makeColumn(page, kRightMin, kRightMax, QStringLiteral("realtimeRailRight"), rightLayout);
    center->setMinimumWidth(kCenterMin);

    QSplitter *split = new QSplitter(Qt::Horizontal, page);
    split->setObjectName(QStringLiteral("realtimeSplit"));
    split->setHandleWidth(kMargin);
    split->setChildrenCollapsible(false);
    split->addWidget(left);
    split->addWidget(center);
    split->addWidget(right);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setStretchFactor(2, 0);
    QList<int> sizes;
    sizes << 200 << 640 << 240;
    split->setSizes(sizes);
    return split;
}

void RealtimePage::fillFilterColumn(QVBoxLayout *layout, int index, const QString &hint)
{
    QWidget *parent = layout->parentWidget();
    QLabel *caption = new QLabel(tr(tableSpecAt(index).tabTitle), parent);
    caption->setObjectName(QStringLiteral("pageCaption"));
    layout->addWidget(caption);
    layout->addWidget(new QLabel(tr("过滤"), parent));

    QLineEdit *edit = new QLineEdit(parent);
    edit->setPlaceholderText(tr("输入标识或名称"));
    edit->setClearButtonEnabled(true);
    edit->setMinimumWidth(0);
    tab_[index].filter = edit;
    connect(edit, &QLineEdit::textChanged, tab_[index].proxy, &QSortFilterProxyModel::setFilterFixedString);
    layout->addWidget(edit);
    layout->addWidget(makeHint(hint, parent));
}

void RealtimePage::fillContextColumn(QVBoxLayout *layout)
{
    QWidget *parent = layout->parentWidget();
    QLabel *note = makeHint(tr("正常值不着色。异常才着色，并带 ▲ 或 ▼。"), parent);
    note->setObjectName(QStringLiteral("legendNote"));
    layout->addWidget(note);
    layout->addWidget(markLine(QStringLiteral("▲"), tr("越上限"), parent));
    layout->addWidget(markLine(QStringLiteral("▼"), tr("超下限"), parent));

    for (int line = 0; line < 5; ++line) {
        QLabel *queue = new arp::ui::WrapLabel(QString(), parent);
        queue->setObjectName(QStringLiteral("queueLabel"));
        queue->setTextInteractionFlags(Qt::TextSelectableByMouse);
        queueLabels_.append(queue);
        layout->addWidget(queue);
    }
}

void RealtimePage::fillActions(QVBoxLayout *layout)
{
    QWidget *body = layout->parentWidget();
    layout->addWidget(new QLabel(tr("操作"), body));
    actionBox_ = new QComboBox(body);
    actionBox_->setObjectName(QStringLiteral("actionBox"));
    actionBox_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    actionBox_->setMinimumContentsLength(2);
    actionBox_->setMinimumWidth(0);
    selectButton_ = new QPushButton(tr("选择"), body);
    executeButton_ = new QPushButton(tr("执行"), body);
    cancelButton_ = new QPushButton(tr("撤销"), body);
    selectButton_->setObjectName(QStringLiteral("selectButton"));
    executeButton_->setObjectName(QStringLiteral("executeButton"));
    cancelButton_->setObjectName(QStringLiteral("cancelButton"));
    styleRealtimeButton(selectButton_, RealtimeButtonRole::Select);
    styleRealtimeButton(executeButton_, RealtimeButtonRole::Execute);
    styleRealtimeButton(cancelButton_, RealtimeButtonRole::Cancel);
    selectButton_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    executeButton_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    cancelButton_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(actionBox_);
    layout->addWidget(selectButton_);
    layout->addWidget(executeButton_);
    layout->addWidget(cancelButton_);

    commandHint_ = new arp::ui::WrapLabel(tr("未选择遥控。"), body);
    commandHint_->setObjectName(QStringLiteral("commandHint"));
    layout->addWidget(commandHint_);
}

QWidget *RealtimePage::makePlainTab(int index, const QString &hint)
{
    QWidget *page = new QWidget(tabs_);
    QVBoxLayout *leftLayout = 0;
    QVBoxLayout *rightLayout = 0;
    QSplitter *split = assembleColumns(page, tab_.at(index).view, &leftLayout, &rightLayout);
    fillFilterColumn(leftLayout, index, hint);
    leftLayout->addStretch(1);
    fillContextColumn(rightLayout);
    rightLayout->addStretch(1);
    pageLayout(page)->addWidget(split);
    return page;
}

QWidget *RealtimePage::makeControlTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    QWidget *main = new QWidget(page);
    QVBoxLayout *mainLayout = new QVBoxLayout(main);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(kMargin);
    mainLayout->addWidget(tab_.at(index).view, 1);
    mainLayout->addWidget(new QLabel(tr("命令队列"), main));

    CommandTraceModel *traceModel = new CommandTraceModel(store_, this);
    commandView_ = new QTableView(main);
    commandView_->setObjectName(QStringLiteral("commandView"));
    commandView_->setModel(traceModel);
    configureTable(commandView_);
    commandView_->setSortingEnabled(false);
    mainLayout->addWidget(commandView_, 0);

    QVBoxLayout *leftLayout = 0;
    QVBoxLayout *rightLayout = 0;
    QSplitter *split = assembleColumns(page, main, &leftLayout, &rightLayout);
    fillFilterColumn(leftLayout, index, tr("选择、执行和撤销只记入命令队列。"));
    leftLayout->addStretch(1);
    fillActions(rightLayout);
    fillContextColumn(rightLayout);
    rightLayout->addStretch(1);
    pageLayout(page)->addWidget(split);

    connect(selectButton_, &QPushButton::clicked, this, &RealtimePage::onSelect);
    connect(executeButton_, &QPushButton::clicked, this, &RealtimePage::onExecute);
    connect(cancelButton_, &QPushButton::clicked, this, &RealtimePage::onCancel);
    connect(tab_.at(index).view->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &RealtimePage::refreshActions);
    connect(store_, &MemoryStore::commandTraceChanged, traceModel, &CommandTraceModel::onChanged);
    connect(store_, &MemoryStore::commandTraceChanged, this, &RealtimePage::onCommandTraceChanged);
    return page;
}

QWidget *RealtimePage::makeCalculationTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    BindingModel *bindingModel = new BindingModel(store_, this);
    QSortFilterProxyModel *bindingProxy = new QSortFilterProxyModel(this);
    bindingProxy->setSourceModel(bindingModel);
    bindingProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    bindingProxy->setFilterKeyColumn(-1);

    QWidget *main = new QWidget(page);
    QVBoxLayout *mainLayout = new QVBoxLayout(main);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(kMargin);
    mainLayout->addWidget(tab_.at(index).view, 1);
    bindingView_ = new QTableView(main);
    bindingView_->setObjectName(QStringLiteral("bindingView"));
    bindingView_->setModel(bindingProxy);
    configureTable(bindingView_);
    mainLayout->addWidget(bindingView_, 0);

    QVBoxLayout *leftLayout = 0;
    QVBoxLayout *rightLayout = 0;
    QSplitter *split = assembleColumns(page, main, &leftLayout, &rightLayout);
    fillFilterColumn(leftLayout, index, tr("只展示表达式和信号绑定，不在这里求值。"));
    QWidget *body = leftLayout->parentWidget();
    leftLayout->addWidget(new QLabel(tr("信号绑定"), body));
    QLineEdit *bindingEdit = new QLineEdit(body);
    bindingEdit->setPlaceholderText(tr("输入标识或名称"));
    bindingEdit->setClearButtonEnabled(true);
    bindingEdit->setMinimumWidth(0);
    connect(bindingEdit, &QLineEdit::textChanged, bindingProxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(bindingEdit, &QLineEdit::textChanged, this, [this]() { this->tightenStrip(this->bindingView_, 5, 1); });
    leftLayout->addWidget(bindingEdit);
    leftLayout->addStretch(1);
    fillContextColumn(rightLayout);
    rightLayout->addStretch(1);
    pageLayout(page)->addWidget(split);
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

    // 工具条同 NS3000：重载、四遥、保护、系统，后面是按名称或标识筛选当前页。
    QToolBar *bar = addToolBar(tr("实时数据"));
    bar->setObjectName(QStringLiteral("realtimeToolBar"));
    bar->setMovable(false);
    QAction *reload = bar->addAction(tr("重载"));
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
            kind->setToolTip(tr("保护信息和系统表还没有接入实时数据窗口"));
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
    connect(filter, &QLineEdit::textChanged, this,
            [this](const QString &text) { page_->setFilter(page_->currentTab(), text); });

    // 状态栏：左边是实时库来源，右边是日期、时间和星期。
    QLabel *source = new QLabel(tr("实时库：内存样例数据"), this);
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

    applyRealtimePaper(this);
    setWindowTitle(tr("实时数据"));
    setObjectName(QStringLiteral("realtimeWindow"));
    resize(1280, 800);
}

RealtimePage *RealtimeWindow::page() const
{
    return page_;
}

} // namespace arp
