#include "arp/operate/config_watch.h"

#include "arp/db/database.h"
#include "arp/operate/online_modify.h"

#include <QList>

namespace arp {
namespace operate {

namespace {

QString resolveChangedTableName(const DbValue &nameCell, const DbValue &typeCell)
{
    if (!nameCell.isNull()) {
        const QString direct = nameCell.text().trimmed().toUpper();
        if (!direct.isEmpty()) {
            return direct;
        }
    }
    if (!typeCell.isNull()) {
        const qint64 tableType = typeCell.toInteger(0);
        if (tableType > 0) {
            return tableNameOf(tableType).toUpper();
        }
    }
    return QString();
}

// 一行一列的整数结果；NULL（表里没有行时的 MAX）按 0。
bool readNumber(db::Database *db, const QString &sql, const QList<DbParam> &params, qint64 *out,
                QString *error)
{
    QList<DbRow> rows;
    if (!db->queryRows(sql, params, &rows, error)) {
        return false;
    }
    if (rows.isEmpty() || rows.first().isEmpty() || rows.first().first().isNull()) {
        *out = 0;
        return true;
    }
    qint64 parsed = 0;
    if (!rows.first().first().readInteger(&parsed)) {
        *error = QStringLiteral("版本号不是数：%1").arg(rows.first().first().text());
        return false;
    }
    *out = parsed;
    return true;
}

class ChangeRecordSink : public db::DbRowSink {
public:
    ChangeRecordSink(int maxRecords, QVector<ConfigChangeRecord> *records, bool *overflowed,
                     int *seenRows = nullptr, bool *sawUnknownTable = nullptr)
        : m_maxRecords(maxRecords)
        , m_records(records)
        , m_overflowed(overflowed)
        , m_seenRows(seenRows)
        , m_sawUnknownTable(sawUnknownTable)
    {
    }

