/*
 * arp_trend_check：曲线查询窗口的自检（docs/ui/curve-query.md 第 8 节）。
 *   --check：hisstore 的内存后端写已知曲线（分钟级带无效时段、秒级、遥脉回零、前一天的数据），核对：
 *     曲线色组、选点树、按单位分轴、断开处不连线和底带、回零标记、游标读数与品质、统计、阶梯与折线、
 *     叠加昨日（按一天内时刻对齐）、同屏最多 8 条、小时统计、包络、区间上限、缩放后重读、实时滚动
 *     （内存断面）与固定游标暂停、导出 CSV、存图片、打印内容、从历史查询和主接线图打开。
 *   --perf-check：8 条分钟曲线 31 天，画的点数按像素列收窄、重画和鼠标移动的耗时有上限。
 *   --bench：8 条分钟曲线一年，打印几种跨度和粒度的读点、整理、重画、鼠标移动耗时。
 *   --layout-check <宽x高>：版面检查。
 *   --snap <目录>：截图。
 */

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/memory_backend.h"
#include "arp/hisstore/store_units.h"
#include "arp/history/point_tree.h"
#include "arp/history/sample_data.h"
#include "arp/realtime/live_data_source.h"
#include "arp/scada/quality.h"
#include "arp/trend/curve_geometry.h"
#include "arp/trend/trend_plot.h"
#include "arp/trend/trend_window.h"
#include "arp/ui/curve_colors.h"
#include "arp/ui/layout_audit.h"
#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"

#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextStream>

#include <cmath>
#include <cstdio>
#include <functional>
#include <limits>

