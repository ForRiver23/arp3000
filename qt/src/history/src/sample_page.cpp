#include "arp/history/sample_page.h"

#include "arp/db/database.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/query_worker.h"
#include "arp/hisstore/registration_list.h"
#include "arp/history/history_limits.h"
#include "arp/history/history_text.h"
#include "arp/history/point_tree.h"
#include "arp/history/range_bar.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"

#include <QAbstractTableModel>
#include <QBrush>
#include <QButtonGroup>
#include <QComboBox>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPalette>
#include <QPushButton>
#include <QRadioButton>
#include <QSplitter>
#include <QTableView>
#include <QTableWidget>
#include <QVBoxLayout>

namespace arp {
namespace history {

/* 采样值表：第一列时间，每个点两列（值、品质）。 */
class SampleTableModel : public QAbstractTableModel {
public:
    explicit SampleTableModel(QObject *parent) : QAbstractTableModel(parent) {}

    void reset(const QList<HTDAYSTORE> &points, const QList<SampleRow> &rows,
               Granularity granularity) {
        beginResetModel();
        m_points = points;
        m_rows = rows;
        m_granularity = granularity;
        endResetModel();
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_rows.size();
    }

    int columnCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : 1 + m_points.size() * 2;
    }

    QString timeText(qint64 ms) const {
        const QDateTime time = QDateTime::fromMSecsSinceEpoch(ms);
        switch (m_granularity) {
            case Granularity::Day:
                return time.toString(QStringLiteral("yyyy-MM-dd"));
            case Granularity::Hour:
            case Granularity::Minute:
                return time.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
            case Granularity::Raw:
                break;
        }
        return time.toString(time.time().msec() == 0 ? QStringLiteral("yyyy-MM-dd HH:mm:ss")
                                                     : QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    }

    static QString valueText(const SampleCell &cell) {
        return cell.hasValue ? QString::number(cell.value, 'f', 2) : QStringLiteral("—");
    }

    QString text(int row, int column) const {
        const SampleRow &line = m_rows.at(row);
        if (column == 0) {
            return timeText(line.timeMs);
        }
        const SampleCell &cell = line.cells.at((column - 1) / 2);
        return (column - 1) % 2 == 0 ? valueText(cell) : cell.quality;
    }

    QVariant data(const QModelIndex &index, int role) const override {
        if (!index.isValid() || index.row() >= m_rows.size()) {
            return QVariant();
        }
        if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
            return text(index.row(), index.column());
        }
        if (index.column() == 0) {
            return QVariant();
        }
        const SampleCell &cell = m_rows.at(index.row()).cells.at((index.column() - 1) / 2);
        const bool valueColumn = (index.column() - 1) % 2 == 0;
        if (role == Qt::ForegroundRole) {
            const QPalette palette = QGuiApplication::palette();
            if (!cell.good) {
                return QBrush(
                    ui::StatusColors::foreground(palette, ui::StatusTone::CommBreak, true));
            }
            if (cell.held && valueColumn) {
                return QBrush(palette.color(QPalette::Disabled, QPalette::Text));
            }
        }
        if (role == Qt::TextAlignmentRole && valueColumn) {
            return QVariant(Qt::AlignRight | Qt::AlignVCenter);
        }
        return QVariant();
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
            return QAbstractTableModel::headerData(section, orientation, role);
        }
        if (section == 0) {
            return HistoryText::tr("时间");
        }
        const HTDAYSTORE &point = m_points.at((section - 1) / 2);
        return (section - 1) % 2 == 0 ? registrationLabel(point) : HistoryText::tr("品质");
    }

    const QList<SampleRow> &rows() const { return m_rows; }

private:
    QList<HTDAYSTORE> m_points;
    QList<SampleRow> m_rows;
    Granularity m_granularity = Granularity::Raw;
};

