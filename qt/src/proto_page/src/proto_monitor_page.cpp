#include "arp/proto_page/proto_monitor_page.h"

#include "arp/proto_debug/monitor_subscriber.h"
#include "arp/proto_page/demo_seed_data.h"
#include "arp/proto_page/monitor_filter_bar.h"
#include "arp/proto_page/monitor_port_tree.h"
#include "arp/proto_page/monitor_record_detail.h"
#include "arp/proto_page/monitor_record_file.h"
#include "arp/proto_page/monitor_table_model.h"
#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/proto_page/record_bridge.h"
#include "arp/proto_page/record_field_parser.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDialog>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QShortcut>
#include <QSplitter>
#include <QTableView>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <cctype>
#include <utility>

namespace arp {
namespace proto_page {
namespace {

// 超出上限时一次多丢十分之一：不在每条新报文到来时都整表重排。
const int kTrimStep = ProtoMonitorPage::kRecordLimit / 10;
const char kColumnsKey[] = "protoMonitor/shownColumns";
// 页面宽度不到这么多个平均字宽时算窄：端口树收起，解析与原文上下排。
const int kNarrowChars = 120;

QToolButton *toolButton(QWidget *parent, const char *name, const QString &text, ui::IconKind icon) {
    QToolButton *button = new QToolButton(parent);
    button->setObjectName(QLatin1String(name));
    button->setText(text);
    button->setIcon(ui::Icons::icon(icon));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    return button;
}

/* 十六进制串：去掉空格后只剩成对的十六进制数字；返回大写的去空格串，不是时返回空。 */
QByteArray hexNeedle(const QString &text) {
    QString compact = text;
    compact.remove(QLatin1Char(' '));
    if (compact.isEmpty() || compact.size() % 2 != 0) {
        return QByteArray();
    }
    for (int i = 0; i < compact.size(); ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(compact.at(i).toLatin1()))) {
            return QByteArray();
        }
    }
    return compact.toUpper().toLatin1();
}

bool rawContains(const QByteArray &raw, const QByteArray &needle) {
    const QByteArray hex = raw.toHex().toUpper();
    for (int at = hex.indexOf(needle); at >= 0; at = hex.indexOf(needle, at + 1)) {
        if (at % 2 == 0) {
            return true;
        }
    }
    return false;
}

/* 端口信息 = 宿主给的（名称、所属节点和板卡）叠上监视通道报来的状态（通断、断开起始、累计收发），
 * 再写上前置报没报（连着前置时这一回连上以后报过状态的算报了）。宿主的端口表是只读的，状态由页面
 * 自己记一份。 */
class MergedPortDirectory : public PortDirectory {
public:
    void setBase(const PortDirectory *base) { m_base = base; }
    /* 连上、断开前置时调：这一回连上以后报过的重新记。 */
    void setLive(bool live) {
        m_live = live;
        m_reported.clear();
    }
    void setStatus(const proto_debug::PortStatus &status) {
        m_statuses.insert(status.portId, status);
        if (m_live) {
            m_reported.insert(status.portId);
        }
    }
    bool portInfo(qint64 portId, PortInfo *info) const override {
        const bool named = m_base != nullptr && m_base->portInfo(portId, info);
        QHash<qint64, proto_debug::PortStatus>::const_iterator it = m_statuses.constFind(portId);
        if (!named && it == m_statuses.constEnd()) {
            return false;
        }
        info->run = m_reported.contains(portId)
                        ? PortRun::Reported
                        : (m_live ? PortRun::NotReported : PortRun::Unknown);
        if (it == m_statuses.constEnd()) {
            return true;
        }
        switch (it.value().link) {
            case proto_debug::kPortLinkUp:
                info->link = PortLink::Up;
                break;
            case proto_debug::kPortLinkDown:
                info->link = PortLink::Down;
                break;
            case proto_debug::kPortLinkUnknown:
                info->link = PortLink::Unknown;
                break;
        }
        info->downSince = it.value().downSince;
        if (it.value().receivedTotal >= 0) {
            info->receivedTotal = it.value().receivedTotal;
        }
        if (it.value().sentTotal >= 0) {
            info->sentTotal = it.value().sentTotal;
        }
        return true;
    }

    QList<qint64> portIds() const override {
        return m_base != nullptr ? m_base->portIds() : QList<qint64>();
    }

private:
    const PortDirectory *m_base = nullptr;
    QHash<qint64, proto_debug::PortStatus> m_statuses;
    QSet<qint64> m_reported;
    bool m_live = false;
};

void trimFront(MonitorRecordList *records, int *dropped) {
    if (records->size() <= ProtoMonitorPage::kRecordLimit) {
        return;
    }
    const int count = records->size() - ProtoMonitorPage::kRecordLimit + kTrimStep;
    records->remove(0, count);
    if (dropped != nullptr) {
        *dropped += count;
    }
}

}  // namespace

