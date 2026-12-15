#include "arp/history/event_page.h"

#include "arp/db/database.h"
#include "arp/history/history_limits.h"
#include "arp/history/history_text.h"
#include "arp/history/range_bar.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"

#include <QAbstractTableModel>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableView>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace arp {
namespace history {

/* 事件表：时间（到毫秒，写法同告警窗）、类别、厂站、间隔、内容、确认。 */
class EventTableModel : public QAbstractTableModel {
public:
    explicit EventTableModel(QObject *parent) : QAbstractTableModel(parent) {}

    void reset(const QList<EventRow> &rows) {
        beginResetModel();
        m_rows = rows;
        endResetModel();
    }

    const QList<EventRow> &rows() const { return m_rows; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_rows.size();
    }

    int columnCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : 6;
    }

    static QString text(const EventRow &row, int column) {
        switch (column) {
            case 0:
                return row.time.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss:zzz"));
            case 1:
                return eventCategoryTitle(row.category);
            case 2:
                return row.siteName;
            case 3:
                return row.bayName;
            case 4:
                return row.content;
            case 5:
                if (!row.hasAck) {
                    return QString();
                }
                return row.acked ? HistoryText::tr("✓ %1").arg(row.ackPerson).trimmed()
                                 : HistoryText::tr("未确认");
            default:
                break;
        }
        return QString();
    }

    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= m_rows.size()) {
            return QVariant();
        }
        if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
            return text(m_rows.at(index.row()), index.column());
        }
        return QVariant();
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QAbstractTableModel::headerData(section, orientation, role);
        }
        const QString titles[] = {HistoryText::tr("时间"), HistoryText::tr("类别"),
                                  HistoryText::tr("厂站"), HistoryText::tr("间隔"),
                                  HistoryText::tr("内容"), HistoryText::tr("确认")};
        return section >= 0 && section < 6 ? titles[section] : QString();
    }

private:
    QList<EventRow> m_rows;
};

namespace {

const int kCategoryRole = Qt::UserRole + 1;

QStringList outputHeader() {
    return QStringList() << HistoryText::tr("时间") << HistoryText::tr("类别")
                         << HistoryText::tr("厂站") << HistoryText::tr("间隔")
                         << HistoryText::tr("内容") << HistoryText::tr("确认");
}

}  // namespace

EventPage::EventPage(QWidget *parent)
    : QWidget(parent),
      m_db(nullptr),
      m_model(new EventTableModel(this)),
      m_total(0),
      m_offset(0),
      m_ascending(false) {
    setObjectName(QStringLiteral("history.events"));
    const int gap = ui::Metrics::gap();
    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    QSplitter *split = new QSplitter(Qt::Horizontal, this);

    QWidget *left = new QWidget(split);
    QVBoxLayout *leftColumn = new QVBoxLayout(left);
    leftColumn->setContentsMargins(0, 0, 0, 0);
    leftColumn->setSpacing(gap);
    QLabel *title = new QLabel(tr("类别"), left);
    ui::TextRoles::apply(title, ui::TextRole::Title);
    leftColumn->addWidget(title);
    m_categories = new QListWidget(left);
    m_categories->setObjectName(QStringLiteral("history.categories"));
    const QList<EventCategory> all = allEventCategories();
    for (int i = 0; i < all.size(); ++i) {
        QListWidgetItem *item = new QListWidgetItem(eventCategoryTitle(all.at(i)), m_categories);
        item->setData(kCategoryRole, static_cast<int>(all.at(i)));
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(i < 3 ? Qt::Checked : Qt::Unchecked);
    }
    leftColumn->addWidget(m_categories, 1);
    QHBoxLayout *allRow = new QHBoxLayout;
    QPushButton *checkAll = new QPushButton(tr("全选"), left);
    QPushButton *checkNone = new QPushButton(tr("全不选"), left);
    allRow->addWidget(checkAll);
    allRow->addWidget(checkNone);
    leftColumn->addLayout(allRow);

    split->addWidget(left);
    split->addWidget(buildFilters());
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    const int chars = fontMetrics().averageCharWidth();
    split->setSizes(QList<int>() << chars * 22 << chars * 130);
    layout->addWidget(split);

    connect(checkAll, &QPushButton::clicked, this,
            [this]() { setCategories(allEventCategories()); });
    connect(checkNone, &QPushButton::clicked, this,
            [this]() { setCategories(QList<EventCategory>()); });
}

