#include "arp/report/report_run_engine.h"

#include "arp/hisstore/store_units.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/report/report_formula_sheet.h"
#include "arp/report/report_history_reader.h"
#include "arp/report/report_period.h"

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPair>
#include <QStringList>

namespace arp {
namespace report {

namespace {

const double kMsPerHour = 3600000.0;

void setNumber(ReportCell *cell, double value)
{
    cell->hasRunValue = true;
    cell->runValue = value;
    cell->displayText = formatReportNumber(value, cell->decimalPlaces);
}

void setMissing(ReportCell *cell, const QString &reason)
{
    cell->missing = true;
    cell->displayText = QString::fromLatin1(kMissingDisplay);
    cell->runMessage = reason;
}

QString timeText(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

/* 回零或换表的说明：每段写前后两个表底的时刻和读数。 */
QString resetNote(const QList<hisstore::EnergyReset> &resets)
{
    QStringList spans;
    for (int i = 0; i < resets.size(); ++i) {
        const hisstore::EnergyReset &reset = resets.at(i);
        spans << QObject::tr("%1（%2）到 %3（%4）")
                     .arg(timeText(reset.beforeMs), QString::number(reset.beforeValue),
                          timeText(reset.afterMs), QString::number(reset.afterValue));
    }
    return QObject::tr("表底回零或换表 %1 次，这几段不计入：%2。").arg(resets.size()).arg(spans.join(QObject::tr("；")));
}

void keepFirst(QString *firstError, const QString &error)
{
    if (firstError->isEmpty() && !error.isEmpty()) {
        *firstError = error;
    }
}

} // namespace

/* 一个信号单元格要取的数。endMs 已截到「现在」。 */
struct ReportRunEngine::Request {
    int row;
    int col;
    qint64 linkId;
    int storeMode;
    int sigType;
    int valueType;
    qint64 startMs;
    qint64 endMs;
};

ReportRunEngine::ReportRunEngine(ReportDocument *document, arp::db::Database *db)
    : m_document(document)
    , m_history(new ReportHistoryReader(db))
    , m_hasDatabase(db != nullptr)
    , m_nowMs(-1)
{
}

ReportRunEngine::~ReportRunEngine()
{
}

void ReportRunEngine::setNow(qint64 nowMs)
{
    m_nowMs = nowMs;
}

void ReportRunEngine::fillTimeCells(const ReportPeriod &period)
{
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            ReportCell &cell = m_document->cellAt(row, col);
            if (cell.cellType == kCellTypeTimeLabel && period.isSlotValid(cell.offsetTime)) {
                cell.displayText = period.slotLabel(cell.offsetTime);
            }
        }
    }
}

bool ReportRunEngine::alignedOffset(int row, int col, qint64 *offset) const
{
    /* 纵向时间轴：时间在同一行；横向：时间在同一列。先找左边（上边）最近的，再找右边（下边）。 */
    const bool vertical = m_document->timeAxisOrientation() == kTimeAxisVertical;
    const int span = vertical ? m_document->colCount() : m_document->rowCount();
    const int here = vertical ? col : row;
    for (int pass = 0; pass < 2; ++pass) {
        const int step = pass == 0 ? -1 : 1;
        for (int i = here + step; i >= 0 && i < span; i += step) {
            const ReportCell &cell = vertical ? m_document->cellAt(row, i) : m_document->cellAt(i, col);
            if (cell.cellType == kCellTypeTimeLabel) {
                *offset = cell.offsetTime;
                return true;
            }
        }
    }
    return false;
}

void ReportRunEngine::fillSignalCells(const ReportPeriod &period, QString *firstError)
{
    const qint64 now = m_nowMs >= 0 ? m_nowMs : QDateTime::currentMSecsSinceEpoch();
    QList<Request> requests;
    /* 每个登记要读的范围，用来一次预读。 */
    QHash<QPair<qint64, int>, QPair<qint64, qint64> > ranges;
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            ReportCell &cell = m_document->cellAt(row, col);
            if (cell.cellType != kCellTypeSignal) {
                continue;
            }
            qint64 timeOffset = 0;
            QDateTime start = period.start();
            QDateTime end = period.end();
            if (alignedOffset(row, col, &timeOffset)) {
                if (!period.isSlotValid(timeOffset)) {
                    continue;
                }
                start = period.slotStart(timeOffset + cell.offsetTime);
                end = period.slotEnd(timeOffset + cell.offsetTime);
            }
            if (start.toMSecsSinceEpoch() >= now) {
                continue;
            }
            if (!m_hasDatabase) {
                setMissing(&cell, QObject::tr("没有连接配置库。"));
                keepFirst(firstError, QObject::tr("没有连接配置库，信号单元格取不到历史。"));
                continue;
            }
            HTDAYSTORE registration;
            bool found = false;
            QString error;
            if (!m_history->resolve(cell.linkId, cell.signalId, cell.sigType, &registration, &found, &error)) {
                setMissing(&cell, error);
                keepFirst(firstError, error);
                continue;
            }
            if (!found) {
                setMissing(&cell, QObject::tr("这个信号没有历史登记（登记号 %1，信号号 %2）。")
                                      .arg(cell.linkId).arg(cell.signalId));
                continue;
            }
            if (registration.STOREMODE != hisstore::kStoreMinute
                && registration.STOREMODE != hisstore::kStoreSecond) {
                setMissing(&cell, QObject::tr("历史登记 %1 的存储方式不是分钟级或秒级。").arg(registration.ID));
                continue;
            }
            Request request;
            request.row = row;
            request.col = col;
            request.linkId = registration.ID;
            request.storeMode = static_cast<int>(registration.STOREMODE);
            request.sigType = static_cast<int>(registration.SIGTYPE);
            request.valueType = cell.valueType;
            request.startMs = start.toMSecsSinceEpoch();
            request.endMs = qMin(end.toMSecsSinceEpoch(), now);
            requests.append(request);
            const QPair<qint64, int> key = qMakePair(request.linkId, request.storeMode);
            QPair<qint64, qint64> range = ranges.value(key, qMakePair(request.startMs, request.endMs + 1));
            range.first = qMin(range.first, request.startMs);
            range.second = qMax(range.second, request.endMs + 1);
            ranges.insert(key, range);
        }
    }
    /* 存储方式和范围相同的登记一次读（hisstore 的多登记读，关系库是一条语句）。
     * HistoryQuery 读起点所在段和前一段，预读也从前一段开始。 */
    QMap<QPair<int, QPair<qint64, qint64> >, QList<qint64> > groups;
    for (QHash<QPair<qint64, int>, QPair<qint64, qint64> >::const_iterator it = ranges.constBegin();
         it != ranges.constEnd(); ++it) {
        const int storeMode = it.key().second;
        const qint64 from = hisstore::segmentStartOf(storeMode, it.value().first)
                            - hisstore::segmentLengthMs(storeMode);
        groups[qMakePair(storeMode, qMakePair(from, it.value().second))].append(it.key().first);
    }
    for (QMap<QPair<int, QPair<qint64, qint64> >, QList<qint64> >::const_iterator it = groups.constBegin();
         it != groups.constEnd(); ++it) {
        QString error;
        if (!m_history->prefetch(it.value(), it.key().first, it.key().second.first, it.key().second.second,
                                 &error)) {
            keepFirst(firstError, error);
        }
    }
    for (int i = 0; i < requests.size(); ++i) {
        const Request &request = requests.at(i);
        evaluate(request, &m_document->cellAt(request.row, request.col), firstError);
    }
}

