#include "realtime_page.h"

#include "binding_model.h"
#include "command_trace_model.h"
#include "realtime_style.h"
#include "realtime_table_model.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/widgets.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShowEvent>
#include <QSortFilterProxyModel>
#include <QSplitter>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace arp {

namespace {

const int kMargin = 4;
const int kRailMin = 200;
const int kRailMax = 320;
const int kRailStart = 240;
const int kCenterMin = 240;
const int kSummaryDelayMs = 150;
const int kControlTab = 3;
const int kCalculationTab = 4;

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
    // 行号对值班员没有意义，点有自己的标识列。
    view->verticalHeader()->setVisible(false);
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

void setInk(QWidget *widget, const QColor &color)
{
    QPalette palette = widget->palette();
    palette.setColor(QPalette::WindowText, color);
    widget->setPalette(palette);
}

void fillPanel(QWidget *widget)
{
    widget->setAutoFillBackground(true);
    QPalette palette = widget->palette();
    palette.setColor(QPalette::Window, ui::Palette::panel());
    widget->setPalette(palette);
}

QLabel *caption(const QString &text, QWidget *parent)
{
    QLabel *label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("sectionCaption"));
    label->setFont(ui::Metrics::font(ui::Metrics::bodyPointSize(), true));
    return label;
}

QVBoxLayout *pageLayout(QWidget *page)
{
    QVBoxLayout *layout = new QVBoxLayout(page);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    return layout;
}

/* 图例色块：用表格里真实的底色和字色画出标记，值班员一眼对上。 */
class LegendSwatch : public QWidget {
public:
    LegendSwatch(const QString &mark, const QColor &background, const QColor &foreground, QWidget *parent)
        : QWidget(parent),
          m_mark(mark),
          m_background(background),
          m_foreground(foreground)
    {
        setObjectName(QStringLiteral("legendSwatch"));
        setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }

    QColor background() const
    {
        return m_background;
    }

    QSize sizeHint() const override
    {
        const int side = fontMetrics().height();
        return QSize(side + kMargin, side);
    }

protected:
    void paintEvent(QPaintEvent *event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_background);
        painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 1.5, -0.5, -1.5), 2.0, 2.0);
        painter.setPen(m_foreground);
        painter.drawText(rect(), Qt::AlignCenter, m_mark);
    }

private:
    QString m_mark;
    QColor m_background;
    QColor m_foreground;
};

QWidget *legendItem(const QString &mark, const QColor &background, const QColor &foreground, const QString &text,
                    QWidget *parent)
{
    QWidget *item = new QWidget(parent);
    QHBoxLayout *layout = new QHBoxLayout(item);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kMargin);
    layout->addWidget(new LegendSwatch(mark, background, foreground, item));
    QLabel *label = new QLabel(text, item);
    label->setObjectName(QStringLiteral("legendText"));
    setInk(label, ui::Palette::muted());
    layout->addWidget(label);
    return item;
}

QWidget *chip(ui::StatusLamp **lamp, QLabel **label, const QString &name, QWidget *parent)
{
    QWidget *holder = new QWidget(parent);
    holder->setObjectName(name);
    QHBoxLayout *layout = new QHBoxLayout(holder);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(kMargin + kMargin / 2);
    *lamp = new ui::StatusLamp(holder);
    (*lamp)->setObjectName(name + QStringLiteral("Lamp"));
    *label = new QLabel(holder);
    (*label)->setObjectName(name + QStringLiteral("Text"));
    layout->addWidget(*lamp);
    layout->addWidget(*label);
    return holder;
}

} // namespace