EventPage::~EventPage() {}

QWidget *EventPage::buildFilters() {
    const int gap = ui::Metrics::gap();
    QWidget *right = new QWidget(this);
    QVBoxLayout *column = new QVBoxLayout(right);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(gap);
    m_range = new RangeBar(right);
    QHBoxLayout *rangeRow = new QHBoxLayout;
    rangeRow->addWidget(m_range);
    rangeRow->addStretch(1);
    column->addLayout(rangeRow);

    QHBoxLayout *filters = new QHBoxLayout;
    filters->setSpacing(gap);
    const auto addCombo = [right, filters](const QString &text, const char *name) {
        QLabel *label = new QLabel(text, right);
        QComboBox *combo = new QComboBox(right);
        combo->setObjectName(QLatin1String(name));
        combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
        label->setBuddy(combo);
        filters->addWidget(label);
        filters->addWidget(combo);
        return combo;
    };
    m_site = addCombo(tr("厂站"), "history.site");
    m_bay = addCombo(tr("间隔"), "history.bay");
    m_equip = addCombo(tr("设备"), "history.equip");
    m_level = addCombo(tr("级别"), "history.level");
    m_level->addItem(tr("全部"), int(EventLevel::Any));
    m_level->addItem(tr("事故"), int(EventLevel::Accident));
    m_level->addItem(tr("预告"), int(EventLevel::Forecast));
    m_level->addItem(tr("告知"), int(EventLevel::Notice));
    m_ack = addCombo(tr("确认"), "history.ack");
    m_ack->addItem(tr("全部"), int(AckFilter::Any));
    m_ack->addItem(tr("已确认"), int(AckFilter::Acked));
    m_ack->addItem(tr("未确认"), int(AckFilter::Unacked));
    QLabel *keywordLabel = new QLabel(tr("关键字"), right);
    m_keyword = new QLineEdit(right);
    m_keyword->setObjectName(QStringLiteral("history.keyword"));
    m_keyword->setClearButtonEnabled(true);
    keywordLabel->setBuddy(m_keyword);
    filters->addWidget(keywordLabel);
    filters->addWidget(m_keyword, 1);
    column->addLayout(filters);

    QHBoxLayout *actions = new QHBoxLayout;
    actions->setSpacing(gap);
    QPushButton *query = new QPushButton(ui::Icons::icon(ui::IconKind::Preview), tr("查询"), right);
    query->setObjectName(QStringLiteral("history.eventQuery"));
    QPushButton *exportButton =
        new QPushButton(ui::Icons::icon(ui::IconKind::Export), tr("导出"), right);
    QPushButton *print = new QPushButton(ui::Icons::icon(ui::IconKind::Print), tr("打印"), right);
    actions->addWidget(query);
    actions->addWidget(exportButton);
    actions->addWidget(print);
    actions->addStretch(1);
    column->addLayout(actions);

    QSplitter *tables = new QSplitter(Qt::Vertical, right);
    m_table = new QTableView(tables);
    m_table->setObjectName(QStringLiteral("history.eventTable"));
    m_table->setModel(m_model);
    m_table->setAlternatingRowColors(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() * 8 / 5);
    QHeaderView *header = m_table->horizontalHeader();
    header->setSectionResizeMode(QHeaderView::ResizeToContents);
    header->setSectionResizeMode(4, QHeaderView::Stretch);
    header->setSortIndicatorShown(true);
    header->setSortIndicator(0, Qt::DescendingOrder);
    header->setSectionsClickable(true);
    m_detail = new QTableWidget(tables);
    m_detail->setObjectName(QStringLiteral("history.eventDetail"));
    m_detail->setColumnCount(2);
    m_detail->setHorizontalHeaderLabels(QStringList() << tr("项") << tr("内容"));
    m_detail->verticalHeader()->setVisible(false);
    m_detail->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_detail->horizontalHeader()->setStretchLastSection(true);
    m_detail->setEditTriggers(QAbstractItemView::NoEditTriggers);
    QAction *copy = new QAction(tr("复制"), m_detail);
    copy->setShortcut(QKeySequence::Copy);
    copy->setShortcutContext(Qt::WidgetShortcut);
    m_detail->addAction(copy);
    m_detail->setContextMenuPolicy(Qt::ActionsContextMenu);
    tables->addWidget(m_table);
    tables->addWidget(m_detail);
    tables->setStretchFactor(0, 4);
    tables->setStretchFactor(1, 1);
    column->addWidget(tables, 1);

    QHBoxLayout *pager = new QHBoxLayout;
    m_pager = new QLabel(right);
    m_pager->setObjectName(QStringLiteral("history.pager"));
    m_previous = new QPushButton(tr("上一页"), right);
    m_previous->setObjectName(QStringLiteral("history.previousPage"));
    m_next = new QPushButton(tr("下一页"), right);
    m_next->setObjectName(QStringLiteral("history.nextPage"));
    m_status = new QLabel(right);
    m_status->setObjectName(QStringLiteral("history.eventStatus"));
    pager->addWidget(m_pager);
    pager->addWidget(m_previous);
    pager->addWidget(m_next);
    pager->addSpacing(gap * 3);
    pager->addWidget(m_status, 1);
    column->addLayout(pager);
    refreshPager();

    connect(m_site, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            &EventPage::refreshBays);
    connect(m_bay, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
            &EventPage::refreshEquips);
    connect(query, &QPushButton::clicked, this, [this]() {
        QString error;
        runQuery(&error);
    });
    connect(m_keyword, &QLineEdit::returnPressed, this, [this]() {
        QString error;
        runQuery(&error);
    });
    connect(exportButton, &QPushButton::clicked, this, &EventPage::onExport);
    connect(print, &QPushButton::clicked, this, &EventPage::onPrint);
    connect(m_previous, &QPushButton::clicked, this, &EventPage::previousPage);
    connect(m_next, &QPushButton::clicked, this, &EventPage::nextPage);
    connect(header, &QHeaderView::sectionClicked, this, [this](int section) {
        if (section == 0) {
            setAscending(!m_ascending);
        } else {
            m_table->horizontalHeader()->setSortIndicator(
                0, m_ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
        }
    });
    connect(m_table->selectionModel(), &QItemSelectionModel::selectionChanged, this,
            &EventPage::refreshDetail);
    connect(m_table, &QTableView::doubleClicked, this, [this](const QModelIndex &index) {
        const EventRow &row = m_model->rows().at(index.row());
        if (row.pointKind == PointKind::None) {
            setStatus(tr("这条事件没有关联到测点"), true);
            return;
        }
        emit locateRequested(static_cast<int>(row.pointKind), row.pointId);
    });
    connect(copy, &QAction::triggered, this,
            [this]() { QApplication::clipboard()->setText(detailText()); });
    return right;
}

void EventPage::setDatabase(db::Database *db) {
    m_db = db;
    QString error;
    if (db == nullptr || !db->isOpen() || !loadNameLookup(db, &m_names, &error)) {
        m_names = NameLookup();
        setStatus(db == nullptr ? tr("没有接入数据库，查不了事件") : error, true);
    }
    fillPlaces();
}

/* 厂站 → 间隔 → 设备联动，各加一项「全部」。 */
void EventPage::fillPlaces() {
    const QSignalBlocker block(m_site);
    m_site->clear();
    m_site->addItem(tr("全部"), qlonglong(-1));
    QList<qint64> sites = m_names.sites.keys();
    std::sort(sites.begin(), sites.end());
    for (int i = 0; i < sites.size(); ++i) {
        m_site->addItem(m_names.sites.value(sites.at(i)), qlonglong(sites.at(i)));
    }
    refreshBays();
}

void EventPage::refreshBays() {
    const qint64 site = m_site->currentData().toLongLong();
    const QSignalBlocker block(m_bay);
    m_bay->clear();
    m_bay->addItem(tr("全部"), qlonglong(-1));
    QList<qint64> bays = m_names.bays.keys();
    std::sort(bays.begin(), bays.end());
    for (int i = 0; i < bays.size(); ++i) {
        if (site < 0 || m_names.siteOfBay.value(bays.at(i), -1) == site) {
            m_bay->addItem(m_names.bays.value(bays.at(i)), qlonglong(bays.at(i)));
        }
    }
    refreshEquips();
}

void EventPage::refreshEquips() {
    const qint64 bay = m_bay->currentData().toLongLong();
    const qint64 site = m_site->currentData().toLongLong();
    m_equip->clear();
    m_equip->addItem(tr("全部"), qlonglong(-1));
    QList<qint64> equips = m_names.equips.keys();
    std::sort(equips.begin(), equips.end());
    for (int i = 0; i < equips.size(); ++i) {
        const qint64 equipBay = m_names.bayOfEquip.value(equips.at(i), -1);
        const bool inBay = bay < 0 || equipBay == bay;
        const bool inSite = site < 0 || m_names.siteOfBay.value(equipBay, -1) == site;
        if (inBay && inSite) {
            m_equip->addItem(m_names.equips.value(equips.at(i)), qlonglong(equips.at(i)));
        }
    }
}

void EventPage::setCategories(const QList<EventCategory> &categories) {
    for (int i = 0; i < m_categories->count(); ++i) {
        QListWidgetItem *item = m_categories->item(i);
        const EventCategory category =
            static_cast<EventCategory>(item->data(kCategoryRole).toInt());
        item->setCheckState(categories.contains(category) ? Qt::Checked : Qt::Unchecked);
    }
}

QList<EventCategory> EventPage::categories() const {
    QList<EventCategory> out;
    for (int i = 0; i < m_categories->count(); ++i) {
        if (m_categories->item(i)->checkState() == Qt::Checked) {
            out << static_cast<EventCategory>(m_categories->item(i)->data(kCategoryRole).toInt());
        }
    }
    return out;
}

void EventPage::setLevel(EventLevel level) {
    m_level->setCurrentIndex(qMax(0, m_level->findData(static_cast<int>(level))));
}

void EventPage::setAck(AckFilter ack) {
    m_ack->setCurrentIndex(qMax(0, m_ack->findData(static_cast<int>(ack))));
}

void EventPage::setKeyword(const QString &keyword) { m_keyword->setText(keyword); }

void EventPage::setRange(const QDateTime &from, const QDateTime &to) {
    m_range->setRange(from, to);
}

void EventPage::setPlace(qint64 siteId, qint64 bayId, qint64 equipId) {
    m_site->setCurrentIndex(qMax(0, m_site->findData(qlonglong(siteId))));
    m_bay->setCurrentIndex(qMax(0, m_bay->findData(qlonglong(bayId))));
    m_equip->setCurrentIndex(qMax(0, m_equip->findData(qlonglong(equipId))));
}

EventFilter EventPage::filter() const {
    EventFilter filter;
    filter.from = m_range->from();
    filter.to = m_range->to();
    filter.categories = categories();
    filter.siteId = m_site->currentData().toLongLong();
    filter.siteName = filter.siteId >= 0 ? m_site->currentText() : QString();
    filter.bayId = m_bay->currentData().toLongLong();
    filter.bayName = filter.bayId >= 0 ? m_bay->currentText() : QString();
    filter.equipId = m_equip->currentData().toLongLong();
    filter.equipName = filter.equipId >= 0 ? m_equip->currentText() : QString();
    filter.level = static_cast<EventLevel>(m_level->currentData().toInt());
    filter.ack = static_cast<AckFilter>(m_ack->currentData().toInt());
    filter.keyword = m_keyword->text();
    filter.ascending = m_ascending;
    return filter;
}

bool EventPage::runQuery(QString *error) {
    const EventFilter wanted = filter();
    QString problem;
    if (m_db == nullptr || !m_db->isOpen()) {
        problem = tr("没有接入数据库，查不了事件");
    } else if (wanted.categories.isEmpty()) {
        problem = tr("先在左边勾选要查的类别");
    } else if (wanted.from >= wanted.to) {
        problem = tr("结束时间要晚于开始时间");
    } else if (wanted.from.daysTo(wanted.to) > kEventRangeDays) {
        problem = tr("一次最多查 %1 天，请缩短时间").arg(kEventRangeDays);
    } else {
        bool any = false;
        for (int i = 0; i < wanted.categories.size(); ++i) {
            any = any || EventQuery::participates(wanted.categories.at(i), wanted);
        }
        if (!any) {
            problem = tr("所选的类别都不带这个级别或确认条件");
        }
    }
    if (problem.isEmpty()) {
        m_queried = wanted;
        EventQuery query(m_db, &m_names);
        if (query.count(m_queried, &m_total, &problem) && showPage(0, &problem)) {
            return true;
        }
    }
    m_total = 0;
    m_offset = 0;
    m_model->reset(QList<EventRow>());
    refreshPager();
    setStatus(problem, true);
    if (error != nullptr) {
        *error = problem;
    }
    return false;
}

bool EventPage::showPage(int offset, QString *error) {
    QList<EventRow> rows;
    EventQuery query(m_db, &m_names);
    if (m_db == nullptr) {
        const QString msg = tr("未连接历史数据库");
        if (error != nullptr) {
            *error = msg;
        }
        setStatus(msg, true);
        return false;
    }
    if (!query.page(m_queried, offset, kEventPageSize, &rows, error)) {
        if (error != nullptr && !error->isEmpty()) {
            setStatus(*error, true);
        }
        return false;
    }
    m_offset = offset;
    m_model->reset(rows);
    refreshPager();
    refreshDetail();
    setStatus(m_total == 0 ? tr("没有符合条件的事件") : QString(), false);
    return true;
}

bool EventPage::nextPage() {
    if (m_offset + kEventPageSize >= m_total) {
        return false;
    }
    QString error;
    return showPage(m_offset + kEventPageSize, &error);
}

bool EventPage::previousPage() {
    if (m_offset <= 0) {
        return false;
    }
    QString error;
    return showPage(qMax(0, m_offset - kEventPageSize), &error);
}

/* 点「时间」表头：正序、倒序切换，回到第一页重新查（排序在库里做，换页时结果一致）。 */
void EventPage::setAscending(bool ascending) {
    m_ascending = ascending;
    m_table->horizontalHeader()->setSortIndicator(
        0, ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
    if (!m_queried.categories.isEmpty()) {
        m_queried.ascending = ascending;
        QString error;
        showPage(0, &error);
    }
}

qint64 EventPage::total() const { return m_total; }

int EventPage::offset() const { return m_offset; }

void EventPage::refreshPager() {
    if (m_total == 0) {
        m_pager->setText(tr("共 0 条"));
    } else {
        m_pager->setText(tr("共 %1 条，显示第 %2～%3 条")
                             .arg(QLocale().toString(m_total))
                             .arg(m_offset + 1)
                             .arg(m_offset + m_model->rowCount()));
    }
    m_previous->setEnabled(m_offset > 0);
    m_next->setEnabled(m_offset + kEventPageSize < m_total);
}

QString EventPage::pageText() const { return m_pager->text(); }

QString EventPage::statusText() const { return m_status->text(); }

void EventPage::showNotice(const QString &text) { setStatus(text, true); }

void EventPage::setStatus(const QString &text, bool problem) {
    m_status->setText(text);
    ui::StatusColors::apply(m_status, ui::StatusTone::LowAlarm, problem && !text.isEmpty());
}

QAbstractItemModel *EventPage::tableModel() const { return m_model; }

QList<EventRow> EventPage::rows() const { return m_model->rows(); }

void EventPage::selectRow(int row) { m_table->selectRow(row); }

/* 详情：这一类特有的字段，键值两列。 */
void EventPage::refreshDetail() {
    const QModelIndexList selected = m_table->selectionModel()->selectedRows();
    m_detail->setRowCount(0);
    if (selected.isEmpty()) {
        return;
    }
    const EventRow &row = m_model->rows().at(selected.first().row());
    m_detail->setRowCount(row.details.size());
    for (int i = 0; i < row.details.size(); ++i) {
        m_detail->setItem(i, 0, new QTableWidgetItem(row.details.at(i).first));
        QTableWidgetItem *value = new QTableWidgetItem(row.details.at(i).second);
        value->setToolTip(row.details.at(i).second);
        m_detail->setItem(i, 1, value);
    }
}

QString EventPage::detailText() const {
    QStringList lines;
    for (int i = 0; i < m_detail->rowCount(); ++i) {
        lines << m_detail->item(i, 0)->text() + QLatin1Char('\t') + m_detail->item(i, 1)->text();
    }
    return lines.join(QLatin1Char('\n'));
}

bool EventPage::outputTable(OutputTable *table, QString *error) const {
    if (m_total > kEventExportLimit) {
        *error = tr("结果有 %1 条，超过 %2 条，请缩小时间或条件后再导出")
                     .arg(m_total)
                     .arg(kEventExportLimit);
        return false;
    }
    QList<EventRow> rows;
    EventQuery query(m_db, &m_names);
    if (m_db == nullptr || !query.page(m_queried, 0, static_cast<int>(m_total), &rows, error)) {
        return false;
    }
    QStringList titles;
    for (int i = 0; i < m_queried.categories.size(); ++i) {
        titles << eventCategoryTitle(m_queried.categories.at(i));
    }
    const QString format = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    table->title = tr("历史事件（%1）").arg(titles.join(QStringLiteral("、")));
    table->notes =
        QStringList()
        << tr("时间 %1 至 %2").arg(m_queried.from.toString(format), m_queried.to.toString(format))
        << tr("打印时间 %1").arg(QDateTime::currentDateTime().toString(format));
    table->header = outputHeader();
    table->rows.clear();
    for (int r = 0; r < rows.size(); ++r) {
        QStringList line;
        for (int c = 0; c < 6; ++c) {
            line << EventTableModel::text(rows.at(r), c);
        }
        table->rows << line;
    }
    return true;
}

bool EventPage::exportCsv(const QString &path, QString *error) const {
    OutputTable table;
    return outputTable(&table, error) && writeCsv(path, table, error);
}

void EventPage::onExport() {
    if (m_queried.categories.isEmpty()) {
        setStatus(tr("先查询，再导出"), true);
        return;
    }
    const QString path =
        QFileDialog::getSaveFileName(this, tr("导出历史事件"), QString(), tr("CSV 文件 (*.csv)"));
    QString error;
    if (!path.isEmpty() && !exportCsv(path, &error)) {
        QMessageBox::warning(this, tr("导出历史事件"), error);
    }
}

void EventPage::onPrint() {
    OutputTable table;
    QString error;
    if (m_queried.categories.isEmpty()) {
        setStatus(tr("先查询，再打印"), true);
        return;
    }
    if (!outputTable(&table, &error)) {
        QMessageBox::warning(this, tr("打印历史事件"), error);
        return;
    }
    if (table.rows.size() > kPrintRowLimit) {
        table.rows = table.rows.mid(0, kPrintRowLimit);
        table.notes << tr("只打印前 %1 条；全部结果请导出").arg(kPrintRowLimit);
    }
    previewTable(this, table, true);
}

}  // namespace history
}  // namespace arp