namespace {

using arp::hisstore::HistoryPoint;
using arp::hisstore::Segment;
using arp::history::HTDAYSTORE;
using arp::trend::TrendWindow;

const char kProgram[] = "arp_trend_check";
const qint64 kMsPerDay = 86400000;

void printLine(FILE *stream, const QString &text) {
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text << QLatin1Char('\n');
}

void printError(const QString &text) {
    printLine(stderr, QString::fromLatin1(kProgram) + QStringLiteral(": ") + text);
}

class Checks {
public:
    void expect(bool ok, const QString &what) {
        ++m_count;
        if (!ok) {
            m_problems << what;
        }
    }
    void add(const QStringList &problems) { m_problems += problems; }
    const QStringList &problems() const { return m_problems; }
    int count() const { return m_count; }

private:
    QStringList m_problems;
    int m_count = 0;
};

QDateTime at(int day, int hour, int minute = 0, int second = 0) {
    return QDateTime(QDate(2026, 1, day), QTime(hour, minute, second));
}

qint64 msAt(int day, int hour, int minute = 0, int second = 0) {
    return at(day, hour, minute, second).toMSecsSinceEpoch();
}

HTDAYSTORE registration(qint64 id, qint64 sigType, qint64 sigId, const char *name, qint64 mode,
                        const char *bay) {
    HTDAYSTORE item;
    item.ID = id;
    item.SIGTYPE = sigType;
    item.SIGID = sigId;
    item.SIGNAME = QString::fromUtf8(name);
    item.STOREMODE = mode;
    item.STOREPERIOD = mode == 2 ? 1 : 60;
    item.SITENAME = QStringLiteral("测试站");
    item.BAYNAME = QString::fromUtf8(bay);
    item.EQUIPNAME = QStringLiteral("测试设备");
    return item;
}

/* 登记：1 测试电压（分钟，kV），2 测试电流（秒级，A），3 测试电量（遥脉，kWh），4 测试电压二（kV），
 * 5～9 另外五个遥测（MW，没有数据），凑满 8 条用。 */
QList<HTDAYSTORE> registrations() {
    QList<HTDAYSTORE> out;
    out << registration(1, 1, 11, "测试电压", 1, "测试间隔一")
        << registration(2, 1, 12, "测试电流", 2, "测试间隔一")
        << registration(3, 3, 21, "测试电量", 1, "测试间隔二")
        << registration(4, 1, 13, "测试电压二", 1, "测试间隔二");
    for (int i = 0; i < 5; ++i) {
        out << registration(5 + i, 1, 31 + i, "测试功率", 1, "测试间隔三");
        out.last().SIGNAME += QString::number(i + 1);
    }
    return out;
}

void units(QHash<qint64, QString> *analog, QHash<qint64, QString> *power) {
    analog->insert(11, QStringLiteral("kV"));
    analog->insert(12, QStringLiteral("A"));
    analog->insert(13, QStringLiteral("kV"));
    for (int i = 0; i < 5; ++i) {
        analog->insert(31 + i, QStringLiteral("MW"));
    }
    power->insert(21, QStringLiteral("kWh"));
}

Segment minuteSegment(qint64 linkId, int day, bool energy) {
    Segment segment;
    segment.linkId = linkId;
    segment.storeMode = arp::hisstore::kStoreMinute;
    segment.startMs = msAt(day, 0);
    segment.periodMs = 3600000;
    segment.energy = energy;
    return segment;
}

/* 已知曲线：电压 10 日 h 时为 100+h（5 时无效），9 日为 90+h；电压二 10 日 200+h；电流 10 日 8 时 1、
 * 8:00:30 变 3；电量 12 时前 5000+10h，12 时回零后 10(h-12)。 */
void writeCurves(arp::hisstore::MemoryBackend *backend) {
    QString error;
    Segment voltage = minuteSegment(1, 10, false);
    Segment yesterday = minuteSegment(1, 9, false);
    Segment second = minuteSegment(4, 10, false);
    Segment energy = minuteSegment(3, 10, true);
    for (int hour = 0; hour < 24; ++hour) {
        voltage.points << (hour == 5 ? HistoryPoint(msAt(10, hour),
                                                    arp::hisstore::CurveCodec::missingValue(),
                                                    arp::scada::quality::Invalid)
                                     : HistoryPoint(msAt(10, hour), 100.0 + hour, 0));
        yesterday.points << HistoryPoint(msAt(9, hour), 90.0 + hour, 0);
        second.points << HistoryPoint(msAt(10, hour), 200.0 + hour, 0);
        energy.points << HistoryPoint(msAt(10, hour),
                                      hour < 12 ? 5000.0 + 10 * hour : 10.0 * (hour - 12), 0);
    }
    Segment current;
    current.linkId = 2;
    current.storeMode = arp::hisstore::kStoreSecond;
    current.startMs = msAt(10, 8);
    current.points << HistoryPoint(msAt(10, 8), 1.0, 0) << HistoryPoint(msAt(10, 8, 0, 30), 3.0, 0);
    backend->writeSegment(voltage, &error);
    backend->writeSegment(yesterday, &error);
    backend->writeSegment(second, &error);
    backend->writeSegment(energy, &error);
    backend->writeSegment(current, &error);
}

/* 相对亮度与对比度（WCAG）：曲线色在白底上不低于 3:1。 */
double luminance(const QColor &color) {
    const double channels[] = {color.redF(), color.greenF(), color.blueF()};
    double linear[3];
    for (int i = 0; i < 3; ++i) {
        const double c = channels[i];
        linear[i] = c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    }
    return 0.2126 * linear[0] + 0.7152 * linear[1] + 0.0722 * linear[2];
}

void checkColors(Checks *checks) {
    QSet<QRgb> seen;
    bool contrast = true;
    for (int i = 0; i < arp::ui::CurveColors::count(); ++i) {
        const QColor color = arp::ui::CurveColors::color(i);
        seen.insert(color.rgb());
        contrast = contrast && (1.05 / (luminance(color) + 0.05)) >= 3.0;
    }
    checks->expect(arp::ui::CurveColors::count() == 8 && seen.size() == 8 && contrast,
                   QStringLiteral("曲线色组不是 8 种不同颜色，或白底上对比度不到 3:1"));
}

/* 等后台重读回来（选点、缩放平移、转到曲线、切实时都在后台读）。 */
bool settle(TrendWindow *window) {
    return QTest::qWaitFor([window]() { return !window->isLoading(); }, 30000);
}

void selectOnly(TrendWindow *window, const QList<qint64> &ids) {
    arp::history::PointTree *tree = window->pointTree();
    const QList<qint64> before = tree->checkedIds();
    for (int i = 0; i < before.size(); ++i) {
        tree->setChecked(before.at(i), false);
    }
    for (int i = 0; i < ids.size(); ++i) {
        tree->setChecked(ids.at(i), true);
    }
    settle(window);
}

void checkHistory(TrendWindow *window, Checks *checks) {
    arp::trend::TrendPlot *plot = window->plot();
    arp::history::PointTree *tree = window->pointTree();
    checks->expect(tree->visiblePoints() == 9, QStringLiteral("选点树不是 9 个点"));
    tree->setTypeFilter(3);
    checks->expect(tree->visiblePoints() == 1,
                   QStringLiteral("只看遥脉不是 1 个点（遥测、遥脉同一层级加类型筛选）"));
    tree->setTypeFilter(0);

    window->setRange(at(10, 0), at(11, 0));
    window->setGranularity(arp::trend::TrendGranularity::Auto);
    selectOnly(window, QList<qint64>() << 1 << 3 << 4);
    const QList<arp::trend::TrendCurve> curves = window->curves();
    QStringList units;
    for (int i = 0; i < plot->axes().size(); ++i) {
        units << plot->axes().at(i).unit;
    }
    checks->expect(curves.size() == 3 &&
                       units == (QStringList() << QStringLiteral("kV") << QStringLiteral("kWh")),
                   QStringLiteral("按单位分轴不对：") + units.join(QLatin1Char(',')));
    checks->expect(plot->runCount(0) == 2 && plot->runCount(2) == 1,
                   QStringLiteral("电压 5 时无效处没有断开（应 2 段）"));
    const QList<arp::hisstore::TimeInterval> gaps =
        arp::trend::curveGaps(curves.at(0).points, msAt(10, 0), msAt(11, 0));
    checks->expect(gaps.size() == 1 && gaps.first().startMs == msAt(10, 5) &&
                       gaps.first().endMs == msAt(10, 6),
                   QStringLiteral("无效区间（底带）不是 5 时到 6 时"));
    checks->expect(plot->resetMarks(1) == (QList<qint64>() << msAt(10, 12)),
                   QStringLiteral("遥脉回零没有标在 12 时"));
    const QList<arp::history::PointStats> stats = window->stats();
    checks->expect(stats.size() == 3 && stats.at(0).maximum == 123.0 &&
                       stats.at(0).maximumMs == msAt(10, 23) &&
                       qAbs(stats.at(0).validRatio - 23.0 / 24.0) < 1e-9 &&
                       stats.at(1).sum == 220.0 && stats.at(1).resets == 1,
                   QStringLiteral("统计不对（最大、有效、电量增量或回零次数）"));

    plot->setCursorAt(msAt(10, 3, 30), true);
    QList<arp::trend::Reading> readings = plot->readings();
    checks->expect(readings.size() == 3 && readings.at(0).found && readings.at(0).value == 103.0 &&
                       readings.at(0).good && readings.at(0).quality == QStringLiteral("正常"),
                   QStringLiteral("游标 03:30 的读数不是 103 正常"));
    plot->setCursorAt(msAt(10, 5, 30), true);
    readings = plot->readings();
    checks->expect(!readings.isEmpty() && !readings.at(0).good &&
                       readings.at(0).quality == QStringLiteral("无效"),
                   QStringLiteral("游标在无效时段没有写「无效」"));
    const QRect card = plot->cardRect();
    const int cursorX = plot->plotRect().left() + plot->plotRect().width() *
                                                      (msAt(10, 5, 30) - plot->fromMs()) /
                                                      (plot->toMs() - plot->fromMs());
    checks->expect(!card.isEmpty() && plot->plotRect().contains(card) &&
                       (card.left() > cursorX || card.right() < cursorX),
                   QStringLiteral("读数卡不在绘图区里，或压住了游标线"));
    plot->setFocus();
    QTest::keyClick(plot, Qt::Key_Right);
    checks->expect(plot->cursorFixed() && plot->cursorMs() == msAt(10, 6),
                   QStringLiteral("按右方向键游标没有跳到下一个数据点 06:00"));
    QTest::keyClick(plot, Qt::Key_Escape);
    checks->expect(!plot->hasCursor(), QStringLiteral("按 Esc 没有取消游标"));
    plot->grab();
    const int lines = plot->drawnVertices();
    window->setPointStyle(arp::trend::PointStyle::Marked);
    plot->grab();
    const int marked = plot->drawnVertices();
    window->setPointStyle(arp::trend::PointStyle::Only);
    plot->grab();
    const int only = plot->drawnVertices();
    window->setLineStyle(arp::trend::LineStyle::Step);
    checks->expect(marked > lines && only > 0 && only < marked &&
                       plot->pointStyle() == arp::trend::PointStyle::None,
                   QStringLiteral("阶梯加点、只画点没有画出数据点（线 %1，加点 %2，只画点 %3）")
                       .arg(lines)
                       .arg(marked)
                       .arg(only));
    QTemporaryDir settingsDir;
    QSettings settings(settingsDir.filePath(QStringLiteral("trend.ini")), QSettings::IniFormat);
    window->setSettings(&settings);
    window->setCurveColor(1, QColor(0x12, 0x34, 0x56));
    QString colorError;
    window->reload(&colorError);
    const QColor recolored = window->curves().first().color;
    const bool stored =
        settings.value(QStringLiteral("trend/color/1")).toString() == QStringLiteral("#123456");
    window->setCurveColor(1, QColor());
    checks->expect(recolored == QColor(0x12, 0x34, 0x56) && stored &&
                       window->curves().first().color == arp::ui::CurveColors::color(0) &&
                       !settings.contains(QStringLiteral("trend/color/1")),
                   QStringLiteral("换颜色没有记进本机设置，或恢复缺省颜色不对"));
    window->setSettings(nullptr);
    const QTableWidget *table = window->findChild<QTableWidget *>(QStringLiteral("trend.stats"));
    checks->expect(
        table != nullptr && table->rowCount() == 3 &&
            table->horizontalHeaderItem(0)->text() == QStringLiteral("曲线") &&
            table->viewport()->height() >= table->verticalHeader()->defaultSectionSize() * 3,
        QStringLiteral("统计表没有把三条曲线都露出来"));

    const QList<HistoryPoint> points = curves.at(0).points;
    const int step =
        arp::trend::curveRuns(points, msAt(10, 0), msAt(11, 0), arp::trend::LineStyle::Step)
            .first()
            .size();
    const int line =
        arp::trend::curveRuns(points, msAt(10, 0), msAt(11, 0), arp::trend::LineStyle::Line)
            .first()
            .size();
    checks->expect(step > line, QStringLiteral("阶梯和折线画出来一样"));

    window->setOverlay(arp::trend::Overlay::Yesterday);
    QString error;
    window->reload(&error);
    const QList<arp::trend::TrendCurve> withOverlay = window->curves();
    const bool overlay = withOverlay.size() == 4 && withOverlay.last().overlayDays == 1 &&
                         withOverlay.last().shiftMs == kMsPerDay &&
                         withOverlay.last().penStyle == Qt::DashLine &&
                         withOverlay.last().name.contains(QStringLiteral("01-09"));
    plot->setCursorAt(msAt(10, 3, 30), true);
    readings = plot->readings();
    checks->expect(overlay && readings.size() == 4 && readings.last().value == 93.0,
                   QStringLiteral("叠加昨日没有按一天内时刻对齐（03:30 应读到 93）"));
    window->setAligned(false);
    window->reload(&error);
    checks->expect(window->curves().size() == 4 && window->curves().last().shiftMs == 0,
                   QStringLiteral("切回绝对时间后叠加的曲线还挪着"));
    window->setOverlay(arp::trend::Overlay::None);

    selectOnly(window, QList<qint64>() << 1 << 3 << 4 << 5 << 6 << 7 << 8 << 9);
    const bool ninth = tree->setChecked(2, true);
    window->setOverlay(arp::trend::Overlay::Yesterday);
    window->reload(&error);
    checks->expect(!ninth && window->curves().size() == 8 &&
                       window->statusText().contains(QStringLiteral("最多")),
                   QStringLiteral("同屏超过 8 条没有拦住或没有提示"));
    window->setOverlay(arp::trend::Overlay::None);

    selectOnly(window, QList<qint64>() << 1);
    window->setGranularity(arp::trend::TrendGranularity::HourStats);
    window->reload(&error);
    checks->expect(plot->drawMode() == arp::trend::DrawMode::Buckets &&
                       window->curves().first().buckets.size() == 24 &&
                       !window->curves().first().buckets.at(5).valid &&
                       window->curves().first().buckets.at(3).average == 103.0,
                   QStringLiteral("小时统计不是 24 段（5 时无效、3 时平均 103）"));
    window->setGranularity(arp::trend::TrendGranularity::Auto);
    window->setRange(at(1, 0), at(10, 0).addDays(31));
    window->reload(&error);
    checks->expect(plot->drawMode() == arp::trend::DrawMode::Envelope,
                   QStringLiteral("跨度超过 31 天没有画包络"));
    selectOnly(window, QList<qint64>() << 2);
    window->setRange(at(1, 0), at(9, 0));
    checks->expect(!window->reload(&error) && error.contains(QStringLiteral("7 天")),
                   QStringLiteral("秒级的点看 8 天没有提示：") + error);

    selectOnly(window, QList<qint64>() << 1);
    window->setRange(at(10, 0), at(11, 0));
    window->reload(&error);
    plot->zoomAt(msAt(10, 12), 0.5);
    const bool background = window->isLoading();
    checks->expect(background && settle(window) && plot->fromMs() == msAt(10, 6) &&
                       plot->toMs() == msAt(10, 18) && window->curves().size() == 1,
                   QStringLiteral("以 12 时为中心放大一倍后没有在后台重读 6 时到 18 时"));
    QTest::mouseDClick(plot, Qt::LeftButton, Qt::NoModifier, plot->plotRect().center());
    checks->expect(settle(window) && plot->fromMs() == msAt(10, 0) && plot->toMs() == msAt(11, 0),
                   QStringLiteral("在图上双击没有回到查询的 10 日一天"));
    plot->clearCursor();
}

/* 像素列收窄：十万个点画进 500 像素宽，每列最多 4 个点，最高、最低和逐点画的一样。 */
void checkPixelRuns(Checks *checks) {
    QList<HistoryPoint> points;
    for (int i = 0; i < 100000; ++i) {
        points << HistoryPoint(i * 1000LL, std::sin(i / 300.0) * 50.0 + (i % 7), 0);
    }
    const QRectF area(10, 10, 500, 200);
    const qint64 to = 100000 * 1000LL;
    const QList<QPolygonF> runs =
        arp::trend::pixelRuns(points, 0, to, arp::trend::LineStyle::Step, area, -60.0, 60.0);
    int vertices = 0;
    double top = area.bottom();
    double bottom = area.top();
    for (int r = 0; r < runs.size(); ++r) {
        vertices += runs.at(r).size();
        top = qMin(top, runs.at(r).boundingRect().top());
        bottom = qMax(bottom, runs.at(r).boundingRect().bottom());
    }
    double low = points.first().value;
    double high = low;
    arp::trend::valueRange(points, 0, to, &low, &high);
    const double yScale = area.height() / 120.0;
    checks->expect(runs.size() == 1 && vertices <= 4 * 501 &&
                       qAbs(top - (area.bottom() - (high + 60.0) * yScale)) < 1e-6 &&
                       qAbs(bottom - (area.bottom() - (low + 60.0) * yScale)) < 1e-6,
                   QStringLiteral("十万个点按像素列收窄后点数（%1）超过每列 4 个，或最高最低变了")
                       .arg(vertices));
}

void checkOutputs(TrendWindow *window, Checks *checks) {
    QString error;
    selectOnly(window, QList<qint64>() << 1 << 3);
    window->setRange(at(10, 0), at(11, 0));
    window->reload(&error);
    QTemporaryDir dir;
    const QString csv = dir.filePath(QStringLiteral("curve.csv"));
    checks->expect(window->exportCsv(csv, &error), QStringLiteral("导出 CSV 失败：") + error);
    QFile file(csv);
    file.open(QIODevice::ReadOnly);
    const QByteArray bytes = file.readAll();
    checks->expect(bytes.startsWith("\xEF\xBB\xBF") && bytes.count("\r\n") == 1 + 24 + 1 + 1 + 2,
                   QStringLiteral("导出的 CSV 不是表头、24 行、空行、统计表头和 2 行"));
    const QString png = dir.filePath(QStringLiteral("curve.png"));
    checks->expect(window->savePng(png, &error) && QFileInfo(png).size() > 0,
                   QStringLiteral("存图片失败：") + error);
    checks->expect(window->printHtml().contains(QStringLiteral("data:image/png;base64,")),
                   QStringLiteral("打印的内容里没有图"));

    window->showCurves(QList<qint64>() << 4, at(10, 0), at(11, 0), 2);
    settle(window);
    checks->expect(
        window->curves().size() == 1 && window->plot()->drawMode() == arp::trend::DrawMode::Buckets,
        QStringLiteral("从历史查询转来时没有带上点和小时粒度"));
    checks->expect(window->showSignal(1, 13, &error) && window->curves().size() == 1 &&
                       window->curves().first().registration.ID == 4,
                   QStringLiteral("从主接线图打开时没有选上这个点的登记"));
    checks->expect(!window->showSignal(1, 999, &error) && !error.isEmpty(),
                   QStringLiteral("没有登记的点没有说明"));
}

void checkRealtime(TrendWindow *window, Checks *checks) {
    arp::realtime::MemoryLiveDataSource live;
    arp::realtime::LivePoint point;
    point.value = 150.0;
    point.status = 0;
    live.setAnalog(11, point);
    window->setLiveSource(&live);
    selectOnly(window, QList<qint64>() << 1);
    window->setLiveWindowMinutes(10);
    window->setMode(TrendWindow::Mode::Realtime);
    settle(window);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    window->tickLive(now + 1000);
    point.value = 151.0;
    live.setAnalog(11, point);
    window->tickLive(now + 2000);
    const QList<arp::trend::TrendCurve> curves = window->curves();
    checks->expect(curves.size() == 1 && curves.first().points.size() >= 2 &&
                       curves.first().points.last().value == 151.0 &&
                       window->plot()->toMs() == now + 2000 &&
                       window->plot()->fromMs() == now + 2000 - 600000,
                   QStringLiteral("实时滚动没有追加断面或窗口不是 10 分钟"));
    window->plot()->setCursorAt(now + 1500, true);
    window->tickLive(now + 3000);
    QLabel *paused = window->findChild<QLabel *>(QStringLiteral("trend.paused"));
    checks->expect(window->livePaused() && window->plot()->toMs() == now + 2000 &&
                       paused != nullptr && paused->isVisibleTo(window),
                   QStringLiteral("固定游标后实时没有暂停，或没有写「已暂停」"));
    window->plot()->clearCursor();
    window->setMode(TrendWindow::Mode::History);
    settle(window);
    window->setLiveSource(nullptr);
}

void prepare(TrendWindow *window, arp::hisstore::MemoryBackend *backend) {
    QHash<qint64, QString> analog;
    QHash<qint64, QString> power;
    units(&analog, &power);
    writeCurves(backend);
    window->setSources(registrations(), backend, analog, power);
}

/* UI-25 回归：1e9 级 ULP 抖动与 ±Inf / NaN 数据下，isGoodPoint、niceRange 与 TrendPlot::drawAxes
 * 必须拦截非有限值、保证最小有效跨度与严格步进，渲染不死循环不冻结。 */
void checkDegenerateAndNonFinite(Checks *checks) {
    const double posInf = std::numeric_limits<double>::infinity();
    const double negInf = -std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();

    checks->expect(arp::trend::isGoodPoint(HistoryPoint(0, 12.5, 0)) &&
                       !arp::trend::isGoodPoint(HistoryPoint(0, nan, 0)) &&
                       !arp::trend::isGoodPoint(HistoryPoint(0, posInf, 0)) &&
                       !arp::trend::isGoodPoint(HistoryPoint(0, negInf, 0)) &&
                       !arp::trend::isGoodPoint(HistoryPoint(0, 12.5, arp::scada::quality::Invalid)),
                   QStringLiteral("UI-25 isGoodPoint 未正确拦截 NaN / ±Inf / 无效品质"));

    const double base1e9 = 1e9;
    const double jitter1e9 = std::nextafter(base1e9, posInf);
    const double negBase1e9 = -1e9;
    const double negJitter1e9 = std::nextafter(negBase1e9, posInf);
    const double base1e15 = 1e15;
    const double jitter1e15 = std::nextafter(base1e15, posInf);
    const struct RangeCase {
        double low;
        double high;
        bool checkMinSpan;
        const char *label;
    } cases[] = {
        {base1e9, jitter1e9, true, "1e9 ULP 抖动"},
        {negBase1e9, negJitter1e9, true, "-1e9 ULP 抖动"},
        {base1e15, jitter1e15, true, "1e15 ULP 抖动"},
        {posInf, posInf, false, "+Inf/+Inf"},
        {negInf, posInf, false, "-Inf/+Inf"},
        {nan, 10.0, false, "NaN/10"},
        {10.0, nan, false, "10/NaN"},
        {-1e308, 1e308, false, "-1e308/1e308"},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        double outLow = 0.0;
        double outHigh = 0.0;
        double step = 0.0;
        arp::trend::niceRange(cases[i].low, cases[i].high, &outLow, &outHigh, &step);
        const bool finite = std::isfinite(outLow) && std::isfinite(outHigh) && std::isfinite(step);
        const bool progresses = step > 0.0 && outHigh > outLow && (outLow + step > outLow);
        bool spanOk = true;
        if (cases[i].checkMinSpan) {
            const double minSpan = qMax(1e-9, qAbs(cases[i].low) * 1e-12);
            spanOk = (outHigh - outLow) >= minSpan;
        }
        checks->expect(finite && progresses && spanOk,
                       QStringLiteral("UI-25 niceRange(%1) 输出异常：low=%2 high=%3 step=%4")
                           .arg(QString::fromUtf8(cases[i].label))
                           .arg(outLow)
                           .arg(outHigh)
                           .arg(step));
    }

    const qint64 t0 = msAt(10, 0);
    const qint64 t1 = msAt(10, 1);
    const qint64 t2 = msAt(10, 2);
    const qint64 t3 = msAt(10, 3);
    const qint64 t4 = msAt(10, 4);

    arp::trend::TrendCurve ulpCurve;
    ulpCurve.name = QStringLiteral("1e9 ULP 抖动");
    ulpCurve.unit = QStringLiteral("kWh");
    ulpCurve.color = arp::ui::CurveColors::color(0);
    ulpCurve.points << HistoryPoint(t0, base1e9, 0) << HistoryPoint(t1, jitter1e9, 0)
                    << HistoryPoint(t2, base1e9, 0) << HistoryPoint(t3, jitter1e9, 0);

    arp::trend::TrendCurve infMixedCurve;
    infMixedCurve.name = QStringLiteral("含 Inf 曲线");
    infMixedCurve.unit = QStringLiteral("kV");
    infMixedCurve.color = arp::ui::CurveColors::color(1);
    infMixedCurve.points << HistoryPoint(t0, 10.0, 0) << HistoryPoint(t1, posInf, 0)
                         << HistoryPoint(t2, 20.0, 0) << HistoryPoint(t3, negInf, 0);

    arp::trend::TrendCurve allInfCurve;
    allInfCurve.name = QStringLiteral("全 Inf 曲线");
    allInfCurve.unit = QStringLiteral("A");
    allInfCurve.color = arp::ui::CurveColors::color(2);
    allInfCurve.points << HistoryPoint(t0, posInf, 0) << HistoryPoint(t2, negInf, 0);

    double mixedLow = 0.0;
    double mixedHigh = 0.0;
    const bool hasMixed = arp::trend::valueRange(infMixedCurve.points, t0, t4, &mixedLow, &mixedHigh);
    double allInfLow = 0.0;
    double allInfHigh = 0.0;
    const bool hasAllInf =
        arp::trend::valueRange(allInfCurve.points, t0, t4, &allInfLow, &allInfHigh);
    const QList<arp::hisstore::TimeInterval> infGaps =
        arp::trend::curveGaps(infMixedCurve.points, t0, t4);
    checks->expect(hasMixed && mixedLow == 10.0 && mixedHigh == 20.0 && !hasAllInf &&
                       arp::trend::curveRuns(infMixedCurve.points, t0, t4, arp::trend::LineStyle::Step)
                               .size() == 2 &&
                       infGaps.size() == 2,
                   QStringLiteral("UI-25 ±Inf 未从值域/连续段过滤或未记入不可用区间"));

    arp::trend::TrendPlot plot;
    plot.setAttribute(Qt::WA_DontShowOnScreen, true);
    plot.resize(640, 360);
    plot.setRange(t0, t4);
    plot.setCurves(QList<arp::trend::TrendCurve>() << ulpCurve << infMixedCurve << allInfCurve);
    plot.setCursorAt(t1 + 1000, true);
    QElapsedTimer timer;
    timer.start();
    const QPixmap rendered = plot.grab();
    const qint64 elapsedMs = timer.elapsed();
    const QList<arp::trend::TrendPlot::Axis> axes = plot.axes();
    bool axesHealthy = axes.size() == 3;
    for (int a = 0; a < axes.size(); ++a) {
        const arp::trend::TrendPlot::Axis &axis = axes.at(a);
        axesHealthy = axesHealthy && std::isfinite(axis.low) && std::isfinite(axis.high) &&
                      std::isfinite(axis.step) && axis.step > 0.0 && axis.high > axis.low &&
                      (axis.low + axis.step > axis.low);
    }
    const QList<arp::trend::Reading> readings = plot.readings();
    const bool infRejected = readings.size() == 3 && !readings.at(1).found && !readings.at(1).good &&
                             !readings.at(2).found && !readings.at(2).good;
    checks->expect(!rendered.isNull() && elapsedMs < 5000 && axesHealthy && infRejected,
                   QStringLiteral("UI-25 1e9 ULP 抖动与 ±Inf 渲染异常（耗时 %1 ms）").arg(elapsedMs));
}

int runCheck() {
    Checks checks;
    arp::hisstore::MemoryBackend backend;
    TrendWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    prepare(&window, &backend);
    window.show();
    checkColors(&checks);
    checkPixelRuns(&checks);
    checkDegenerateAndNonFinite(&checks);
    checkHistory(&window, &checks);
    checkOutputs(&window, &checks);
    checkRealtime(&window, &checks);
    {
        checks.expect(!window.showSignal(1, 999999, nullptr),
                      QStringLiteral("UI-27 showSignal 查无登记且 error 为空指针时不崩溃"));
        arp::realtime::MemoryLiveDataSource nanLive;
        arp::realtime::LivePoint nanPt;
        nanPt.value = std::numeric_limits<double>::quiet_NaN();
        nanPt.status = 0;
        nanPt.timeTag = msAt(10, 12, 0);
        nanLive.setAnalog(11, nanPt);
        window.setLiveSource(&nanLive);
        selectOnly(&window, QList<qint64>() << 1);
        window.setMode(TrendWindow::Mode::Realtime);
        settle(&window);
        const qint64 liveBase = QDateTime::currentMSecsSinceEpoch();
        window.tickLive(liveBase + 1000);
        const int afterFirstNan =
            window.curves().isEmpty() ? 0 : window.curves().first().points.size();
        window.tickLive(liveBase + 2000);
        window.tickLive(liveBase + 3000);
        const int afterRepeatedNan =
            window.curves().isEmpty() ? 0 : window.curves().first().points.size();
        checks.expect(afterFirstNan > 0 && afterRepeatedNan == afterFirstNan,
                      QStringLiteral("UI-27 实时模式连续 NaN 按值未变去重，不无限追加点"));
        window.hide();
        window.show();
        window.setMode(TrendWindow::Mode::History);
        settle(&window);
        window.setLiveSource(nullptr);
    }
    for (int i = 0; i < checks.problems().size(); ++i) {
        printError(checks.problems().at(i));
    }
    if (!checks.problems().isEmpty()) {
        return 1;
    }
    printLine(stdout,
              QStringLiteral("%1: %2 项核对通过").arg(QLatin1String(kProgram)).arg(checks.count()));
    return 0;
}

/* 截图和版面检查用的画面：电压、电量、电压二三条，10 日一天，游标固定在 10:30。 */
void showSample(TrendWindow *window) {
    selectOnly(window, QList<qint64>() << 1 << 3 << 4);
    window->setRange(at(10, 0), at(11, 0));
    QString error;
    window->reload(&error);
    window->plot()->setCursorAt(msAt(10, 10, 30), true);
    QApplication::processEvents();
}

int runLayoutCheck(const QSize &screen) {
    arp::hisstore::MemoryBackend backend;
    TrendWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    prepare(&window, &backend);
    window.show();
    showSample(&window);
    const qreal ratio = qApp->devicePixelRatio();
    const QSize logical(qRound(screen.width() / ratio), qRound(screen.height() / ratio));
    const QStringList problems = arp::ui::LayoutAudit::findProblems(&window, logical);
    const QString where =
        QStringLiteral("%1x%2 缩放 %3").arg(screen.width()).arg(screen.height()).arg(ratio);
    for (int i = 0; i < problems.size(); ++i) {
        printError(where + QStringLiteral("：") + problems.at(i));
    }
    if (!problems.isEmpty()) {
        return 1;
    }
    printLine(stdout, QStringLiteral("%1: 版面检查通过（%2）").arg(QLatin1String(kProgram), where));
    return 0;
}

/* 性能用的曲线：count 条分钟级遥测（101 起编号），从 first 起 days 天，每分钟一个变化点。 */
QList<HTDAYSTORE> writeBenchCurves(arp::hisstore::MemoryBackend *backend, int count,
                                   const QDate &first, int days) {
    QList<HTDAYSTORE> out;
    QString error;
    quint32 noise = 12345;
    for (int c = 0; c < count; ++c) {
        out << registration(101 + c, 1, 101 + c, "性能曲线", 1, "性能间隔");
        out.last().SIGNAME += QString::number(c + 1);
        for (int d = 0; d < days; ++d) {
            Segment segment;
            segment.linkId = 101 + c;
            segment.storeMode = arp::hisstore::kStoreMinute;
            segment.startMs = QDateTime(first.addDays(d), QTime(0, 0)).toMSecsSinceEpoch();
            segment.periodMs = 60000;
            for (int m = 0; m < 1440; ++m) {
                noise = noise * 1103515245u + 12345u;
                const double wave = std::sin((d * 1440 + m) / 240.0 + c);
                segment.points << HistoryPoint(segment.startMs + m * 60000LL,
                                               100.0 * (c + 1) + 20.0 * wave + (noise >> 24) / 64.0,
                                               0);
            }
            backend->writeSegment(segment, &error);
        }
    }
    return out;
}

/* 一段工作平均每次多少毫秒。 */
double averageMs(const std::function<void()> &work, int repeat) {
    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < repeat; ++i) {
        work();
    }
    return timer.nsecsElapsed() / 1e6 / repeat;
}

