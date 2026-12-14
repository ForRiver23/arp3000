#include "point_catalog.h"

#include "arp/realtime/column_spec.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_values.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QMap>
#include <QPair>
#include <QSet>
#include <QStringList>

namespace arp {
namespace realtime {

namespace {

// 存储里同一列的值类型要一致（比较有没有变化时按类型比）：整数列放 qlonglong，实数列放 double。
QVariant asColumnType(const QVariant &value, ColumnKind kind)
{
    if (kind == ColumnKind::Integer && value.type() != QVariant::LongLong) {
        return QVariant(static_cast<qlonglong>(qRound64(value.toDouble())));
    }
    if (kind == ColumnKind::Real && value.type() != QVariant::Double) {
        return QVariant(value.toDouble());
    }
    return value;
}

// 一行配置按显示顺序逐列取值；NULL 和取不到的列留缺省值。
template <typename Row>
QVector<QVariant> rowOf(TableKind kind, const config::ConfigRow<Row> &source)
{
    QVector<QVariant> row = MemoryStore::blankRow(kind);
    const TableSpec &spec = tableSpec(kind);
    for (int column = 0; column < spec.columnCount; ++column) {
        const QVariant value =
            config::columnValue(source, QString::fromLatin1(spec.columns[column].name));
        if (value.isValid()) {
            row[column] = asColumnType(value, spec.columns[column].kind);
        }
    }
    return row;
}

template <typename Row>
TableRows rowsOf(TableKind kind, const QList<config::ConfigRow<Row> > &source)
{
    TableRows rows;
    rows.reserve(source.size());
    for (int i = 0; i < source.size(); ++i) {
        rows.append(rowOf(kind, source.at(i)));
    }
    return rows;
}

bool failed(const char *what, const QString &reason, QString *error)
{
    if (error != nullptr) {
        *error = QCoreApplication::translate("arp::realtime::PointCatalog", "%1读取失败：%2")
                     .arg(QCoreApplication::translate("arp::realtime::PointCatalog", what), reason);
    }
    return false;
}

// 名称字典：厂站、间隔、装置、量纲。
bool loadNames(db::Database &db, StoreNames *names, QString *error)
{
    const config::ConfigLoader loader;
    QList<config::ConfigRow<arp::CFGSITE> > sites;
    QList<config::ConfigRow<arp::CFGBAY> > bays;
    QList<config::ConfigRow<arp::RTUNITINFO> > units;
    QList<config::ConfigRow<arp::STDVALUNIT> > valueUnits;
    QString reason;
    if (!loader.loadSites(db, &sites, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "厂站"), reason, error);
    }
    if (!loader.loadBays(db, &bays, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "间隔"), reason, error);
    }
    if (!loader.loadUnits(db, &units, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "装置"), reason, error);
    }
    if (!loader.loadValueUnits(db, &valueUnits, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "量纲"), reason, error);
    }
    for (int i = 0; i < sites.size(); ++i) {
        names->sites.insert(sites.at(i).row.SITEID, sites.at(i).row.SITENAME);
    }
    for (int i = 0; i < bays.size(); ++i) {
        names->bays.insert(bays.at(i).row.BAYID, bays.at(i).row.BAYNAME);
    }
    for (int i = 0; i < units.size(); ++i) {
        names->devices.insert(units.at(i).row.UNITID, units.at(i).row.UNITNAME);
        names->deviceSites.insert(units.at(i).row.UNITID, units.at(i).row.SITEID);
    }
    for (int i = 0; i < valueUnits.size(); ++i) {
        names->units.insert(valueUnits.at(i).row.VALUNITID, valueUnits.at(i).row.VALUNITNAME);
    }
    return true;
}

