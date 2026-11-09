#include "realtime_page.h"

#include "binding_model.h"
#include "command_trace_model.h"
#include "realtime_style.h"
#include "realtime_table_model.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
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

int railWidth()
{
    const QFontMetrics metrics(QApplication::font());
    const QStringList samples = QStringList()
        << QObject::tr("输入标识或名称")
        << QObject::tr("表 HTBREAKLIMITLOG")
        << QObject::tr("遥测 64/64，丢弃 64")
        << QObject::tr("只列出 HTBREAKLIMITLOG。");
    int widest = 0;
    for (int i = 0; i < samples.size(); ++i) {
        widest = qMax(widest, metrics.boundingRect(samples.at(i)).width());
    }
    const int bar = QApplication::style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    return widest + bar + 28;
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

    const QString analogHint = tr("实时值来自遥测队列。");
    const QString digitalHint = tr("实时值来自遥信和 SOE。");
    const QString powerHint = tr("遥脉显示内存快照。");
    const QString breakHint = tr("只列出 HTBREAKLIMITLOG。");

    tabs_->addTab(makePlainTab(0, analogHint), tr(tableSpecAt(0).tabTitle));
    tabs_->addTab(makePlainTab(1, digitalHint), tr(tableSpecAt(1).tabTitle));
    tabs_->addTab(makePlainTab(2, powerHint), tr(tableSpecAt(2).tabTitle));
    tabs_->addTab(makeControlTab(3), tr(tableSpecAt(3).tabTitle));
    tabs_->addTab(makeCalculationTab(4), tr(tableSpecAt(4).tabTitle));
    tabs_->addTab(makePlainTab(5, breakHint), tr(tableSpecAt(5).tabTitle));

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(tabs_, 1);
    setMinimumWidth(railWidth() + 420);
    setMinimumHeight(480);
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
    const QString yc = tr("遥测 %1/%2，丢弃 %3")
                           .arg(stats.ycDepth)
                           .arg(stats.cap)
                           .arg(stats.ycDropped);
    const QString yx = tr("遥信 %1/%2，丢弃 %3")
                           .arg(stats.yxDepth)
                           .arg(stats.cap)
                           .arg(stats.yxDropped);
    const QString soe = tr("SOE %1/%2，丢弃 %3")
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
        << tr("最近 SOE：%1").arg(last);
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
        fitColumns(views.at(i));
    }
    refreshQueues();
    tightenStrip(bindingView_, 5, 1);
    tightenStrip(commandView_, 4, 2);
}

void RealtimePage::tightenStrip(QTableView *view, int maxRows, int minRows)
{
    if (view == 0 || view->model() == 0) {
        return;
    }
    const int rows = qBound(minRows, view->model()->rowCount(), maxRows);
    const int header = qMax(view->horizontalHeader()->sizeHint().height(),
                            view->fontMetrics().height() + 8);
    const int rowHeight = qMax(view->verticalHeader()->defaultSectionSize(),
                               view->fontMetrics().height() + 6);
    const int bar = view->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int frame = view->frameWidth() * 2;
    const int height = header + rowHeight * rows + bar + frame + 2;
    view->setMinimumHeight(height);
    view->setMaximumHeight(height);
}

QScrollArea *RealtimePage::makeRail(QWidget *parent, QVBoxLayout **layout)
{
    QWidget *body = new QWidget(parent);
    body->setObjectName(QStringLiteral("realtimeRailBody"));
    body->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    QPalette palette = body->palette();
    palette.setColor(QPalette::Window, QColor(243, 246, 249));
    body->setAutoFillBackground(true);
    body->setPalette(palette);
    *layout = new QVBoxLayout(body);
    (*layout)->setContentsMargins(8, 6, 8, 6);
    (*layout)->setSpacing(6);

    QScrollArea *area = new QScrollArea(parent);
    area->setObjectName(QStringLiteral("realtimeRail"));
    area->setWidget(body);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    area->setFixedWidth(railWidth());
    area->setAutoFillBackground(true);
    area->setPalette(palette);
    return area;
}

