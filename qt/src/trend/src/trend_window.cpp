#include "arp/trend/trend_window.h"

#include "arp/db/database.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/query_worker.h"
#include "arp/history/history_limits.h"
#include "arp/history/history_text.h"
#include "arp/history/point_tree.h"
#include "arp/history/range_bar.h"
#include "arp/history/sql_dialect.h"
#include "arp/history/table_output.h"
#include "arp/realtime/live_data_source.h"
#include "arp/ui/curve_colors.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"

#include <QBuffer>
#include <QButtonGroup>
#include <QColorDialog>
#include <QComboBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPixmap>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QStyle>
#include <QTableWidget>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVector>

#include <cmath>
#include <limits>

namespace arp {
namespace trend {
namespace {

const qint64 kMsPerDay = 86400000;
const qint64 kEnvelopeDays = 31;
const int kLiveMinutes[] = {10, 60, 240, 1440};

QIcon swatch(const QColor &color, int side) {
    QPixmap pixmap(side, side);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.fillRect(QRect(1, 1, side - 2, side - 2), color);
    return QIcon(pixmap);
}

QString numberText(double value) { return QString::number(value, 'f', 2); }

/* 「画法」下拉框一项的值：线的画法和点的画法合成一个整数。 */
int drawStyleKey(LineStyle line, PointStyle points) { return int(line) | (int(points) << 8); }

LineStyle lineOf(int key) { return static_cast<LineStyle>(key & 0xff); }

PointStyle pointsOf(int key) { return static_cast<PointStyle>(key >> 8); }

/* 换过的曲线颜色按登记记在本机设置里，下次勾这个点还是这个颜色。 */
QString colorKey(qint64 registrationId) {
    return QStringLiteral("trend/color/%1").arg(registrationId);
}

/* 把 ±Inf 替换成 NaN（正常有限点零拷贝），保证统计与分桶同样拦截非有限值。 */
QList<hisstore::HistoryPoint> sanitizePoints(const QList<hisstore::HistoryPoint> &points) {
    QList<hisstore::HistoryPoint> out = points;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (int i = 0; i < out.size(); ++i) {
        const double value = out.at(i).value;
        if (!std::isfinite(value) && value == value) {
            out[i].value = nan;
        }
    }
    return out;
}

/*
 * 读点之后的整理：[fromMs, toMs) 上的统计和不可用区间，包络时按 columns 个像素列算好包络。历史读的在
 * 工作线程里算（一年 8 条曲线约 400 万点，在界面线程里算要将近一秒）；实时追加点之后在界面线程里算。
 */
history::PointStats summarize(TrendCurve *curve, qint64 fromMs, qint64 toMs, int columns) {
    curve->rangeFromMs = fromMs;
    curve->rangeToMs = toMs;
    curve->gaps = curveGaps(curve->points, fromMs, toMs);
    curve->envelope =
        columns > 0 ? envelope(curve->points, fromMs, toMs, columns) : QList<EnvelopeColumn>();
    history::PointSeries series;
    series.registration = curve->registration;
    series.points = sanitizePoints(curve->points);
    return history::computeStats(series, fromMs, toMs);
}

/*
 * 这些曲线（同一区间）一次读（hisstore 的多登记读），分段统计时再按段聚合，再整理出统计、不可用区间
 * 和包络（columns 是绘图区的宽）。工作线程里跑；被新的查询取代时提前停下。
 */
bool loadCurves(const hisstore::QueryContext &context, QList<TrendCurve> *curves, qint64 fromMs,
                qint64 toMs, DrawMode mode, history::Granularity granularity, int columns,
                QList<history::PointStats> *stats, QString *error) {
    if (curves->isEmpty()) {
        return true;
    }
    hisstore::HistoryBackend *backend = context.backend();
    hisstore::HistoryQuery query(backend);
    QList<hisstore::SeriesKey> keys;
    for (int i = 0; i < curves->size(); ++i) {
        const history::HTDAYSTORE &registration = curves->at(i).registration;
        keys << hisstore::SeriesKey(registration.ID, static_cast<int>(registration.STOREMODE));
    }
    QList<QList<hisstore::HistoryPoint> > raw;
    if (!query.rawRanges(keys, fromMs, toMs, &raw, error)) {
        return false;
    }
    for (int i = 0; i < curves->size() && !context.cancelled(); ++i) {
        TrendCurve *curve = &(*curves)[i];
        curve->points = raw.at(i);
        curve->buckets.clear();
        *stats << summarize(curve, fromMs, toMs, mode == DrawMode::Envelope ? columns : 0);
        if (mode != DrawMode::Buckets) {
            continue;
        }
        // 读进来的点一遍分桶（hisstore 的 aggregateBuckets），不每段从头扫。
        const QList<qint64> starts = history::bucketStarts(fromMs, toMs, granularity);
        const QVector<hisstore::BucketStats> buckets =
            hisstore::aggregateBuckets(sanitizePoints(curve->points), starts, toMs, nullptr);
        for (int b = 0; b < buckets.size(); ++b) {
            BucketBar bar;
            bar.startMs = buckets.at(b).startMs;
            bar.endMs = buckets.at(b).endMs;
            const hisstore::HistoryAggregate &agg = buckets.at(b).aggregate;
            const bool finite = std::isfinite(agg.avgValue) && std::isfinite(agg.minValue) &&
                                std::isfinite(agg.maxValue);
            bar.valid = agg.hasValue && finite;
            bar.average = finite ? agg.avgValue : 0.0;
            bar.minimum = finite ? agg.minValue : 0.0;
            bar.maximum = finite ? agg.maxValue : 0.0;
            curve->buckets << bar;
        }
    }
    return true;
}

}  // namespace

struct TrendWindow::EnvelopeRecompute {
    QList<TrendCurve> curves;
    qint64 fromMs = 0;
    qint64 toMs = 0;
    int columns = 0;
};

TrendWindow::TrendWindow(QWidget *parent)
    : QWidget(parent),
      m_db(nullptr),
      m_worker(new hisstore::QueryWorker(this)),
      m_pendingTicket(0),
      m_envelopeTicket(0),
      m_live(nullptr),
      m_settings(nullptr),
      m_fittedRows(0),
      m_fittedHeight(0),
      m_liveTimer(new QTimer(this)),
      m_envelopeTimer(new QTimer(this)),
      m_queryFrom(0),
      m_queryTo(0),
      m_mode(Mode::History),
      m_lastExportTruncated(false) {
    setObjectName(QStringLiteral("trend.window"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    layout->setSpacing(gap);
    layout->addWidget(buildToolbar());
    layout->addWidget(buildBody(), 1);
    m_status = new QLabel(this);
    m_status->setObjectName(QStringLiteral("trend.status"));
    m_status->setWordWrap(true);
    layout->addWidget(m_status);
    connect(m_worker, &hisstore::QueryWorker::finished, this, &TrendWindow::onLoadFinished);
    m_liveTimer->setInterval(1000);
    connect(m_liveTimer, &QTimer::timeout, this,
            [this]() { tickLive(QDateTime::currentMSecsSinceEpoch()); });
    m_envelopeTimer->setSingleShot(true);
    m_envelopeTimer->setInterval(150);
    connect(m_envelopeTimer, &QTimer::timeout, this, &TrendWindow::startEnvelopeRecompute);
    m_queryFrom = m_range->from().toMSecsSinceEpoch();
    m_queryTo = m_range->to().toMSecsSinceEpoch();
    m_plot->setRange(m_queryFrom, m_queryTo);
    const QFontMetrics metrics(font());
    const int chars = metrics.averageCharWidth();
    const int line = metrics.height();
    // 最小目标屏幕（1920x1080 缩放 150%，逻辑 1280x720）上含窗口边框也能完整放下。
    resize(qBound(960, chars * 116, 1180), qBound(580, line * 26, 650));
    refreshModeUi();
    setStatus(tr("在左边勾选要看的点（最多 %1 条曲线）").arg(kMaxCurves), false);
}

TrendWindow::~TrendWindow() {}

QWidget *TrendWindow::buildToolbar() {
    const int gap = ui::Metrics::gap();
    QWidget *bar = new QWidget(this);
    QVBoxLayout *rows = new QVBoxLayout(bar);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(gap);
    QHBoxLayout *first = new QHBoxLayout;
    first->setSpacing(gap);
    m_modeGroup = new QButtonGroup(bar);
    const QString modeNames[] = {tr("历史"), tr("实时")};
    for (int i = 0; i < 2; ++i) {
        QToolButton *button = new QToolButton(bar);
        button->setObjectName(QStringLiteral("trend.mode%1").arg(i));
        button->setText(modeNames[i]);
        button->setCheckable(true);
        button->setChecked(i == 0);
        m_modeGroup->addButton(button, i);
        first->addWidget(button);
    }
    first->addSpacing(gap * 2);
    m_historyBar = new QWidget(bar);
    QHBoxLayout *historyRow = new QHBoxLayout(m_historyBar);
    historyRow->setContentsMargins(0, 0, 0, 0);
    historyRow->setSpacing(gap);
    m_range = new history::RangeBar(m_historyBar);
    QPushButton *query =
        new QPushButton(ui::Icons::icon(ui::IconKind::Preview), tr("查询"), m_historyBar);
    query->setObjectName(QStringLiteral("trend.query"));
    historyRow->addWidget(m_range);
    historyRow->addWidget(query);
    first->addWidget(m_historyBar);
    m_liveBar = new QWidget(bar);
    QHBoxLayout *liveRow = new QHBoxLayout(m_liveBar);
    liveRow->setContentsMargins(0, 0, 0, 0);
    liveRow->setSpacing(gap);
    QLabel *windowLabel = new QLabel(tr("窗口"), m_liveBar);
    m_liveWindow = new QComboBox(m_liveBar);
    m_liveWindow->setObjectName(QStringLiteral("trend.liveWindow"));
    const QString windowNames[] = {tr("10 分钟"), tr("1 小时"), tr("4 小时"), tr("24 小时")};
    for (int i = 0; i < 4; ++i) {
        m_liveWindow->addItem(windowNames[i], kLiveMinutes[i]);
    }
    windowLabel->setBuddy(m_liveWindow);
    liveRow->addWidget(windowLabel);
    liveRow->addWidget(m_liveWindow);
    m_paused = new QLabel(tr("已暂停"), m_liveBar);
    m_paused->setObjectName(QStringLiteral("trend.paused"));
    ui::StatusColors::apply(m_paused, ui::StatusTone::LowAlarm, true);
    m_paused->setVisible(false);
    liveRow->addSpacing(gap * 2);
    liveRow->addWidget(m_paused);
    first->addWidget(m_liveBar);
    first->addStretch(1);
    rows->addLayout(first);

    QHBoxLayout *second = new QHBoxLayout;
    second->setSpacing(gap);
    QLabel *grainLabel = new QLabel(tr("粒度"), bar);
    m_granularity = new QComboBox(bar);
    m_granularity->setObjectName(QStringLiteral("trend.granularity"));
    m_granularity->addItem(tr("自动"), int(TrendGranularity::Auto));
    m_granularity->addItem(tr("原始"), int(TrendGranularity::Raw));
    m_granularity->addItem(tr("分钟"), int(TrendGranularity::Minute));
    m_granularity->addItem(tr("小时统计"), int(TrendGranularity::HourStats));
    m_granularity->addItem(tr("日统计"), int(TrendGranularity::DayStats));
    grainLabel->setBuddy(m_granularity);
    second->addWidget(grainLabel);
    second->addWidget(m_granularity);
    const auto addCombo = [bar, second](const QString &text, const char *name) {
        QLabel *label = new QLabel(text, bar);
        QComboBox *combo = new QComboBox(bar);
        combo->setObjectName(QLatin1String(name));
        label->setBuddy(combo);
        second->addWidget(label);
        second->addWidget(combo);
        return combo;
    };
    m_overlay = addCombo(tr("叠加"), "trend.overlay");
    m_overlay->addItem(tr("无"), int(Overlay::None));
    m_overlay->addItem(tr("今日"), int(Overlay::Today));
    m_overlay->addItem(tr("昨日"), int(Overlay::Yesterday));
    m_overlay->addItem(tr("上周同日"), int(Overlay::LastWeek));
    m_align = addCombo(tr("对齐"), "trend.align");
    m_align->addItem(tr("绝对时间"), false);
    m_align->addItem(tr("按一天内时刻"), true);
    // 画法（照 PlotJuggler 的曲线样式）：阶梯同存储语义；加点标出真实的采样，看清哪里是保持。
    m_style = addCombo(tr("画法"), "trend.style");
    m_style->addItem(tr("阶梯"), drawStyleKey(LineStyle::Step, PointStyle::None));
    m_style->addItem(tr("折线"), drawStyleKey(LineStyle::Line, PointStyle::None));
    m_style->addItem(tr("阶梯加点"), drawStyleKey(LineStyle::Step, PointStyle::Marked));
    m_style->addItem(tr("只画点"), drawStyleKey(LineStyle::Step, PointStyle::Only));
    second->addSpacing(gap * 2);
    struct Tool {
        const char *name;
        QString text;
        ui::IconKind icon;
    };
    const Tool tools[] = {{"trend.zoomIn", tr("放大"), ui::IconKind::ZoomIn},
                          {"trend.zoomOut", tr("缩小"), ui::IconKind::ZoomOut},
                          {"trend.reset", tr("复位"), ui::IconKind::ZoomFit},
                          {"trend.export", tr("导出"), ui::IconKind::Export},
                          {"trend.savePng", tr("存图片"), ui::IconKind::Save},
                          {"trend.print", tr("打印"), ui::IconKind::Print}};
    QList<QToolButton *> buttons;
    for (int i = 0; i < 6; ++i) {
        QToolButton *button = new QToolButton(bar);
        button->setObjectName(QLatin1String(tools[i].name));
        button->setText(tools[i].text);
        button->setIcon(ui::Icons::icon(tools[i].icon));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        second->addWidget(button);
        buttons << button;
        if (i <= 2) {
            m_zoomTools << button;
        }
        if (i == 2) {
            second->addSpacing(gap * 2);
        }
    }
    second->addStretch(1);
    rows->addLayout(second);

    connect(m_modeGroup,
            static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked),
            this, [this](QAbstractButton *) {
                setMode(m_modeGroup->checkedId() == 1 ? Mode::Realtime : Mode::History);
            });
    connect(query, &QPushButton::clicked, this, [this]() {
        m_queryFrom = m_range->from().toMSecsSinceEpoch();
        m_queryTo = m_range->to().toMSecsSinceEpoch();
        startReload();
    });
    const auto reloadNow = [this]() { startReload(); };
    connect(m_liveWindow, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int) { setMode(Mode::Realtime); });
    connect(m_granularity, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            reloadNow);
    connect(m_overlay, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int) {
                // 叠加时自动切到按一天内时刻对齐，可以再切回。
                if (overlayDays() != 0) {
                    m_align->setCurrentIndex(1);
                }
                startReload();
            });
    connect(m_align, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, reloadNow);
    connect(m_style, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this,
            [this](int) {
                m_plot->setLineStyle(lineOf(m_style->currentData().toInt()));
                m_plot->setPointStyle(pointsOf(m_style->currentData().toInt()));
            });
    connect(buttons.at(0), &QToolButton::clicked, this,
            [this]() { m_plot->zoomAt((m_plot->fromMs() + m_plot->toMs()) / 2, 0.5); });
    connect(buttons.at(1), &QToolButton::clicked, this,
            [this]() { m_plot->zoomAt((m_plot->fromMs() + m_plot->toMs()) / 2, 2.0); });
    connect(buttons.at(2), &QToolButton::clicked, this, &TrendWindow::resetView);
    connect(buttons.at(3), &QToolButton::clicked, this, &TrendWindow::onExport);
    connect(buttons.at(4), &QToolButton::clicked, this, &TrendWindow::onSavePng);
    connect(buttons.at(5), &QToolButton::clicked, this, &TrendWindow::onPrint);
    return bar;
}

/*
 * 主体：左边选点树，右边绘图区占满宽（游标读数是贴着游标的读数卡，不另占一栏），下面统计表。
 * 统计表兼图例：第一列勾选显示、色块和名称在一格里。
 */
QWidget *TrendWindow::buildBody() {
    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("trend.split"));
    m_tree = new history::PointTree(split);
    m_tree->setMaxChecked(kMaxCurves);
    m_chartArea = new QWidget(split);
    QVBoxLayout *chart = new QVBoxLayout(m_chartArea);
    chart->setContentsMargins(0, 0, 0, 0);
    m_vertical = new QSplitter(Qt::Vertical, m_chartArea);
    m_vertical->setObjectName(QStringLiteral("trend.vertical"));
    m_plot = new TrendPlot(m_vertical);
    const int chars = fontMetrics().averageCharWidth();
    m_stats = new QTableWidget(m_vertical);
    m_stats->setObjectName(QStringLiteral("trend.stats"));
    m_stats->setColumnCount(8);
    m_stats->setHorizontalHeaderLabels(QStringList()
                                       << tr("曲线") << tr("单位") << tr("最大") << tr("最小")
                                       << tr("平均") << tr("加权平均") << tr("累计") << tr("有效"));
    m_stats->verticalHeader()->setVisible(false);
    m_stats->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_stats->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_stats->setSelectionMode(QAbstractItemView::SingleSelection);
    m_stats->horizontalHeaderItem(5)->setToolTip(tr("时间加权平均：只计可用的时间"));
    // 各列按内容宽，名称写全；窗口窄时右边几列横向滚出（docs/ui/curve-query.md 第 2 节）。
    m_stats->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_stats->horizontalHeader()->setStretchLastSection(true);
    m_stats->setSortingEnabled(false);
    m_stats->setContextMenuPolicy(Qt::CustomContextMenu);
    m_vertical->addWidget(m_plot);
    m_vertical->addWidget(m_stats);
    m_vertical->setStretchFactor(0, 1);
    m_vertical->setStretchFactor(1, 0);
    m_vertical->setCollapsible(0, false);
    m_vertical->setCollapsible(1, false);
    chart->addWidget(m_vertical);
    split->addWidget(m_tree);
    split->addWidget(m_chartArea);
    split->setStretchFactor(0, 0);
    split->setStretchFactor(1, 1);
    split->setSizes(QList<int>() << chars * 36 << chars * 120);