namespace {

QString granularityTitle(Granularity granularity) {
    switch (granularity) {
        case Granularity::Minute:
            return HistoryText::tr("分钟");
        case Granularity::Hour:
            return HistoryText::tr("小时");
        case Granularity::Day:
            return HistoryText::tr("日");
        case Granularity::Raw:
            break;
    }
    return HistoryText::tr("原始");
}

QString numberText(double value) { return QString::number(value, 'f', 2); }

QString limitText(int count, qint64 ms) {
    return count == 0 ? HistoryText::tr("0 次")
                      : HistoryText::tr("%1 次 共 %2").arg(count).arg(durationText(ms));
}

QString spansTip(const LimitSummary &summary, bool upper) {
    QStringList lines;
    for (int i = 0; i < summary.spans.size(); ++i) {
        const LimitSpan &span = summary.spans.at(i);
        if (isUpperLimit(span.type) != upper) {
            continue;
        }
        const QString format = QStringLiteral("MM-dd HH:mm:ss");
        lines << HistoryText::tr("%1 ～ %2 %3")
                     .arg(QDateTime::fromMSecsSinceEpoch(span.startMs).toString(format),
                          span.open ? HistoryText::tr("未恢复")
                                    : QDateTime::fromMSecsSinceEpoch(span.endMs).toString(format),
                          limitTypeText(span.type));
    }
    return lines.join(QLatin1Char('\n'));
}

}  // namespace

/* 一次后台查询：界面线程记下的参数，工作线程填的结果。 */
struct SamplePage::Pending {
    QList<HTDAYSTORE> points;
    QDateTime from;
    QDateTime to;
    Granularity granularity = Granularity::Raw;
    SampleResult result;
};

SamplePage::SamplePage(QWidget *parent)
    : QWidget(parent),
      m_worker(new hisstore::QueryWorker(this)),
      m_pendingTicket(0),
      m_tree(nullptr),
      m_range(nullptr),
      m_granularity(nullptr),
      m_value(nullptr),
      m_curve(nullptr),
      m_table(nullptr),
      m_stats(nullptr),
      m_status(nullptr),
      m_model(new SampleTableModel(this)),
      m_queriedGranularity(Granularity::Raw) {
    setObjectName(QStringLiteral("history.samples"));
    QHBoxLayout *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    m_tree = new PointTree(split);
    m_tree->setMaxChecked(kMaxSamplePoints);
    QWidget *right = buildControls();
    split->addWidget(m_tree);
    split->addWidget(right);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    const int chars = fontMetrics().averageCharWidth();
    split->setSizes(QList<int>() << chars * 34 << chars * 120);
    layout->addWidget(split);
    connect(m_worker, &hisstore::QueryWorker::finished, this, &SamplePage::onQueryFinished);
}

SamplePage::~SamplePage() {}

QWidget *SamplePage::buildControls() {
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

    QHBoxLayout *options = new QHBoxLayout;
    options->setSpacing(gap);
    options->addWidget(new QLabel(tr("粒度"), right));
    m_granularity = new QButtonGroup(right);
    const Granularity grains[] = {Granularity::Raw, Granularity::Minute, Granularity::Hour,
                                  Granularity::Day};
    for (int i = 0; i < 4; ++i) {
        QRadioButton *button = new QRadioButton(granularityTitle(grains[i]), right);
        button->setObjectName(QStringLiteral("history.granularity%1").arg(i));
        m_granularity->addButton(button, i);
        options->addWidget(button);
    }
    m_granularity->button(0)->setChecked(true);
    options->addSpacing(gap * 2);
    QLabel *valueLabel = new QLabel(tr("取值"), right);
    m_value = new QComboBox(right);
    m_value->setObjectName(QStringLiteral("history.bucketValue"));
    m_value->addItem(tr("平均"), int(BucketValue::Average));
    m_value->addItem(tr("最大"), int(BucketValue::Maximum));
    m_value->addItem(tr("最小"), int(BucketValue::Minimum));
    m_value->addItem(tr("末值"), int(BucketValue::Last));
    m_value->addItem(tr("累计"), int(BucketValue::Sum));
    m_value->setEnabled(false);
    valueLabel->setBuddy(m_value);
    options->addWidget(valueLabel);
    options->addWidget(m_value);
    options->addSpacing(gap * 2);
    QPushButton *query = new QPushButton(ui::Icons::icon(ui::IconKind::Preview), tr("查询"), right);
    query->setObjectName(QStringLiteral("history.sampleQuery"));
    QPushButton *exportButton =
        new QPushButton(ui::Icons::icon(ui::IconKind::Export), tr("导出"), right);
    QPushButton *print = new QPushButton(ui::Icons::icon(ui::IconKind::Print), tr("打印"), right);
    m_curve = new QPushButton(tr("转到曲线"), right);
    m_curve->setObjectName(QStringLiteral("history.toCurve"));
    m_curve->setVisible(false);
    options->addWidget(query);
    options->addWidget(exportButton);
    options->addWidget(print);
    options->addWidget(m_curve);
    options->addStretch(1);
    column->addLayout(options);

    QSplitter *tables = new QSplitter(Qt::Vertical, right);
    m_table = new QTableView(tables);
    m_table->setObjectName(QStringLiteral("history.sampleTable"));
    m_table->setModel(m_model);
    m_table->setAlternatingRowColors(true);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->setVisible(false);
    m_table->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() * 8 / 5);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_stats = new QTableWidget(tables);
    m_stats->setObjectName(QStringLiteral("history.sampleStats"));
    m_stats->setColumnCount(9);
    m_stats->setHorizontalHeaderLabels(
        QStringList() << tr("统计") << tr("最大") << tr("最小") << tr("平均") << tr("时间加权平均")
                      << tr("累计") << tr("有效") << tr("越上限") << tr("越下限"));
    m_stats->verticalHeader()->setVisible(false);
    m_stats->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_stats->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    tables->addWidget(m_table);
    tables->addWidget(m_stats);
    tables->setStretchFactor(0, 3);
    tables->setStretchFactor(1, 1);
    column->addWidget(tables, 1);
    m_status = new QLabel(right);
    m_status->setObjectName(QStringLiteral("history.sampleStatus"));
    m_status->setWordWrap(true);
    column->addWidget(m_status);

    connect(m_granularity,
            static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked),
            this,
            [this](QAbstractButton *) { m_value->setEnabled(granularity() != Granularity::Raw); });
    connect(query, &QPushButton::clicked, this, [this]() {
        QString error;
        startQuery(&error);
    });
    connect(exportButton, &QPushButton::clicked, this, &SamplePage::onExport);
    connect(print, &QPushButton::clicked, this, &SamplePage::onPrint);
    connect(m_curve, &QPushButton::clicked, this, [this]() {
        emit curveRequested(m_tree->checkedIds(), m_range->from(), m_range->to(),
                            static_cast<int>(granularity()));
    });
    return right;
}

