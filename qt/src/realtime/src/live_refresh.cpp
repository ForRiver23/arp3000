#include "live_refresh.h"

#include "arp/realtime/live_data_source.h"
#include "column_spec.h"
#include "memory_store.h"

#include <QDateTime>
#include <QList>
#include <QVariant>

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
                      const LivePoint &point)
{
    CellChanges changes;
    const bool integer = kind == TableKind::Digital;
    const QVariant value = integer ? QVariant(static_cast<qlonglong>(qRound64(point.value)))
                                   : QVariant(point.value);
    const QVariant previous = row.at(columns.value);
    if (previous != value) {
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
    changes.append(qMakePair(columns.status, QVariant(static_cast<qlonglong>(point.status))));
    changes.append(qMakePair(columns.time, timeOf(point.timeTag)));
    if (point.hasBreakLimit && columns.breakLimit >= 0) {
        changes.append(
            qMakePair(columns.breakLimit, QVariant(static_cast<qlonglong>(point.breakLimit))));
    }
    return changes;
}

int refreshTable(const LiveDataSource &source, TableKind kind, MemoryStore *store)
{
    const Columns columns(kind);
    const TableRows &rows = store->table(kind);
    QList<qint64> ids;
    ids.reserve(rows.size());
    for (int row = 0; row < rows.size(); ++row) {
        ids.append(rows.at(row).at(columns.id).toLongLong());
    }
    QList<LivePoint> points;
    QList<bool> found;
    if (kind == TableKind::Analog) {
        source.analogBatch(ids, &points, &found);
    } else if (kind == TableKind::Digital) {
        source.digitalBatch(ids, &points, &found);
    } else {
        source.powerBatch(ids, &points, &found);
    }
    int changed = 0;
    for (int row = 0; row < ids.size() && row < found.size(); ++row) {
        if (!found.at(row)) {
            // 实时库里还没有这个点（前置、计算都没写过）：不显示配置库里存的 REALVALUE（那是导出或组态时的
            // 旧值，不是现场值），值和时标清空、品质按无效，与接线图「读不到点按品质无效」一致。
            CellChanges absent;
            absent.append(qMakePair(columns.value, QVariant()));
            absent.append(qMakePair(columns.status, QVariant(static_cast<qlonglong>(kLiveQualityInvalid))));
            absent.append(qMakePair(columns.time, timeOf(0)));
            changed += store->updateCells(kind, row, absent) ? 1 : 0;
            continue;
        }
        const LivePoint &point = points.at(row);
        bool rowChanged =
            store->updateCells(kind, row, changesOf(kind, columns, store->table(kind).at(row), point));
        if (kind == TableKind::Digital && store->setUnacked(ids.at(row), point.unacked)) {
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