ProtoMonitorPage::ProtoMonitorPage(QWidget *parent)
    : QWidget(parent),
      m_filterBar(nullptr),
      m_tree(nullptr),
      m_detail(nullptr),
      m_model(new MonitorTableModel(this)),
      m_table(nullptr),
      m_split(nullptr),
      m_tableSplit(nullptr),
      m_sideToggle(nullptr),
      m_pause(nullptr),
      m_backToLive(nullptr),
      m_findEdit(nullptr),
      m_autoScroll(nullptr),
      m_status(nullptr),
      m_sourceLabel(nullptr),
      m_countLabel(nullptr),
      m_linkTimer(new QTimer(this)),
      m_subscriber(nullptr),
      m_merged(new MergedPortDirectory),
      m_settings(nullptr),
      m_newSinceStop(0),
      m_droppedWhilePaused(0),
      m_attached(false),
      m_paused(false),
      m_fileMode(false),
      m_quiet(false),
      m_narrow(false),
      m_columnsSized(false) {
    setObjectName(QStringLiteral("ProtoMonitorPage"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap);
    layout->addWidget(buildToolbar());
    layout->addWidget(buildBody(), 1);
    bindTable();
    m_model->setPortDirectory(m_merged.get());
    m_tree->setPortDirectory(m_merged.get());
    m_linkTimer->setInterval(1000);
    connect(m_linkTimer, &QTimer::timeout, m_tree, &MonitorPortTree::refreshLinks);
    m_linkTimer->start();
    rebuildFilteredView();
    refreshPauseButton();
}

ProtoMonitorPage::~ProtoMonitorPage() {}

QWidget *ProtoMonitorPage::buildToolbar() {
    QWidget *bar = new QWidget(this);
    bar->setObjectName(QStringLiteral("MonitorToolbar"));
    QHBoxLayout *row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(ui::Metrics::gap());
    m_sideToggle = new QToolButton(bar);
    m_sideToggle->setObjectName(QStringLiteral("monitor.sideToggle"));
    m_sideToggle->setIcon(ui::Icons::icon(ui::IconKind::Folder));
    m_sideToggle->setCheckable(true);
    m_sideToggle->setChecked(true);
    m_sideToggle->setToolTip(tr("显示或收起端口"));
    m_pause = toolButton(bar, "monitor.pause", tr("暂停"), ui::IconKind::Pause);
    m_pause->setCheckable(true);
    QToolButton *clear = toolButton(bar, "monitor.clear", tr("清空"), ui::IconKind::Delete);
    QToolButton *save = toolButton(bar, "monitor.save", tr("保存"), ui::IconKind::Save);
    save->setPopupMode(QToolButton::InstantPopup);
    QMenu *saveMenu = new QMenu(save);
    saveMenu->addAction(tr("当前显示存为文本…"), this,
                        [this]() { chooseSave(SaveScope::Shown, SaveFormat::Text); });
    saveMenu->addAction(tr("当前显示存为 CSV…"), this,
                        [this]() { chooseSave(SaveScope::Shown, SaveFormat::Csv); });
    saveMenu->addSeparator();
    saveMenu->addAction(tr("全部存为文本…"), this,
                        [this]() { chooseSave(SaveScope::All, SaveFormat::Text); });
    saveMenu->addAction(tr("全部存为 CSV…"), this,
                        [this]() { chooseSave(SaveScope::All, SaveFormat::Csv); });
    save->setMenu(saveMenu);
    QToolButton *open = toolButton(bar, "monitor.open", tr("打开文件…"), ui::IconKind::Open);
    m_backToLive = toolButton(bar, "monitor.backToLive", tr("回到接收"), ui::IconKind::Reload);
    m_backToLive->setVisible(false);
    QLabel *findLabel = new QLabel(tr("查找"), bar);
    m_findEdit = new QLineEdit(bar);
    m_findEdit->setObjectName(QStringLiteral("monitor.find"));
    m_findEdit->setPlaceholderText(tr("文字或十六进制，如 68 0E"));
    m_findEdit->setClearButtonEnabled(true);
    findLabel->setBuddy(m_findEdit);
    QToolButton *previous = new QToolButton(bar);
    previous->setObjectName(QStringLiteral("monitor.findPrevious"));
    previous->setArrowType(Qt::UpArrow);
    previous->setToolTip(tr("上一个"));
    QToolButton *next = new QToolButton(bar);
    next->setObjectName(QStringLiteral("monitor.findNext"));
    next->setArrowType(Qt::DownArrow);
    next->setToolTip(tr("下一个"));
    m_autoScroll = new QCheckBox(tr("自动滚动"), bar);
    m_autoScroll->setObjectName(QStringLiteral("monitor.autoScroll"));
    m_autoScroll->setChecked(true);

    row->addWidget(m_sideToggle);
    row->addWidget(m_pause);
    row->addWidget(clear);
    row->addWidget(save);
    row->addWidget(open);
    row->addWidget(m_backToLive);
    row->addSpacing(ui::Metrics::gap() * 3);
    row->addWidget(findLabel);
    row->addWidget(m_findEdit, 1);
    row->addWidget(previous);
    row->addWidget(next);
    row->addSpacing(ui::Metrics::gap() * 3);
    row->addWidget(m_autoScroll);

    connect(m_sideToggle, &QToolButton::toggled, this,
            [this](bool shown) { m_tree->setVisible(shown); });
    connect(m_pause, &QToolButton::toggled, this, &ProtoMonitorPage::setPaused);
    connect(clear, &QToolButton::clicked, this, &ProtoMonitorPage::clearRecords);
    connect(open, &QToolButton::clicked, this, &ProtoMonitorPage::chooseOpen);
    connect(m_backToLive, &QToolButton::clicked, this, &ProtoMonitorPage::backToLive);
    connect(m_findEdit, &QLineEdit::returnPressed, this,
            [this]() { find(m_findEdit->text(), true); });
    connect(previous, &QToolButton::clicked, this, [this]() { find(m_findEdit->text(), false); });
    connect(next, &QToolButton::clicked, this, [this]() { find(m_findEdit->text(), true); });
    connect(m_autoScroll, &QCheckBox::toggled, this, &ProtoMonitorPage::setAutoScroll);
    QShortcut *findKey = new QShortcut(QKeySequence::Find, this);
    findKey->setContext(Qt::WidgetWithChildrenShortcut);
    connect(findKey, &QShortcut::activated, this, [this]() {
        m_findEdit->setFocus();
        m_findEdit->selectAll();
    });
    QShortcut *nextKey = new QShortcut(QKeySequence::FindNext, this);
    nextKey->setContext(Qt::WidgetWithChildrenShortcut);
    connect(nextKey, &QShortcut::activated, this, [this]() { find(m_findEdit->text(), true); });
    QShortcut *prevKey = new QShortcut(QKeySequence::FindPrevious, this);
    prevKey->setContext(Qt::WidgetWithChildrenShortcut);
    connect(prevKey, &QShortcut::activated, this, [this]() { find(m_findEdit->text(), false); });
    return bar;
}

QWidget *ProtoMonitorPage::buildBody() {
    m_split = new QSplitter(Qt::Horizontal, this);
    m_split->setObjectName(QStringLiteral("MonitorSplit"));
    m_tree = new MonitorPortTree(m_split);
    QWidget *right = new QWidget(m_split);
    QVBoxLayout *column = new QVBoxLayout(right);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(ui::Metrics::gap());
    m_filterBar = new MonitorFilterBar(right);
    column->addWidget(m_filterBar);
    m_tableSplit = new QSplitter(Qt::Vertical, right);
    m_tableSplit->setObjectName(QStringLiteral("MonitorTableSplit"));
    m_table = new QTableView(m_tableSplit);
    m_detail = new MonitorRecordDetail(m_tableSplit);
    m_detail->setVisible(false);
    m_tableSplit->addWidget(m_table);
    m_tableSplit->addWidget(m_detail);
    m_tableSplit->setStretchFactor(0, 11);
    m_tableSplit->setStretchFactor(1, 9);
    column->addWidget(m_tableSplit, 1);

    QHBoxLayout *statusRow = new QHBoxLayout;
    statusRow->setSpacing(ui::Metrics::gap() * 3);
    m_status = new QToolButton(right);
    m_status->setObjectName(QStringLiteral("monitor.status"));
    m_status->setAutoRaise(true);
    m_status->setVisible(false);
    m_sourceLabel = new QLabel(right);
    m_sourceLabel->setObjectName(QStringLiteral("MonitorSourceLabel"));
    m_sourceLabel->hide();
    m_countLabel = new QLabel(right);
    m_countLabel->setObjectName(QStringLiteral("MonitorCountLabel"));
    statusRow->addWidget(m_status);
    statusRow->addStretch(1);
    statusRow->addWidget(m_sourceLabel);
    statusRow->addWidget(m_countLabel);
    column->addLayout(statusRow);

    m_split->addWidget(m_tree);
    m_split->addWidget(right);
    m_split->setStretchFactor(0, 0);
    m_split->setStretchFactor(1, 1);
    // 端口树采用紧凑层级缩进，左栏约 40 字宽兼顾端口名与计数，同时让主表六列与下方解析区同屏无裁切。
    const int chars = fontMetrics().averageCharWidth();
    m_split->setSizes(QList<int>() << chars * 40 << chars * 132);

    connect(m_filterBar, &MonitorFilterBar::filterChanged, this,
            &ProtoMonitorPage::rebuildFilteredView);
    connect(m_tree, &MonitorPortTree::selectionChanged, this,
            &ProtoMonitorPage::rebuildFilteredView);
    connect(m_status, &QToolButton::clicked, this, [this]() {
        setPaused(false);
        m_findMiss.clear();
        setAutoScroll(true);
    });
    return m_split;
}

// 每条报文一行，行高 1.4 倍字高，斑马纹，不折行；放不下的格子悬停看全文。
void ProtoMonitorPage::bindTable() {
    m_table->setObjectName(QStringLiteral("MonitorTableView"));
    m_table->setModel(m_model);
    m_table->setAlternatingRowColors(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() * 7 / 5);
    QHeaderView *header = m_table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::Interactive);
    header->setStretchLastSection(false);
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    for (int column = 0; column < MonitorTableModel::kColCount; ++column) {
        m_table->setColumnHidden(column, MonitorTableModel::hiddenByDefault(column));
    }
    connect(header, &QHeaderView::customContextMenuRequested, this,
            &ProtoMonitorPage::showHeaderMenu);
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &ProtoMonitorPage::onSelectionChanged);
    connect(m_table->verticalScrollBar(), &QScrollBar::valueChanged, this,
            &ProtoMonitorPage::onUserScrolled);
    connect(m_table, &QTableView::doubleClicked, this,
            [this](const QModelIndex &index) { openRecordWindow(index.row()); });
}