/* 一种情形的耗时：读点（hisstore）、整理（纵轴、分段、统计表）、整幅重画、鼠标移动一次。 */
struct BenchResult {
    int points = 0;
    double readMs = 0.0;
    double applyMs = 0.0;
    double fullMs = 0.0;
    double moveMs = 0.0;
    int vertices = 0;
};

/*
 * 性能用的窗口：count 条分钟曲线（first 起 days 天）都勾上，窗口 1600x900。逐个情形调 measure：
 * 按粒度和天数重读一次（不算勾选时的后台重读），再量整幅重画和鼠标移动。
 */
class Bench {
public:
    Bench(int count, const QDate &first, int days) : m_first(first), m_days(days) {
        const QList<HTDAYSTORE> curves = writeBenchCurves(&m_backend, count, first, days);
        m_window.setAttribute(Qt::WA_DontShowOnScreen, true);
        QHash<qint64, QString> analog;
        for (int c = 0; c < curves.size(); ++c) {
            analog.insert(curves.at(c).SIGID,
                          c % 2 == 0 ? QStringLiteral("kV") : QStringLiteral("MW"));
            m_ids << curves.at(c).ID;
        }
        m_window.setSources(curves, &m_backend, analog, QHash<qint64, QString>());
        m_window.resize(1600, 900);
        m_window.show();
        m_window.setRange(QDateTime(first, QTime(0, 0)), QDateTime(first.addDays(1), QTime(0, 0)));
        selectOnly(&m_window, m_ids);
    }

