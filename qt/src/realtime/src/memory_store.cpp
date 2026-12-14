#include "arp/realtime/memory_store.h"

#include <QDate>
#include <QTime>

namespace arp {
namespace realtime {

namespace {

QVariant i64(qint64 value)
{
    return QVariant(static_cast<qlonglong>(value));
}

QVariant real(double value)
{
    return QVariant(value);
}

QVariant text(const char *value)
{
    return QVariant(QString::fromUtf8(value));
}

QVariant stamp(int hour, int minute, int second)
{
    return QVariant(QDateTime(QDate(2026, 11, 9), QTime(hour, minute, second)));
}

QVariant opaque(int size)
{
    return QVariant(QByteArray(size, '\x01'));
}

const char *primaryIdColumn(TableKind kind)
{
    switch (kind) {
    case TableKind::Analog:
        return "YCSIGNALID";
    case TableKind::Digital:
        return "YXSIGNALID";
    case TableKind::Power:
        return "YMSIGNALID";
    case TableKind::Control:
        return "CTRLSIGNALID";
    case TableKind::Calculation:
        return "CALCID";
    case TableKind::BreakLimit:
        return "LOCALID";
    }
    return "";
}

} // namespace

MemoryStore::MemoryStore(QObject *parent)
    : QObject(parent),
      ycDropped_(0),
      yxDropped_(0),
      soeDropped_(0),
      ycCursor_(0),
      yxCursor_(0),
      soeCursor_(0),
      hasLastSoe_(false),
      lastSoeId_(0),
      lastSoeValue_(0),
      lastSoeMsec_(0)
{
    for (int k = 0; k < 6; ++k) {
        const TableKind kind = static_cast<TableKind>(k);
        idColumn_[k] = columnIndex(kind, primaryIdColumn(kind));
    }
    loadSamples();
    for (int k = 0; k < 6; ++k) {
        rebuildRowIndex(static_cast<TableKind>(k));
    }
    for (int i = 0; i < 3; ++i) {
        yc_.append(nextYc());
        yx_.append(nextYx());
        soe_.append(nextSoe());
    }
}

QString MemoryStore::loadError() const
{
    return loadError_;
}

int MemoryStore::rowCount(TableKind kind) const
{
    return rows_[static_cast<int>(kind)].size();
}

QVariant MemoryStore::cell(TableKind kind, int row, int column) const
{
    const QVector<QVector<QVariant> > &table = rows_[static_cast<int>(kind)];
    if (row < 0 || row >= table.size()) {
        return QVariant();
    }
    if (column < 0 || column >= table.at(row).size()) {
        return QVariant();
    }
    return table.at(row).at(column);
}

QString MemoryStore::bayName(qint64 bayId) const
{
    return names_.bays.value(bayId);
}

QString MemoryStore::unitName(qint64 unitId) const
{
    return names_.units.value(unitId);
}

QString MemoryStore::deviceName(qint64 unitId) const
{
    return names_.devices.value(unitId);
}

QString MemoryStore::siteName(qint64 siteId) const
{
    return names_.sites.value(siteId);
}

const StoreNames &MemoryStore::names() const
{
    return names_;
}

void MemoryStore::setNames(const StoreNames &names)
{
    names_ = names;
}

void MemoryStore::setCommissioningCatalog(const realtime::CommissioningCatalog &catalog)
{
    commissioning_ = catalog;
    emit commissioningReset();
}

const realtime::CommissioningCatalog &MemoryStore::commissioningCatalog() const
{
    return commissioning_;
}

void MemoryStore::rebuildRowIndex(TableKind kind)
{
    const int k = static_cast<int>(kind);
    QHash<qint64, int> &index = rowIndex_[k];
    index.clear();
    const int col = idColumn_[k];
    const TableRows &table = rows_[k];
    if (col < 0 || table.isEmpty()) {
        return;
    }
    index.reserve(table.size());
    for (int row = 0; row < table.size(); ++row) {
        if (col < table.at(row).size()) {
            const qint64 id = table.at(row).at(col).toLongLong();
            if (!index.contains(id)) {
                index.insert(id, row);
            }
        }
    }
}

void MemoryStore::replaceTable(TableKind kind, const TableRows &rows)
{
    emit tableAboutToReset(static_cast<int>(kind));
    rows_[static_cast<int>(kind)] = rows;
    rebuildRowIndex(kind);
    if (kind == TableKind::Digital) {
        unacked_.clear();
    }
    emit tableReset(static_cast<int>(kind));
}

const TableRows &MemoryStore::table(TableKind kind) const
{
    return rows_[static_cast<int>(kind)];
}

bool MemoryStore::updateCells(TableKind kind, int row, const CellChanges &changes)
{
    const int k = static_cast<int>(kind);
    TableRows &table = rows_[k];
    if (row < 0 || row >= table.size()) {
        return false;
    }
    QVector<QVariant> &cells = table[row];
    bool changed = false;
    bool idChanged = false;
    for (int i = 0; i < changes.size(); ++i) {
        const int column = changes.at(i).first;
        if (column < 0 || column >= cells.size() || cells.at(column) == changes.at(i).second) {
            continue;
        }
        cells[column] = changes.at(i).second;
        changed = true;
        if (column == idColumn_[k]) {
            idChanged = true;
        }
    }
    if (idChanged) {
        rebuildRowIndex(kind);
    }
    if (changed) {
        emit rowUpdated(k, row);
    }
    return changed;
}

bool MemoryStore::setUnacked(qint64 yxSignalId, bool unacked)
{
    if (unacked_.value(yxSignalId, false) == unacked) {
        return false;
    }
    if (unacked) {
        unacked_.insert(yxSignalId, true);
    } else {
        unacked_.remove(yxSignalId);
    }
    const int row = rowOf(TableKind::Digital, "YXSIGNALID", yxSignalId);
    if (row >= 0) {
        emit rowUpdated(static_cast<int>(TableKind::Digital), row);
    }
    return true;
}

bool MemoryStore::isUnacked(qint64 yxSignalId) const
{
    return unacked_.value(yxSignalId, false);
}

QVariant MemoryStore::cellByName(TableKind kind, int row, const char *name) const
{
    return cell(kind, row, columnIndex(kind, name));
}

int MemoryStore::rowOf(TableKind kind, const char *name, qint64 id) const
{
    const int k = static_cast<int>(kind);
    const int column = columnIndex(kind, name);
    if (column < 0) {
        return -1;
    }
    if (column == idColumn_[k]) {
        const QHash<qint64, int>::const_iterator it = rowIndex_[k].constFind(id);
        return it != rowIndex_[k].constEnd() ? it.value() : -1;
    }
    const QVector<QVector<QVariant> > &table = rows_[k];
    for (int row = 0; row < table.size(); ++row) {
        if (table.at(row).at(column).toLongLong() == id) {
            return row;
        }
    }
    return -1;
}

bool MemoryStore::enqueueYc(const YcQueueItem &item)
{
    if (yc_.size() >= kQueueCap) {
        ++ycDropped_;
        emit queuesChanged();
        return false;
    }
    yc_.append(item);
    emit queuesChanged();
    return true;
}

void MemoryStore::pump()
{
    if (!yc_.isEmpty()) {
        const YcQueueItem item = yc_.takeFirst();
        applyYc(item);
    }
    if (!yx_.isEmpty()) {
        const YxQueueItem item = yx_.takeFirst();
        applyYx(item);
    }
    if (!soe_.isEmpty()) {
        const SoeQueueItem item = soe_.takeFirst();
        applySoe(item);
    }
    topUp();
    emit queuesChanged();
}

QueueStats MemoryStore::stats() const
{
    QueueStats stats;
    stats.ycDepth = yc_.size();
    stats.yxDepth = yx_.size();
    stats.soeDepth = soe_.size();
    stats.cap = kQueueCap;
    stats.ycDropped = ycDropped_;
    stats.yxDropped = yxDropped_;
    stats.soeDropped = soeDropped_;
    stats.hasLastSoe = hasLastSoe_;
    stats.lastSoeId = lastSoeId_;
    stats.lastSoeValue = lastSoeValue_;
    stats.lastSoeMsec = lastSoeMsec_;
    return stats;
}

QVector<QVariant> MemoryStore::blankRow(TableKind kind)
{
    const TableSpec &spec = tableSpec(kind);
    QVector<QVariant> row(spec.columnCount);
    for (int column = 0; column < spec.columnCount; ++column) {
        const ColumnSpec &field = spec.columns[column];
        switch (field.kind) {
        case ColumnKind::Integer:
            row[column] = i64(field.integerDefault);
            break;
        case ColumnKind::Real:
            row[column] = real(0.0);
            break;
        case ColumnKind::Text:
            row[column] = QVariant(QString());
            break;
        case ColumnKind::Time:
            row[column] = QVariant(QDateTime());
            break;
        case ColumnKind::Blob:
            row[column] = QVariant(QByteArray());
            break;
        }
    }
    return row;
}

void MemoryStore::put(QVector<QVariant> &row, TableKind kind, const char *name, const QVariant &value)
{
    const int index = columnIndex(kind, name);
    if (index < 0 || index >= row.size()) {
        if (!loadError_.isEmpty()) {
            loadError_.append(QLatin1Char(' '));
        }
        loadError_.append(QString::fromLatin1(name));
        return;
    }
    row[index] = value;
}

void MemoryStore::loadSamples()
{
    // 示例名称：实时库只带标识，名称由配置装入。这里只放样例用到的几个，界面上照常显示。
    names_.sites.insert(1, QStringLiteral("测试站"));
    names_.bays.insert(11, QStringLiteral("示例 1 号间隔"));
    names_.bays.insert(12, QStringLiteral("示例 2 号间隔"));
    names_.units.insert(1, QStringLiteral("千伏"));
    names_.units.insert(2, QStringLiteral("安"));
    names_.units.insert(3, QStringLiteral("赫兹"));
    names_.units.insert(4, QStringLiteral("兆瓦"));
    names_.units.insert(5, QStringLiteral("千瓦时"));
    names_.devices.insert(21, QStringLiteral("示例 1 号测控"));
    names_.devices.insert(22, QStringLiteral("示例 2 号测控"));
    names_.devices.insert(23, QStringLiteral("示例保护装置"));
    names_.devices.insert(24, QStringLiteral("示例电能表"));
    for (qint64 unit = 21; unit <= 24; ++unit) {
        names_.deviceSites.insert(unit, 1);
    }

    {
        QVector<QVariant> row = blankRow(TableKind::Analog);
        put(row, TableKind::Analog, "YCSIGNALID", i64(101));
        put(row, TableKind::Analog, "YCSIGNALNAME", text("母线电压"));
        put(row, TableKind::Analog, "SITEID", i64(1));
        put(row, TableKind::Analog, "BAYID", i64(11));
        put(row, TableKind::Analog, "EQUIPID", i64(1001));
        put(row, TableKind::Analog, "PROPERTY", i64(1));
        put(row, TableKind::Analog, "SIGNALGRADE", i64(1));
        put(row, TableKind::Analog, "TYPE", i64(1));
        put(row, TableKind::Analog, "NODEALIAID", i64(1));
        put(row, TableKind::Analog, "UNITID", i64(21));
        put(row, TableKind::Analog, "UNITMODELID", i64(3));
        put(row, TableKind::Analog, "POINTID", i64(1));
        put(row, TableKind::Analog, "ALARMAVAILBLE", i64(1));
        put(row, TableKind::Analog, "ALARMGRADE", i64(2));
        put(row, TableKind::Analog, "ALARMTOP", real(115.0));
        put(row, TableKind::Analog, "ALARMTOPDEATH", real(0.5));
        put(row, TableKind::Analog, "ALARMBOTTOM", real(100.0));
        put(row, TableKind::Analog, "ALARMBOTTOMDEATH", real(0.5));
        put(row, TableKind::Analog, "ALARMHITOP", real(120.0));
        put(row, TableKind::Analog, "ALARMHITOPDEATH", real(0.5));
        put(row, TableKind::Analog, "ALARMLOWBOTTOM", real(95.0));
        put(row, TableKind::Analog, "ALARMLOWBOTTOMDEATH", real(0.5));
        put(row, TableKind::Analog, "ALARMCHANGEVALUE", real(5.0));
        put(row, TableKind::Analog, "PTORCT", real(1.0));
        put(row, TableKind::Analog, "TIMESPARA", real(1.0));
        put(row, TableKind::Analog, "SIGUNITNAMEID", i64(1));
        put(row, TableKind::Analog, "SENSITY", real(0.1));
        put(row, TableKind::Analog, "CALCID", i64(0));
        put(row, TableKind::Analog, "STOREMODE", i64(1));
        put(row, TableKind::Analog, "STOREPERIOD", i64(60));
        put(row, TableKind::Analog, "SEQINNODE", i64(1));
        put(row, TableKind::Analog, "VALUEOLD", real(110.0));
        put(row, TableKind::Analog, "REALVALUE", real(110.4));
        put(row, TableKind::Analog, "DVALUE", real(0.4));
        put(row, TableKind::Analog, "STATUS", i64(0));
        put(row, TableKind::Analog, "BREAKLIMIT", i64(0));
        put(row, TableKind::Analog, "CURRENTTIMETAG", stamp(8, 0, 0));
        put(row, TableKind::Analog, "SCALE", real(1.0));
        put(row, TableKind::Analog, "SCOPE", real(150.0));
        put(row, TableKind::Analog, "YCMAXVALUE", real(130.0));
        put(row, TableKind::Analog, "YCPROPERTYNAME", text("电压"));
        put(row, TableKind::Analog, "ALARMDELAYTIMER", i64(2));
        put(row, TableKind::Analog, "LOWVOLTRATING", real(110.0));
        rows_[static_cast<int>(TableKind::Analog)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Analog);
        put(row, TableKind::Analog, "YCSIGNALID", i64(102));
        put(row, TableKind::Analog, "YCSIGNALNAME", text("线路电流"));
        put(row, TableKind::Analog, "SITEID", i64(1));
        put(row, TableKind::Analog, "BAYID", i64(12));
        put(row, TableKind::Analog, "EQUIPID", i64(1002));
        put(row, TableKind::Analog, "NODEALIAID", i64(1));
        put(row, TableKind::Analog, "UNITID", i64(22));
        put(row, TableKind::Analog, "UNITMODELID", i64(3));
        put(row, TableKind::Analog, "POINTID", i64(2));
        put(row, TableKind::Analog, "ALARMAVAILBLE", i64(1));
        put(row, TableKind::Analog, "ALARMGRADE", i64(1));
        put(row, TableKind::Analog, "ALARMTOP", real(400.0));
        put(row, TableKind::Analog, "ALARMTOPDEATH", real(2.0));
        put(row, TableKind::Analog, "ALARMBOTTOM", real(0.0));
        put(row, TableKind::Analog, "ALARMHITOP", real(500.0));
        put(row, TableKind::Analog, "ALARMHITOPDEATH", real(2.0));
        put(row, TableKind::Analog, "PTORCT", real(1.0));
        put(row, TableKind::Analog, "TIMESPARA", real(1.0));
        put(row, TableKind::Analog, "SIGUNITNAMEID", i64(2));
        put(row, TableKind::Analog, "CALCID", i64(501));
        put(row, TableKind::Analog, "STOREMODE", i64(1));
        put(row, TableKind::Analog, "STOREPERIOD", i64(60));
        put(row, TableKind::Analog, "VALUEOLD", real(390.0));
        put(row, TableKind::Analog, "REALVALUE", real(420.0));
        put(row, TableKind::Analog, "DVALUE", real(30.0));
        put(row, TableKind::Analog, "STATUS", i64(0));
        put(row, TableKind::Analog, "BREAKLIMIT", i64(1));
        put(row, TableKind::Analog, "CURRENTTIMETAG", stamp(8, 1, 0));
        put(row, TableKind::Analog, "YCPROPERTYNAME", text("电流"));
        rows_[static_cast<int>(TableKind::Analog)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Analog);
        put(row, TableKind::Analog, "YCSIGNALID", i64(103));
        put(row, TableKind::Analog, "YCSIGNALNAME", text("有功功率"));
        put(row, TableKind::Analog, "SITEID", i64(1));
        put(row, TableKind::Analog, "BAYID", i64(12));
        put(row, TableKind::Analog, "EQUIPID", i64(1002));
        put(row, TableKind::Analog, "UNITID", i64(22));
        put(row, TableKind::Analog, "POINTID", i64(3));
        put(row, TableKind::Analog, "ALARMAVAILBLE", i64(1));
        put(row, TableKind::Analog, "ALARMTOP", real(80.0));
        put(row, TableKind::Analog, "ALARMBOTTOM", real(0.0));
        put(row, TableKind::Analog, "ALARMHITOP", real(100.0));
        put(row, TableKind::Analog, "PTORCT", real(1.0));
        put(row, TableKind::Analog, "TIMESPARA", real(1.0));
        put(row, TableKind::Analog, "CALCID", i64(0));
        put(row, TableKind::Analog, "REALVALUE", real(35.2));
        put(row, TableKind::Analog, "VALUEOLD", real(34.8));
        put(row, TableKind::Analog, "DVALUE", real(0.4));
        put(row, TableKind::Analog, "BREAKLIMIT", i64(0));
        put(row, TableKind::Analog, "CURRENTTIMETAG", stamp(8, 1, 5));
        put(row, TableKind::Analog, "YCPROPERTYNAME", text("有功"));
        put(row, TableKind::Analog, "SIGUNITNAMEID", i64(4));
        rows_[static_cast<int>(TableKind::Analog)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Analog);
        put(row, TableKind::Analog, "YCSIGNALID", i64(104));
        put(row, TableKind::Analog, "YCSIGNALNAME", text("系统频率"));
        put(row, TableKind::Analog, "SITEID", i64(1));
        put(row, TableKind::Analog, "BAYID", i64(11));
        put(row, TableKind::Analog, "EQUIPID", i64(1001));
        put(row, TableKind::Analog, "UNITID", i64(21));
        put(row, TableKind::Analog, "POINTID", i64(4));
        put(row, TableKind::Analog, "ALARMAVAILBLE", i64(1));
        put(row, TableKind::Analog, "ALARMTOP", real(50.2));
        put(row, TableKind::Analog, "ALARMBOTTOM", real(49.8));
        put(row, TableKind::Analog, "ALARMHITOP", real(50.5));
        put(row, TableKind::Analog, "ALARMLOWBOTTOM", real(49.5));
        put(row, TableKind::Analog, "PTORCT", real(1.0));
        put(row, TableKind::Analog, "TIMESPARA", real(1.0));
        put(row, TableKind::Analog, "CALCID", i64(0));
        put(row, TableKind::Analog, "REALVALUE", real(50.02));
        put(row, TableKind::Analog, "VALUEOLD", real(50.01));
        put(row, TableKind::Analog, "DVALUE", real(0.01));
        put(row, TableKind::Analog, "BREAKLIMIT", i64(0));
        put(row, TableKind::Analog, "CURRENTTIMETAG", stamp(8, 1, 6));
        put(row, TableKind::Analog, "YCPROPERTYNAME", text("频率"));
        put(row, TableKind::Analog, "SIGUNITNAMEID", i64(3));
        rows_[static_cast<int>(TableKind::Analog)].append(row);
    }

    {
        QVector<QVariant> row = blankRow(TableKind::Digital);
        put(row, TableKind::Digital, "YXSIGNALID", i64(301));
        put(row, TableKind::Digital, "YXSIGNALNAME", text("断路器位置"));
        put(row, TableKind::Digital, "SITEID", i64(1));
        put(row, TableKind::Digital, "BAYID", i64(12));
        put(row, TableKind::Digital, "EQUIPID", i64(1002));
        put(row, TableKind::Digital, "UNITID", i64(22));
        put(row, TableKind::Digital, "POINTID", i64(1));
        put(row, TableKind::Digital, "ALARMFLAGOPEN", i64(1));
        put(row, TableKind::Digital, "ALARMFLAGCLOSE", i64(1));
        put(row, TableKind::Digital, "ALARMOPENMSG", text("分闸"));
        put(row, TableKind::Digital, "ALARMCLOSEMSG", text("合闸"));
        put(row, TableKind::Digital, "LINKCTRLID", i64(201));
        put(row, TableKind::Digital, "CALCID", i64(0));
        put(row, TableKind::Digital, "VALUEOLD", i64(0));
        put(row, TableKind::Digital, "REALVALUE", i64(1));
        put(row, TableKind::Digital, "DVALUE", i64(1));
        put(row, TableKind::Digital, "STATUS", i64(0));
        put(row, TableKind::Digital, "CURRENTTIMETAG", stamp(8, 2, 0));
        rows_[static_cast<int>(TableKind::Digital)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Digital);
        put(row, TableKind::Digital, "YXSIGNALID", i64(302));
        put(row, TableKind::Digital, "YXSIGNALNAME", text("隔离开关位置"));
        put(row, TableKind::Digital, "SITEID", i64(1));
        put(row, TableKind::Digital, "BAYID", i64(12));
        put(row, TableKind::Digital, "EQUIPID", i64(1003));
        put(row, TableKind::Digital, "UNITID", i64(22));
        put(row, TableKind::Digital, "POINTID", i64(2));
        put(row, TableKind::Digital, "LINKCTRLID", i64(202));
        put(row, TableKind::Digital, "CALCID", i64(0));
        put(row, TableKind::Digital, "REALVALUE", i64(0));
        put(row, TableKind::Digital, "VALUEOLD", i64(0));
        put(row, TableKind::Digital, "STATUS", i64(0));
        put(row, TableKind::Digital, "CURRENTTIMETAG", stamp(8, 2, 1));
        rows_[static_cast<int>(TableKind::Digital)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Digital);
        put(row, TableKind::Digital, "YXSIGNALID", i64(303));
        put(row, TableKind::Digital, "YXSIGNALNAME", text("保护动作"));
        put(row, TableKind::Digital, "SITEID", i64(1));
        put(row, TableKind::Digital, "BAYID", i64(12));
        put(row, TableKind::Digital, "EQUIPID", i64(1002));
        put(row, TableKind::Digital, "UNITID", i64(23));
        put(row, TableKind::Digital, "POINTID", i64(3));
        put(row, TableKind::Digital, "CALCID", i64(502));
        put(row, TableKind::Digital, "REALVALUE", i64(0));
        put(row, TableKind::Digital, "STATUS", i64(0));
        put(row, TableKind::Digital, "CURRENTTIMETAG", stamp(8, 2, 2));
        rows_[static_cast<int>(TableKind::Digital)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Digital);
        put(row, TableKind::Digital, "YXSIGNALID", i64(304));
        put(row, TableKind::Digital, "YXSIGNALNAME", text("弹簧未储能"));
        put(row, TableKind::Digital, "SITEID", i64(1));
        put(row, TableKind::Digital, "BAYID", i64(12));
        put(row, TableKind::Digital, "EQUIPID", i64(1002));
        put(row, TableKind::Digital, "UNITID", i64(22));
        put(row, TableKind::Digital, "POINTID", i64(4));
        put(row, TableKind::Digital, "CALCID", i64(0));
        put(row, TableKind::Digital, "REALVALUE", i64(1));
        put(row, TableKind::Digital, "VALUEOLD", i64(1));
        put(row, TableKind::Digital, "STATUS", i64(0));
        put(row, TableKind::Digital, "CURRENTTIMETAG", stamp(8, 2, 3));
        rows_[static_cast<int>(TableKind::Digital)].append(row);
    }

    {
        QVector<QVariant> row = blankRow(TableKind::Power);
        put(row, TableKind::Power, "YMSIGNALID", i64(401));
        put(row, TableKind::Power, "YMSIGNALNAME", text("正向有功电量"));
        put(row, TableKind::Power, "SITEID", i64(1));
        put(row, TableKind::Power, "BAYID", i64(12));
        put(row, TableKind::Power, "SIGUNITNAMEID", i64(5));
        put(row, TableKind::Power, "EQUIPID", i64(1002));
        put(row, TableKind::Power, "UNITID", i64(24));
        put(row, TableKind::Power, "POINTID", i64(1));
        put(row, TableKind::Power, "INITVALUE", real(0.0));
        put(row, TableKind::Power, "MAXVALUE", real(999999.0));
        put(row, TableKind::Power, "PTORCT", real(1.0));
        put(row, TableKind::Power, "TIMESPARA", real(1.0));
        put(row, TableKind::Power, "CALCID", i64(503));
        put(row, TableKind::Power, "STOREMODE", i64(1));
        put(row, TableKind::Power, "STOREPERIOD", i64(300));
        put(row, TableKind::Power, "VALUEOLD", real(1020.0));
        put(row, TableKind::Power, "REALVALUE", real(1024.5));
        put(row, TableKind::Power, "DVALUE", real(4.5));
        put(row, TableKind::Power, "CUMULATEVALUE", real(1024.5));
        put(row, TableKind::Power, "STATUS", i64(0));
        put(row, TableKind::Power, "CURRENTTIMETAG", stamp(8, 3, 0));
        put(row, TableKind::Power, "SCALE", real(1.0));
        rows_[static_cast<int>(TableKind::Power)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Power);
        put(row, TableKind::Power, "YMSIGNALID", i64(402));
        put(row, TableKind::Power, "YMSIGNALNAME", text("反向有功电量"));
        put(row, TableKind::Power, "SITEID", i64(1));
        put(row, TableKind::Power, "BAYID", i64(12));
        put(row, TableKind::Power, "SIGUNITNAMEID", i64(5));
        put(row, TableKind::Power, "EQUIPID", i64(1002));
        put(row, TableKind::Power, "UNITID", i64(24));
        put(row, TableKind::Power, "POINTID", i64(2));
        put(row, TableKind::Power, "INITVALUE", real(0.0));
        put(row, TableKind::Power, "MAXVALUE", real(999999.0));
        put(row, TableKind::Power, "PTORCT", real(1.0));
        put(row, TableKind::Power, "TIMESPARA", real(1.0));
        put(row, TableKind::Power, "CALCID", i64(0));
        put(row, TableKind::Power, "REALVALUE", real(12.0));
        put(row, TableKind::Power, "CUMULATEVALUE", real(12.0));
        put(row, TableKind::Power, "STATUS", i64(0));
        put(row, TableKind::Power, "CURRENTTIMETAG", stamp(8, 3, 1));
        rows_[static_cast<int>(TableKind::Power)].append(row);
    }

    {
        QVector<QVariant> row = blankRow(TableKind::Control);
        put(row, TableKind::Control, "CTRLSIGNALID", i64(201));
        put(row, TableKind::Control, "CTRLSIGNALNAME", text("断路器遥控"));
        put(row, TableKind::Control, "SITEID", i64(1));
        put(row, TableKind::Control, "BAYID", i64(12));
        put(row, TableKind::Control, "EQUIPID", i64(1002));
        put(row, TableKind::Control, "NODEALIAID", i64(1));
        put(row, TableKind::Control, "UNITID", i64(22));
        put(row, TableKind::Control, "UNITMODELID", i64(3));
        put(row, TableKind::Control, "CLOSEPOINTID", i64(1));
        put(row, TableKind::Control, "TRIPPOINTID", i64(2));
        put(row, TableKind::Control, "STOPPOINTID", i64(3));
        put(row, TableKind::Control, "CONTROLTYPE", i64(0));
        put(row, TableKind::Control, "CONDITIONEXPID", i64(0));
        put(row, TableKind::Control, "CLOSEDESCRIPTION", text("合闸"));
        put(row, TableKind::Control, "TRIPDESCRIPTION", text("分闸"));
        put(row, TableKind::Control, "NEEDCHECKSTATE", i64(1));
        put(row, TableKind::Control, "NEEDWFCHECK", i64(1));
        put(row, TableKind::Control, "YKALLOWSTOP", i64(1));
        rows_[static_cast<int>(TableKind::Control)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Control);
        put(row, TableKind::Control, "CTRLSIGNALID", i64(202));
        put(row, TableKind::Control, "CTRLSIGNALNAME", text("隔离开关遥控"));
        put(row, TableKind::Control, "SITEID", i64(1));
        put(row, TableKind::Control, "BAYID", i64(12));
        put(row, TableKind::Control, "EQUIPID", i64(1003));
        put(row, TableKind::Control, "UNITID", i64(22));
        put(row, TableKind::Control, "CLOSEPOINTID", i64(4));
        put(row, TableKind::Control, "TRIPPOINTID", i64(5));
        put(row, TableKind::Control, "STOPPOINTID", i64(0));
        put(row, TableKind::Control, "CLOSEDESCRIPTION", text("合上"));
        put(row, TableKind::Control, "TRIPDESCRIPTION", text("拉开"));
        put(row, TableKind::Control, "NEEDCHECKSTATE", i64(1));
        put(row, TableKind::Control, "NEEDWFCHECK", i64(1));
        put(row, TableKind::Control, "YKALLOWSTOP", i64(0));
        rows_[static_cast<int>(TableKind::Control)].append(row);
    }

    {
        QVector<QVariant> row = blankRow(TableKind::Calculation);
        put(row, TableKind::Calculation, "CALCID", i64(501));
        put(row, TableKind::Calculation, "SITEID", i64(1));
        put(row, TableKind::Calculation, "EQUIPID", i64(1002));
        put(row, TableKind::Calculation, "SIGNALTYPE", i64(0));
        put(row, TableKind::Calculation, "SIGNALID", i64(102));
        put(row, TableKind::Calculation, "EXPRESSION", opaque(8));
        put(row, TableKind::Calculation, "MIDCODE", opaque(4));
        rows_[static_cast<int>(TableKind::Calculation)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Calculation);
        put(row, TableKind::Calculation, "CALCID", i64(502));
        put(row, TableKind::Calculation, "SITEID", i64(1));
        put(row, TableKind::Calculation, "EQUIPID", i64(1002));
        put(row, TableKind::Calculation, "SIGNALID", i64(303));
        rows_[static_cast<int>(TableKind::Calculation)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::Calculation);
        put(row, TableKind::Calculation, "CALCID", i64(503));
        put(row, TableKind::Calculation, "SITEID", i64(1));
        put(row, TableKind::Calculation, "EQUIPID", i64(1002));
        put(row, TableKind::Calculation, "SIGNALID", i64(401));
        put(row, TableKind::Calculation, "EXPRESSION", opaque(4));
        rows_[static_cast<int>(TableKind::Calculation)].append(row);
    }

    {
        QVector<QVariant> row = blankRow(TableKind::BreakLimit);
        put(row, TableKind::BreakLimit, "LOCALID", i64(1));
        put(row, TableKind::BreakLimit, "REMOTEID", i64(1));
        put(row, TableKind::BreakLimit, "SIGTYPE", i64(0));
        put(row, TableKind::BreakLimit, "SIGNALID", i64(102));
        put(row, TableKind::BreakLimit, "SIGNALNAME", text("线路电流"));
        put(row, TableKind::BreakLimit, "BREAKLIMITTYPE", i64(1));
        put(row, TableKind::BreakLimit, "EVENTNAME", text("越上限"));
        put(row, TableKind::BreakLimit, "STARTTIME", stamp(8, 1, 0));
        put(row, TableKind::BreakLimit, "LIMITVALUE", real(400.0));
        put(row, TableKind::BreakLimit, "BREAKVALUE", real(420.0));
        put(row, TableKind::BreakLimit, "RECOVERD", i64(0));
        put(row, TableKind::BreakLimit, "FLAGACK", i64(0));
        put(row, TableKind::BreakLimit, "SITEID", i64(1));
        put(row, TableKind::BreakLimit, "BAYID", i64(12));
        put(row, TableKind::BreakLimit, "EQUIPID", i64(1002));
        rows_[static_cast<int>(TableKind::BreakLimit)].append(row);
    }
    {
        QVector<QVariant> row = blankRow(TableKind::BreakLimit);
        put(row, TableKind::BreakLimit, "LOCALID", i64(2));
        put(row, TableKind::BreakLimit, "REMOTEID", i64(1));
        put(row, TableKind::BreakLimit, "SIGTYPE", i64(0));
        put(row, TableKind::BreakLimit, "SIGNALID", i64(101));
        put(row, TableKind::BreakLimit, "SIGNALNAME", text("母线电压"));
        put(row, TableKind::BreakLimit, "BREAKLIMITTYPE", i64(2));
        put(row, TableKind::BreakLimit, "EVENTNAME", text("越下限"));
        put(row, TableKind::BreakLimit, "STARTTIME", stamp(7, 40, 0));
        put(row, TableKind::BreakLimit, "ENDTIME", stamp(7, 55, 0));
        put(row, TableKind::BreakLimit, "LIMITVALUE", real(100.0));
        put(row, TableKind::BreakLimit, "BREAKVALUE", real(98.5));
        put(row, TableKind::BreakLimit, "RECOVERVALUE", real(110.4));
        put(row, TableKind::BreakLimit, "RECOVERD", i64(1));
        put(row, TableKind::BreakLimit, "FLAGACK", i64(1));
        put(row, TableKind::BreakLimit, "SITEID", i64(1));
        put(row, TableKind::BreakLimit, "BAYID", i64(11));
        put(row, TableKind::BreakLimit, "EQUIPID", i64(1001));
        rows_[static_cast<int>(TableKind::BreakLimit)].append(row);
    }

    {
        realtime::CatalogSetpoint sp;
        sp.signalId = 601;
        sp.signalName = QStringLiteral("母线电压目标设定");
        sp.siteId = 1;
        sp.bayId = 11;
        sp.unitId = 21;
        sp.pointId = 10;
        sp.seqInNode = 1;
        sp.linkedYcId = 101;
        commissioning_.setpoints.append(sp);

        realtime::CatalogDispatchChannel ch;
        ch.ddNo = 1;
        ch.title = QStringLiteral("示例调度转发");
        commissioning_.dispatchChannels.append(ch);

        realtime::CatalogDispatchPoint p1;
        p1.ddNo = 1;
        p1.ddSeqId = 16385;
        p1.channelName = QStringLiteral("调度上送母线电压");
        p1.targetKind = 1;
        p1.targetSignalId = 101;
        commissioning_.dispatchPoints.append(p1);

        realtime::CatalogDispatchPoint p2;
        p2.ddNo = 1;
        p2.ddSeqId = 1;
        p2.channelName = QStringLiteral("调度上送断路器位置");
        p2.targetKind = 2;
        p2.targetSignalId = 301;
        commissioning_.dispatchPoints.append(p2);

        realtime::CatalogDispatchPoint p3;
        p3.ddNo = 1;
        p3.ddSeqId = 25601;
        p3.channelName = QStringLiteral("调度上送正向有功电量");
        p3.targetKind = 3;
        p3.targetSignalId = 401;
        commissioning_.dispatchPoints.append(p3);

        realtime::CatalogDispatchPoint p4;
        p4.ddNo = 1;
        p4.ddSeqId = 24577;
        p4.channelName = QStringLiteral("调度下行断路器遥控");
        p4.targetKind = 4;
        p4.targetSignalId = 201;
        commissioning_.dispatchPoints.append(p4);

        realtime::CatalogDispatchPoint p5;
        p5.ddNo = 1;
        p5.ddSeqId = 25089;
        p5.channelName = QStringLiteral("调度下行母线电压设定");
        p5.targetKind = 5;
        p5.targetSignalId = 601;
        commissioning_.dispatchPoints.append(p5);
    }
}

void MemoryStore::applyYc(const YcQueueItem &item)
{
    const int row = rowOf(TableKind::Analog, "YCSIGNALID", item.YCSIGNALID);
    if (row < 0) {
        return;
    }
    QVector<QVariant> &cells = rows_[static_cast<int>(TableKind::Analog)][row];
    const int oldColumn = columnIndex(TableKind::Analog, "VALUEOLD");
    const int realColumn = columnIndex(TableKind::Analog, "REALVALUE");
    const double previous = cells.at(realColumn).toDouble();
    cells[oldColumn] = real(previous);
    cells[realColumn] = real(item.REALVALUE);
    cells[columnIndex(TableKind::Analog, "DVALUE")] = real(item.REALVALUE - previous);
    cells[columnIndex(TableKind::Analog, "STATUS")] = i64(item.STATUS);
    cells[columnIndex(TableKind::Analog, "BREAKLIMIT")] = i64(item.BREAKLIMIT);
    cells[columnIndex(TableKind::Analog, "CURRENTTIMETAG")] = QVariant(item.CURRENTTIMETAG);
    emit rowUpdated(static_cast<int>(TableKind::Analog), row);
}

void MemoryStore::applyYx(const YxQueueItem &item)
{
    const int row = rowOf(TableKind::Digital, "YXSIGNALID", item.YXSIGNALID);
    if (row < 0) {
        return;
    }
    QVector<QVariant> &cells = rows_[static_cast<int>(TableKind::Digital)][row];
    const int realColumn = columnIndex(TableKind::Digital, "REALVALUE");
    const qint64 previous = cells.at(realColumn).toLongLong();
    cells[columnIndex(TableKind::Digital, "VALUEOLD")] = i64(previous);
    cells[realColumn] = i64(item.REALVALUE);
    cells[columnIndex(TableKind::Digital, "DVALUE")] = i64(item.REALVALUE - previous);
    cells[columnIndex(TableKind::Digital, "STATUS")] = i64(item.STATUS);
    cells[columnIndex(TableKind::Digital, "CURRENTTIMETAG")] = QVariant(item.CURRENTTIMETAG);
    emit rowUpdated(static_cast<int>(TableKind::Digital), row);
}

void MemoryStore::applySoe(const SoeQueueItem &item)
{
    YxQueueItem point;
    point.YXSIGNALID = item.YXSIGNALID;
    point.REALVALUE = item.REALVALUE;
    point.STATUS = item.STATUS;
    point.CURRENTTIMETAG = item.CURRENTTIMETAG;
    applyYx(point);
    hasLastSoe_ = true;
    lastSoeId_ = item.YXSIGNALID;
    lastSoeValue_ = item.REALVALUE;
    lastSoeMsec_ = item.msec;
}

void MemoryStore::topUp()
{
    if (yc_.size() < 4) {
        if (yc_.size() < kQueueCap) {
            yc_.append(nextYc());
        }
    }
    if (yx_.size() < 4) {
        if (yx_.size() < kQueueCap) {
            yx_.append(nextYx());
        }
    }
    if (soe_.size() < 4) {
        if (soe_.size() < kQueueCap) {
            soe_.append(nextSoe());
        }
    }
}

YcQueueItem MemoryStore::nextYc()
{
    struct Sample {
        qint64 id;
        double value;
        qint64 status;
        qint64 broken;
    };
    // BREAKLIMIT 随队列项带来，当作上游已经写好的结果，取值同 scada 的越限状态（1 越上限、
    // 4 越下下限）。这里不比较限值。
    static const Sample kScript[] = {
        {102, 390.0, 0, 0},
        {102, 430.0, 0, 1},
        {101, 110.6, 0, 0},
        {104, 49.5, 0, 4}
    };
    const int count = int(sizeof(kScript) / sizeof(kScript[0]));
    const Sample &sample = kScript[ycCursor_ % count];
    ++ycCursor_;
    YcQueueItem item;
    item.YCSIGNALID = sample.id;
    item.REALVALUE = sample.value;
    item.STATUS = sample.status;
    item.BREAKLIMIT = sample.broken;
    item.CURRENTTIMETAG = QDateTime::currentDateTime();
    return item;
}

YxQueueItem MemoryStore::nextYx()
{
    struct Sample {
        qint64 id;
        qint64 value;
        qint64 status;
    };
    static const Sample kScript[] = {
        {301, 0, 0},
        {301, 1, 0},
        {302, 1, 0},
        {304, 0, 0}
    };
    const int count = int(sizeof(kScript) / sizeof(kScript[0]));
    const Sample &sample = kScript[yxCursor_ % count];
    ++yxCursor_;
    YxQueueItem item;
    item.YXSIGNALID = sample.id;
    item.REALVALUE = sample.value;
    item.STATUS = sample.status;
    item.CURRENTTIMETAG = QDateTime::currentDateTime();
    return item;
}

SoeQueueItem MemoryStore::nextSoe()
{
    struct Sample {
        qint64 id;
        qint64 value;
        qint64 status;
        int msec;
    };
    static const Sample kScript[] = {
        {303, 1, 0, 15},
        {303, 0, 0, 128},
        {303, 1, 0, 640},
        {301, 1, 0, 8}
    };
    const int count = int(sizeof(kScript) / sizeof(kScript[0]));
    const Sample &sample = kScript[soeCursor_ % count];
    ++soeCursor_;
    SoeQueueItem item;
    item.YXSIGNALID = sample.id;
    item.REALVALUE = sample.value;
    item.STATUS = sample.status;
    item.CURRENTTIMETAG = QDateTime::currentDateTime();
    item.msec = sample.msec;
    return item;
}

QVector<SignalBinding> signalBindings(const MemoryStore *store)
{
    QVector<SignalBinding> bindings;
    if (store == 0) {
        return bindings;
    }

    struct Source {
        TableKind kind;
        const char *tableName;
        const char *idColumn;
        const char *nameColumn;
    };
    const Source sources[] = {
        {TableKind::Analog, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME"},
        {TableKind::Digital, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME"},
        {TableKind::Power, "RTPOWER", "YMSIGNALID", "YMSIGNALNAME"}
    };
    const int sourceCount = int(sizeof(sources) / sizeof(sources[0]));
    for (int sourceIndex = 0; sourceIndex < sourceCount; ++sourceIndex) {
        const Source &source = sources[sourceIndex];
        const int calcCol = columnIndex(source.kind, "CALCID");
        const int idCol = columnIndex(source.kind, source.idColumn);
        const int nameCol = columnIndex(source.kind, source.nameColumn);
        if (calcCol < 0 || idCol < 0 || nameCol < 0) {
            continue;
        }
        const TableRows &rows = store->table(source.kind);
        const QString tableName = QString::fromLatin1(source.tableName);
        const QString idColumn = QString::fromLatin1(source.idColumn);
        const QString nameColumn = QString::fromLatin1(source.nameColumn);
        for (int row = 0; row < rows.size(); ++row) {
            const QVector<QVariant> &cells = rows.at(row);
            const qint64 calcId = cells.at(calcCol).toLongLong();
            if (calcId == 0) {
                continue;
            }
            SignalBinding binding;
            binding.tableName = tableName;
            binding.idColumn = idColumn;
            binding.nameColumn = nameColumn;
            binding.signalId = cells.at(idCol).toLongLong();
            binding.signalName = cells.at(nameCol).toString();
            binding.calcId = calcId;
            bindings.append(binding);
        }
    }
    return bindings;
}

} // namespace realtime
} // namespace arp
