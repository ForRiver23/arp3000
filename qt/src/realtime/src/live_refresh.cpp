#include "live_refresh.h"

#include "arp/realtime/live_data_source.h"
#include "arp/realtime/column_spec.h"
#include "arp/realtime/memory_store.h"

#include <QDateTime>
#include <QVariant>
#include <QVector>

namespace arp {
namespace realtime {

namespace {

// 断面时标是 Unix 纪元毫秒，0 表示没有时标。
QVariant timeOf(qint64 timeTag)
{
    if (timeTag == 0) {
        return QVariant(QDateTime());
    }
    return QVariant(QDateTime::fromMSecsSinceEpoch(timeTag));
}

// 一张表的列号，按名字取一次。
struct Columns {
    explicit Columns(TableKind kind)
        : id(columnIndex(kind, kind == TableKind::Analog
                                   ? "YCSIGNALID"
                                   : (kind == TableKind::Digital ? "YXSIGNALID" : "YMSIGNALID"))),
          value(columnIndex(kind, "REALVALUE")),
          old(columnIndex(kind, "VALUEOLD")),
          delta(columnIndex(kind, "DVALUE")),
          status(columnIndex(kind, "STATUS")),
          time(columnIndex(kind, "CURRENTTIMETAG")),
          breakLimit(columnIndex(kind, "BREAKLIMIT"))
    {
    }

    int id;
    int value;
    int old;
    int delta;
    int status;
    int time;
    int breakLimit;
};

// 遥信的值是 0 到 3 的整数（单点、双点），表里按整数存；遥测、遥脉按实数存。
CellChanges changesOf(TableKind kind, const Columns &columns, const QVector<QVariant> &row,
                      const LivePoint &point, bool valueSame, bool statusSame, bool timeSame,
                      bool breakLimitSame)
{
    CellChanges changes;
    changes.reserve(6);
    if (!valueSame) {
        const bool integer = kind == TableKind::Digital;
        const QVariant value = integer ? QVariant(static_cast<qlonglong>(qRound64(point.value)))
                                       : QVariant(point.value);
        const QVariant previous = row.at(columns.value);
        changes.append(qMakePair(columns.value, value));
        changes.append(qMakePair(columns.old, previous));
        if (previous.isNull()) {
            // 之前实时库里没有这个点：没有上次值，差值也不按 0 起算。
            changes.append(qMakePair(columns.delta, QVariant()));
        } else if (integer) {
            changes.append(qMakePair(columns.delta, QVariant(value.toLongLong()
                                                             - previous.toLongLong())));
        } else {
            changes.append(
                qMakePair(columns.delta, QVariant(value.toDouble() - previous.toDouble())));
        }
    }
    if (!statusSame) {
        changes.append(qMakePair(columns.status, QVariant(static_cast<qlonglong>(point.status))));
    }
    if (!timeSame) {
        changes.append(qMakePair(columns.time, timeOf(point.timeTag)));
    }
    if (!breakLimitSame && point.hasBreakLimit && columns.breakLimit >= 0) {
        changes.append(
            qMakePair(columns.breakLimit, QVariant(static_cast<qlonglong>(point.breakLimit))));
    }
    return changes;
}

int refreshTable(const LiveDataSource &source, TableKind kind, MemoryStore *store)
{
    const Columns columns(kind);
    const TableRows &rows = store->table(kind);
    QVector<qint64> ids;
    ids.reserve(rows.size());
    for (int row = 0; row < rows.size(); ++row) {
        ids.append(rows.at(row).at(columns.id).toLongLong());
    }
    QVector<LivePoint> points;
    QVector<bool> found;
    if (kind == TableKind::Analog) {
        source.analogBatch(ids, &points, &found);
    } else if (kind == TableKind::Digital) {
        source.digitalBatch(ids, &points, &found);
    } else {
        source.powerBatch(ids, &points, &found);
    }
    const bool integer = kind == TableKind::Digital;
    int changed = 0;
    for (int row = 0; row < ids.size() && row < found.size(); ++row) {
        const QVector<QVariant> &curRow = store->table(kind).at(row);
        if (!found.at(row)) {
            // 实时库里还没有这个点（前置、计算都没写过）：不显示配置库里存的 REALVALUE（那是导出或组态时的
            // 旧值，不是现场值），值和时标清空、品质按无效，与接线图「读不到点按品质无效」一致。
            const QVariant &curVal = curRow.at(columns.value);
            const QVariant &curStatus = curRow.at(columns.status);
            const QVariant &curTime = curRow.at(columns.time);
            const bool alreadyAbsent =
                curVal.isNull()
                && curStatus.type() == QVariant::LongLong
                && curStatus.toLongLong() == kLiveQualityInvalid
                && curTime.type() == QVariant::DateTime
                && !curTime.toDateTime().isValid();
            if (!alreadyAbsent) {
                CellChanges absent;
                absent.reserve(3);
                absent.append(qMakePair(columns.value, QVariant()));
                absent.append(
                    qMakePair(columns.status, QVariant(static_cast<qlonglong>(kLiveQualityInvalid))));
                absent.append(qMakePair(columns.time, timeOf(0)));
                changed += store->updateCells(kind, row, absent) ? 1 : 0;
            }
            continue;
        }
        const LivePoint &point = points.at(row);
        const QVariant &curVal = curRow.at(columns.value);
        const bool valueSame = integer
            ? (curVal.type() == QVariant::LongLong && curVal.toLongLong() == qRound64(point.value))
            : (curVal.type() == QVariant::Double && curVal.toDouble() == point.value);
        const QVariant &curStatus = curRow.at(columns.status);
        const bool statusSame =
            curStatus.type() == QVariant::LongLong && curStatus.toLongLong() == point.status;
        const QVariant &curTime = curRow.at(columns.time);
        const bool timeSame = curTime.type() == QVariant::DateTime
            && (point.timeTag == 0
                    ? !curTime.toDateTime().isValid()
                    : (curTime.toDateTime().isValid()
                       && curTime.toDateTime().toMSecsSinceEpoch() == point.timeTag));
        bool breakLimitSame = true;
        if (point.hasBreakLimit && columns.breakLimit >= 0) {
            const QVariant &curBreak = curRow.at(columns.breakLimit);
            breakLimitSame =
                curBreak.type() == QVariant::LongLong && curBreak.toLongLong() == point.breakLimit;
        }
        bool rowChanged = false;
        if (!valueSame || !statusSame || !timeSame || !breakLimitSame) {
            rowChanged = store->updateCells(
                kind, row,
                changesOf(kind, columns, curRow, point, valueSame, statusSame, timeSame,
                          breakLimitSame));
        }
        if (integer && store->setUnacked(ids.at(row), point.unacked)) {
            rowChanged = true;
        }
        changed += rowChanged ? 1 : 0;
    }
    return changed;
}

} // namespace

int refreshLiveValues(const LiveDataSource &source, MemoryStore *store)
{
    if (store == nullptr || !source.connected()) {
        return 0;
    }
    return refreshTable(source, TableKind::Analog, store)
           + refreshTable(source, TableKind::Digital, store)
           + refreshTable(source, TableKind::Power, store);
}

} // namespace realtime
} // namespace arp