RealtimePage::RealtimePage(QWidget *parent)
    : QWidget(parent),
      store_(new MemoryStore(this)),
      tabs_(new QTabWidget(this)),
      timer_(new QTimer(this)),
      summaryTimer_(new QTimer(this)),
      header_(0),
      footer_(0),
      title_(0),
      legendNote_(0),
      pageHint_(0),
      filterEdit_(0),
      countLabel_(0),
      alarmChip_(0),
      alarmLamp_(0),
      alarmLabel_(0),
      invalidChip_(0),
      invalidLamp_(0),
      invalidLabel_(0),
      pauseButton_(0),
      queueLabel_(0),
      actionBox_(0),
      commandTarget_(0),
      selectButton_(0),
      executeButton_(0),
      cancelButton_(0),
      commandHint_(0),
      commandView_(0),
      bindingView_(0),
      pumpEnabled_(true),
      paused_(false),
      columnsFitted_(false),
      fitTries_(0)
{
    setObjectName(QStringLiteral("realtimePage"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    tabs_->setObjectName(QStringLiteral("realtimeTabs"));
    tabs_->setDocumentMode(true);
    tabs_->tabBar()->setExpanding(false);
    tabs_->tabBar()->setElideMode(Qt::ElideNone);
    tabs_->tabBar()->setUsesScrollButtons(true);
    tabs_->tabBar()->setDrawBase(true);
    tabs_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    const char *hints[] = {
        QT_TR_NOOP("查看实时值、品质和越限。"),
        QT_TR_NOOP("查看遥信实时值和变位。"),
        QT_TR_NOOP("查看遥脉实时值。"),
        QT_TR_NOOP("选中一条遥控，在右侧选好动作后先选择、再执行。"),
        QT_TR_NOOP("只展示表达式和信号绑定，不在这里求值。"),
        QT_TR_NOOP("查看越限记录，区分越上限和超下限。")
    };
    tab_.resize(tableCount());
    for (int index = 0; index < tableCount(); ++index) {
        Tab &tab = tab_[index];
        tab.kind = tableSpecAt(index).kind;
        tab.hint = tr(hints[index]);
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
        connect(tab.proxy, &QSortFilterProxyModel::rowsInserted, this, &RealtimePage::scheduleSummary);
        connect(tab.proxy, &QSortFilterProxyModel::rowsRemoved, this, &RealtimePage::scheduleSummary);
        connect(tab.proxy, &QSortFilterProxyModel::modelReset, this, &RealtimePage::scheduleSummary);
        connect(tab.proxy, &QSortFilterProxyModel::layoutChanged, this, &RealtimePage::scheduleSummary);
    }

    header_ = makeHeader();
    tabs_->addTab(makePlainTab(0), tr(tableSpecAt(0).tabTitle));
    tabs_->addTab(makePlainTab(1), tr(tableSpecAt(1).tabTitle));
    tabs_->addTab(makePlainTab(2), tr(tableSpecAt(2).tabTitle));
    tabs_->addTab(makeControlTab(kControlTab), tr(tableSpecAt(kControlTab).tabTitle));
    tabs_->addTab(makeCalculationTab(kCalculationTab), tr(tableSpecAt(kCalculationTab).tabTitle));
    tabs_->addTab(makePlainTab(5), tr(tableSpecAt(5).tabTitle));
    footer_ = makeFooter();

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kMargin, kMargin, kMargin, kMargin);
    layout->setSpacing(kMargin);
    layout->addWidget(header_);
    layout->addWidget(tabs_, 1);
    layout->addWidget(footer_);

    connect(tabs_, &QTabWidget::currentChanged, this, &RealtimePage::onTabChanged);

    summaryTimer_->setSingleShot(true);
    summaryTimer_->setInterval(kSummaryDelayMs);
    connect(summaryTimer_, &QTimer::timeout, this, &RealtimePage::refreshSummary);
    connect(store_, &MemoryStore::rowUpdated, this, &RealtimePage::scheduleSummary);

    timer_->setInterval(1000);
    connect(timer_, &QTimer::timeout, store_, &MemoryStore::pump);
    connect(store_, &MemoryStore::queuesChanged, this, &RealtimePage::refreshQueues);

    // 遥控页预先选中第一条，切过去就能操作；打开窗口时仍停在第一页（遥测）。
    if (tab_.at(kControlTab).proxy->rowCount() > 0) {
        tab_.at(kControlTab).view->selectRow(0);
    }
    refreshActions();
    refreshQueues();
    onTabChanged(tabs_->currentIndex());
}

QWidget *RealtimePage::makeHeader()
{
    QFrame *header = new QFrame(this);
    header->setObjectName(QStringLiteral("realtimeHeader"));
    fillPanel(header);

    title_ = new QLabel(tr("实时数据"), header);
    title_->setObjectName(QStringLiteral("realtimeTitle"));
    title_->setFont(ui::Metrics::font(ui::Metrics::titlePointSize(), true));
    // 说明只占一行；最小宽度给 1，不计入整页的最窄宽度，放不下时由 fitChromeToWidth 收起。
    pageHint_ = new QLabel(header);
    pageHint_->setObjectName(QStringLiteral("realtimeHint"));
    pageHint_->setMinimumWidth(1);
    setInk(pageHint_, ui::Palette::muted());

    filterEdit_ = new QLineEdit(header);
    filterEdit_->setObjectName(QStringLiteral("realtimeFilter"));
    filterEdit_->setPlaceholderText(tr("过滤当前页：输入标识或名称"));
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    filterEdit_->setMinimumWidth(fontMetrics().averageCharWidth() * 16);
    filterEdit_->setMaximumWidth(fontMetrics().averageCharWidth() * 44);
    connect(filterEdit_, &QLineEdit::textEdited, this, &RealtimePage::onFilterEdited);

    countLabel_ = new QLabel(header);
    countLabel_->setObjectName(QStringLiteral("realtimeCount"));
    setInk(countLabel_, ui::Palette::muted());
    alarmChip_ = chip(&alarmLamp_, &alarmLabel_, QStringLiteral("realtimeAlarm"), header);
    invalidChip_ = chip(&invalidLamp_, &invalidLabel_, QStringLiteral("realtimeInvalid"), header);

    pauseButton_ = new QPushButton(tr("暂停刷新"), header);
    pauseButton_->setObjectName(QStringLiteral("pauseButton"));
    pauseButton_->setCheckable(true);
    pauseButton_->setToolTip(tr("冻结当前显示，方便读数；再按一次继续刷新"));
    connect(pauseButton_, &QPushButton::toggled, this, &RealtimePage::onPauseToggled);

    QHBoxLayout *layout = new QHBoxLayout(header);
    const int pad = kMargin * 2;
    layout->setContentsMargins(pad + kMargin, pad, pad, pad);
    layout->setSpacing(pad + kMargin);
    layout->addWidget(title_);
    layout->addWidget(pageHint_, 2);
    layout->addWidget(filterEdit_, 1);
    layout->addWidget(countLabel_);
    layout->addWidget(alarmChip_);
    layout->addWidget(invalidChip_);
    layout->addWidget(pauseButton_);
    return header;
}

QWidget *RealtimePage::makeFooter()
{
    QFrame *footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("realtimeFooter"));
    fillPanel(footer);
    QHBoxLayout *layout = new QHBoxLayout(footer);
    layout->setContentsMargins(kMargin * 3, kMargin, kMargin * 3, kMargin);
    layout->setSpacing(kMargin * 4);
    legendItems_ << legendItem(QStringLiteral("▲"), realtimeAlarmBackground(), realtimeAlarmForeground(),
                               tr("越上限"), footer)
                 << legendItem(QStringLiteral("▼"), realtimeLowAlarmBackground(), realtimeLowAlarmForeground(),
                               tr("超下限"), footer)
                 << legendItem(QStringLiteral("■"), realtimeInvalidBackground(), realtimeInvalidForeground(),
                               tr("品质异常"), footer);
    for (int i = 0; i < legendItems_.size(); ++i) {
        layout->addWidget(legendItems_.at(i));
    }
    legendNote_ = new QLabel(tr("正常值不着色"), footer);
    legendNote_->setObjectName(QStringLiteral("legendNote"));
    setInk(legendNote_, ui::Palette::muted());
    layout->addWidget(legendNote_);
    queueLabel_ = new QLabel(footer);
    queueLabel_->setObjectName(QStringLiteral("queueLabel"));
    queueLabel_->setMinimumWidth(1);
    queueLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    queueLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    setInk(queueLabel_, ui::Palette::muted());
    layout->addWidget(queueLabel_, 1);
    return footer;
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
    if (index < 0 || index >= tab_.size()) {
        return;
    }
    tab_[index].filter = text;
    tab_.at(index).proxy->setFilterFixedString(text);
    if (index == tabs_->currentIndex() && filterEdit_->text() != text) {
        filterEdit_->setText(text);
    }
    refreshSummary();
}