    bool onRow(const DbRow &row) override
    {
        if (row.size() < 4) {
            return true;
        }
        if (m_seenRows != nullptr) {
            *m_seenRows += 1;
        }
        if (m_maxRecords > 0 && m_records->size() >= m_maxRecords) {
            if (m_overflowed != nullptr) {
                *m_overflowed = true;
            }
            return false;
        }
        ConfigChangeRecord item;
        item.tableName = resolveChangedTableName(row.at(0), row.at(3));
        item.recordId = row.at(1).toInteger(0);
        item.modifyType = static_cast<int>(row.at(2).toInteger(0));
        if (!item.tableName.isEmpty()) {
            m_records->append(item);
        } else if (m_sawUnknownTable != nullptr) {
            *m_sawUnknownTable = true;
        }
        return true;
    }

private:
    int m_maxRecords;
    QVector<ConfigChangeRecord> *m_records;
    bool *m_overflowed;
    int *m_seenRows;
    bool *m_sawUnknownTable;
};

}  // namespace

bool readConfigVersion(db::Database *db, qint64 *version, QString *error)
{
    if (db == nullptr || version == nullptr || error == nullptr) {
        return false;
    }
    return readNumber(db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\""),
                      QList<DbParam>(), version, error);
}

bool readChangedTables(db::Database *db, qint64 after, qint64 upTo, QSet<QString> *tables,
                       QString *error)
{
    if (db == nullptr || tables == nullptr || error == nullptr) {
        return false;
    }
    QList<DbRow> rows;
    const QList<DbParam> params = QList<DbParam>() << DbParam::integerParam(after)
                                                   << DbParam::integerParam(upTo);
    if (!db->queryRows(QStringLiteral("SELECT DISTINCT \"TABLENAME\", \"TABLETYPE\" "
                                      "FROM \"RTMODIFYONLINE\" "
                                      "WHERE \"UPDATEDBVERSION\" > ? AND \"UPDATEDBVERSION\" <= ?"),
                       params, &rows, error)) {
        return false;
    }
    tables->clear();
    for (const DbRow &row : rows) {
        if (row.size() >= 2) {
            const QString resolved = resolveChangedTableName(row.at(0), row.at(1));
            if (!resolved.isEmpty()) {
                tables->insert(resolved);
            }
        }
    }
    return true;
}

bool readChangedRecords(db::Database *db, qint64 after, qint64 upTo, int maxRecords,
                        QVector<ConfigChangeRecord> *records, bool *overflowed, QString *error)
{
    if (db == nullptr || records == nullptr || error == nullptr) {
        return false;
    }
    records->clear();
    if (overflowed != nullptr) {
        *overflowed = false;
    }
    const QList<DbParam> params = QList<DbParam>() << DbParam::integerParam(after)
                                                   << DbParam::integerParam(upTo);
    ChangeRecordSink sink(maxRecords, records, overflowed);
    return db->queryEach(
        QStringLiteral("SELECT \"TABLENAME\", \"RECORDID\", \"MODIFYTYPE\", \"TABLETYPE\" "
                       "FROM \"RTMODIFYONLINE\" "
                       "WHERE \"UPDATEDBVERSION\" > ? AND \"UPDATEDBVERSION\" <= ? ORDER BY \"ID\""),
        params, &sink, error);
}

ConfigWatch::ConfigWatch(const QStringList &tables)
    : m_generation(0)
    , m_version(-1)
    , m_canIncremental(false)
{
    for (const QString &table : tables) {
        m_tables.insert(table.toUpper());
    }
}

void ConfigWatch::markLoaded(quint32 generation, qint64 version)
{
    m_generation = generation;
    m_version = version;
    m_retry.invalidate();
}

bool ConfigWatch::changed(quint32 generation) const
{
    return generation != m_generation;
}

bool ConfigWatch::needsReload(quint32 generation, qint64 version, db::Database *db, QString *why,
                              QString *error)
{
    if (!changed(generation)) {
        return false;
    }
    if (version == m_version) {
        m_generation = generation;
        return false;
    }
    if (m_version < 0 || version < m_version) {
        m_lastChanged.clear();
        m_lastRecords.clear();
        m_canIncremental = false;
        *why = m_version < 0 ? QStringLiteral("装载时不知道配置版本，全部重装")
                              : QStringLiteral("配置版本从 %1 退回 %2（换了库或恢复了备份），全部重装")
                                    .arg(m_version)
                                    .arg(version);
        return true;
    }
    if (m_retry.isValid() && !m_retry.hasExpired(kRetryMs)) {
        return false;
    }

    QVector<ConfigChangeRecord> records;
    bool overflowed = false;
    int seenRows = 0;
    bool sawUnknownTable = false;
    {
        if (db == nullptr || error == nullptr) {
            return false;
        }
        const QList<DbParam> params = QList<DbParam>() << DbParam::integerParam(m_version)
                                                       << DbParam::integerParam(version);
        ChangeRecordSink sink(kMaxIncrementalRecords, &records, &overflowed, &seenRows,
                              &sawUnknownTable);
        if (!db->queryEach(
                QStringLiteral("SELECT \"TABLENAME\", \"RECORDID\", \"MODIFYTYPE\", \"TABLETYPE\" "
                               "FROM \"RTMODIFYONLINE\" "
                               "WHERE \"UPDATEDBVERSION\" > ? AND \"UPDATEDBVERSION\" <= ? "
                               "ORDER BY \"ID\""),
                params, &sink, error)) {
            m_retry.start();
            return false;
        }
    }

    QSet<QString> tables;
    if (overflowed) {
        // 批量变更超出记录级阈值：改查去重表集合以便仍能准确过滤与本进程无关的批量改表。
        QList<DbRow> rows;
        const QList<DbParam> params = QList<DbParam>() << DbParam::integerParam(m_version)
                                                       << DbParam::integerParam(version);
        if (!db->queryRows(QStringLiteral("SELECT DISTINCT \"TABLENAME\", \"TABLETYPE\" "
                                          "FROM \"RTMODIFYONLINE\" "
                                          "WHERE \"UPDATEDBVERSION\" > ? AND \"UPDATEDBVERSION\" <= ?"),
                           params, &rows, error)) {
            m_retry.start();
            return false;
        }
        seenRows = rows.size();
        sawUnknownTable = false;
        for (const DbRow &row : rows) {
            if (row.size() >= 2) {
                const QString resolved = resolveChangedTableName(row.at(0), row.at(1));
                if (!resolved.isEmpty()) {
                    tables.insert(resolved);
                } else {
                    sawUnknownTable = true;
                }
            }
        }
    } else {
        for (int i = 0; i < records.size(); ++i) {
            tables.insert(records.at(i).tableName);
        }
    }
    m_retry.invalidate();

    // 版本已前进但 RTMODIFYONLINE 无对应明细行，或存在表名/表号均无法识别的记录：
    // 不能假定与本进程无关而静默跳过，保守触发一次全量重装。
    if (seenRows == 0 || sawUnknownTable) {
        m_lastChanged.clear();
        m_lastRecords.clear();
        m_canIncremental = false;
        *why = seenRows == 0
            ? QStringLiteral("配置版本 %1 → %2 在 RTMODIFYONLINE 中缺少变更明细，保守全部重装")
                  .arg(m_version)
                  .arg(version)
            : QStringLiteral("配置版本 %1 → %2 含未识别表名的变更明细，保守全部重装")
                  .arg(m_version)
                  .arg(version);
        return true;
    }

    QStringList hits;
    for (const QString &table : tables) {
        if (m_tables.contains(table)) {
            hits << table;
        }
    }
    if (hits.isEmpty()) {
        // 改的表本进程不用：到这个版本为止本进程用的表都没改，装载版本记成它，下次从这里接着比。
        m_generation = generation;
        m_version = version;
        m_lastChanged.clear();
        m_lastRecords.clear();
        m_canIncremental = false;
        return false;
    }
    hits.sort();
    m_lastChanged = hits;

    m_lastRecords.clear();
    m_canIncremental = false;
    if (!overflowed) {
        bool allHaveKey = true;
        for (int i = 0; i < records.size(); ++i) {
            const ConfigChangeRecord &rec = records.at(i);
            if (!m_tables.contains(rec.tableName)) {
                continue;
            }
            if (rec.recordId <= 0) {
                allHaveKey = false;
                break;
            }
            m_lastRecords.append(rec);
        }
        if (allHaveKey && !m_lastRecords.isEmpty()) {
            m_canIncremental = true;
        } else {
            m_lastRecords.clear();
        }
    }

    *why = QStringLiteral("配置版本 %1 → %2，改了 %3").arg(m_version).arg(version).arg(
        hits.join(QStringLiteral("、")));
    return true;
}

void ConfigWatch::reloaded(quint32 generation, qint64 version)
{
    markLoaded(generation, version);
}

qint64 ConfigWatch::loadedVersion() const
{
    return m_version;
}

QStringList ConfigWatch::lastChangedTables() const
{
    return m_lastChanged;
}

QVector<ConfigChangeRecord> ConfigWatch::lastChangedRecords() const
{
    return m_lastRecords;
}

bool ConfigWatch::canIncrementalReload() const
{
    return m_canIncremental;
}

}  // namespace operate
}  // namespace arp