MonitorTableModel *ProtoMonitorPage::tableModel() const { return m_model; }

MonitorPortTree *ProtoMonitorPage::portTree() const { return m_tree; }

MonitorFilterBar *ProtoMonitorPage::filterBar() const { return m_filterBar; }

MonitorRecordDetail *ProtoMonitorPage::detail() const { return m_detail; }

void ProtoMonitorPage::attachLive(const QString &channelName) {
    m_attached = true;
    if (channelName.isEmpty()) {
        refreshSource();
        return;
    }
    if (m_subscriber == nullptr) {
        m_subscriber = new proto_debug::MonitorSubscriber(this);
        connect(
            m_subscriber, &proto_debug::MonitorSubscriber::recordsReceived, this,
            [this](const QVector<proto_debug::DebugRecord> &records) { appendRecords(records); });
        connect(m_subscriber, &proto_debug::MonitorSubscriber::connectedChanged, this,
                &ProtoMonitorPage::onLiveConnected);
        connect(m_subscriber, &proto_debug::MonitorSubscriber::portStatusReceived, this,
                &ProtoMonitorPage::onPortStatus);
    }
    onLiveConnected(false);
    m_subscriber->start(channelName);
}

bool ProtoMonitorPage::liveConnected() const {
    return m_subscriber != nullptr && m_subscriber->isConnected();
}