    connect(m_tree, &history::PointTree::checkedChanged, this, [this]() { startReload(); });
    connect(m_plot, &TrendPlot::rangeRequested, this, &TrendWindow::onRangeRequested);
    connect(m_plot, &TrendPlot::resetRequested, this, &TrendWindow::resetView);
    connect(m_plot, &TrendPlot::cursorChanged, this, &TrendWindow::refreshPaused);
    connect(m_plot, &TrendPlot::plotWidthChanged, this, [this](int) { scheduleEnvelopeRecompute(); });
    connect(m_stats, &QTableWidget::customContextMenuRequested, this, &TrendWindow::onStatsMenu);
    connect(m_stats, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (item->column() != 0 || item->row() >= m_curves.size()) {
            return;
        }
        const bool visible = item->checkState() == Qt::Checked;
        if (m_curves.at(item->row()).visible != visible) {
            m_curves[item->row()].visible = visible;
            m_plot->setCurves(m_curves);
        }
    });
    return split;
}

void TrendWindow::setDatabase(db::Database *db) {
    m_db = db;
    m_worker->useDatabase(db);
    m_pendingTicket = 0;
    m_pending.reset();
    loadRegistrationsAndUnits();
}

/* 单位：遥测 RTANALOG.SIGUNITNAMEID、遥脉 RTPOWER.SIGUNITNAMEID → STDVALUNIT.VALUNITNAME。读不到时没有单位。 */
void TrendWindow::loadRegistrationsAndUnits() {
    m_registrations.setRegistrations(QList<history::HTDAYSTORE>());
    m_analogUnits.clear();
    m_powerUnits.clear();
    QString error;
    // 登记清单用 hisstore 共用的那一份读法。
    if (m_db == nullptr || !m_registrations.load(m_db, &error)) {
        setStatus(m_db == nullptr ? tr("没有接入数据库，看不了曲线") : error, true);
    }
    const struct {
        const char *sql;
        QHash<qint64, QString> *units;
    } sources[] = {{"SELECT A.YCSIGNALID, U.VALUNITNAME FROM RTANALOG A JOIN STDVALUNIT U "
                    "ON A.SIGUNITNAMEID = U.VALUNITID",
                    &m_analogUnits},
                   {"SELECT P.YMSIGNALID, U.VALUNITNAME FROM RTPOWER P JOIN STDVALUNIT U "
                    "ON P.SIGUNITNAMEID = U.VALUNITID",
                    &m_powerUnits}};
    for (int i = 0; i < 2 && m_db != nullptr && m_db->isOpen(); ++i) {
        QList<DbRow> rows;
        if (m_db->queryRows(QString::fromLatin1(sources[i].sql), QList<DbParam>(), &rows, &error)) {
            for (int r = 0; r < rows.size(); ++r) {
                sources[i].units->insert(
                    history::SqlDialect::longOf(rows.at(r).value(0)),
                    history::SqlDialect::textOf(rows.at(r).value(1)).trimmed());
            }
        }
    }
    m_tree->setRegistrations(m_registrations.all());
}