void SamplePage::setDatabase(db::Database *db) {
    m_worker->useDatabase(db);
    m_pendingTicket = 0;
    m_pending.reset();
    // 登记清单用 hisstore 共用的那一份读法。
    hisstore::RegistrationList registrations;
    QString error;
    if (db == nullptr || !registrations.load(db, &error)) {
        setStatus(db == nullptr ? tr("没有接入数据库，查不了历史数据") : error, true);
    } else {
        setStatus(
            tr("在左边勾选点（最多 %1 个），选好时间和粒度后点「查询」").arg(kMaxSamplePoints),
            false);
    }
    m_tree->setRegistrations(registrations.all());
}

PointTree *SamplePage::pointTree() const { return m_tree; }

void SamplePage::setRange(const QDateTime &from, const QDateTime &to) {
    m_range->setRange(from, to);
}

void SamplePage::setGranularity(Granularity value) {
    QAbstractButton *button = m_granularity->button(static_cast<int>(value));
    if (button != nullptr) {
        button->setChecked(true);
    }
    m_value->setEnabled(value != Granularity::Raw);
}

void SamplePage::setBucketValue(BucketValue value) {
    m_value->setCurrentIndex(qMax(0, m_value->findData(static_cast<int>(value))));
}

void SamplePage::setCurveAvailable(bool available) { m_curve->setVisible(available); }

Granularity SamplePage::granularity() const {
    return static_cast<Granularity>(qMax(0, m_granularity->checkedId()));
}

BucketValue SamplePage::bucketValue() const {
    return static_cast<BucketValue>(m_value->currentData().toInt());
}

/* 区间上限（history_limits.h）：分钟、小时、日粒度在后台逐段算，分钟级登记 3 年、有秒级登记 31 天；
 * 原始粒度要把原始点读进来，分钟级 31 天、有秒级 7 天。 */
bool SamplePage::checkRange(const QList<HTDAYSTORE> &points, QString *error) const {
    const qint64 days = m_range->from().daysTo(m_range->to());
    bool second = false;
    for (int i = 0; i < points.size(); ++i) {
        second = second || points.at(i).STOREMODE == 2;
    }
    const bool raw = granularity() == Granularity::Raw;
    const int limit = raw ? (second ? kSecondRawRangeDays : kMinuteRawRangeDays)
                          : (second ? kSecondRangeDays : kMinuteRangeDays);
    if (days > limit) {
        *error = second && !raw ? tr("有秒级的点，一次最多查 %1 天，请缩短时间").arg(limit)
                                : tr("这个粒度一次最多查 %1 天，请缩短时间或改粗粒度").arg(limit);
        return false;
    }
    return true;
}