    TrendWindow *window() { return &m_window; }

    BenchResult measure(int days, arp::trend::TrendGranularity granularity) {
        BenchResult result;
        arp::trend::TrendPlot *plot = m_window.plot();
        const QDateTime from(m_first.addDays((m_days - days) / 2), QTime(0, 0));
        m_window.setGranularity(granularity);
        m_window.setRange(from, from.addDays(days));
        QElapsedTimer timer;
        timer.start();
        QString error;
        m_window.reload(&error);
        const double loadMs = timer.nsecsElapsed() / 1e6;
        QList<arp::hisstore::SeriesKey> keys;
        for (int c = 0; c < m_ids.size(); ++c) {
            keys << arp::hisstore::SeriesKey(m_ids.at(c), arp::hisstore::kStoreMinute);
        }
        QList<QList<HistoryPoint> > raw;
        arp::hisstore::HistoryQuery query(&m_backend);
        timer.restart();
        query.rawRanges(keys, from.toMSecsSinceEpoch(), from.addDays(days).toMSecsSinceEpoch(),
                        &raw, &error);
        result.readMs = timer.nsecsElapsed() / 1e6;
        result.applyMs = qMax(0.0, loadMs - result.readMs);
        for (int c = 0; c < m_window.curves().size(); ++c) {
            result.points += m_window.curves().at(c).points.size();
        }
        plot->clearCursor();
        result.fullMs = averageMs(
            [plot]() {
                plot->setLineStyle(plot->lineStyle());
                plot->grab();
            },
            3);
        result.vertices = plot->drawnVertices();
        const qint64 fromMs = plot->fromMs();
        const qint64 span = plot->toMs() - fromMs;
        int step = 0;
        result.moveMs = averageMs(
            [plot, fromMs, span, &step]() {
                plot->setCursorAt(fromMs + span * (++step % 97) / 97, false);
                plot->grab();
            },
            20);
        return result;
    }

private:
    arp::hisstore::MemoryBackend m_backend;
    TrendWindow m_window;
    QDate m_first;
    int m_days;
    QList<qint64> m_ids;
};