/* 连上、断开前置：端口树重写哪些口前置没报（断开时都不知道）。 */
void ProtoMonitorPage::onLiveConnected(bool connected) {
    static_cast<MergedPortDirectory *>(m_merged.get())->setLive(connected);
    m_tree->refreshLinks();
    refreshSource();
}

/* 来源：看文件时写文件名；接了通道写连没连上；没给通道（没有接入实时库）写明没有来源。 */
void ProtoMonitorPage::refreshSource() {
    m_sourceLabel->setVisible(m_fileMode || m_attached);
    if (m_fileMode) {
        m_sourceLabel->setText(ProtoPageUi::fileSourceText(m_fileName));
        ui::StatusColors::apply(m_sourceLabel, ui::StatusTone::Normal);
    } else if (m_subscriber != nullptr) {
        const bool connected = liveConnected();
        m_sourceLabel->setText(ProtoPageUi::sourceText(connected));
        ui::StatusColors::apply(m_sourceLabel,
                                connected ? ui::StatusTone::Normal : ui::StatusTone::CommBreak);
    } else {
        m_sourceLabel->setText(ProtoPageUi::noSourceText());
        ui::StatusColors::apply(m_sourceLabel, ui::StatusTone::CommBreak);
    }
}

void ProtoMonitorPage::setSettings(QSettings *settings) {
    m_settings = settings;
    m_filterBar->setSettings(settings);
    restoreColumns();
    rebuildFilteredView();
}

void ProtoMonitorPage::setPortDirectory(std::unique_ptr<PortDirectory> directory) {
    m_directory = std::move(directory);
    static_cast<MergedPortDirectory *>(m_merged.get())->setBase(m_directory.get());
    m_model->setPortDirectory(m_merged.get());
    m_tree->setPortDirectory(m_merged.get());
    refreshDetail();
}