bool SamplePage::startQuery(QString *error) {
    const QList<HTDAYSTORE> points = m_tree->checked();
    QString problem;
    if (!m_worker->hasSource()) {
        problem = tr("没有接入数据库，查不了历史数据");
    } else if (points.isEmpty()) {
        problem = tr("先在左边勾选要查的点");
    } else if (m_range->from() >= m_range->to()) {
        problem = tr("结束时间要晚于开始时间");
    } else {
        checkRange(points, &problem);
    }
    if (!problem.isEmpty()) {
        setStatus(problem, true);
        if (error != nullptr) {
            *error = problem;
        }
        return false;
    }
    std::shared_ptr<Pending> pending(new Pending);
    pending->points = points;
    pending->from = m_range->from();
    pending->to = m_range->to();
    pending->granularity = granularity();
    const BucketValue value = bucketValue();
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    m_pending = pending;
    // 工作线程：读数据、分段、统计，越限记录在同一条连接上读（只对遥测）。
    m_pendingTicket = m_worker->submit(
        [pending, value, nowMs](const hisstore::QueryContext &context, QString *error) {
            const qint64 fromMs = pending->from.toMSecsSinceEpoch();
            const qint64 toMs = pending->to.toMSecsSinceEpoch();
            hisstore::HistoryQuery query(context.backend());
            if (!querySamples(&query, pending->points, fromMs, toMs, pending->granularity, value,
                              kSampleRowLimit, &pending->result, error,
                              [&context]() { return context.cancelled(); })) {
                return false;
            }
            for (int i = 0; i < pending->points.size() && context.database() != nullptr; ++i) {
                const HTDAYSTORE &registration = pending->points.at(i);
                QList<LimitRecord> records;
                QString limitError;
                if (registration.SIGTYPE == kSigTypeAnalog &&
                    loadLimitRecords(context.database(), kSigTypeAnalog, registration.SIGID,
                                     pending->from, pending->to, &records, &limitError)) {
                    PointStats &stats = pending->result.stats[i];
                    stats.hasLimits = true;
                    stats.limits = summarizeLimits(records, fromMs, toMs, nowMs);
                }
            }
            return true;
        });
    setStatus(tr("正在查询……"), false);
    return true;
}

bool SamplePage::runQuery(QString *error) {
    if (!startQuery(error)) {
        return false;
    }
    const quint64 ticket = m_pendingTicket;
    m_worker->wait(ticket);
    bool ok = false;
    QString problem;
    m_worker->lastResult(ticket, &ok, &problem);
    applyQuery(ok, problem);
    if (!ok && error != nullptr) {
        *error = problem;
    }
    return ok;
}

bool SamplePage::isQuerying() const { return m_pendingTicket != 0; }

void SamplePage::onQueryFinished(quint64 ticket, bool ok, const QString &error) {
    if (ticket != 0 && ticket == m_pendingTicket) {
        applyQuery(ok, error);
    }
}

void SamplePage::applyQuery(bool ok, const QString &error) {
    const std::shared_ptr<Pending> pending = m_pending;
    m_pending.reset();
    m_pendingTicket = 0;
    if (!ok || pending == nullptr) {
        setStatus(error, true);
        return;
    }
    m_queriedFrom = pending->from;
    m_queriedTo = pending->to;
    m_queriedGranularity = pending->granularity;
    m_points = pending->points;
    m_pointStats = pending->result.stats;
    m_model->reset(m_points, pending->result.rows, m_queriedGranularity);
    fillStats();
    setStatus(pending->result.truncated
                  ? tr("数据太多，只列出前 %1 行；请缩短时间或改粗粒度").arg(kSampleRowLimit)
                  : tr("共 %1 行").arg(pending->result.rows.size()),
              pending->result.truncated);
}