/* --bench：8 条分钟曲线一年，几种跨度和粒度的耗时打印出来（不判对错）。 */
int runBench() {
    Bench bench(8, QDate(2025, 1, 1), 365);
    const arp::trend::TrendPlot *plot = bench.window()->plot();
    struct Case {
        const char *name;
        int days;
        arp::trend::TrendGranularity granularity;
    };
    const Case cases[] = {{"1 天 分钟", 1, arp::trend::TrendGranularity::Auto},
                          {"31 天 逐点", 31, arp::trend::TrendGranularity::Auto},
                          {"365 天 包络", 365, arp::trend::TrendGranularity::Auto},
                          {"365 天 原始", 365, arp::trend::TrendGranularity::Raw},
                          {"365 天 日统计", 365, arp::trend::TrendGranularity::DayStats}};
    printLine(stdout,
              QStringLiteral("8 条曲线，绘图区 %1x%2").arg(plot->width()).arg(plot->height()));
    printLine(stdout,
              QStringLiteral("情形\t点数\t读点ms\t整理ms\t整幅重画ms\t画的点数\t鼠标移动ms"));
    for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); ++k) {
        const BenchResult r = bench.measure(cases[k].days, cases[k].granularity);
        printLine(stdout, QStringLiteral("%1\t%2\t%3\t%4\t%5\t%6\t%7")
                              .arg(QString::fromUtf8(cases[k].name))
                              .arg(r.points)
                              .arg(r.readMs, 0, 'f', 1)
                              .arg(r.applyMs, 0, 'f', 1)
                              .arg(r.fullMs, 0, 'f', 1)
                              .arg(r.vertices)
                              .arg(r.moveMs, 0, 'f', 1));
    }
    return 0;
}