QString RealtimePage::filterText(int index) const
{
    return index >= 0 && index < tab_.size() ? tab_.at(index).filter : QString();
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
    if (tab_.size() <= kControlTab || tab_.at(kControlTab).proxy == 0
        || tab_.at(kControlTab).proxy->rowCount() <= 0) {
        return false;
    }
    setCurrentTab(kControlTab);
    const QModelIndex index = tab_.at(kControlTab).proxy->index(0, 0);
    tab_.at(kControlTab).view->setCurrentIndex(index);
    tab_.at(kControlTab).view->selectRow(0);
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
    updateTimer();
}

bool RealtimePage::isPaused() const
{
    return paused_;
}

void RealtimePage::updateTimer()
{
    if (!pumpEnabled_ || paused_) {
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

QString RealtimePage::summaryText() const
{
    return countLabel_->text();
}

QString RealtimePage::alarmSummaryText() const
{
    return alarmChip_->isHidden() ? QString() : alarmLabel_->text();
}

QString RealtimePage::queueText() const
{
    return queueFull_;
}

void RealtimePage::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    updateTimer();
    QTimer::singleShot(0, this, [this]() { this->fitAfterShow(); });
}

void RealtimePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    fitChromeToWidth();
}

void RealtimePage::fitChromeToWidth()
{
    if (header_ == 0 || footer_ == 0) {
        return;
    }
    const int width = qMax(header_->width(), this->width() - kMargin * 2);

    // 页头：除说明外各项的宽度之和；说明的整行宽度放得下才显示。
    QBoxLayout *head = qobject_cast<QBoxLayout *>(header_->layout());
    const QMargins headMargins = head->contentsMargins();
    int used = headMargins.left() + headMargins.right();
    int items = 0;
    QWidget *parts[] = {title_, filterEdit_, countLabel_, alarmChip_, invalidChip_, pauseButton_};
    for (int i = 0; i < 6; ++i) {
        if (parts[i]->isHidden()) {
            continue;
        }
        used += parts[i] == filterEdit_ ? filterEdit_->minimumWidth() : parts[i]->sizeHint().width();
        ++items;
    }
    used += head->spacing() * items;
    const int hintWidth = pageHint_->fontMetrics().boundingRect(pageHint_->text()).width() + 2;
    const bool hintFits = used + hintWidth <= width;
    pageHint_->setVisible(hintFits);
    title_->setToolTip(hintFits ? QString() : pageHint_->text());

    // 页脚：图例总在；其后按宽度依次放「正常值不着色」和队列全文，放不下换简写，再放不下就只在提示里。
    QBoxLayout *foot = qobject_cast<QBoxLayout *>(footer_->layout());
    const QMargins footMargins = foot->contentsMargins();
    int legend = footMargins.left() + footMargins.right();
    for (int i = 0; i < legendItems_.size(); ++i) {
        legend += legendItems_.at(i)->sizeHint().width() + foot->spacing();
    }
    const QFontMetrics metrics(queueLabel_->font());
    const int note = legendNote_->sizeHint().width() + foot->spacing();
    const int full = metrics.boundingRect(queueFull_).width() + 2;
    const int compact = metrics.boundingRect(queueCompact_).width() + 2;
    bool showNote = true;
    QString queue = queueFull_;
    if (legend + note + full > width) {
        showNote = false;
        if (legend + full > width) {
            queue = legend + compact <= width ? queueCompact_ : QString();
        }
    }
    legendNote_->setVisible(showNote);
    queueLabel_->setText(queue);
    queueLabel_->setVisible(!queue.isEmpty());
    footer_->setToolTip(queueFull_);
}