void TrendWindow::setSources(const QList<history::HTDAYSTORE> &registrations,
                             hisstore::HistoryBackend *backend,
                             const QHash<qint64, QString> &analogUnits,
                             const QHash<qint64, QString> &powerUnits) {
    m_db = nullptr;
    m_worker->useBackend(backend);
    m_registrations.setRegistrations(registrations);
    m_analogUnits = analogUnits;
    m_powerUnits = powerUnits;
    m_tree->setRegistrations(registrations);
}

void TrendWindow::setLiveSource(realtime::LiveDataSource *source) { m_live = source; }

void TrendWindow::setSettings(QSettings *settings) { m_settings = settings; }

QColor TrendWindow::savedColor(qint64 registrationId) const {
    if (m_colors.contains(registrationId)) {
        return m_colors.value(registrationId);
    }
    return m_settings != nullptr ? QColor(m_settings->value(colorKey(registrationId)).toString())
                                 : QColor();
}

history::PointTree *TrendWindow::pointTree() const { return m_tree; }

TrendPlot *TrendWindow::plot() const { return m_plot; }

void TrendWindow::setRange(const QDateTime &from, const QDateTime &to) {
    m_range->setRange(from, to);
    m_queryFrom = from.toMSecsSinceEpoch();
    m_queryTo = to.toMSecsSinceEpoch();
}

