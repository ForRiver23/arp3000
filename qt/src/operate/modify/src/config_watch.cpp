#include "arp/operate/config_watch.h"

#include "arp/db/database.h"

#include <QList>

namespace arp {
namespace operate {

namespace {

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
    ChangeRecordSink(int maxRecords, QVector<ConfigChangeRecord> *records, bool *overflowed)
        : m_maxRecords(maxRecords)
        , m_records(records)
        , m_overflowed(overflowed)
    {
    }

    bool onRow(const DbRow &row) override
    {
        if (row.size() < 3 || row.at(0).isNull()) {
            return true;
        }
        if (m_maxRecords > 0 && m_records->size() >= m_maxRecords) {
            if (m_overflowed != nullptr) {
                *m_overflowed = true;
            }
            return false;
        }
        ConfigChangeRecord item;
        item.tableName = row.at(0).text().trimmed().toUpper();
        item.recordId = row.at(1).toInteger(0);
        item.modifyType = static_cast<int>(row.at(2).toInteger(0));
        if (!item.tableName.isEmpty()) {
            m_records->append(item);
        }
        return true;
    }

private:
    int m_maxRecords;
    QVector<ConfigChangeRecord> *m_records;
    bool *m_overflowed;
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
    if (!db->queryRows(QStringLiteral("SELECT DISTINCT \"TABLENAME\" FROM \"RTMODIFYONLINE\" "
                                      "WHERE \"UPDATEDBVERSION\" > ? AND \"UPDATEDBVERSION\" <= ?"),
                       params, &rows, error)) {
        return false;
    }
    tables->clear();
    for (const DbRow &row : rows) {
        if (!row.isEmpty() && !row.first().isNull()) {
            tables->insert(row.first().text().trimmed().toUpper());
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
        QStringLiteral("SELECT \"TABLENAME\", \"RECORDID\", \"MODIFYTYPE\" FROM \"RTMODIFYONLINE\" "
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
    if (!readChangedRecords(db, m_version, version, kMaxIncrementalRecords, &records, &overflowed,
                            error)) {
        m_retry.start();
        return false;
    }

    QSet<QString> tables;
    if (overflowed) {
        // 批量变更超出记录级阈值：改查去重表集合以便仍能准确过滤与本进程无关的批量改表。
        if (!readChangedTables(db, m_version, version, &tables, error)) {
            m_retry.start();
            return false;
        }
    } else {
        for (int i = 0; i < records.size(); ++i) {
            tables.insert(records.at(i).tableName);
        }
    }
    m_retry.invalidate();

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