/*
 * --perf-check（ctest trend_perf）：8 条分钟曲线 31 天（36 万点，改前重画一次 9 秒）。
 * 画的点数不超过每条每像素列 4 个；整幅重画、鼠标移动的耗时上限放得很宽，只拦住退回逐点重画。
 */
int runPerfCheck() {
    Bench bench(8, QDate(2025, 1, 1), 31);
    const BenchResult r = bench.measure(31, arp::trend::TrendGranularity::Auto);
    const int width = bench.window()->plot()->plotRect().width();
    Checks checks;
    checks.expect(r.points > 300000,
                  QStringLiteral("性能用的曲线没有读进来（%1 点）").arg(r.points));
    checks.expect(r.vertices <= 8 * 4 * (width + 2),
                  QStringLiteral("画了 %1 个点，超过每条每像素列 4 个").arg(r.vertices));
    checks.expect(r.fullMs < 2000.0, QStringLiteral("整幅重画 %1 ms").arg(r.fullMs, 0, 'f', 1));
    checks.expect(r.moveMs < 100.0, QStringLiteral("鼠标移动一次 %1 ms").arg(r.moveMs, 0, 'f', 1));
    for (int i = 0; i < checks.problems().size(); ++i) {
        printError(checks.problems().at(i));
    }
    if (!checks.problems().isEmpty()) {
        return 1;
    }
    printLine(stdout, QStringLiteral("%1: 性能核对通过（%2 点，画 %3 点，整幅 %4 ms，移动 %5 ms）")
                          .arg(QLatin1String(kProgram))
                          .arg(r.points)
                          .arg(r.vertices)
                          .arg(r.fullMs, 0, 'f', 1)
                          .arg(r.moveMs, 0, 'f', 1));
    return 0;
}