void TrendWindow::setGranularity(TrendGranularity granularity) {
    m_granularity->setCurrentIndex(qMax(0, m_granularity->findData(int(granularity))));
}

void TrendWindow::setOverlay(Overlay overlay) {
    m_overlay->setCurrentIndex(qMax(0, m_overlay->findData(int(overlay))));
    if (overlayDays() != 0) {
        m_align->setCurrentIndex(1);
    }
}

void TrendWindow::setAligned(bool aligned) { m_align->setCurrentIndex(aligned ? 1 : 0); }

void TrendWindow::setLineStyle(LineStyle style) {
    m_style->setCurrentIndex(qMax(0, m_style->findData(drawStyleKey(style, PointStyle::None))));
    m_plot->setLineStyle(style);
    m_plot->setPointStyle(PointStyle::None);
}

void TrendWindow::setPointStyle(PointStyle style) {
    int index = m_style->findData(drawStyleKey(m_plot->lineStyle(), style));
    if (index < 0) {
        index = qMax(0, m_style->findData(drawStyleKey(LineStyle::Step, style)));
    }
    m_style->setCurrentIndex(index);
    m_plot->setLineStyle(lineOf(m_style->currentData().toInt()));
    m_plot->setPointStyle(pointsOf(m_style->currentData().toInt()));
}

/* 换颜色：记在本机，这个登记的曲线（连叠加出来的）马上换；给无效颜色时回到色组里的缺省颜色。 */
void TrendWindow::setCurveColor(qint64 registrationId, const QColor &color) {
    m_colors.insert(registrationId, color);
    if (m_settings != nullptr && color.isValid()) {
        m_settings->setValue(colorKey(registrationId), color.name());
    } else if (m_settings != nullptr) {
        m_settings->remove(colorKey(registrationId));
    }
    // 缺省颜色按这个点在勾选里的位置取（同 makeCurve），叠加出来的跟它同色。
    QColor applied = color;
    for (int i = 0; i < m_curves.size() && !applied.isValid(); ++i) {
        if (m_curves.at(i).registration.ID == registrationId && m_curves.at(i).overlayDays == 0) {
            applied = ui::CurveColors::color(i);
        }
    }
    for (int i = 0; i < m_curves.size(); ++i) {
        if (m_curves.at(i).registration.ID == registrationId) {
            m_curves[i].color = applied;
        }
    }
    m_plot->setCurves(m_curves);
    refreshStats();
}

QString TrendWindow::unitOf(const history::HTDAYSTORE &registration) const {
    return registration.SIGTYPE == history::kSigTypePower ? m_powerUnits.value(registration.SIGID)
                                                          : m_analogUnits.value(registration.SIGID);
}

TrendCurve TrendWindow::makeCurve(const history::HTDAYSTORE &registration, int index) const {
    TrendCurve curve;
    curve.registration = registration;
    curve.name = history::registrationLabel(registration);
    curve.unit = unitOf(registration);
    const QColor saved = savedColor(registration.ID);
    curve.color = saved.isValid() ? saved : ui::CurveColors::color(index);
    return curve;
}

/* 粒度对应的画法：小时、日统计分段画；自动时跨度超过 31 天画包络，否则逐点。 */
DrawMode TrendWindow::drawModeFor(qint64 spanMs) const {
    const TrendGranularity granularity =
        static_cast<TrendGranularity>(m_granularity->currentData().toInt());
    if (m_mode == Mode::Realtime) {
        return DrawMode::Points;
    }
    if (granularity == TrendGranularity::HourStats || granularity == TrendGranularity::DayStats) {
        return DrawMode::Buckets;
    }
    if (granularity == TrendGranularity::Auto && spanMs > kEnvelopeDays * kMsPerDay) {
        return DrawMode::Envelope;
    }
    return DrawMode::Points;
}

/* 区间上限（history_limits.h）：一年；有秒级登记时 7 天。曲线要把原始点全读进内存（游标读数、统计、
 * 导出用），所以比历史查询的分段统计短。 */
bool TrendWindow::checkRange(const QList<history::HTDAYSTORE> &points, qint64 spanMs,
                             QString *error) const {
    bool second = false;
    for (int i = 0; i < points.size(); ++i) {
        second = second || points.at(i).STOREMODE == 2;
    }
    if (spanMs <= 0) {
        *error = tr("结束时间要晚于开始时间");
        return false;
    }
    if (second && spanMs > history::kCurveSecondRangeDays * kMsPerDay) {
        *error = tr("有秒级的点，一次最多看 %1 天；请缩短时间，或改勾这个点的分钟级登记")
                     .arg(history::kCurveSecondRangeDays);
        return false;
    }
    if (spanMs > history::kCurveRangeDays * kMsPerDay) {
        *error = tr("一次最多看 %1 天，请缩短时间").arg(history::kCurveRangeDays);
        return false;
    }
    return true;
}

/* 叠加的那一天比查询区间早几天：昨日 1、上周同日 7、今日按区间开头到今天倒算（同一天时 0，不画）。 */
int TrendWindow::overlayDays() const {
    switch (static_cast<Overlay>(m_overlay->currentData().toInt())) {
        case Overlay::Yesterday:
            return 1;
        case Overlay::LastWeek:
            return 7;
        case Overlay::Today:
            return -static_cast<int>(
                QDateTime::fromMSecsSinceEpoch(m_queryFrom).date().daysTo(QDate::currentDate()));
        case Overlay::None:
            break;
    }
    return 0;
}

struct TrendWindow::Load {
    QList<TrendCurve> curves;
    /* 叠加的那条（没有叠加时为空），时间往前挪 shiftMs 读。 */
    QList<TrendCurve> overlay;
    qint64 fromMs = 0;
    qint64 toMs = 0;
    qint64 shiftMs = 0;
    DrawMode mode = DrawMode::Points;
    history::Granularity bucketGranularity = history::Granularity::Hour;
    /* 绘图区的宽（包络的列数）。 */
    int columns = 0;
    /* 工作线程算好的统计，先 curves 后 overlay。 */
    QList<history::PointStats> stats;
    QString note;
};

/*
 * 一次重读（hisstore 的 QueryWorker 在工作线程里跑，界面不卡）：界面线程先按当前的点、时间、粒度、
 * 叠加备好曲线（登记、名称、单位、颜色）和参数，工作线程读点、分段，回到界面线程再画。
 */