void ProtoMonitorPage::setFieldParser(std::unique_ptr<RecordFieldParser> parser) {
    m_parser = std::move(parser);
    m_detail->setFieldParser(m_parser.get());
    refreshDetail();
}

void ProtoMonitorPage::setReadOnlyRecords(const MonitorRecordList &records) {
    m_records = records;
    for (int i = 0; i < m_records.size(); ++i) {
        normalizeRecordForView(&m_records[i]);
    }
    trimFront(&m_records, nullptr);
    m_tree->clearCounts();
    m_tree->noteRecords(m_records);
    rebuildFilteredView();
}

/* 新报文：都计入端口树；暂停或在看文件时进缓冲，否则接到表尾。 */
void ProtoMonitorPage::appendRecords(const MonitorRecordList &records) {
    MonitorRecordList added = records;
    for (int i = 0; i < added.size(); ++i) {
        normalizeRecordForView(&added[i]);
    }
    if (m_paused || m_fileMode) {
        if (!m_fileMode) {
            m_tree->noteRecords(added);
        }
        m_pending += added;
        trimFront(&m_pending, &m_droppedWhilePaused);
        refreshPauseButton();
        refreshStatus();
        return;
    }
    m_tree->noteRecords(added);
    acceptRecords(added);
}

void ProtoMonitorPage::acceptRecords(const MonitorRecordList &records) {
    m_records += records;
    if (m_records.size() > kRecordLimit) {
        trimFront(&m_records, nullptr);
        rebuildFilteredView();
        return;
    }
    const MonitorRecordList shown = filterRecords(records, currentFilter());
    if (!shown.isEmpty()) {
        const int firstNewRow = m_model->rowCount();
        m_model->appendRecords(shown);
        if (autoScroll()) {
            scrollToBottomQuietly();
        } else {
            m_newSinceStop += shown.size();
        }
        if (!m_columnsSized) {
            fitColumns();
        } else {
            // 增量追加仅按本次新加入行的显示文本评估是否需要放宽非解析列，避免每批全表扫描触发 O(N²) 卡顿。
            QHeaderView *header = m_table->horizontalHeader();
            const QFontMetrics fm = m_table->fontMetrics();
            const int pad = fm.averageCharWidth() * 3 + 16;
            bool widened = false;
            int others = 0;
            for (int col = 0; col < m_model->columnCount(); ++col) {
                if (col == MonitorTableModel::kColParse || m_table->isColumnHidden(col)) {
                    continue;
                }
                int width = header->sectionSize(col);
                for (int r = 0; r < shown.size(); ++r) {
                    const QString cellText =
                        m_model->data(m_model->index(firstNewRow + r, col), Qt::DisplayRole)
                            .toString();
                    width = qMax(width, fm.horizontalAdvance(cellText) + pad);
                }
                if (width > header->sectionSize(col)) {
                    header->resizeSection(col, width);
                    widened = true;
                }
                others += width;
            }
            if (widened) {
                const int chars = fm.averageCharWidth();
                const int minParse =
                    qMax(chars * 24, header->sectionSizeHint(MonitorTableModel::kColParse));
                header->resizeSection(MonitorTableModel::kColParse,
                                      qMax(minParse, m_table->viewport()->width() - others));
            }
        }
    }
    updateCount();
    refreshStatus();
}

void ProtoMonitorPage::loadDemoRecords() {
    if (!m_directory) {
        setPortDirectory(buildDemoPortDirectory());
    }
    setReadOnlyRecords(buildDemoMonitorRecords());
}

void ProtoMonitorPage::clearRecords() {
    m_records.clear();
    m_pending.clear();
    m_droppedWhilePaused = 0;
    m_newSinceStop = 0;
    m_findMiss.clear();
    m_columnsSized = false;
    m_tree->clearCounts();
    rebuildFilteredView();
    refreshPauseButton();
}

int ProtoMonitorPage::recordCount() const { return m_records.size(); }

void ProtoMonitorPage::setPaused(bool paused) {
    if (m_fileMode || paused == m_paused) {
        m_pause->setChecked(m_paused);
        return;
    }
    m_paused = paused;
    m_pause->setChecked(paused);
    if (!paused) {
        const MonitorRecordList pending = m_pending;
        m_pending.clear();
        m_droppedWhilePaused = 0;
        acceptRecords(pending);
    }
    refreshPauseButton();
    refreshStatus();
}

bool ProtoMonitorPage::isPaused() const { return m_paused; }

int ProtoMonitorPage::pendingCount() const { return m_pending.size(); }

void ProtoMonitorPage::refreshPauseButton() {
    m_pause->setEnabled(!m_fileMode);
    m_pause->setText(m_paused ? tr("继续（新 %1 条）").arg(m_pending.size()) : tr("暂停"));
}