void ReportRunEngine::evaluate(const Request &request, ReportCell *cell, QString *firstError)
{
    QString error;
    const bool pointValue = request.valueType == kValueTypeRealtime
                            || request.valueType == kValueTypeCurvePoint;
    const bool energy = request.valueType == kValueTypeSum && request.sigType == kSigTypePower;
    if (pointValue || energy) {
        double first = 0.0;
        bool firstOk = false;
        if (!m_history->valueAt(request.linkId, request.storeMode, request.startMs, &first, &firstOk, &error)) {
            setMissing(cell, error);
            keepFirst(firstError, error);
            return;
        }
        if (!firstOk) {
            setMissing(cell, QObject::tr("%1 没有可用数据。").arg(timeText(request.startMs)));
            return;
        }
        if (pointValue) {
            setNumber(cell, first);
            return;
        }
        double last = 0.0;
        bool lastOk = false;
        if (!m_history->valueAt(request.linkId, request.storeMode, request.endMs, &last, &lastOk, &error)) {
            setMissing(cell, error);
            keepFirst(firstError, error);
            return;
        }
        if (!lastOk) {
            setMissing(cell, QObject::tr("%1 没有可用的表底。").arg(timeText(request.endMs)));
            return;
        }
        /* 电量是表底增量：回零或换表那段不计入，在属性栏标出是哪几段。 */
        hisstore::EnergyDelta delta;
        if (!m_history->energyDelta(request.linkId, request.storeMode, request.startMs, request.endMs, &delta,
                                    &error)) {
            setMissing(cell, error);
            keepFirst(firstError, error);
            return;
        }
        setNumber(cell, delta.delta);
        if (!delta.resets.isEmpty()) {
            cell->runMessage = resetNote(delta.resets);
        }
        return;
    }
    if (request.valueType != kValueTypeMax && request.valueType != kValueTypeMin
        && request.valueType != kValueTypeAvg && request.valueType != kValueTypeSum) {
        setMissing(cell, QObject::tr("不认识的取值类型（%1）。").arg(request.valueType));
        return;
    }
    if (request.endMs <= request.startMs) {
        setMissing(cell, QObject::tr("时段还没有数据。"));
        return;
    }
    hisstore::HistoryAggregate aggregate;
    if (!m_history->aggregate(request.linkId, request.storeMode, request.startMs, request.endMs, &aggregate,
                              &error)) {
        setMissing(cell, error);
        keepFirst(firstError, error);
        return;
    }
    if (!aggregate.hasValue) {
        setMissing(cell, QObject::tr("%1 起的时段内没有可用数据。").arg(timeText(request.startMs)));
        return;
    }
    switch (request.valueType) {
    case kValueTypeMax:
        setNumber(cell, aggregate.maxValue);
        break;
    case kValueTypeMin:
        setNumber(cell, aggregate.minValue);
        break;
    case kValueTypeAvg:
        setNumber(cell, aggregate.avgValue);
        break;
    default:
        setNumber(cell, aggregate.avgValue * static_cast<double>(aggregate.validMs) / kMsPerHour);
        break;
    }
}

bool ReportRunEngine::run(const QDate &date, QString *error)
{
    if (m_document == nullptr) {
        if (error != nullptr) {
            *error = QObject::tr("报表文档为空。");
        }
        return false;
    }
    m_document->clearRunResults();
    const ReportPeriod period(m_document->reportType(), date);
    fillTimeCells(period);
    QString firstError;
    fillSignalCells(period, &firstError);
    ReportFormulaSheet sheet(m_document);
    sheet.evaluateAll();
    if (!firstError.isEmpty()) {
        if (error != nullptr) {
            *error = firstError;
        }
        return false;
    }
    return true;
}

} // namespace report
} // namespace arp