TrendWindow::LoadStart TrendWindow::startLoad(QString *error) {
    const QList<history::HTDAYSTORE> points = m_tree->checked();
    const qint64 span = m_queryTo - m_queryFrom;
    // 之前没回来的查询作废，结果不再画。
    m_pendingTicket = 0;
    m_pending.reset();
    if (points.isEmpty()) {
        m_curves.clear();
        m_pointStats.clear();
        m_plot->setRange(m_queryFrom, m_queryTo);
        m_plot->setCurves(m_curves);
        refreshStats();
        setStatus(tr("在左边勾选要看的点（最多 %1 条曲线）").arg(kMaxCurves), false);
        return LoadStart::Applied;
    }
    QString problem;
    if (!m_worker->hasSource()) {
        problem = tr("没有接入数据库，看不了曲线");
    } else {
        checkRange(points, span, &problem);
    }
    if (!problem.isEmpty()) {
        showLoadFailure(problem);
        if (error != nullptr) {
            *error = problem;
        }
        return LoadStart::Failed;
    }
    std::shared_ptr<Load> load(new Load);
    load->fromMs = m_queryFrom;
    load->toMs = m_queryTo;
    load->mode = drawModeFor(span);
    load->bucketGranularity = static_cast<TrendGranularity>(m_granularity->currentData().toInt()) ==
                                      TrendGranularity::DayStats
                                  ? history::Granularity::Day
                                  : history::Granularity::Hour;
    for (int i = 0; i < points.size(); ++i) {
        load->curves << makeCurve(points.at(i), i);
    }
    const int days = m_mode == Mode::History ? overlayDays() : 0;
    if (days != 0) {
        // 叠加选中的那条（统计表里选中的行），没选时叠第一条。
        const int selected = m_stats->currentRow();
        const int base = selected >= 0 && selected < load->curves.size() ? selected : 0;
        if (load->curves.size() >= kMaxCurves) {
            load->note = tr("同屏最多 %1 条曲线，叠加的没有画").arg(kMaxCurves);
        } else {
            TrendCurve overlay = load->curves.at(base);
            overlay.overlayDays = days;
            load->shiftMs = days * kMsPerDay;
            const bool aligned = m_align->currentData().toBool();
            overlay.shiftMs = aligned ? load->shiftMs : 0;
            const Overlay kind = static_cast<Overlay>(m_overlay->currentData().toInt());
            overlay.penStyle = kind == Overlay::Yesterday  ? Qt::DashLine
                               : kind == Overlay::LastWeek ? Qt::DashDotLine
                                                           : Qt::DotLine;
            overlay.name = tr("%1（%2）")
                               .arg(load->curves.at(base).name,
                                    QDateTime::fromMSecsSinceEpoch(m_queryFrom - load->shiftMs)
                                        .toString(QStringLiteral("MM-dd")));
            load->overlay << overlay;
        }
    }
    load->columns = m_plot->plotRect().width();
    m_pending = load;
    m_envelopeTicket = 0;
    m_pendingEnvelope.reset();
    m_envelopeTimer->stop();
    m_pendingTicket =
        m_worker->submit([load](const hisstore::QueryContext &context, QString *error) {
            return loadCurves(context, &load->curves, load->fromMs, load->toMs, load->mode,
                              load->bucketGranularity, load->columns, &load->stats, error) &&
                   loadCurves(context, &load->overlay, load->fromMs - load->shiftMs,
                              load->toMs - load->shiftMs, load->mode, load->bucketGranularity,
                              load->columns, &load->stats, error);
        });
    setStatus(tr("正在读取……"), false);
    return LoadStart::Submitted;
}

void TrendWindow::applyLoad(bool ok, const QString &error) {
    const std::shared_ptr<Load> load = m_pending;
    m_pending.reset();
    m_pendingTicket = 0;
    if (!ok || load == nullptr) {
        showLoadFailure(error);
        return;
    }
    m_curves = load->curves + load->overlay;
    m_pointStats = load->stats;
    m_plot->setDrawMode(load->mode);
    m_plot->setLineStyle(lineOf(m_style->currentData().toInt()));
    m_plot->setPointStyle(pointsOf(m_style->currentData().toInt()));
    m_plot->setRange(load->fromMs, load->toMs);
    m_plot->setCurves(m_curves);
    refreshStats();
    if (load->mode == DrawMode::Envelope && m_plot->plotRect().width() > 0 &&
        m_plot->plotRect().width() != load->columns) {
        scheduleEnvelopeRecompute();
    }
    if (load->note.isEmpty()) {
        setStatus(m_mode == Mode::Realtime
                      ? tr("鼠标移到图上看读数；单击固定游标时暂停滚动，再单击继续")
                      : tr("鼠标移到图上看读数，单击固定游标，方向键逐点移动；滚轮缩放，拖框放大，"
                           "中键拖动平移，双击复位"),
                  false);
    } else {
        setStatus(load->note, true);
    }
}

void TrendWindow::showLoadFailure(const QString &problem) {
    m_curves.clear();
    m_pointStats.clear();
    m_plot->setCurves(m_curves);
    refreshStats();
    setStatus(problem, true);
}

void TrendWindow::onLoadFinished(quint64 ticket, bool ok, const QString &error) {
    if (ticket != 0 && ticket == m_pendingTicket) {
        applyLoad(ok, error);
        return;
    }
    if (ticket != 0 && ticket == m_envelopeTicket) {
        const std::shared_ptr<EnvelopeRecompute> env = m_pendingEnvelope;
        m_pendingEnvelope.reset();
        m_envelopeTicket = 0;
        if (ok && env != nullptr && m_plot->drawMode() == DrawMode::Envelope &&
            env->fromMs == m_queryFrom && env->toMs == m_queryTo &&
            env->curves.size() == m_curves.size()) {
            for (int i = 0; i < m_curves.size(); ++i) {
                if (m_curves.at(i).registration.ID == env->curves.at(i).registration.ID &&
                    m_curves.at(i).shiftMs == env->curves.at(i).shiftMs) {
                    m_curves[i].envelope = env->curves.at(i).envelope;
                }
            }
            m_plot->setCurves(m_curves);
        }
    }
}

void TrendWindow::scheduleEnvelopeRecompute() {
    if (m_mode != Mode::History || m_plot->drawMode() != DrawMode::Envelope || m_curves.isEmpty()) {
        return;
    }
    const int width = m_plot->plotRect().width();
    if (width <= 0) {
        return;
    }
    bool allMatch = true;
    for (int i = 0; i < m_curves.size(); ++i) {
        if (m_curves.at(i).envelope.size() != width) {
            allMatch = false;
            break;
        }
    }
    if (!allMatch) {
        m_envelopeTimer->start();
    }
}

void TrendWindow::startEnvelopeRecompute() {
    if (isLoading() || m_mode != Mode::History || m_plot->drawMode() != DrawMode::Envelope ||
        m_curves.isEmpty()) {
        return;
    }
    const int width = m_plot->plotRect().width();
    if (width <= 0) {
        return;
    }
    std::shared_ptr<EnvelopeRecompute> env(new EnvelopeRecompute);
    env->curves = m_curves;
    env->fromMs = m_queryFrom;
    env->toMs = m_queryTo;
    env->columns = width;
    m_pendingEnvelope = env;
    m_envelopeTicket =
        m_worker->submit([env](const hisstore::QueryContext &context, QString *) -> bool {
            for (int i = 0; i < env->curves.size() && !context.cancelled(); ++i) {
                TrendCurve &c = env->curves[i];
                c.envelope = envelope(c.points, c.rangeFromMs, c.rangeToMs, env->columns);
            }
            return !context.cancelled();
        });
}