void RealtimePage::fillRail(QVBoxLayout *layout, int index, const QString &hint)
{
    QWidget *parent = layout->parentWidget();
    QLabel *caption = new QLabel(tr("表 %1").arg(QString::fromLatin1(tableSpecAt(index).tableName)), parent);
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
    layout->addWidget(legendChip(realtimeNormalBackground(), tr("正常"), parent));
    layout->addWidget(legendChip(realtimeAlarmBackground(), tr("告警"), parent));

    for (int line = 0; line < 5; ++line) {
        QLabel *queue = new QLabel(parent);
        queue->setObjectName(QStringLiteral("queueLabel"));
        queue->setTextInteractionFlags(Qt::TextSelectableByMouse);
        queue->setWordWrap(line == 4);
        queue->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
        queueLabels_.append(queue);
        layout->addWidget(queue);
    }
}

QWidget *RealtimePage::makePlainTab(int index, const QString &hint)
{
    QWidget *page = new QWidget(tabs_);
    QHBoxLayout *layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QVBoxLayout *railLayout = 0;
    layout->addWidget(makeRail(page, &railLayout));
    fillRail(railLayout, index, hint);
    railLayout->addStretch(1);
    layout->addWidget(tab_.at(index).view, 1);
    return page;
}

QWidget *RealtimePage::makeControlTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    QHBoxLayout *layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QVBoxLayout *railLayout = 0;
    layout->addWidget(makeRail(page, &railLayout));
    fillRail(railLayout, index, tr("操作只进入命令队列。"));

    QWidget *body = railLayout->parentWidget();
    railLayout->addWidget(new QLabel(tr("操作"), body));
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
    railLayout->addWidget(actionBox_);
    railLayout->addWidget(selectButton_);
    railLayout->addWidget(executeButton_);
    railLayout->addWidget(cancelButton_);

    commandHint_ = new QLabel(tr("未选择遥控。"), body);
    commandHint_->setObjectName(QStringLiteral("commandHint"));
    commandHint_->setWordWrap(true);
    railLayout->addWidget(commandHint_);
    railLayout->addStretch(1);

    QWidget *main = new QWidget(page);
    QVBoxLayout *mainLayout = new QVBoxLayout(main);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);
    mainLayout->addWidget(tab_.at(index).view, 1);
    mainLayout->addWidget(new QLabel(tr("命令队列"), main));

    CommandTraceModel *traceModel = new CommandTraceModel(store_, this);
    commandView_ = new QTableView(main);
    commandView_->setObjectName(QStringLiteral("commandView"));
    commandView_->setModel(traceModel);
    configureTable(commandView_);
    commandView_->setSortingEnabled(false);
    mainLayout->addWidget(commandView_, 0);
    layout->addWidget(main, 1);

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
    QHBoxLayout *layout = new QHBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    QVBoxLayout *railLayout = 0;
    layout->addWidget(makeRail(page, &railLayout));
    fillRail(railLayout, index, tr("只展示表达式和绑定。"));

    BindingModel *bindingModel = new BindingModel(store_, this);
    QSortFilterProxyModel *bindingProxy = new QSortFilterProxyModel(this);
    bindingProxy->setSourceModel(bindingModel);
    bindingProxy->setFilterCaseSensitivity(Qt::CaseInsensitive);
    bindingProxy->setFilterKeyColumn(-1);
    QWidget *body = railLayout->parentWidget();
    railLayout->addWidget(new QLabel(tr("信号绑定"), body));
    QLineEdit *bindingEdit = new QLineEdit(body);
    bindingEdit->setPlaceholderText(tr("输入标识或名称"));
    bindingEdit->setClearButtonEnabled(true);
    bindingEdit->setMinimumWidth(0);
    connect(bindingEdit, &QLineEdit::textChanged, bindingProxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(bindingEdit, &QLineEdit::textChanged, this, [this]() { this->tightenStrip(this->bindingView_, 5, 1); });
    railLayout->addWidget(bindingEdit);
    railLayout->addStretch(1);

    QWidget *main = new QWidget(page);
    QVBoxLayout *mainLayout = new QVBoxLayout(main);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);
    mainLayout->addWidget(tab_.at(index).view, 1);

    bindingView_ = new QTableView(main);
    bindingView_->setObjectName(QStringLiteral("bindingView"));
    bindingView_->setModel(bindingProxy);
    configureTable(bindingView_);
    mainLayout->addWidget(bindingView_, 0);
    layout->addWidget(main, 1);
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