void ProtoMonitorPage::setAutoScroll(bool on) {
    if (m_autoScroll->isChecked() != on) {
        m_autoScroll->setChecked(on);
        return;
    }
    if (on) {
        m_newSinceStop = 0;
        scrollToBottomQuietly();
    }
    refreshStatus();
}

bool ProtoMonitorPage::autoScroll() const { return m_autoScroll->isChecked(); }

int ProtoMonitorPage::newSinceStop() const { return m_newSinceStop; }

void ProtoMonitorPage::scrollToBottomQuietly() {
    m_quiet = true;
    m_table->scrollToBottom();
    m_quiet = false;
}

/* 用户往上翻：取消自动滚动，停在这里。 */
void ProtoMonitorPage::onUserScrolled(int value) {
    if (!m_quiet && autoScroll() && value < m_table->verticalScrollBar()->maximum()) {
        setAutoScroll(false);
    }
}

/* 用户选中一行：取消自动滚动，下方显示这条的解析与原文。 */
void ProtoMonitorPage::onSelectionChanged() {
    if (!m_quiet && autoScroll() && m_table->selectionModel()->hasSelection()) {
        setAutoScroll(false);
    }
    refreshDetail();
    refreshStatus();
}

void ProtoMonitorPage::refreshDetail() {
    const QModelIndexList rows = m_table->selectionModel()->selectedRows();
    if (rows.isEmpty()) {
        m_detail->setVisible(false);
        m_detail->clear();
        return;
    }
    const MonitorRecord record = m_model->recordAt(rows.first().row());
    m_detail->setRecord(record, recordPortLabel(record));
    m_detail->setVisible(true);
}

QString ProtoMonitorPage::statusText() const {
    return m_status->isVisible() ? m_status->text() : QString();
}

void ProtoMonitorPage::refreshStatus() {
    QString text;
    if (!m_findMiss.isEmpty()) {
        text = tr("没有找到「%1」").arg(m_findMiss);
    } else if (m_paused && m_droppedWhilePaused > 0) {
        text = tr("暂停时缓冲满了，最早的 %1 条已丢掉，点这里继续").arg(m_droppedWhilePaused);
    } else if (m_paused) {
        text = tr("已暂停，新来的 %1 条先放着，点这里继续").arg(m_pending.size());
    } else if (!autoScroll() && !m_fileMode) {
        const QModelIndexList rows = m_table->selectionModel()->selectedRows();
        const int at = rows.isEmpty() ? m_table->rowAt(0) : rows.first().row();
        text = tr("已停在第 %1 条，新报文 %2 条，点这里回到最新")
                   .arg(qMax(at, 0) + 1)
                   .arg(m_newSinceStop);
    }
    m_status->setText(text);
    m_status->setVisible(!text.isEmpty());
}

MonitorViewFilter ProtoMonitorPage::currentFilter() const {
    MonitorViewFilter filter = m_filterBar->filter();
    filter.portIds = m_tree->selectedPorts();
    filter.treeModules = m_tree->selectedModules();
    return filter;
}

void ProtoMonitorPage::rebuildFilteredView() {
    m_quiet = true;
    m_model->replaceRecords(filterRecords(m_records, currentFilter()));
    m_quiet = false;
    if (autoScroll()) {
        scrollToBottomQuietly();
    }
    fitColumns();
    updateCount();
    refreshDetail();
    refreshStatus();
}

void ProtoMonitorPage::updateCount() {
    m_countLabel->setText(tr("显示 %1 / %2 条").arg(m_model->rowCount()).arg(m_records.size()));
}

// 首次有数据时按真实内容紧凑定宽（摆脱 Qt 缺省 100px 撑宽方向/类别/长度列的问题），
// 之后只随更长内容放宽、不缩回，避免筛选或实时滚动时列宽来回跳动。
// 解析列保底至少 24 个字宽，视口多余宽度自动给解析列，让时间/方向/端口/类别/解析/长度同屏可读。
void ProtoMonitorPage::fitColumns() {
    QHeaderView *header = m_table->horizontalHeader();
    const int chars = m_table->fontMetrics().averageCharWidth();
    const int viewportW = m_table->viewport()->width();
    const bool initial = !m_columnsSized && m_model->rowCount() > 0;
    int others = 0;
    for (int column = 0; column < m_model->columnCount(); ++column) {
        if (column == MonitorTableModel::kColParse || m_table->isColumnHidden(column)) {
            continue;
        }
        const int before = header->sectionSize(column);
        m_table->resizeColumnToContents(column);
        int width = header->sectionSize(column);
        if (!initial) {
            width = qMax(before, width);
        }
        header->resizeSection(column, width);
        others += width;
    }
    if (initial) {
        m_columnsSized = true;
    }
    const int minParse = qMax(chars * 24, header->sectionSizeHint(MonitorTableModel::kColParse));
    const int remain = viewportW - others;
    header->resizeSection(MonitorTableModel::kColParse, qMax(minParse, remain));
}