void TrendWindow::showEvent(QShowEvent *event) {
    QWidget::showEvent(event);
    if (m_mode == Mode::Realtime && !m_liveTimer->isActive()) {
        m_liveTimer->start();
        tickLive(QDateTime::currentMSecsSinceEpoch());
    }
}

void TrendWindow::hideEvent(QHideEvent *event) {
    if (m_liveTimer->isActive()) {
        m_liveTimer->stop();
    }
    QWidget::hideEvent(event);
}

void TrendWindow::startReload() {
    QString error;
    startLoad(&error);
}

/* 复位（工具栏「复位」、在图上双击）：回到工具栏的时间范围和自动纵轴。实时时不动。 */
void TrendWindow::resetView() {
    if (m_mode != Mode::History) {
        return;
    }
    m_queryFrom = m_range->from().toMSecsSinceEpoch();
    m_queryTo = m_range->to().toMSecsSinceEpoch();
    startReload();
}

bool TrendWindow::isLoading() const { return m_pendingTicket != 0; }

bool TrendWindow::reload(QString *error) {
    const LoadStart start = startLoad(error);
    if (start != LoadStart::Submitted) {
        return start == LoadStart::Applied;
    }
    const quint64 ticket = m_pendingTicket;
    m_worker->wait(ticket);
    bool ok = false;
    QString problem;
    m_worker->lastResult(ticket, &ok, &problem);
    applyLoad(ok, problem);
    if (!ok && error != nullptr) {
        *error = problem;
    }
    return ok;
}

/* 统计表：每条曲线一行，按查询区间（叠加的按它自己的日期）。遥脉的累计回零那段不计。统计和不可用
 * 区间是读点之后算好的（summarize），这里只填表。 */
void TrendWindow::refreshStats() {
    const QSignalBlocker block(m_stats);
    m_stats->setRowCount(qMin(m_curves.size(), m_pointStats.size()));
    const QString none = QStringLiteral("—");
    const qint64 span = m_queryTo - m_queryFrom;
    const QString timeFormat =
        span <= kMsPerDay ? QStringLiteral("HH:mm:ss") : QStringLiteral("MM-dd HH:mm");
    const int side = fontMetrics().height();
    for (int i = 0; i < m_stats->rowCount(); ++i) {
        const TrendCurve &curve = m_curves.at(i);
        const history::PointStats &stats = m_pointStats.at(i);
        // 最大、最小的时刻：整分钟的不写秒（分钟级登记都是整分钟），表窄一些。
        const auto at = [span, &timeFormat](double value, qint64 ms) {
            const QString format =
                span <= kMsPerDay && ms % 60000 == 0 ? QStringLiteral("HH:mm") : timeFormat;
            return history::HistoryText::tr("%1（%2）")
                .arg(numberText(value), QDateTime::fromMSecsSinceEpoch(ms).toString(format));
        };
        QStringList cells;
        cells << curve.name << curve.unit
              << (stats.hasValue ? at(stats.maximum, stats.maximumMs) : none)
              << (stats.hasValue ? at(stats.minimum, stats.minimumMs) : none)
              << (stats.hasValue ? numberText(stats.mean) : none)
              << (stats.hasValue ? numberText(stats.weighted) : none)
              << (stats.hasSum ? numberText(stats.sum) : none)
              << QStringLiteral("%1%").arg(stats.validRatio * 100.0, 0, 'f', 1);
        for (int c = 0; c < cells.size(); ++c) {
            QTableWidgetItem *item = new QTableWidgetItem(cells.at(c));
            item->setToolTip(cells.at(c));
            m_stats->setItem(i, c, item);
        }
        QTableWidgetItem *show = m_stats->item(i, 0);
        show->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        show->setCheckState(curve.visible ? Qt::Checked : Qt::Unchecked);
        show->setIcon(swatch(curve.color, side));
        m_stats->item(i, 6)->setToolTip(
            curve.isEnergy()
                ? (stats.resets > 0
                       ? tr("表底增量；回零或换表 %1 次，那几段不计入（图上标「回零」）")
                             .arg(stats.resets)
                       : tr("表底增量"))
                : tr("对时间的积分（值 × 小时）"));
        QStringList gaps;
        const QList<hisstore::TimeInterval> &invalid = curve.gaps;
        for (int g = 0; g < invalid.size() && g < 20; ++g) {
            gaps << tr("%1 ～ %2 不可用")
                        .arg(QDateTime::fromMSecsSinceEpoch(invalid.at(g).startMs)
                                 .toString(timeFormat),
                             QDateTime::fromMSecsSinceEpoch(invalid.at(g).endMs)
                                 .toString(timeFormat));
        }
        if (!gaps.isEmpty()) {
            m_stats->item(i, 7)->setToolTip(gaps.join(QLatin1Char('\n')));
        }
    }
    fitStatsHeight();
    refreshPaused();
}

/*
 * 统计表的高：表头加每条曲线一行，放不下各列时再加横向滚动条（多出来的高给绘图区）。行数或要不要
 * 滚动条变了才调，其余时候不动，用户拖过的分隔条保持原样。改前统计表固定占四分之一，三条曲线只露出
 * 一行半。
 */
void TrendWindow::fitStatsHeight() {
    const int rows = qBound(1, m_stats->rowCount(), int(kMaxCurves));
    const int wanted = m_stats->horizontalHeader()->sizeHint().height() +
                       m_stats->verticalHeader()->defaultSectionSize() * rows +
                       m_stats->frameWidth() * 2;
    const auto apply = [this](int height) {
        const int total = qMax(m_vertical->height(), m_plot->minimumHeight() + height);
        m_vertical->setSizes(QList<int>() << total - height << height);
    };
    // 列宽按看得见的行算（Qt 只量视口里的行），行数变了先让各行都露出来再量。
    if (rows != m_fittedRows) {
        m_fittedRows = rows;
        apply(wanted);
    }
    const QAbstractItemView *view = m_stats;
    int columns = 0;
    for (int c = 0; c < m_stats->columnCount(); ++c) {
        columns +=
            qMax(view->sizeHintForColumn(c), m_stats->horizontalHeader()->sectionSizeHint(c));
    }
    const int height =
        wanted + (columns > m_stats->viewport()->width()
                      ? m_stats->style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, m_stats)
                      : 0);
    if (height != m_fittedHeight) {
        m_fittedHeight = height;
        apply(height);
    }
}

/* 实时时游标固定就暂停滚动，工具栏写「已暂停」。 */
void TrendWindow::refreshPaused() { m_paused->setVisible(livePaused()); }

QList<TrendCurve> TrendWindow::curves() const { return m_curves; }

QList<history::PointStats> TrendWindow::stats() const { return m_pointStats; }

QString TrendWindow::statusText() const { return m_status->text(); }

void TrendWindow::setStatus(const QString &text, bool problem) {
    m_status->setText(text);
    ui::StatusColors::apply(m_status, ui::StatusTone::LowAlarm, problem && !text.isEmpty());
}

