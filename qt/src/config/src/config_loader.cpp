#include "arp/config/config_loader.h"

#include "table_specs.h"

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace arp {
namespace config {

namespace {

const double kMinInt64AsDouble = -9223372036854775808.0;
const double kMaxInt64ExclusiveAsDouble = 9223372036854775808.0;

bool parseIntegerBytes(const QByteArray &raw, qint64 *value) {
    const QByteArray trimmed = raw.trimmed();
    bool ok = false;
    *value = trimmed.toLongLong(&ok);
    if (ok) {
        return true;
    }
    // MySQL 将 Oracle NUMBER 映射为 DECIMAL(38,10)，整数会带全零小数（如 12.0000000000）；
    // 小数部分全为 0 才按整数读入，含非零小数仍拒绝。
    const int dot = trimmed.indexOf('.');
    if (dot <= 0 || dot + 1 >= trimmed.size()) {
        return false;
    }
    for (int i = dot + 1; i < trimmed.size(); ++i) {
        if (trimmed.at(i) != '0') {
            return false;
        }
    }
    *value = trimmed.left(dot).toLongLong(&ok);
    return ok;
}

bool parseIntegerCell(const DbValue &cell, qint64 *value) {
    if (cell.isInteger()) {
        *value = cell.integer;
        return true;
    }
    if (cell.isReal()) {
        if (!std::isfinite(cell.real) || std::floor(cell.real) != cell.real
            || cell.real < kMinInt64AsDouble || cell.real >= kMaxInt64ExclusiveAsDouble) {
            return false;
        }
        *value = static_cast<qint64>(cell.real);
        return true;
    }
    if (cell.isText()) {
        return parseIntegerBytes(cell.data, value);
    }
    return false;
}

bool parseRealCell(const DbValue &cell, double *value) {
    return cell.readReal(value);
}

bool parseTime(const DbValue &cell, QDateTime *value) {
    const QDateTime when = arp::db::SqlDialect::dateOf(cell);
    if (!when.isValid()) {
        return false;
    }
    *value = when;
    return true;
}

/* 主键的文本，用于错误信息。 */
template <typename Row>
QString keyText(const TableSpec<Row> &spec, const DbRow &row) {
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        if (QLatin1String(spec.ints[i].name) == QLatin1String(spec.keyName)) {
            const DbValue &cell = row.at(static_cast<int>(i));
            return cell.isNull() ? QStringLiteral("<NULL>") : cell.text();
        }
    }
    return QString();
}

/* 报出表名、主键、列名和原始文本。 */
QString typeError(const char *table,
                  const char *keyName,
                  const QString &keyValue,
                  const char *column,
                  const char *expected,
                  const QString &text) {
    return QString::fromUtf8("装载 %1 失败：主键 %2=%3 的列 %4 不是有效的%5：'%6'")
        .arg(QString::fromLatin1(table),
             QString::fromLatin1(keyName),
             keyValue,
             QString::fromLatin1(column),
             QString::fromUtf8(expected),
             text);
}

/* 一张表所有列名的共享 QString，避免 10 万行装载时每个 NULL 单元格单独分配字符串。 */
struct ColumnNameCache {
    QVector<QString> ints;
    QVector<QString> reals;
    QVector<QString> texts;
    QVector<QString> times;
    QVector<QString> blobs;
};

template <typename Row>
ColumnNameCache makeColumnNames(const TableSpec<Row> &spec) {
    ColumnNameCache cache;
    cache.ints.reserve(static_cast<int>(spec.ints.size()));
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        cache.ints.append(QString::fromLatin1(spec.ints[i].name));
    }
    cache.reals.reserve(static_cast<int>(spec.reals.size()));
    for (std::size_t i = 0; i < spec.reals.size(); ++i) {
        cache.reals.append(QString::fromLatin1(spec.reals[i].name));
    }
    cache.texts.reserve(static_cast<int>(spec.texts.size()));
    for (std::size_t i = 0; i < spec.texts.size(); ++i) {
        cache.texts.append(QString::fromLatin1(spec.texts[i].name));
    }
    cache.times.reserve(static_cast<int>(spec.times.size()));
    for (std::size_t i = 0; i < spec.times.size(); ++i) {
        cache.times.append(QString::fromLatin1(spec.times[i].name));
    }
    cache.blobs.reserve(static_cast<int>(spec.blobs.size()));
    for (std::size_t i = 0; i < spec.blobs.size(); ++i) {
        cache.blobs.append(QString::fromLatin1(spec.blobs[i].name));
    }
    return cache;
}

template <typename Row>
bool decodeInts(const TableSpec<Row> &spec, const ColumnNameCache &names, const DbRow &row,
                ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        const IntColumn<Row> &column = spec.ints[i];
        const DbValue &cell = row.at(static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << names.ints.at(static_cast<int>(i));
            continue;
        }
        qint64 value = 0;
        if (!parseIntegerCell(cell, &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyText(spec, row), column.name, "整数",
                               cell.text());
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
bool decodeReals(const TableSpec<Row> &spec, const ColumnNameCache &names, const DbRow &row,
                 int offset, ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.reals.size(); ++i) {
        const RealColumn<Row> &column = spec.reals[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << names.reals.at(static_cast<int>(i));
            continue;
        }
        double value = 0.0;
        if (!parseRealCell(cell, &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyText(spec, row), column.name, "数值",
                               cell.text());
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
void decodeTexts(const TableSpec<Row> &spec, const ColumnNameCache &names, const DbRow &row,
                 int offset, ConfigRow<Row> *out) {
    for (std::size_t i = 0; i < spec.texts.size(); ++i) {
        const TextColumn<Row> &column = spec.texts[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << names.texts.at(static_cast<int>(i));
            continue;
        }
        (out->row).*(column.field) = cell.text();
    }
}

template <typename Row>
bool decodeTimes(const TableSpec<Row> &spec, const ColumnNameCache &names, const DbRow &row,
                 int offset, ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.times.size(); ++i) {
        const TimeColumn<Row> &column = spec.times[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << names.times.at(static_cast<int>(i));
            continue;
        }
        QDateTime value;
        if (!parseTime(cell, &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyText(spec, row), column.name,
                               "日期时间", cell.text());
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

/* 二进制列按原始字节取出，空二进制与 NULL 不同；SQLite 里文本字面量写进 BLOB 列时取其 UTF-8 字节。 */
template <typename Row>
void decodeBlobs(const TableSpec<Row> &spec, const ColumnNameCache &names, const DbRow &row,
                 int offset, ConfigRow<Row> *out) {
    for (std::size_t i = 0; i < spec.blobs.size(); ++i) {
        const BlobColumn<Row> &column = spec.blobs[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << names.blobs.at(static_cast<int>(i));
            continue;
        }
        (out->row).*(column.field) = (cell.isBytes() || cell.isText()) ? cell.data : cell.text().toUtf8();
    }
}

template <typename Row>
bool decodeRow(const TableSpec<Row> &spec, const ColumnNameCache &names, const DbRow &row,
               ConfigRow<Row> *out, QString *error) {
    const int realOffset = static_cast<int>(spec.ints.size());
    const int textOffset = realOffset + static_cast<int>(spec.reals.size());
    const int timeOffset = textOffset + static_cast<int>(spec.texts.size());
    const int blobOffset = timeOffset + static_cast<int>(spec.times.size());
    if (!decodeInts(spec, names, row, out, error)
        || !decodeReals(spec, names, row, realOffset, out, error)) {
        return false;
    }
    decodeTexts(spec, names, row, textOffset, out);
    if (!decodeTimes(spec, names, row, timeOffset, out, error)) {
        return false;
    }
    decodeBlobs(spec, names, row, blobOffset, out);
    return true;
}

template <typename Row>
class TableDecodeSink : public arp::db::DbRowSink {
public:
    TableDecodeSink(const TableSpec<Row> &spec, const ColumnNameCache &names,
                    QList<ConfigRow<Row>> *out)
        : m_spec(spec)
        , m_names(names)
        , m_out(out)
        , m_ok(true) {
    }

    bool onRow(const DbRow &row) override {
        ConfigRow<Row> item;
        if (!decodeRow(m_spec, m_names, row, &item, &m_error)) {
            m_ok = false;
            return false;
        }
        m_out->append(item);
        return true;
    }

    bool ok() const {
        return m_ok;
    }

    const QString &error() const {
        return m_error;
    }

private:
    const TableSpec<Row> &m_spec;
    const ColumnNameCache &m_names;
    QList<ConfigRow<Row>> *m_out;
    QString m_error;
    bool m_ok;
};

template <typename Row>
QStringList selectColumnExpressions(const arp::db::SqlDialect &dialect,
                                    const TableSpec<Row> &spec) {
    QStringList expressions;
    const int total = static_cast<int>(spec.ints.size() + spec.reals.size() + spec.texts.size()
                                       + spec.times.size() + spec.blobs.size());
    expressions.reserve(total);
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        expressions.append(arp::db::SqlDialect::quote(QString::fromLatin1(spec.ints[i].name)));
    }
    for (std::size_t i = 0; i < spec.reals.size(); ++i) {
        expressions.append(arp::db::SqlDialect::quote(QString::fromLatin1(spec.reals[i].name)));
    }
    for (std::size_t i = 0; i < spec.texts.size(); ++i) {
        expressions.append(arp::db::SqlDialect::quote(QString::fromLatin1(spec.texts[i].name)));
    }
    for (std::size_t i = 0; i < spec.times.size(); ++i) {
        const QString quoted = arp::db::SqlDialect::quote(QString::fromLatin1(spec.times[i].name));
        expressions.append(dialect.oracleLike()
                               ? QStringLiteral("%1 AS %2").arg(dialect.dateText(quoted), quoted)
                               : dialect.dateText(quoted));
    }
    for (std::size_t i = 0; i < spec.blobs.size(); ++i) {
        expressions.append(arp::db::SqlDialect::quote(QString::fromLatin1(spec.blobs[i].name)));
    }
    return expressions;
}

/* 读一张表：按主键升序，通过 queryEach 逐行流式解码，避免把整张原始结果表同时缓存在内存里。 */
template <typename Row>
bool loadTable(arp::db::Database &db, const TableSpec<Row> &spec, QList<ConfigRow<Row>> *out,
               QString *error) {
    out->clear();
    const QStringList quotedColumns = selectColumnExpressions(db.dialect(), spec);
    const QString table = QString::fromLatin1(spec.tableName);
    const QString sql = QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
                            .arg(quotedColumns.join(QLatin1String(", ")),
                                 arp::db::SqlDialect::quote(table),
                                 arp::db::SqlDialect::quote(QString::fromLatin1(spec.keyName)));
    const ColumnNameCache names = makeColumnNames(spec);
    TableDecodeSink<Row> sink(spec, names, out);
    if (!db.queryEach(sql, QList<DbParam>(), &sink, error)) {
        if (error != nullptr) {
            *error = QString::fromUtf8("装载 %1 失败: %2").arg(table, *error);
        }
        return false;
    }
    if (!sink.ok()) {
        if (error != nullptr) {
            *error = sink.error();
        }
        return false;
    }
    return true;
}

/* 按主键集合分片精确装载：去重升序后按 SqlDialect::inListLimit 分批查询，供记录级增量重装使用。 */
template <typename Row>
bool loadTableByIds(arp::db::Database &db, const TableSpec<Row> &spec,
                    const QVector<qint64> &rawIds, QList<ConfigRow<Row>> *out, QString *error) {
    out->clear();
    QVector<qint64> ids;
    ids.reserve(rawIds.size());
    for (int i = 0; i < rawIds.size(); ++i) {
        if (rawIds.at(i) >= 0) {
            ids.append(rawIds.at(i));
        }
    }
    if (ids.isEmpty()) {
        return true;
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());

    const QStringList quotedColumns = selectColumnExpressions(db.dialect(), spec);
    const QString table = QString::fromLatin1(spec.tableName);
    const QString quotedTable = arp::db::SqlDialect::quote(table);
    const QString quotedKey = arp::db::SqlDialect::quote(QString::fromLatin1(spec.keyName));
    const QString colList = quotedColumns.join(QLatin1String(", "));
    const ColumnNameCache names = makeColumnNames(spec);
    const int chunkSize = qMax(1, db.dialect().inListLimit());

    for (int start = 0; start < ids.size(); start += chunkSize) {
        const int end = qMin(ids.size(), start + chunkSize);
        QStringList marks;
        marks.reserve(end - start);
        QList<DbParam> params;
        params.reserve(end - start);
        for (int i = start; i < end; ++i) {
            marks.append(QStringLiteral("?"));
            params.append(DbParam::integerParam(ids.at(i)));
        }
        const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE %3 IN (%4) ORDER BY %3")
                                .arg(colList, quotedTable, quotedKey,
                                     marks.join(QLatin1String(", ")));
        TableDecodeSink<Row> sink(spec, names, out);
        if (!db.queryEach(sql, params, &sink, error)) {
            if (error != nullptr) {
                *error = QString::fromUtf8("按主键装载 %1 失败: %2").arg(table, *error);
            }
            out->clear();
            return false;
        }
        if (!sink.ok()) {
            if (error != nullptr) {
                *error = sink.error();
            }
            out->clear();
            return false;
        }
    }
    return true;
}

} // namespace

bool ConfigLoader::load(arp::db::Database &db, ConfigSnapshot *out, QString *error) const {
    return loadSites(db, &out->sites, error)
        && loadBays(db, &out->bays, error)
        && loadEquips(db, &out->equips, error)
        && loadUnits(db, &out->units, error)
        && loadAnalogs(db, &out->analogs, error)
        && loadDigitals(db, &out->digitals, error)
        && loadControls(db, &out->controls, error)
        && loadPowers(db, &out->powers, error)
        && loadSetpoints(db, &out->setpoints, error)
        && loadPorts(db, &out->ports, error)
        && loadSections(db, &out->sections, error)
        && loadDayStores(db, &out->dayStores, error)
        && loadSysInfo(db, &out->sysInfo, error)
        && loadPictures(db, &out->pictures, error)
        && loadSymbolFiles(db, &out->symbolFiles, error)
        && loadSymbolGroups(db, &out->symbolGroups, error)
        && loadSymbolPolicies(db, &out->symbolPolicies, error)
        && loadSigns(db, &out->signs, error)
        && loadHosts(db, &out->hosts, error)
        && loadDispatches(db, &out->dispatches, error)
        && loadDispatchSignals(db, &out->dispatchSignals, error)
        && loadDispatchScopeModels(db, &out->dispatchScopeModels, error)
        && loadUnitModels(db, &out->unitModels, error)
        && loadIec61850Lds(db, &out->iec61850Lds, error)
        && loadIec61850Rcbs(db, &out->iec61850Rcbs, error)
        && loadIec61850Gocbs(db, &out->iec61850Gocbs, error)
        && loadIec61850Sgcbs(db, &out->iec61850Sgcbs, error)
        && loadIec61850VarAssocs(db, &out->iec61850VarAssocs, error)
        && loadIec61850SoeAssocs(db, &out->iec61850SoeAssocs, error);
}

bool ConfigLoader::loadSysInfo(arp::db::Database &db, QList<ConfigRow<arp::SYSINFOTABLE>> *out,
                               QString *error) const {
    return loadTable(db, sysInfoSpec(), out, error);
}

bool ConfigLoader::loadPictures(arp::db::Database &db, QList<ConfigRow<arp::PICFILEINFO>> *out,
                                QString *error) const {
    return loadTable(db, picFileInfoSpec(), out, error);
}

bool ConfigLoader::loadSymbolFiles(arp::db::Database &db, QList<ConfigRow<arp::SYMBOLFILEINFO>> *out,
                                   QString *error) const {
    return loadTable(db, symbolFileInfoSpec(), out, error);
}

bool ConfigLoader::loadSymbolGroups(arp::db::Database &db, QList<ConfigRow<arp::SYMBOLGRPINFO>> *out,
                                    QString *error) const {
    return loadTable(db, symbolGrpInfoSpec(), out, error);
}

bool ConfigLoader::loadSymbolPolicies(arp::db::Database &db, QList<ConfigRow<arp::SYMBOLGRPPOLICYINFO>> *out,
                                      QString *error) const {
    return loadTable(db, symbolGrpPolicyInfoSpec(), out, error);
}

bool ConfigLoader::loadSigns(arp::db::Database &db, QList<ConfigRow<arp::SIGNDATA>> *out, QString *error) const {
    return loadTable(db, signDataSpec(), out, error);
}

bool ConfigLoader::loadHosts(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGHOST>> *out,
                             QString *error) const {
    return loadTable(db, hostSpec(), out, error);
}

bool ConfigLoader::loadDispatches(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGDIAODU>> *out,
                                  QString *error) const {
    return loadTable(db, dispatchSpec(), out, error);
}

bool ConfigLoader::loadDispatchSignals(arp::db::Database &db,
                                       QList<ConfigRow<arp::acquire::CFGDIAODUSIG>> *out,
                                       QString *error) const {
    return loadTable(db, dispatchSignalSpec(), out, error);
}

bool ConfigLoader::loadDispatchScopeModels(arp::db::Database &db,
                                           QList<ConfigRow<arp::acquire::YCDDSCOPEMODEL>> *out,
                                           QString *error) const {
    return loadTable(db, dispatchScopeModelSpec(), out, error);
}

bool ConfigLoader::loadUnitModels(arp::db::Database &db, QList<ConfigRow<arp::CFGUNITMODEL>> *out,
                                  QString *error) const {
    return loadTable(db, cfgUnitModelSpec(), out, error);
}

bool ConfigLoader::loadIec61850Lds(arp::db::Database &db,
                                   QList<ConfigRow<arp::acquire::LDTABLE61850>> *out,
                                   QString *error) const {
    return loadTable(db, ldTable61850Spec(), out, error);
}

bool ConfigLoader::loadIec61850Rcbs(arp::db::Database &db,
                                    QList<ConfigRow<arp::acquire::RCBTABLE61850>> *out,
                                    QString *error) const {
    return loadTable(db, rcbTable61850Spec(), out, error);
}

bool ConfigLoader::loadIec61850Gocbs(arp::db::Database &db,
                                     QList<ConfigRow<arp::acquire::GOCBTABLE61850>> *out,
                                     QString *error) const {
    return loadTable(db, gocbTable61850Spec(), out, error);
}

bool ConfigLoader::loadIec61850Sgcbs(arp::db::Database &db,
                                     QList<ConfigRow<arp::acquire::SGCBTABLE61850>> *out,
                                     QString *error) const {
    return loadTable(db, sgcbTable61850Spec(), out, error);
}

bool ConfigLoader::loadIec61850VarAssocs(arp::db::Database &db,
                                         QList<ConfigRow<arp::acquire::VARASSOCTABLE61850>> *out,
                                         QString *error) const {
    return loadTable(db, varAssocTable61850Spec(), out, error);
}

bool ConfigLoader::loadIec61850SoeAssocs(arp::db::Database &db,
                                         QList<ConfigRow<arp::acquire::SOEASSOCTABLE61850>> *out,
                                         QString *error) const {
    return loadTable(db, soeAssocTable61850Spec(), out, error);
}

bool ConfigLoader::loadCalculations(arp::db::Database &db,
                                    QList<ConfigRow<arp::RTCALCULATION>> *out,
                                    QString *error) const {
    return loadTable(db, rtCalculationSpec(), out, error);
}

bool ConfigLoader::loadFunctions(arp::db::Database &db, QList<ConfigRow<arp::FUNCTABLE>> *out,
                                 QString *error) const {
    return loadTable(db, funcTableSpec(), out, error);
}

bool ConfigLoader::loadValueUnits(arp::db::Database &db, QList<ConfigRow<arp::STDVALUNIT>> *out,
                                  QString *error) const {
    return loadTable(db, stdValUnitSpec(), out, error);
}

bool ConfigLoader::loadDayStores(arp::db::Database &db, QList<ConfigRow<arp::acquire::HTDAYSTORE>> *out,
                                 QString *error) const {
    return loadTable(db, htDayStoreSpec(), out, error);
}

bool ConfigLoader::loadSites(arp::db::Database &db, QList<ConfigRow<arp::CFGSITE>> *out,
                             QString *error) const {
    return loadTable(db, cfgSiteSpec(), out, error);
}

bool ConfigLoader::loadBays(arp::db::Database &db, QList<ConfigRow<arp::CFGBAY>> *out,
                            QString *error) const {
    return loadTable(db, cfgBaySpec(), out, error);
}

bool ConfigLoader::loadEquips(arp::db::Database &db, QList<ConfigRow<arp::CFGEQUIP>> *out,
                              QString *error) const {
    return loadTable(db, cfgEquipSpec(), out, error);
}

bool ConfigLoader::loadUnits(arp::db::Database &db, QList<ConfigRow<arp::RTUNITINFO>> *out,
                             QString *error) const {
    return loadTable(db, rtUnitInfoSpec(), out, error);
}

bool ConfigLoader::loadAnalogs(arp::db::Database &db, QList<ConfigRow<arp::RTANALOG>> *out,
                               QString *error) const {
    return loadTable(db, rtAnalogSpec(), out, error);
}

bool ConfigLoader::loadDigitals(arp::db::Database &db, QList<ConfigRow<arp::RTDIGITAL>> *out,
                                QString *error) const {
    return loadTable(db, rtDigitalSpec(), out, error);
}

bool ConfigLoader::loadControls(arp::db::Database &db, QList<ConfigRow<arp::RTCONTROL>> *out,
                                QString *error) const {
    return loadTable(db, rtControlSpec(), out, error);
}

bool ConfigLoader::loadPowers(arp::db::Database &db, QList<ConfigRow<arp::RTPOWER>> *out,
                              QString *error) const {
    return loadTable(db, rtPowerSpec(), out, error);
}

bool ConfigLoader::loadSetpoints(arp::db::Database &db, QList<ConfigRow<arp::ARPSET>> *out,
                                 QString *error) const {
    return loadTable(db, arpSetSpec(), out, error);
}

bool ConfigLoader::loadPorts(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGCOMMPORT>> *out,
                             QString *error) const {
    return loadTable(db, cfgCommPortSpec(), out, error);
}

bool ConfigLoader::loadSections(arp::db::Database &db, QList<ConfigRow<arp::acquire::CFGSECTION>> *out,
                                QString *error) const {
    return loadTable(db, cfgSectionSpec(), out, error);
}

bool ConfigLoader::loadSitesByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                  QList<ConfigRow<arp::CFGSITE>> *out, QString *error) const {
    return loadTableByIds(db, cfgSiteSpec(), ids, out, error);
}

bool ConfigLoader::loadBaysByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                 QList<ConfigRow<arp::CFGBAY>> *out, QString *error) const {
    return loadTableByIds(db, cfgBaySpec(), ids, out, error);
}

bool ConfigLoader::loadEquipsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                   QList<ConfigRow<arp::CFGEQUIP>> *out, QString *error) const {
    return loadTableByIds(db, cfgEquipSpec(), ids, out, error);
}

bool ConfigLoader::loadUnitsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                  QList<ConfigRow<arp::RTUNITINFO>> *out, QString *error) const {
    return loadTableByIds(db, rtUnitInfoSpec(), ids, out, error);
}

bool ConfigLoader::loadAnalogsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                    QList<ConfigRow<arp::RTANALOG>> *out, QString *error) const {
    return loadTableByIds(db, rtAnalogSpec(), ids, out, error);
}

bool ConfigLoader::loadDigitalsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                     QList<ConfigRow<arp::RTDIGITAL>> *out, QString *error) const {
    return loadTableByIds(db, rtDigitalSpec(), ids, out, error);
}

bool ConfigLoader::loadControlsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                     QList<ConfigRow<arp::RTCONTROL>> *out, QString *error) const {
    return loadTableByIds(db, rtControlSpec(), ids, out, error);
}

bool ConfigLoader::loadPowersByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                   QList<ConfigRow<arp::RTPOWER>> *out, QString *error) const {
    return loadTableByIds(db, rtPowerSpec(), ids, out, error);
}

bool ConfigLoader::loadSetpointsByIds(arp::db::Database &db, const QVector<qint64> &ids,
                                      QList<ConfigRow<arp::ARPSET>> *out, QString *error) const {
    return loadTableByIds(db, arpSetSpec(), ids, out, error);
}

} // namespace config
} // namespace arp