void RealtimePage::onTabChanged(int index)
{
    if (index < 0 || index >= tab_.size()) {
        return;
    }
    pageHint_->setText(tab_.at(index).hint);
    if (filterEdit_->text() != tab_.at(index).filter) {
        filterEdit_->setText(tab_.at(index).filter);
    }
    refreshSummary();
    fitChromeToWidth();
    QTimer::singleShot(0, this, [this]() {
        this->tightenStrip(this->bindingView_, 5, 1);
        this->tightenStrip(this->commandView_, 4, 2);
    });
}

void RealtimePage::onFilterEdited(const QString &text)
{
    setFilter(tabs_->currentIndex(), text);
}

void RealtimePage::onPauseToggled(bool paused)
{
    paused_ = paused;
    pauseButton_->setText(paused ? tr("继续刷新") : tr("暂停刷新"));
    updateTimer();
}

void RealtimePage::scheduleSummary()
{
    if (!summaryTimer_->isActive()) {
        summaryTimer_->start();
    }
}

/* 页头摘要：当前页共几点（过滤后写「显示 m / 共 n」），越限几条、品质异常几点；没有该概念的页不显示。 */
void RealtimePage::refreshSummary()
{
    const int index = tabs_->currentIndex();
    if (index < 0 || index >= tab_.size()) {
        return;
    }
    const Tab &tab = tab_.at(index);
    const int total = tab.model->rowCount();
    const int shown = tab.proxy->rowCount();
    const bool records = tab.kind == TableKind::BreakLimit;
    if (shown == total) {
        countLabel_->setText(records ? tr("共 %1 条").arg(total) : tr("共 %1 点").arg(total));
    } else {
        countLabel_->setText(records ? tr("显示 %1 / 共 %2 条").arg(shown).arg(total)
                                     : tr("显示 %1 / 共 %2 点").arg(shown).arg(total));
    }

    alarmChip_->setVisible(tab.model->hasAlarmColumn());
    if (tab.model->hasAlarmColumn()) {
        const int alarms = tab.model->alarmRowCount();
        const ui::StatusTone tone = alarms > 0 ? ui::StatusTone::Alarm : ui::StatusTone::Normal;
        alarmLamp_->setTone(tone, true);
        alarmLabel_->setText(records ? tr("未恢复 %1").arg(alarms) : tr("越限 %1").arg(alarms));
        setInk(alarmLabel_, ui::StatusColors::foreground(tone, true));
    }
    invalidChip_->setVisible(tab.model->hasQualityColumn());
    if (tab.model->hasQualityColumn()) {
        const int invalid = tab.model->invalidRowCount();
        const ui::StatusTone tone = invalid > 0 ? ui::StatusTone::CommBreak : ui::StatusTone::Normal;
        invalidLamp_->setTone(tone, true);
        invalidLabel_->setText(tr("品质异常 %1").arg(invalid));
        setInk(invalidLabel_, ui::StatusColors::foreground(tone, true));
    }
}