/* 缩放、平移：新范围不合适时不动并说明原因，否则按新范围后台重读。 */
void TrendWindow::onRangeRequested(qint64 fromMs, qint64 toMs) {
    if (m_mode != Mode::History) {
        return;
    }
    const QList<history::HTDAYSTORE> points = m_tree->checked();
    QString problem;
    if (!points.isEmpty() && !checkRange(points, toMs - fromMs, &problem)) {
        setStatus(problem, true);
        return;
    }
    m_queryFrom = fromMs;
    m_queryTo = toMs;
    startReload();
}

void TrendWindow::showCurves(const QList<qint64> &registrationIds, const QDateTime &from,
                             const QDateTime &to, int historyGranularity) {
    setMode(Mode::History);
    const QSignalBlocker block(m_tree);
    const QList<qint64> before = m_tree->checkedIds();
    for (int i = 0; i < before.size(); ++i) {
        m_tree->setChecked(before.at(i), false);
    }
    for (int i = 0; i < registrationIds.size(); ++i) {
        m_tree->setChecked(registrationIds.at(i), true);
    }
    switch (static_cast<history::Granularity>(historyGranularity)) {
        case history::Granularity::Hour:
            setGranularity(TrendGranularity::HourStats);
            break;
        case history::Granularity::Day:
            setGranularity(TrendGranularity::DayStats);
            break;
        case history::Granularity::Minute:
            setGranularity(TrendGranularity::Minute);
            break;
        case history::Granularity::Raw:
            setGranularity(TrendGranularity::Raw);
            break;
    }
    setRange(from, to);
    startReload();
}

bool TrendWindow::showSignal(qint64 sigType, qint64 sigId, QString *error) {
    // 有分钟级登记时用分钟级（hisstore 登记清单的按信号找）。
    const history::HTDAYSTORE *found = m_registrations.findSignal(sigType, sigId);
    const qint64 chosen = found != nullptr ? found->ID : -1;
    if (chosen < 0) {
        const QString msg = tr("这个点没有历史登记，没有曲线");
        if (error != nullptr) {
            *error = msg;
        }
        setStatus(msg, true);
        return false;
    }
    const QDate today = QDate::currentDate();
    m_mode = Mode::History;
    m_liveTimer->stop();
    {
        const QSignalBlocker blockTree(m_tree);
        const QList<qint64> before = m_tree->checkedIds();
        for (int i = 0; i < before.size(); ++i) {
            m_tree->setChecked(before.at(i), false);
        }
        m_tree->setChecked(chosen, true);
    }
    {
        const QSignalBlocker blockGran(m_granularity);
        setGranularity(TrendGranularity::Auto);
    }
    setRange(QDateTime(today, QTime(0, 0)), QDateTime(today.addDays(1), QTime(0, 0)));
    refreshModeUi();
    return reload(error);
}

void TrendWindow::refreshModeUi() {
    const bool live = m_mode == Mode::Realtime;
    m_historyBar->setVisible(!live);
    m_liveBar->setVisible(live);
    m_granularity->setEnabled(!live);
    m_overlay->setEnabled(!live);
    m_align->setEnabled(!live);
    // 实时时时间轴跟着现在走，放大、缩小、复位不起作用，置灰。
    for (int i = 0; i < m_zoomTools.size(); ++i) {
        m_zoomTools.at(i)->setEnabled(!live);
    }
    m_plot->setInteractive(!live);
    m_modeGroup->button(live ? 1 : 0)->setChecked(true);
    m_paused->setVisible(livePaused());
}

/* 切到实时：时间轴右端是现在，左侧的历史部分读一次，之后每秒追加断面；切回历史时回到工具栏的时间。 */
void TrendWindow::setMode(Mode mode) {
    m_mode = mode;
    if (mode == Mode::Realtime) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        m_queryTo = now;
        m_queryFrom = now - m_liveWindow->currentData().toLongLong() * 60000;
        m_plot->clearCursor();
        if (isVisible()) {
            m_liveTimer->start();
        } else {
            m_liveTimer->stop();
        }
        if (m_live == nullptr) {
            setStatus(tr("没有接入实时数据，只能看历史部分"), true);
        }
    } else {
        m_liveTimer->stop();
        m_queryFrom = m_range->from().toMSecsSinceEpoch();
        m_queryTo = m_range->to().toMSecsSinceEpoch();
    }
    refreshModeUi();
    startReload();
}

TrendWindow::Mode TrendWindow::mode() const { return m_mode; }

void TrendWindow::setLiveWindowMinutes(int minutes) {
    m_liveWindow->setCurrentIndex(qMax(0, m_liveWindow->findData(minutes)));
    if (m_mode == Mode::Realtime) {
        setMode(Mode::Realtime);
    }
}

bool TrendWindow::livePaused() const { return m_mode == Mode::Realtime && m_plot->cursorFixed(); }

/* 一步滚动：遥测按 SIGID 读断面遥测，遥脉读断面累计量；值或品质变了才追加一个点（阶梯保持）。 */
void TrendWindow::tickLive(qint64 nowMs) {
    if (m_mode != Mode::Realtime) {
        return;
    }
    if (livePaused()) {
        m_paused->setVisible(true);
        return;
    }
    if (m_live != nullptr && !m_curves.isEmpty()) {
        QVector<qint64> analogIds;
        QVector<qint64> powerIds;
        for (int i = 0; i < m_curves.size(); ++i) {
            (m_curves.at(i).isEnergy() ? powerIds : analogIds).append(m_curves.at(i).registration.SIGID);
        }
        QVector<realtime::LivePoint> analog;
        QVector<realtime::LivePoint> power;
        QVector<bool> analogFound;
        QVector<bool> powerFound;
        m_live->analogBatch(analogIds, &analog, &analogFound);
        m_live->powerBatch(powerIds, &power, &powerFound);
        int a = 0;
        int p = 0;
        for (int i = 0; i < m_curves.size(); ++i) {
            TrendCurve &curve = m_curves[i];
            const bool energy = curve.isEnergy();
            const int at = energy ? p++ : a++;
            const bool found = energy ? powerFound.value(at) : analogFound.value(at);
            if (!found) {
                continue;
            }
            const realtime::LivePoint &live = energy ? power.at(at) : analog.at(at);
            bool sameValue = false;
            if (!curve.points.isEmpty()) {
                const double prevVal = curve.points.last().value;
                sameValue =
                    (std::isnan(prevVal) && std::isnan(live.value)) || (prevVal == live.value);
            }
            const bool changed = curve.points.isEmpty() || !sameValue ||
                                 curve.points.last().quality != live.status;
            if (changed) {
                curve.points << hisstore::HistoryPoint(nowMs, live.value, live.status);
            }
        }
    }
    const qint64 window = m_liveWindow->currentData().toLongLong() * 60000;
    m_queryTo = nowMs;
    m_queryFrom = nowMs - window;
    for (int i = 0; i < m_curves.size(); ++i) {
        QList<hisstore::HistoryPoint> &points = m_curves[i].points;
        while (points.size() > 1 && points.at(1).timeMs <= m_queryFrom) {
            points.removeFirst();
        }
    }
    // 实时只看逐点，统计和不可用区间按新的窗口在界面线程里重算（每条最多一天的点）。
    m_pointStats.clear();
    for (int i = 0; i < m_curves.size(); ++i) {
        m_pointStats << summarize(&m_curves[i], m_queryFrom, m_queryTo, 0);
    }
    m_plot->setRange(m_queryFrom, m_queryTo);
    m_plot->setCurves(m_curves);
    refreshStats();
}