// 库里的一格按列的类型转换。转换不了的留缺省值（越限记录只用来看，不因一格坏数据整页读不出来）。
void putValue(const DbValue &value, const ColumnSpec &column, QVariant *cell)
{
    if (value.isNull()) {
        return;
    }
    bool ok = false;
    switch (column.kind) {
    case ColumnKind::Integer: {
        // 有的驱动把 NUMBER 整数写成「12.0」：整数读不出来时按实数读再取整。
        const qlonglong number = value.text().toLongLong(&ok);
        if (ok) {
            *cell = number;
            break;
        }
        const double real = value.text().toDouble(&ok);
        if (ok) {
            *cell = static_cast<qlonglong>(qRound64(real));
        }
        break;
    }
    case ColumnKind::Real: {
        const double number = value.text().toDouble(&ok);
        if (ok) {
            *cell = number;
        }
        break;
    }
    case ColumnKind::Text:
        *cell = value.text();
        break;
    case ColumnKind::Time: {
        QDateTime when = QDateTime::fromString(value.text(), Qt::ISODate);
        if (!when.isValid()) {
            when = QDateTime::fromString(value.text(), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        }
        if (when.isValid()) {
            *cell = when;
        }
        break;
    }
    case ColumnKind::Blob:
        *cell = value.bytes();
        break;
    }
}

// 逐行收越限记录；SQL 侧已按方言截断至 limit 条，这里再保留上限作防御性兜底。
class BreakLimitSink : public db::DbRowSink {
public:
    BreakLimitSink(const QList<int> &columns, int limit, TableRows *rows)
        : m_columns(columns), m_limit(limit), m_rows(rows)
    {
    }

    bool onRow(const DbRow &values) override
    {
        const TableSpec &spec = tableSpec(TableKind::BreakLimit);
        QVector<QVariant> row = MemoryStore::blankRow(TableKind::BreakLimit);
        for (int i = 0; i < m_columns.size() && i < values.size(); ++i) {
            putValue(values.at(i), spec.columns[m_columns.at(i)], &row[m_columns.at(i)]);
        }
        m_rows->append(row);
        return m_rows->size() < m_limit;
    }

private:
    QList<int> m_columns;
    int m_limit;
    TableRows *m_rows;
};

} // namespace