void RealtimePage::refreshQueues()
{
    const QueueStats stats = store_->stats();
    const int dropped = stats.ycDropped + stats.yxDropped + stats.soeDropped + stats.commandDropped;
    QString last = tr("无");
    if (stats.hasLastSoe) {
        last = tr("遥信 %1，值 %2，毫秒 %3").arg(stats.lastSoeId).arg(stats.lastSoeValue).arg(stats.lastSoeMsec);
    }
    queueFull_ = tr("队列 遥测 %1/%5 · 遥信 %2/%5 · 事件顺序 %3/%5 · 命令 %4/%5 · 丢弃 %6 · 最近事件：%7")
                     .arg(stats.ycDepth)
                     .arg(stats.yxDepth)
                     .arg(stats.soeDepth)
                     .arg(stats.commandDepth)
                     .arg(stats.cap)
                     .arg(dropped)
                     .arg(last);
    queueCompact_ = tr("队列 %1·%2·%3·%4/%5 丢弃 %6")
                        .arg(stats.ycDepth)
                        .arg(stats.yxDepth)
                        .arg(stats.soeDepth)
                        .arg(stats.commandDepth)
                        .arg(stats.cap)
                        .arg(dropped);
    queueLabel_->setToolTip(tr("丢弃：遥测 %1，遥信 %2，事件顺序 %3，命令 %4")
                                .arg(stats.ycDropped)
                                .arg(stats.yxDropped)
                                .arg(stats.soeDropped)
                                .arg(stats.commandDropped));
    fitChromeToWidth();
}