int runSnap(const QString &target) {
    if (!QDir().mkpath(target)) {
        printError(QStringLiteral("建不了截图目录：") + target);
        return 1;
    }
    arp::hisstore::MemoryBackend backend;
    TrendWindow window;
    window.setAttribute(Qt::WA_DontShowOnScreen, true);
    prepare(&window, &backend);
    window.show();
    showSample(&window);
    bool ok = window.grab().save(QDir(target).filePath(QStringLiteral("curve-history.png")));

    selectOnly(&window, QList<qint64>() << 1);
    window.setOverlay(arp::trend::Overlay::Yesterday);
    QString error;
    window.reload(&error);
    window.plot()->setCursorAt(msAt(10, 15), true);
    QApplication::processEvents();
    ok = window.grab().save(QDir(target).filePath(QStringLiteral("curve-overlay.png"))) && ok;
    window.setOverlay(arp::trend::Overlay::None);

    selectOnly(&window, QList<qint64>() << 1 << 4);
    window.setGranularity(arp::trend::TrendGranularity::HourStats);
    window.reload(&error);
    window.plot()->setCursorAt(msAt(10, 8, 30), true);
    QApplication::processEvents();
    ok = window.grab().save(QDir(target).filePath(QStringLiteral("curve-hourstats.png"))) && ok;
    window.setGranularity(arp::trend::TrendGranularity::Auto);

    // 阶梯加点：真实的采样点标在线上。
    window.setPointStyle(arp::trend::PointStyle::Marked);
    window.reload(&error);
    window.plot()->setCursorAt(msAt(10, 17, 30), true);
    QApplication::processEvents();
    ok = window.grab().save(QDir(target).filePath(QStringLiteral("curve-marked.png"))) && ok;
    window.setLineStyle(arp::trend::LineStyle::Step);

    // 实时：最近一小时的分钟数据先写进内存后端，再每秒追加断面。
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    Segment recent;
    recent.linkId = 1;
    recent.storeMode = arp::hisstore::kStoreMinute;
    recent.startMs =
        (now / kMsPerDay) * kMsPerDay - QDateTime::currentDateTime().offsetFromUtc() * 1000LL;
    recent.periodMs = 60000;
    for (qint64 t = recent.startMs; t < now; t += 60000) {
        recent.points << HistoryPoint(t, 110.0 + 2.0 * std::sin((t - recent.startMs) / 600000.0),
                                      0);
    }
    backend.writeSegment(recent, &error);
    arp::realtime::MemoryLiveDataSource live;
    window.setLiveSource(&live);
    selectOnly(&window, QList<qint64>() << 1);
    window.setLiveWindowMinutes(60);
    window.setMode(TrendWindow::Mode::Realtime);
    settle(&window);
    for (int i = 0; i < 30; ++i) {
        arp::realtime::LivePoint point;
        point.value = 111.0 + 0.1 * i;
        live.setAnalog(11, point);
        window.tickLive(now + i * 1000);
    }
    window.plot()->setCursorAt(now + 20000 - 600000, true);
    window.tickLive(now + 31000);
    QApplication::processEvents();
    ok = window.grab().save(QDir(target).filePath(QStringLiteral("curve-realtime.png"))) && ok;
    if (!ok) {
        printError(QStringLiteral("截图保存失败：") + target);
    }
    return ok ? 0 : 1;
}

