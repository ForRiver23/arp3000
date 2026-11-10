#include "arp/config/config_loader.h"

#include "table_specs.h"

#include "arp_db.h"

#include <QDateTime>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cstddef>

namespace arp {
namespace config {

namespace {

/* 一行的原始文本，列顺序与 SELECT 相同。nulls[i] 为真表示该列是 SQL NULL。 */
struct RawRow {
    QStringList cells;
    QVector<bool> nulls;
};

/* 驱动的行回调。ABI 把值按文本传出，NULL 用空指针表示。 */
int collectRawRow(void *userData,
                  int columnCount,
                  const char *const *columnNames,
                  const char *const *values) {
    (void)columnNames;
    QList<RawRow> *rows = static_cast<QList<RawRow> *>(userData);
    if (columnCount <= 0 || values == nullptr) {
        return 0;
    }
    RawRow raw;
    for (int i = 0; i < columnCount; ++i) {
        raw.nulls.append(values[i] == nullptr);
        raw.cells << (values[i] == nullptr ? QString() : QString::fromUtf8(values[i]));
    }
    rows->append(raw);
    return 0;
}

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
QString keyText(const TableSpec<Row> &spec, const RawRow &raw) {
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        if (QLatin1String(spec.ints[i].name) == QLatin1String(spec.keyName)) {
            const int pos = static_cast<int>(i);
            return raw.nulls.at(pos) ? QStringLiteral("<NULL>") : raw.cells.at(pos);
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
bool decodeInts(const TableSpec<Row> &spec, const RawRow &raw, const QString &keyValue,
                ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.ints.size(); ++i) {
        const IntColumn<Row> &column = spec.ints[i];
        const int pos = static_cast<int>(i);
        if (raw.nulls.at(pos)) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        qint64 value = 0;
        if (!parseInteger(raw.cells.at(pos), &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyValue, column.name, "整数",
                               raw.cells.at(pos));
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
bool decodeReals(const TableSpec<Row> &spec, const RawRow &raw, const QString &keyValue,
                 int offset, ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.reals.size(); ++i) {
        const RealColumn<Row> &column = spec.reals[i];
        const int pos = offset + static_cast<int>(i);
        if (raw.nulls.at(pos)) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        double value = 0.0;
        if (!parseReal(raw.cells.at(pos), &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyValue, column.name, "数值",
                               raw.cells.at(pos));
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
bool decodeTexts(const TableSpec<Row> &spec, const RawRow &raw, int offset, ConfigRow<Row> *out) {
    for (std::size_t i = 0; i < spec.texts.size(); ++i) {
        const TextColumn<Row> &column = spec.texts[i];
        const int pos = offset + static_cast<int>(i);
        if (raw.nulls.at(pos)) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        (out->row).*(column.field) = raw.cells.at(pos);
    }
    return true;
}

template <typename Row>
bool decodeTimes(const TableSpec<Row> &spec, const RawRow &raw, const QString &keyValue,
                 int offset, ConfigRow<Row> *out, QString *error) {
    for (std::size_t i = 0; i < spec.times.size(); ++i) {
        const TimeColumn<Row> &column = spec.times[i];
        const int pos = offset + static_cast<int>(i);
        if (raw.nulls.at(pos)) {
            out->nullColumns << QString::fromLatin1(column.name);
            continue;
        }
        QDateTime value;
        if (!parseTime(raw.cells.at(pos), &value)) {
            *error = typeError(spec.tableName, spec.keyName, keyValue, column.name, "日期时间",
                               raw.cells.at(pos));
            return false;
        }
        (out->row).*(column.field) = value;
    }
    return true;
}

template <typename Row>
bool decodeRow(const TableSpec<Row> &spec, const RawRow &raw, ConfigRow<Row> *out, QString *error) {
    const QString keyValue = keyText(spec, raw);
    const int realOffset = static_cast<int>(spec.ints.size());
    const int textOffset = realOffset + static_cast<int>(spec.reals.size());
    const int timeOffset = textOffset + static_cast<int>(spec.texts.size());
    return decodeInts(spec, raw, keyValue, out, error)
        && decodeReals(spec, raw, keyValue, realOffset, out, error)
        && decodeTexts(spec, raw, textOffset, out)
        && decodeTimes(spec, raw, keyValue, timeOffset, out, error);
}

/* 读一张表：按主键升序，逐行解码。 */
template <typename Row>
bool loadTable(arp::ArpDb &db, const TableSpec<Row> &spec, QList<ConfigRow<Row>> *out,
               QString *error) {
    out->clear();
    const QString table = QString::fromLatin1(spec.tableName);
    const QString sql = QStringLiteral("SELECT %1 FROM %2 ORDER BY %3")
                            .arg(spec.selectColumns().join(QLatin1String(", ")),
                                 table,
                                 QString::fromLatin1(spec.keyName));
    QList<RawRow> raws;
    if (!db.query(sql, collectRawRow, &raws, error)) {
        *error = QString::fromUtf8("装载 %1 失败: %2").arg(table, *error);
        return false;
    }
    for (int i = 0; i < raws.size(); ++i) {
        ConfigRow<Row> item;
        if (!decodeRow(spec, raws.at(i), &item, error)) {
            return false;
        }
        out->append(item);
    }
    return true;
}

} // namespace

bool ConfigLoader::load(arp::ArpDb &db, ConfigSnapshot *out, QString *error) const {
    return loadSites(db, &out->sites, error)
        && loadBays(db, &out->bays, error)
        && loadEquips(db, &out->equips, error)
        && loadUnits(db, &out->units, error)
        && loadAnalogs(db, &out->analogs, error)
        && loadDigitals(db, &out->digitals, error)
        && loadControls(db, &out->controls, error)
        && loadPowers(db, &out->powers, error)
        && loadPorts(db, &out->ports, error)
        && loadSections(db, &out->sections, error)
        && loadDayStores(db, &out->dayStores, error);
}

bool ConfigLoader::loadDayStores(arp::ArpDb &db, QList<ConfigRow<arp::acquire::HTDAYSTORE>> *out,
                                 QString *error) const {
    return loadTable(db, htDayStoreSpec(), out, error);
}

bool ConfigLoader::loadSites(arp::ArpDb &db, QList<ConfigRow<arp::CFGSITE>> *out,
                             QString *error) const {
    return loadTable(db, cfgSiteSpec(), out, error);
}

bool ConfigLoader::loadBays(arp::ArpDb &db, QList<ConfigRow<arp::CFGBAY>> *out,
                            QString *error) const {
    return loadTable(db, cfgBaySpec(), out, error);
}

bool ConfigLoader::loadEquips(arp::ArpDb &db, QList<ConfigRow<arp::CFGEQUIP>> *out,
                              QString *error) const {
    return loadTable(db, cfgEquipSpec(), out, error);
}

bool ConfigLoader::loadUnits(arp::ArpDb &db, QList<ConfigRow<arp::RTUNITINFO>> *out,
                             QString *error) const {
    return loadTable(db, rtUnitInfoSpec(), out, error);
}

bool ConfigLoader::loadAnalogs(arp::ArpDb &db, QList<ConfigRow<arp::RTANALOG>> *out,
                               QString *error) const {
    return loadTable(db, rtAnalogSpec(), out, error);
}

bool ConfigLoader::loadDigitals(arp::ArpDb &db, QList<ConfigRow<arp::RTDIGITAL>> *out,
                                QString *error) const {
    return loadTable(db, rtDigitalSpec(), out, error);
}

bool ConfigLoader::loadControls(arp::ArpDb &db, QList<ConfigRow<arp::RTCONTROL>> *out,
                                QString *error) const {
    return loadTable(db, rtControlSpec(), out, error);
}

bool ConfigLoader::loadPowers(arp::ArpDb &db, QList<ConfigRow<arp::RTPOWER>> *out,
                              QString *error) const {
    return loadTable(db, rtPowerSpec(), out, error);
}

bool ConfigLoader::loadPorts(arp::ArpDb &db, QList<ConfigRow<arp::acquire::CFGCOMMPORT>> *out,
                             QString *error) const {
    return loadTable(db, cfgCommPortSpec(), out, error);
}

bool ConfigLoader::loadSections(arp::ArpDb &db, QList<ConfigRow<arp::acquire::CFGSECTION>> *out,
                                QString *error) const {
    return loadTable(db, cfgSectionSpec(), out, error);
}

} // namespace config
} // namespace arp