void RealtimePage::refreshActions()
{
    if (actionBox_ == 0) {
        return;
    }
    actionBox_->blockSignals(true);
    actionBox_->clear();
    const QModelIndex current = tab_.at(kControlTab).view->currentIndex();
    const bool selected = current.isValid() || tab_.at(kControlTab).view->selectionModel()->hasSelection();
    selectButton_->setEnabled(selected);
    executeButton_->setEnabled(selected);
    cancelButton_->setEnabled(selected);
    actionBox_->setEnabled(selected);
    if (!selected) {
        commandTarget_->setText(tr("未选择遥控"));
        actionBox_->blockSignals(false);
        return;
    }
    const QModelIndexList rows = tab_.at(kControlTab).view->selectionModel()->selectedRows();
    const QModelIndex chosen = current.isValid() ? current : rows.value(0);
    const int row = tab_.at(kControlTab).proxy->mapToSource(chosen).row();
    const QString name = store_->cellByName(TableKind::Control, row, "CTRLSIGNALNAME").toString();
    const qint64 id = store_->cellByName(TableKind::Control, row, "CTRLSIGNALID").toLongLong();
    commandTarget_->setText(tr("当前：%1（%2）").arg(name).arg(id));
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
    refreshSummary();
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
        split->setStretchFactor(0, 1);
        split->setStretchFactor(1, 0);
        const int width = qMax(split->width(), kCenterMin + kRailMin + kMargin);
        const int center = qMax(kCenterMin, width - kRailStart - split->handleWidth());
        split->setSizes(QList<int>() << center << kRailStart);
    }
}

void RealtimePage::tightenStrip(QTableView *view, int maxRows, int minRows)
{
    if (view == 0 || view->model() == 0) {
        return;
    }
    applyRowHeight(view);
    const int rows = qBound(minRows, view->model()->rowCount(), maxRows);
    const int header = qMax(view->horizontalHeader()->sizeHint().height(), view->fontMetrics().height() + 8);
    const int rowHeight = view->fontMetrics().height() + 6;
    const int bar = view->style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int frame = view->frameWidth() * 2;
    const int height = header + rowHeight * rows + bar + frame + 2;
    view->setMinimumHeight(height);
    view->setMaximumHeight(height);
}

QScrollArea *RealtimePage::makeRail(QWidget *parent, QVBoxLayout **layout)
{
    QWidget *body = new QWidget(parent);
    body->setObjectName(QStringLiteral("realtimeRailRightBody"));
    fillPanel(body);
    *layout = new QVBoxLayout(body);
    (*layout)->setContentsMargins(kMargin * 3, kMargin * 3, kMargin * 3, kMargin * 3);
    (*layout)->setSpacing(kMargin * 2);

    QScrollArea *area = new QScrollArea(parent);
    area->setObjectName(QStringLiteral("realtimeRailRight"));
    area->setWidget(body);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    area->setMinimumWidth(kRailMin);
    area->setMaximumWidth(kRailMax);
    area->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    fillPanel(area);
    return area;
}

