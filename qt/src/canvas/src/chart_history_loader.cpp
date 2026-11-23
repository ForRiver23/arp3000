#include "arp/canvas/chart_history_loader.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/chart_style.h"

#include "arp/hisstore/bucket_aggregate.h"
#include "arp/hisstore/history_query.h"
#include "arp/hisstore/registration_list.h"

#include <QDate>
#include <QTime>

#include <limits>

namespace arp {
namespace canvas {

namespace {

const qint64 kSigTypeAnalog = 1;
const int kCurveStyleBar = 2;
const int kMaxRawPlotPoints = 720;

double missingValue()
{
    return std::numeric_limits<double>::quiet_NaN();
}

bool isHistoryChartElement(const CanvasElement &element)
{
    if (chartKindOf(element) == ChartElementKind::None) {
        return false;
    }
    return chartStyleOf(element).curveType != 0;
}

qint64 resolveCurveSignalId(const CanvasSceneData &scene, const CanvasElement &element,
                            const ChartStyle &style, int curveIndex)
{
    if (curveIndex < 0 || curveIndex >= style.curves.size()) {
        return 0;
    }
    qint64 id = style.curves.at(curveIndex).signalId;
    if (id > 0 || curveIndex != 0) {
        return id;
    }
    const PointBinding *point = scene.bindingForElement(element.id);
    if (point != nullptr && point->tableKind == PointTableKind::RtAnalog && point->signalId > 0) {
        return point->signalId;
    }
    if (element.decision.signalKind == PointTableKind::RtAnalog && element.decision.signalId > 0) {
        return element.decision.signalId;
    }
    return element.chart.analogSignalId;
}

const acquire::HTDAYSTORE *resolveRegistration(const CanvasSceneData &scene,
                                               const CanvasElement &element,
                                               const ChartStyle &style, int curveIndex,
                                               const hisstore::RegistrationList &registrations)
{
    const qint64 signalId = resolveCurveSignalId(scene, element, style, curveIndex);
    if (signalId > 0) {
        const acquire::HTDAYSTORE *reg = registrations.findSignal(kSigTypeAnalog, signalId);
        if (reg != nullptr) {
            return reg;
        }
    }
    if (curveIndex == 0 && element.chart.dayStoreId > 0) {
        return registrations.find(element.chart.dayStoreId);
    }
    return nullptr;
}

hisstore::BucketValue bucketValueOf(int valueType)
{
    switch (valueType) {
        case 1:
            return hisstore::BucketValue::Average;
        case 2:
            return hisstore::BucketValue::Maximum;
        case 3:
            return hisstore::BucketValue::Minimum;
        case 0:
        default:
            return hisstore::BucketValue::Last;
    }
}

/* 日曲线原始变化点：超出 kMaxRawPlotPoints 个时按时间槽抽稀，保留断点和最新样点。 */
ChartSeries pointsToDaySeries(const QList<hisstore::HistoryPoint> &points, qint64 dayStartMs)
{
    ChartSeries series;
    if (points.isEmpty()) {
        return series;
    }
    const double missing = missingValue();
    const qint64 minGapMs = points.size() > kMaxRawPlotPoints ? (86400000LL / kMaxRawPlotPoints) : 0;
    qint64 lastKeptMs = -1;
    bool lastWasMissing = false;
    series.reserve(qMin(points.size(), kMaxRawPlotPoints + 8));
    for (int i = 0; i < points.size(); ++i) {
        const hisstore::HistoryPoint &pt = points.at(i);
        const bool good = hisstore::isGoodPoint(pt);
        const double x = static_cast<double>(pt.timeMs - dayStartMs) / 3600000.0;
        const double y = good ? pt.value : missing;
        if (minGapMs > 0 && lastKeptMs >= 0 && i + 1 < points.size() && good == !lastWasMissing
            && pt.timeMs - lastKeptMs < minGapMs) {
            continue;
        }
        series.append(QPointF(x, y));
        lastKeptMs = pt.timeMs;
        lastWasMissing = !good;
    }
    return series;
}

QList<qint64> monthStartsOfYear(int year, qint64 queryEndMs)
{
    QList<qint64> starts;
    for (int m = 1; m <= 12; ++m) {
        const qint64 ms = QDateTime(QDate(year, m, 1), QTime(0, 0, 0)).toMSecsSinceEpoch();
        if (ms >= queryEndMs) {
            break;
        }
        starts.append(ms);
    }
    return starts;
}

bool loadCurveSeries(hisstore::HistoryQuery *query, const acquire::HTDAYSTORE &reg,
                     const ChartStyle &style, const ChartCurve &curve, const QDateTime &now,
                     ChartSeries *out, QString *error)
{
    out->clear();
    const QDate today = now.date();
    const qint64 nowMs = now.toMSecsSinceEpoch();
    const double missing = missingValue();
    const bool meter = (reg.SIGTYPE == 3);

    if (style.curveType == 1) {
        const qint64 dayStartMs = QDateTime(today, QTime(0, 0, 0)).toMSecsSinceEpoch();
        const qint64 dayEndMs = QDateTime(today.addDays(1), QTime(0, 0, 0)).toMSecsSinceEpoch();
        const qint64 queryEndMs = qMin(dayEndMs, nowMs);
        if (queryEndMs <= dayStartMs) {
            return true;
        }
        const bool useBuckets = (curve.style == kCurveStyleBar || curve.valueType != 0);
        if (!useBuckets) {
            QList<hisstore::HistoryPoint> points;
            if (!query->rawRange(reg.ID, static_cast<int>(reg.STOREMODE), dayStartMs, queryEndMs,
                                 &points, error)) {
                return false;
            }
            *out = pointsToDaySeries(points, dayStartMs);
            return true;
        }
        const QList<qint64> starts =
            hisstore::bucketStarts(dayStartMs, queryEndMs, hisstore::BucketWidth::Hour);
        if (starts.isEmpty()) {
            return true;
        }
        QList<hisstore::BucketStats> buckets;
        if (!query->buckets(reg.ID, static_cast<int>(reg.STOREMODE), starts, queryEndMs, &buckets,
                            nullptr, error)) {
            return false;
        }
        const hisstore::BucketValue which = bucketValueOf(curve.valueType);
        const double xOffset = (curve.style == kCurveStyleBar) ? 0.5 : 0.0;
        out->reserve(buckets.size());
        for (int i = 0; i < buckets.size(); ++i) {
            const int hour = QDateTime::fromMSecsSinceEpoch(buckets.at(i).startMs).time().hour();
            double val = missing;
            if (!buckets.at(i).value(which, meter, &val)) {
                val = missing;
            }
            out->append(QPointF(static_cast<double>(hour) + xOffset, val));
        }
        return true;
    }

    if (style.curveType == 2) {
        const QDate firstDay(today.year(), today.month(), 1);
        const qint64 startMs = QDateTime(firstDay, QTime(0, 0, 0)).toMSecsSinceEpoch();
        const qint64 endMs = QDateTime(firstDay.addMonths(1), QTime(0, 0, 0)).toMSecsSinceEpoch();
        const qint64 queryEndMs = qMin(endMs, nowMs);
        if (queryEndMs <= startMs) {
            return true;
        }
        const QList<qint64> starts =
            hisstore::bucketStarts(startMs, queryEndMs, hisstore::BucketWidth::Day);
        if (starts.isEmpty()) {
            return true;
        }
        QList<hisstore::BucketStats> buckets;
        if (!query->buckets(reg.ID, static_cast<int>(reg.STOREMODE), starts, queryEndMs, &buckets,
                            nullptr, error)) {
            return false;
        }
        const hisstore::BucketValue which = bucketValueOf(curve.valueType);
        out->reserve(buckets.size());
        for (int i = 0; i < buckets.size(); ++i) {
            const int day = QDateTime::fromMSecsSinceEpoch(buckets.at(i).startMs).date().day();
            double val = missing;
            if (!buckets.at(i).value(which, meter, &val)) {
                val = missing;
            }
            out->append(QPointF(static_cast<double>(day), val));
        }
        return true;
    }

    if (style.curveType == 3) {
        const QDate firstDay(today.year(), 1, 1);
        const qint64 startMs = QDateTime(firstDay, QTime(0, 0, 0)).toMSecsSinceEpoch();
        const qint64 endMs = QDateTime(firstDay.addYears(1), QTime(0, 0, 0)).toMSecsSinceEpoch();
        const qint64 queryEndMs = qMin(endMs, nowMs);
        if (queryEndMs <= startMs) {
            return true;
        }
        const QList<qint64> starts = monthStartsOfYear(today.year(), queryEndMs);
        if (starts.isEmpty()) {
            return true;
        }
        QList<hisstore::BucketStats> buckets;
        if (!query->buckets(reg.ID, static_cast<int>(reg.STOREMODE), starts, queryEndMs, &buckets,
                            nullptr, error)) {
            return false;
        }
        const hisstore::BucketValue which = bucketValueOf(curve.valueType);
        out->reserve(buckets.size());
        for (int i = 0; i < buckets.size(); ++i) {
            const int month = QDateTime::fromMSecsSinceEpoch(buckets.at(i).startMs).date().month();
            double val = missing;
            if (!buckets.at(i).value(which, meter, &val)) {
                val = missing;
            }
            out->append(QPointF(static_cast<double>(month), val));
        }
        return true;
    }

    return true;
}

}  // namespace

bool sceneHasHistoryCharts(const CanvasSceneData &scene)
{
    const QList<CanvasElement> &elements = scene.elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (isHistoryChartElement(elements.at(i))) {
            return true;
        }
    }
    return false;
}

bool loadChartHistoryElement(const CanvasSceneData &scene, const CanvasElement &element,
                             hisstore::HistoryBackend *backend,
                             const hisstore::RegistrationList &registrations, const QDateTime &now,
                             QList<ChartSeries> *out, QString *error)
{
    if (out == nullptr) {
        return false;
    }
    out->clear();
    if (!isHistoryChartElement(element) || backend == nullptr) {
        return true;
    }
    const ChartStyle style = chartStyleOf(element);
    const QDateTime when = now.isValid() ? now : QDateTime::currentDateTime();
    hisstore::HistoryQuery query(backend);
    out->reserve(style.curves.size());
    for (int c = 0; c < style.curves.size(); ++c) {
        ChartSeries series;
        const acquire::HTDAYSTORE *reg =
            resolveRegistration(scene, element, style, c, registrations);
        if (reg != nullptr) {
            if (!loadCurveSeries(&query, *reg, style, style.curves.at(c), when, &series, error)) {
                return false;
            }
        }
        out->append(series);
    }
    return true;
}

QList<ChartHistoryResult> loadChartHistoryScene(const CanvasSceneData &scene,
                                                hisstore::HistoryBackend *backend,
                                                const hisstore::RegistrationList &registrations,
                                                const QDateTime &now, QString *error)
{
    QList<ChartHistoryResult> results;
    if (backend == nullptr) {
        return results;
    }
    const QList<CanvasElement> &elements = scene.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const CanvasElement &element = elements.at(i);
        if (!isHistoryChartElement(element)) {
            continue;
        }
        ChartHistoryResult item;
        item.elementId = element.id;
        QString localError;
        if (loadChartHistoryElement(scene, element, backend, registrations, now, &item.series,
                                    &localError)) {
            results.append(item);
        } else if (error != nullptr && error->isEmpty()) {
            *error = localError;
        }
    }
    return results;
}

}  // namespace canvas
}  // namespace arp