/* 在解析和原文里找：文字不分大小写；像十六进制串的同时按字节在原文里找（只认字节边界）。 */
bool ProtoMonitorPage::find(const QString &text, bool forward) {
    const QString needle = text.trimmed();
    const int rows = m_model->rowCount();
    m_findMiss.clear();
    if (needle.isEmpty() || rows == 0) {
        refreshStatus();
        return false;
    }
    const QByteArray hex = hexNeedle(needle);
    const QModelIndexList selected = m_table->selectionModel()->selectedRows();
    const int current = selected.isEmpty() ? (forward ? -1 : rows) : selected.first().row();
    for (int step = 1; step <= rows; ++step) {
        const int row = ((current + (forward ? step : -step)) % rows + rows) % rows;
        const MonitorRecord &record = m_model->records().at(row);
        if (ProtoPageUi::parseText(record).contains(needle, Qt::CaseInsensitive) ||
            (!hex.isEmpty() && rawContains(record.raw, hex))) {
            m_table->selectRow(row);
            m_table->scrollTo(m_model->index(row, 0));
            refreshStatus();
            return true;
        }
    }
    m_findMiss = needle;
    refreshStatus();
    return false;
}

bool ProtoMonitorPage::saveRecords(const QString &path, SaveScope scope, SaveFormat format,
                                   QString *error) {
    const MonitorRecordList &records = scope == SaveScope::All ? m_records : m_model->records();
    if (format == SaveFormat::Csv) {
        return MonitorRecordFile::writeCsv(path, records, m_merged.get(), error);
    }
    return MonitorRecordFile::writeText(path, records, m_merged.get(), error);
}

