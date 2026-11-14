#include "arp/config/config_loader.h"

#include "table_specs.h"

#include "arp/db/database.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>

#include <cstddef>

namespace arp {
namespace config {

namespace {

bool parseInteger(const QString &text, qint64 *value) {
    bool ok = false;
    *value = text.toLongLong(&ok);
    return ok;
}

bool parseReal(const QString &text, double *value) {
    bool ok = false;
    *value = text.toDouble(&ok);
    return ok;
}

bool parseTime(const QString &text, QDateTime *value) {
    QDateTime when = QDateTime::fromString(text, Qt::ISODate);
    if (!when.isValid()) {
        when = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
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

template <typename Row>
bool decodeInts(const TableSpec<Row> &spec, const DbRow &row, const QString &keyValue,
                ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        const IntColumn<Row> &column = spec.ints[i];
        const DbValue &cell = row.at(static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        qint64 value = 0;
        if (!parseInteger(cell.text(), &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyValue, column.name, "整数",
                               cell.text());
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
bool decodeReals(const TableSpec<Row> &spec, const DbRow &row, const QString &keyValue,
                 int offset, ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.reals.size(); ++i) {
        const RealColumn<Row> &column = spec.reals[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        double value = 0.0;
        if (!parseReal(cell.text(), &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyValue, column.name, "数值",
                               cell.text());
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
void decodeTexts(const TableSpec<Row> &spec, const DbRow &row, int offset, ConfigRow<Row> *out) {
    for (std::size_t i = 0; i < spec.texts.size(); ++i) {
        const TextColumn<Row> &column = spec.texts[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        (out->row).*(column.field) = cell.text();
    }
}

template <typename Row>
bool decodeTimes(const TableSpec<Row> &spec, const DbRow &row, const QString &keyValue,
                 int offset, ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.times.size(); ++i) {
        const TimeColumn<Row> &column = spec.times[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        QDateTime value;
        if (!parseTime(cell.text(), &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyValue, column.name, "日期时间",
                               cell.text());
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

/* 二进制列按原始字节取出，空二进制与 NULL 不同。 */
template <typename Row>
void decodeBlobs(const TableSpec<Row> &spec, const DbRow &row, int offset, ConfigRow<Row> *out) {
    for (std::size_t i = 0; i < spec.blobs.size(); ++i) {
        const BlobColumn<Row> &column = spec.blobs[i];
        const DbValue &cell = row.at(offset + static_cast<int>(i));
        if (cell.isNull()) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        (out->row).*(column.field) = cell.bytes();
    }
}

template <typename Row>
bool decodeRow(const TableSpec<Row> &spec, const DbRow &row, ConfigRow<Row> *out, QString *error) {
    const QString keyValue = keyText(spec, row);
    const int realOffset = static_cast<int>(spec.ints.size());
    const int textOffset = realOffset + static_cast<int>(spec.reals.size());
    const int timeOffset = textOffset + static_cast<int>(spec.texts.size());
    const int blobOffset = timeOffset + static_cast<int>(spec.times.size());
    if (!decodeInts(spec, row, keyValue, out, error)
        || !decodeReals(spec, row, keyValue, realOffset, out, error)) {
        return false;
    }
    decodeTexts(spec, row, textOffset, out);
    if (!decodeTimes(spec, row, keyValue, timeOffset, out, error)) {
        return false;
    }
    decodeBlobs(spec, row, blobOffset, out);
    return true;
}

/* 读一张表：按主键升序，逐行解码。版本 2 的驱动是必需的。 */
template <typename Row>
bool loadTable(arp::db::Database &db, const TableSpec<Row> &spec, QList<ConfigRow<Row>> *out,
               QString *error) {
    out->clear();
    const QString table = QString::fromLatin1(spec.tableName);
    const QString sql = QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
                            .arg(spec.selectColumns().join(QLatin1String(", ")),
                                 table,
                                 QString::fromLatin1(spec.keyName));
    QList<DbRow> rows;
    if (!db.queryRows(sql, QList<DbParam>(), &rows, error)) {
        *error = QString::fromUtf8("装载 %1 失败: %2").arg(table, *error);
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        ConfigRow<Row> item;
        if (!decodeRow(spec, rows.at(i), &item, error)) {
            return false;
        }
        out->append(item);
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
        && loadDispatches(db, &out->dispatches, error)
        && loadDispatchSignals(db, &out->dispatchSignals, error)
        && loadDispatchScopeModels(db, &out->dispatchScopeModels, error);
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

} // namespace config
} // namespace arp