void printHelp() {
    printLine(
        stdout,
        QStringLiteral(
            "用法：arp_trend_check [--check | --perf-check | --bench | --layout-check <宽x高> |\n"
            "                       --snap <目录>]\n"
            "曲线查询窗口的自检：内存后端写已知曲线，核对绘图、读数、统计、叠加、实时滚动和导出；\n"
            "通过返回 0。\n"
            "  --perf-check  8 条分钟曲线 31 天：画的点数按像素列收窄，重画和鼠标移动不卡\n"
            "  --bench       8 条分钟曲线一年，打印几种跨度和粒度的耗时\n"
            "  --help     显示本帮助并退出\n"
            "  --version  显示版本并退出"));
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::ui::Metrics::prepareHighDpi();
    QApplication app(argc, argv);
    arp::ui::Palette::applyPaper(&app);
    const QStringList args = QCoreApplication::arguments().mid(1);
    if (args.contains(QStringLiteral("--help"))) {
        printHelp();
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        printLine(stdout, QStringLiteral("arp_trend_check 0.1.0"));
        return 0;
    }
    if (args.size() == 2 && args.at(0) == QLatin1String("--layout-check")) {
        const QStringList parts = args.at(1).split(QLatin1Char('x'));
        const QSize screen(parts.value(0).toInt(), parts.value(1).toInt());
        if (screen.width() < 320 || screen.height() < 240) {
            printError(QStringLiteral("--layout-check 需要「宽x高」，例如 1920x1080"));
            return 2;
        }
        return runLayoutCheck(screen);
    }
    if (args.size() == 2 && args.at(0) == QLatin1String("--snap")) {
        return runSnap(args.at(1));
    }
    if (args.size() == 1 && args.at(0) == QLatin1String("--bench")) {
        return runBench();
    }
    if (args.size() == 1 && args.at(0) == QLatin1String("--perf-check")) {
        return runPerfCheck();
    }
    if (args.isEmpty() || (args.size() == 1 && args.at(0) == QLatin1String("--check"))) {
        return runCheck();
    }
    printError(QStringLiteral("参数不对（用 --help 查看用法）"));
    return 2;
}