void ProtoMonitorPage::chooseSave(SaveScope scope, SaveFormat format) {
    const bool csv = format == SaveFormat::Csv;
    const QString path = QFileDialog::getSaveFileName(
        this, tr("保存报文"), QString(), csv ? tr("CSV 文件 (*.csv)") : tr("文本文件 (*.txt)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!saveRecords(path, scope, format, &error)) {
        QMessageBox::warning(this, tr("保存报文"), error);
    }
}

bool ProtoMonitorPage::openFile(const QString &path, QString *error) {
    MonitorRecordList loaded;
    if (!MonitorRecordFile::readText(path, &loaded, error)) {
        return false;
    }
    if (!m_fileMode) {
        m_liveStash = m_records;
    }
    m_fileMode = true;
    m_records = loaded;
    m_fileName = QFileInfo(path).fileName();
    m_tree->clearCounts();
    m_tree->noteRecords(loaded);
    refreshSource();
    m_backToLive->setVisible(true);
    refreshPauseButton();
    rebuildFilteredView();
    return true;
}

void ProtoMonitorPage::chooseOpen() {
    const QString path =
        QFileDialog::getOpenFileName(this, tr("打开报文文件"), QString(), tr("文本文件 (*.txt)"));
    if (path.isEmpty()) {
        return;
    }
    QString error;
    if (!openFile(path, &error)) {
        QMessageBox::warning(this, tr("打开报文文件"), error);
    }
}

/* 回到接收：恢复打开文件前的报文，其间收到的接在后面。 */
void ProtoMonitorPage::backToLive() {
    if (!m_fileMode) {
        return;
    }
    m_fileMode = false;
    m_records = m_liveStash;
    m_liveStash.clear();
    m_tree->clearCounts();
    m_tree->noteRecords(m_records);
    m_tree->noteRecords(m_pending);
    m_backToLive->setVisible(false);
    refreshSource();
    rebuildFilteredView();
    if (!m_paused) {
        const MonitorRecordList pending = m_pending;
        m_pending.clear();
        acceptRecords(pending);
    }
    refreshPauseButton();
}

bool ProtoMonitorPage::showingFile() const { return m_fileMode; }

void ProtoMonitorPage::setColumnShown(int column, bool shown) {
    if (column < 0 || column >= MonitorTableModel::kColCount) {
        return;
    }
    m_table->setColumnHidden(column, !shown);
    if (shown) {
        fitColumns();
    }
    saveColumns();
}

bool ProtoMonitorPage::columnShown(int column) const { return !m_table->isColumnHidden(column); }

/* 表头右键：勾选显示哪些列。时间和解析总是显示。 */
void ProtoMonitorPage::showHeaderMenu(const QPoint &pos) {
    QMenu menu(this);
    for (int column = 0; column < MonitorTableModel::kColCount; ++column) {
        if (column == MonitorTableModel::kColTime || column == MonitorTableModel::kColParse) {
            continue;
        }
        QAction *action = menu.addAction(m_model->headerData(column, Qt::Horizontal).toString());
        action->setCheckable(true);
        action->setChecked(columnShown(column));
        connect(action, &QAction::toggled, this,
                [this, column](bool shown) { setColumnShown(column, shown); });
    }
    menu.exec(m_table->horizontalHeader()->mapToGlobal(pos));
}

void ProtoMonitorPage::saveColumns() const {
    if (m_settings == nullptr) {
        return;
    }
    QStringList shown;
    for (int column = 0; column < MonitorTableModel::kColCount; ++column) {
        if (columnShown(column)) {
            shown << QString::number(column);
        }
    }
    m_settings->setValue(QLatin1String(kColumnsKey), shown);
}

void ProtoMonitorPage::restoreColumns() {
    if (m_settings == nullptr || !m_settings->contains(QLatin1String(kColumnsKey))) {
        return;
    }
    const QStringList shown = m_settings->value(QLatin1String(kColumnsKey)).toStringList();
    for (int column = 0; column < MonitorTableModel::kColCount; ++column) {
        const bool always =
            column == MonitorTableModel::kColTime || column == MonitorTableModel::kColParse;
        m_table->setColumnHidden(column, !always && !shown.contains(QString::number(column)));
    }
}

QWidget *ProtoMonitorPage::openRecordWindow(int row) {
    if (row < 0 || row >= m_model->rowCount()) {
        return nullptr;
    }
    const MonitorRecord record = m_model->recordAt(row);
    QDialog *window = new QDialog(this);
    window->setObjectName(QStringLiteral("MonitorRecordWindow"));
    window->setAttribute(Qt::WA_DeleteOnClose);
    window->setWindowTitle(
        tr("报文 %1 %2")
            .arg(ProtoPageUi::recordFullTimeText(record.time), recordPortLabel(record)));
    QVBoxLayout *layout = new QVBoxLayout(window);
    MonitorRecordDetail *detail = new MonitorRecordDetail(window);
    detail->setFieldParser(m_parser.get());
    detail->setRecord(record, recordPortLabel(record));
    layout->addWidget(detail);
    const int chars = fontMetrics().averageCharWidth();
    QSize size(chars * 136, fontMetrics().height() * 28);
    const QScreen *screen = nullptr;
    if (const QWidget *topWin = this->window()) {
        if (topWin->windowHandle() != nullptr) {
            screen = topWin->windowHandle()->screen();
        }
    }
    if (screen == nullptr) {
        screen = QGuiApplication::screenAt(mapToGlobal(rect().center()));
    }
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    if (screen != nullptr) {
        size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
    }
    const QWidget *host = this->window();
    if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
        size = size.boundedTo(host->size() * 9 / 10);
    }
    window->resize(size);
    window->show();
    return window;
}

QString ProtoMonitorPage::recordPortLabel(const MonitorRecord &record) const {
    return ProtoPageUi::recordPortText(record, m_merged.get());
}

/* 监视通道报来的端口状态（连上时全部端口，之后变了的；通道断了时全改为不知道）：叠到端口信息上，
 * 还没有报文的端口也列进端口树，状态灯、断开时长和累计收发随之重画。 */
void ProtoMonitorPage::onPortStatus(const QVector<proto_debug::PortStatus> &statuses) {
    MergedPortDirectory *merged = static_cast<MergedPortDirectory *>(m_merged.get());
    QList<qint64> ports;
    for (int i = 0; i < statuses.size(); ++i) {
        merged->setStatus(statuses.at(i));
        ports << statuses.at(i).portId;
    }
    m_tree->addPorts(ports);
    m_tree->refreshLinks();
}

void ProtoMonitorPage::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    const QFontMetrics fm = fontMetrics();
    // CJK OpenType 字体（如 Noto Sans CJK）的 averageCharWidth() 偏大（接近全角宽），
    // 用半角数字宽做上限，避免 1920 屏 3/4 宽窗口在纯 Noto 字体下被误判为窄窗。
    const int charWidth = qMin(fm.averageCharWidth(), fm.horizontalAdvance(QLatin1Char('0')));
    applyNarrow(event->size().width() < charWidth * kNarrowChars);
    fitColumns();
}

/* 窄窗口：端口树收起（工具栏左端的按钮还能打开），解析与原文上下排。 */
void ProtoMonitorPage::applyNarrow(bool narrow) {
    if (narrow == m_narrow) {
        return;
    }
    m_narrow = narrow;
    m_sideToggle->setChecked(!narrow);
    m_detail->setOrientation(narrow ? Qt::Vertical : Qt::Horizontal);
}

}  // namespace proto_page
}  // namespace arp