/* 表尾统计：每点一行。越限只对遥测，按越限记录算；遥脉的累计是表底增量，回零的段不计入。 */
void SamplePage::fillStats() {
    m_stats->setRowCount(m_points.size());
    const QString timeFormat = m_queriedFrom.daysTo(m_queriedTo) <= 1
                                   ? QStringLiteral("HH:mm:ss")
                                   : QStringLiteral("MM-dd HH:mm");
    for (int i = 0; i < m_points.size(); ++i) {
        const HTDAYSTORE &registration = m_points.at(i);
        const PointStats &stats = m_pointStats.at(i);
        const auto at = [&timeFormat](double value, qint64 ms) {
            return HistoryText::tr("%1（%2）")
                .arg(numberText(value), QDateTime::fromMSecsSinceEpoch(ms).toString(timeFormat));
        };
        const QString none = QStringLiteral("—");
        QStringList cells;
        cells << registrationLabel(registration)
              << (stats.hasValue ? at(stats.maximum, stats.maximumMs) : none)
              << (stats.hasValue ? at(stats.minimum, stats.minimumMs) : none)
              << (stats.hasValue ? numberText(stats.mean) : none)
              << (stats.hasValue ? numberText(stats.weighted) : none)
              << (stats.hasSum ? numberText(stats.sum) : none)
              << QStringLiteral("%1%").arg(stats.validRatio * 100.0, 0, 'f', 1)
              << (stats.hasLimits ? limitText(stats.limits.upperCount, stats.limits.upperMs) : none)
              << (stats.hasLimits ? limitText(stats.limits.lowerCount, stats.limits.lowerMs)
                                  : none);
        for (int c = 0; c < cells.size(); ++c) {
            QTableWidgetItem *item = new QTableWidgetItem(cells.at(c));
            item->setToolTip(cells.at(c));
            m_stats->setItem(i, c, item);
        }
        m_stats->item(i, 5)->setToolTip(
            registration.SIGTYPE == kSigTypePower
                ? (stats.resets > 0
                       ? tr("表底增量；回零或换表 %1 次，那几段不计入").arg(stats.resets)
                       : tr("表底增量"))
                : tr("对时间的积分（值 × 小时）"));
        if (stats.hasLimits) {
            m_stats->item(i, 7)->setToolTip(spansTip(stats.limits, true));
            m_stats->item(i, 8)->setToolTip(spansTip(stats.limits, false));
        }
    }
}

void SamplePage::setStatus(const QString &text, bool problem) {
    m_status->setText(text);
    ui::StatusColors::apply(m_status, ui::StatusTone::LowAlarm, problem);
}

QAbstractItemModel *SamplePage::tableModel() const { return m_model; }

QList<PointStats> SamplePage::stats() const { return m_pointStats; }

QString SamplePage::statusText() const { return m_status->text(); }

OutputTable SamplePage::outputTable() const {
    OutputTable table;
    table.title = tr("历史数据");
    const QString format = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    table.notes
        << tr("时间 %1 至 %2").arg(m_queriedFrom.toString(format), m_queriedTo.toString(format))
        << tr("粒度 %1").arg(granularityTitle(m_queriedGranularity))
        << tr("打印时间 %1").arg(QDateTime::currentDateTime().toString(format));
    for (int c = 0; c < m_model->columnCount(); ++c) {
        table.header << m_model->headerData(c, Qt::Horizontal, Qt::DisplayRole).toString();
    }
    for (int r = 0; r < m_model->rowCount(); ++r) {
        QStringList row;
        for (int c = 0; c < m_model->columnCount(); ++c) {
            row << m_model->text(r, c);
        }
        table.rows << row;
    }
    QStringList statsHeader;
    for (int c = 0; c < m_stats->columnCount(); ++c) {
        statsHeader << m_stats->horizontalHeaderItem(c)->text();
    }
    table.footer << statsHeader;
    for (int r = 0; r < m_stats->rowCount(); ++r) {
        QStringList row;
        for (int c = 0; c < m_stats->columnCount(); ++c) {
            row << (m_stats->item(r, c) != nullptr ? m_stats->item(r, c)->text() : QString());
        }
        table.footer << row;
    }
    return table;
}

bool SamplePage::exportCsv(const QString &path, QString *error) const {
    return writeCsv(path, outputTable(), error);
}

void SamplePage::onExport() {
    if (m_model->rowCount() == 0) {
        setStatus(tr("先查询，再导出"), true);
        return;
    }
    const QString path =
        QFileDialog::getSaveFileName(this, tr("导出历史数据"), QString(), tr("CSV 文件 (*.csv)"));
    QString error;
    if (!path.isEmpty() && !exportCsv(path, &error)) {
        QMessageBox::warning(this, tr("导出历史数据"), error);
    }
}

void SamplePage::onPrint() {
    if (m_model->rowCount() == 0) {
        setStatus(tr("先查询，再打印"), true);
        return;
    }
    OutputTable table = outputTable();
    if (table.rows.size() > kPrintRowLimit) {
        table.rows = table.rows.mid(0, kPrintRowLimit);
        table.notes << tr("只打印前 %1 行；全部数据请导出").arg(kPrintRowLimit);
    }
    previewTable(this, table, table.header.size() > 5);
}

}  // namespace history
}  // namespace arp