void TrendWindow::onStatsMenu(const QPoint &pos) {
    const int row = m_stats->rowAt(pos.y());
    if (row < 0 || row >= m_curves.size()) {
        return;
    }
    const TrendCurve curve = m_curves.at(row);
    QMenu menu(this);
    QAction *data = menu.addAction(tr("查看数据"));
    QAction *remove = curve.overlayDays == 0 ? menu.addAction(tr("移除")) : nullptr;
    menu.addSeparator();
    QAction *recolor = menu.addAction(tr("换颜色…"));
    QAction *restore =
        savedColor(curve.registration.ID).isValid() ? menu.addAction(tr("恢复缺省颜色")) : nullptr;
    QAction *chosen = menu.exec(m_stats->viewport()->mapToGlobal(pos));
    const qint64 shift = curve.overlayDays * kMsPerDay;
    if (chosen == data) {
        const DrawMode mode = m_plot->drawMode();
        const history::Granularity granularity =
            mode == DrawMode::Buckets
                ? (static_cast<TrendGranularity>(m_granularity->currentData().toInt()) ==
                           TrendGranularity::DayStats
                       ? history::Granularity::Day
                       : history::Granularity::Hour)
                : history::Granularity::Raw;
        emit dataRequested(QList<qint64>() << curve.registration.ID,
                           QDateTime::fromMSecsSinceEpoch(m_queryFrom - shift),
                           QDateTime::fromMSecsSinceEpoch(m_queryTo - shift), int(granularity));
    } else if (chosen != nullptr && chosen == remove) {
        m_tree->setChecked(curve.registration.ID, false);
    } else if (chosen == recolor) {
        const QColor color = QColorDialog::getColor(curve.color, this, tr("曲线颜色"));
        if (color.isValid()) {
            setCurveColor(curve.registration.ID, color);
        }
    } else if (chosen != nullptr && chosen == restore) {
        setCurveColor(curve.registration.ID, QColor());
    }
}

/* 导出：宽表，时间列加每条曲线的值和品质（按画的时间，叠加的挪到查询区间里）；表尾是统计表。 */
bool TrendWindow::exportCsv(const QString &path, QString *error) const {
    QList<history::PointSeries> series;
    for (int i = 0; i < m_curves.size(); ++i) {
        history::PointSeries item;
        item.registration = m_curves.at(i).registration;
        item.points = m_curves.at(i).shiftedPoints();
        series << item;
    }
    history::Granularity granularity = history::Granularity::Raw;
    if (m_plot->drawMode() == DrawMode::Buckets) {
        granularity = static_cast<TrendGranularity>(m_granularity->currentData().toInt()) ==
                              TrendGranularity::DayStats
                          ? history::Granularity::Day
                          : history::Granularity::Hour;
    }
    bool truncated = false;
    const QList<history::SampleRow> rows =
        history::buildRows(series, m_queryFrom, m_queryTo, granularity,
                           history::BucketValue::Average, history::kSampleRowLimit, &truncated);
    m_lastExportTruncated = truncated;
    history::OutputTable table;
    table.title = tr("曲线");
    table.header << tr("时间");
    for (int i = 0; i < m_curves.size(); ++i) {
        table.header << m_curves.at(i).name << tr("品质");
    }
    for (int r = 0; r < rows.size(); ++r) {
        QStringList line;
        line << QDateTime::fromMSecsSinceEpoch(rows.at(r).timeMs)
                    .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
        for (int c = 0; c < rows.at(r).cells.size(); ++c) {
            const history::SampleCell &cell = rows.at(r).cells.at(c);
            line << (cell.hasValue ? numberText(cell.value) : QString()) << cell.quality;
        }
        table.rows << line;
    }
    QStringList statsHeader;
    for (int c = 0; c < m_stats->columnCount(); ++c) {
        statsHeader << m_stats->horizontalHeaderItem(c)->text();
    }
    table.footer << statsHeader;
    for (int r = 0; r < m_stats->rowCount(); ++r) {
        QStringList line;
        for (int c = 0; c < m_stats->columnCount(); ++c) {
            line << m_stats->item(r, c)->text();
        }
        table.footer << line;
    }
    return history::writeCsv(path, table, error);
}

bool TrendWindow::savePng(const QString &path, QString *error) {
    const QPixmap image = m_chartArea->grab();
    if (image.isNull() || !image.save(path, "PNG")) {
        if (error != nullptr) {
            *error = tr("图片存不上：%1").arg(path);
        }
        return false;
    }
    return true;
}

/* 打印的内容：标题、时间范围、打印时间、图（绘图区连统计表）。 */
QString TrendWindow::printHtml() {
    const QString format = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    m_chartArea->grab().save(&buffer, "PNG");
    return QStringLiteral(
               "<html><body><h2 align=\"center\">%1</h2><p>%2</p><p>%3</p>"
               "<img src=\"data:image/png;base64,%4\" width=\"100%\"/></body></html>")
        .arg(tr("曲线").toHtmlEscaped(),
             tr("时间 %1 至 %2")
                 .arg(QDateTime::fromMSecsSinceEpoch(m_queryFrom).toString(format),
                      QDateTime::fromMSecsSinceEpoch(m_queryTo).toString(format))
                 .toHtmlEscaped(),
             tr("打印时间 %1").arg(QDateTime::currentDateTime().toString(format)).toHtmlEscaped(),
             QString::fromLatin1(png.toBase64()));
}

void TrendWindow::onExport() {
    if (m_curves.isEmpty()) {
        setStatus(tr("先勾选点，再导出"), true);
        return;
    }
    const QString path =
        QFileDialog::getSaveFileName(this, tr("导出曲线数据"), QString(), tr("CSV 文件 (*.csv)"));
    QString error;
    if (!path.isEmpty()) {
        if (!exportCsv(path, &error)) {
            QMessageBox::warning(this, tr("导出曲线数据"), error);
        } else if (m_lastExportTruncated) {
            const QString warn =
                tr("导出行数超过上限 %1，已截断输出。请缩小时间范围后分段导出。")
                    .arg(history::kSampleRowLimit);
            setStatus(warn, true);
            QMessageBox::information(this, tr("导出曲线数据"), warn);
        }
    }
}

void TrendWindow::onSavePng() {
    const QString name =
        tr("曲线_%1_%2.png")
            .arg(
                QDateTime::fromMSecsSinceEpoch(m_queryFrom)
                    .toString(QStringLiteral("yyyyMMddHHmm")),
                QDateTime::fromMSecsSinceEpoch(m_queryTo).toString(QStringLiteral("yyyyMMddHHmm")));
    const QString path =
        QFileDialog::getSaveFileName(this, tr("存图片"), name, tr("PNG 图片 (*.png)"));
    QString error;
    if (!path.isEmpty() && !savePng(path, &error)) {
        QMessageBox::warning(this, tr("存图片"), error);
    }
}

void TrendWindow::onPrint() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageOrientation(QPageLayout::Landscape);
    QPrintPreviewDialog dialog(&printer, this);
    dialog.setWindowTitle(tr("打印曲线"));
    const QString html = printHtml();
    connect(&dialog, &QPrintPreviewDialog::paintRequested, this, [html](QPrinter *target) {
        QTextDocument document;
        document.setHtml(html);
        document.print(target);
    });
    dialog.exec();
}

}  // namespace trend
}  // namespace arp