void RealtimePage::fillActions(QVBoxLayout *layout)
{
    QWidget *body = layout->parentWidget();
    layout->addWidget(caption(tr("遥控操作"), body));
    commandTarget_ = new arp::ui::WrapLabel(tr("未选择遥控"), body);
    commandTarget_->setObjectName(QStringLiteral("commandTarget"));
    layout->addWidget(commandTarget_);

    QLabel *actionCaption = new QLabel(tr("动作"), body);
    setInk(actionCaption, ui::Palette::muted());
    layout->addWidget(actionCaption);
    actionBox_ = new QComboBox(body);
    actionBox_->setObjectName(QStringLiteral("actionBox"));
    actionBox_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    actionBox_->setMinimumContentsLength(2);
    actionBox_->setMinimumWidth(0);
    layout->addWidget(actionBox_);

    selectButton_ = new QPushButton(tr("选择"), body);
    executeButton_ = new QPushButton(tr("执行"), body);
    cancelButton_ = new QPushButton(tr("撤销"), body);
    selectButton_->setObjectName(QStringLiteral("selectButton"));
    executeButton_->setObjectName(QStringLiteral("executeButton"));
    cancelButton_->setObjectName(QStringLiteral("cancelButton"));
    styleRealtimeButton(selectButton_, RealtimeButtonRole::Select);
    styleRealtimeButton(executeButton_, RealtimeButtonRole::Execute);
    styleRealtimeButton(cancelButton_, RealtimeButtonRole::Cancel);
    QPushButton *buttons[] = {selectButton_, executeButton_, cancelButton_};
    const int height = fontMetrics().height() + kMargin * 3;
    for (int i = 0; i < 3; ++i) {
        buttons[i]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        buttons[i]->setMinimumHeight(height);
        layout->addWidget(buttons[i]);
    }

    commandHint_ = new arp::ui::WrapLabel(tr("未选择遥控。"), body);
    commandHint_->setObjectName(QStringLiteral("commandHint"));
    layout->addWidget(commandHint_);
    QLabel *note = new arp::ui::WrapLabel(tr("选择、执行和撤销只记入命令队列，不直接下发到装置。"), body);
    note->setObjectName(QStringLiteral("commandNote"));
    setInk(note, ui::Palette::muted());
    layout->addWidget(note);
}

QWidget *RealtimePage::makePlainTab(int index)
{
    QWidget *page = new QWidget(tabs_);
    pageLayout(page)->addWidget(tab_.at(index).view);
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
    mainLayout->addWidget(caption(tr("命令队列"), main));

    CommandTraceModel *traceModel = new CommandTraceModel(store_, this);
    commandView_ = new QTableView(main);
    commandView_->setObjectName(QStringLiteral("commandView"));
    commandView_->setModel(traceModel);
    configureTable(commandView_);
    commandView_->setSortingEnabled(false);
    mainLayout->addWidget(commandView_, 0);
    main->setMinimumWidth(kCenterMin);

    QVBoxLayout *railLayout = 0;
    QScrollArea *rail = makeRail(page, &railLayout);
    fillActions(railLayout);
    railLayout->addStretch(1);

    QSplitter *split = new QSplitter(Qt::Horizontal, page);
    split->setObjectName(QStringLiteral("realtimeSplit"));
    split->setHandleWidth(kMargin);
    split->setChildrenCollapsible(false);
    split->addWidget(main);
    split->addWidget(rail);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 0);
    split->setSizes(QList<int>() << 840 << kRailStart);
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

    bindingView_ = new QTableView(page);
    bindingView_->setObjectName(QStringLiteral("bindingView"));
    bindingView_->setModel(bindingProxy);
    configureTable(bindingView_);

    QWidget *bar = new QWidget(page);
    QHBoxLayout *barLayout = new QHBoxLayout(bar);
    barLayout->setContentsMargins(0, kMargin, 0, 0);
    barLayout->setSpacing(kMargin * 2);
    barLayout->addWidget(caption(tr("信号绑定"), bar));
    QLineEdit *bindingEdit = new QLineEdit(bar);
    bindingEdit->setObjectName(QStringLiteral("bindingFilter"));
    bindingEdit->setPlaceholderText(tr("过滤绑定：输入标识或名称"));
    bindingEdit->setClearButtonEnabled(true);
    bindingEdit->setMinimumWidth(fontMetrics().averageCharWidth() * 20);
    connect(bindingEdit, &QLineEdit::textChanged, bindingProxy, &QSortFilterProxyModel::setFilterFixedString);
    connect(bindingEdit, &QLineEdit::textChanged, this, [this]() { this->tightenStrip(this->bindingView_, 5, 1); });
    barLayout->addWidget(bindingEdit);
    barLayout->addStretch(1);

    QVBoxLayout *layout = pageLayout(page);
    layout->addWidget(tab_.at(index).view, 1);
    layout->addWidget(bar);
    layout->addWidget(bindingView_, 0);
    return page;
}

bool RealtimePage::submitStep(CommandStep step)
{
    const QModelIndex current = tab_.at(kControlTab).view->currentIndex();
    if (!current.isValid()) {
        commandHint_->setText(tr("先选中一条遥控。"));
        return false;
    }
    const int row = tab_.at(kControlTab).proxy->mapToSource(current).row();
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