bool loadPointCatalog(db::Database &db, PointCatalog *out, QString *error)
{
    const config::ConfigLoader loader;
    QList<config::ConfigRow<arp::RTANALOG> > analogs;
    QList<config::ConfigRow<arp::RTDIGITAL> > digitals;
    QList<config::ConfigRow<arp::RTPOWER> > powers;
    QList<config::ConfigRow<arp::RTCONTROL> > controls;
    QList<config::ConfigRow<arp::RTCALCULATION> > calculations;
    QList<config::ConfigRow<arp::ARPSET> > setpoints;
    QList<config::ConfigRow<arp::acquire::CFGHOST> > hosts;
    QList<config::ConfigRow<arp::acquire::CFGDIAODU> > dispatches;
    QList<config::ConfigRow<arp::acquire::CFGDIAODUSIG> > dispatchSignals;
    QString reason;
    if (!loader.loadAnalogs(db, &analogs, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "遥测点表"), reason, error);
    }
    if (!loader.loadDigitals(db, &digitals, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "遥信点表"), reason, error);
    }
    if (!loader.loadPowers(db, &powers, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "遥脉点表"), reason, error);
    }
    if (!loader.loadControls(db, &controls, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "遥控点表"), reason, error);
    }
    if (!loader.loadCalculations(db, &calculations, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "计算量"), reason, error);
    }
    // 遥设（ARPSET）与调度转发表（CFGHOST / CFGDIAODU / CFGDIAODUSIG）用于调试对点的双视角全四遥核对；
    // 旧最小测试夹具若未建其中某张表，只跳过该部分而不阻断基础点表监视。
    loader.loadSetpoints(db, &setpoints, &reason);
    loader.loadHosts(db, &hosts, &reason);
    loader.loadDispatches(db, &dispatches, &reason);
    loader.loadDispatchSignals(db, &dispatchSignals, &reason);

    PointCatalog catalog;
    if (!loadNames(db, &catalog.names, error)) {
        return false;
    }
    catalog.tables[static_cast<int>(TableKind::Analog)] = rowsOf(TableKind::Analog, analogs);
    catalog.tables[static_cast<int>(TableKind::Digital)] = rowsOf(TableKind::Digital, digitals);
    catalog.tables[static_cast<int>(TableKind::Power)] = rowsOf(TableKind::Power, powers);
    catalog.tables[static_cast<int>(TableKind::Control)] = rowsOf(TableKind::Control, controls);
    catalog.tables[static_cast<int>(TableKind::Calculation)] =
        rowsOf(TableKind::Calculation, calculations);

    typedef QPair<qint64, qint64> UnitSeqKey;
    QHash<UnitSeqKey, qint64> ycBySeq;
    QHash<UnitSeqKey, qint64> yxBySeq;
    QHash<UnitSeqKey, qint64> ymBySeq;
    QHash<UnitSeqKey, qint64> ykBySeq;
    QHash<UnitSeqKey, qint64> ysBySeq;
    QHash<qint64, qint64> ycByYsId;
    for (int i = 0; i < analogs.size(); ++i) {
        const config::ConfigRow<arp::RTANALOG> &item = analogs.at(i);
        if (!item.isNull(QStringLiteral("SEQINNODE"))) {
            const UnitSeqKey key(item.row.UNITID, item.row.SEQINNODE);
            if (!ycBySeq.contains(key)) {
                ycBySeq.insert(key, item.row.YCSIGNALID);
            }
        }
        if (item.row.LINKYSID > 0 && !ycByYsId.contains(item.row.LINKYSID)) {
            ycByYsId.insert(item.row.LINKYSID, item.row.YCSIGNALID);
        }
    }
    for (int i = 0; i < digitals.size(); ++i) {
        const config::ConfigRow<arp::RTDIGITAL> &item = digitals.at(i);
        if (!item.isNull(QStringLiteral("SEQINNODE"))) {
            const UnitSeqKey key(item.row.UNITID, item.row.SEQINNODE);
            if (!yxBySeq.contains(key)) {
                yxBySeq.insert(key, item.row.YXSIGNALID);
            }
        }
    }
    for (int i = 0; i < powers.size(); ++i) {
        const config::ConfigRow<arp::RTPOWER> &item = powers.at(i);
        if (!item.isNull(QStringLiteral("SEQINNODE"))) {
            const UnitSeqKey key(item.row.UNITID, item.row.SEQINNODE);
            if (!ymBySeq.contains(key)) {
                ymBySeq.insert(key, item.row.YMSIGNALID);
            }
        }
    }
    for (int i = 0; i < controls.size(); ++i) {
        const config::ConfigRow<arp::RTCONTROL> &item = controls.at(i);
        if (!item.isNull(QStringLiteral("CLOSESEQINNODE"))) {
            const UnitSeqKey key(item.row.UNITID, item.row.CLOSESEQINNODE);
            if (!ykBySeq.contains(key)) {
                ykBySeq.insert(key, item.row.CTRLSIGNALID);
            }
        }
    }
    for (int i = 0; i < setpoints.size(); ++i) {
        const config::ConfigRow<arp::ARPSET> &item = setpoints.at(i);
        CatalogSetpoint sp;
        sp.signalId = item.row.YSSIGNALID;
        sp.signalName = item.row.YSSIGNALNAME;
        sp.siteId = item.row.SITEID;
        sp.bayId = item.row.BAYID;
        sp.unitId = item.row.UNITID;
        sp.pointId = item.row.POINTID;
        sp.seqInNode = item.row.SEQINNODE;
        sp.linkedYcId = ycByYsId.value(item.row.YSSIGNALID, 0);
        catalog.commissioning.setpoints.append(sp);
        if (!item.isNull(QStringLiteral("SEQINNODE"))) {
            const UnitSeqKey key(item.row.UNITID, item.row.SEQINNODE);
            if (!ysBySeq.contains(key)) {
                ysBySeq.insert(key, item.row.YSSIGNALID);
            }
        }
    }

    QMap<qint64, QString> channelTitles;
    for (int i = 0; i < dispatches.size(); ++i) {
        const arp::acquire::CFGDIAODU &d = dispatches.at(i).row;
        if (d.DDNO <= 0) {
            continue;
        }
        const QString desc = d.RES.trimmed();
        if (!desc.isEmpty()) {
            channelTitles.insert(d.DDNO, desc);
        } else if (!channelTitles.contains(d.DDNO)) {
            channelTitles.insert(d.DDNO, QString());
        }
    }
    for (int i = 0; i < hosts.size(); ++i) {
        const arp::acquire::CFGHOST &h = hosts.at(i).row;
        if (h.DDNO <= 0) {
            continue;
        }
        const QString desc = h.HOSTPORTDESCRIPTION.trimmed();
        if (!desc.isEmpty()) {
            channelTitles.insert(h.DDNO, desc);
        } else if (!channelTitles.contains(h.DDNO)) {
            channelTitles.insert(h.DDNO, QString());
        }
    }
    for (int i = 0; i < dispatchSignals.size(); ++i) {
        const arp::acquire::CFGDIAODUSIG &row = dispatchSignals.at(i).row;
        if (row.DDNO > 0 && !channelTitles.contains(row.DDNO)) {
            channelTitles.insert(row.DDNO, QString());
        }
        const UnitSeqKey key(row.UNITID, row.CHANNELID);
        int targetKind = 0;
        qint64 targetId = 0;
        if (row.SIGTYPE == 1 && ycBySeq.contains(key)) {
            targetKind = 1;
            targetId = ycBySeq.value(key);
        } else if (row.SIGTYPE == 2 && yxBySeq.contains(key)) {
            targetKind = 2;
            targetId = yxBySeq.value(key);
        } else if (row.SIGTYPE == 3 && ymBySeq.contains(key)) {
            targetKind = 3;
            targetId = ymBySeq.value(key);
        } else if (row.SIGTYPE == 4 && ykBySeq.contains(key)) {
            targetKind = 4;
            targetId = ykBySeq.value(key);
        } else if (row.SIGTYPE == 5 && ysBySeq.contains(key)) {
            targetKind = 5;
            targetId = ysBySeq.value(key);
        } else if (row.SIGTYPE <= 0 || row.SIGTYPE > 5) {
            int matches = 0;
            if (ycBySeq.contains(key)) {
                targetKind = 1;
                targetId = ycBySeq.value(key);
                ++matches;
            }
            if (yxBySeq.contains(key)) {
                targetKind = 2;
                targetId = yxBySeq.value(key);
                ++matches;
            }
            if (ymBySeq.contains(key)) {
                targetKind = 3;
                targetId = ymBySeq.value(key);
                ++matches;
            }
            if (ykBySeq.contains(key)) {
                targetKind = 4;
                targetId = ykBySeq.value(key);
                ++matches;
            }
            if (ysBySeq.contains(key)) {
                targetKind = 5;
                targetId = ysBySeq.value(key);
                ++matches;
            }
            if (matches != 1) {
                targetKind = 0;
                targetId = 0;
            }
        }
        if (targetKind == 0 || targetId <= 0) {
            continue;
        }
        CatalogDispatchPoint dp;
        dp.ddNo = row.DDNO;
        dp.ddSeqId = row.DDSEQID;
        dp.channelName = row.CHANNELNAME.trimmed();
        dp.targetKind = targetKind;
        dp.targetSignalId = targetId;
        catalog.commissioning.dispatchPoints.append(dp);
    }
    for (QMap<qint64, QString>::const_iterator it = channelTitles.constBegin();
         it != channelTitles.constEnd(); ++it) {
        CatalogDispatchChannel ch;
        ch.ddNo = it.key();
        ch.title = it.value().isEmpty()
                       ? QCoreApplication::translate("arp::realtime::PointCatalog", "调度通道 %1")
                             .arg(it.key())
                       : QCoreApplication::translate("arp::realtime::PointCatalog", "调度 %1 - %2")
                             .arg(it.key())
                             .arg(it.value());
        catalog.commissioning.dispatchChannels.append(ch);
    }

    *out = catalog;
    return true;
}

bool loadBreakLimits(db::Database &db, qint64 afterLocalId, int limit, TableRows *out,
                     QString *error)
{
    out->clear();
    if (limit <= 0) {
        return true;
    }
    QStringList names;
    QList<int> columns;
    for (int i = 0; i < sqlColumnCount(TableKind::BreakLimit); ++i) {
        const char *name = sqlColumnAt(TableKind::BreakLimit, i);
        names.append(db::SqlDialect::quote(QString::fromLatin1(name)));
        columns.append(columnIndex(TableKind::BreakLimit, name));
    }
    QString sql = QStringLiteral("SELECT %1 FROM \"HTBREAKLIMITLOG\"").arg(names.join(QStringLiteral(", ")));
    QList<DbParam> params;
    if (afterLocalId != kNoBreakLimit) {
        sql += QStringLiteral(" WHERE \"LOCALID\" > ?");
        params.append(DbParam::integerParam(afterLocalId));
    }
    sql += QStringLiteral(" ORDER BY \"LOCALID\" DESC");
    sql = db.dialect().paged(sql, 0, limit);
    BreakLimitSink sink(columns, limit, out);
    QString reason;
    if (!db.queryEach(sql, params, &sink, &reason)) {
        return failed(QT_TRANSLATE_NOOP("arp::realtime::PointCatalog", "越限记录"), reason, error);
    }
    return true;
}

void applyPointCatalog(const PointCatalog &catalog, MemoryStore *store)
{
    store->setNames(catalog.names);
    store->setCommissioningCatalog(catalog.commissioning);
    const TableKind kinds[] = {TableKind::Analog, TableKind::Digital, TableKind::Power,
                               TableKind::Control, TableKind::Calculation};
    for (int i = 0; i < int(sizeof(kinds) / sizeof(kinds[0])); ++i) {
        store->replaceTable(kinds[i], catalog.tables[static_cast<int>(kinds[i])]);
    }
}

} // namespace realtime
} // namespace arp
