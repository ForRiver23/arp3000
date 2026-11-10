#include "import_memory_db.h"
#include "import_translate.h"

namespace arp {
namespace import {

ImportMemoryDb::ImportMemoryDb()
    : m_inTransaction(false)
{
}

void ImportMemoryDb::clear()
{
    m_tables.clear();
    m_snapshot.clear();
    m_inTransaction = false;
}

bool ImportMemoryDb::beginTransaction()
{
    if (m_inTransaction) {
        return false;
    }
    m_snapshot = m_tables;
    m_inTransaction = true;
    return true;
}

bool ImportMemoryDb::commit()
{
    if (!m_inTransaction) {
        return false;
    }
    m_snapshot.clear();
    m_inTransaction = false;
    return true;
}

void ImportMemoryDb::rollback()
{
    if (!m_inTransaction) {
        return;
    }
    m_tables = m_snapshot;
    m_snapshot.clear();
    m_inTransaction = false;
}

QString ImportMemoryDb::normalizePk(const QString &pk)
{
    return pk.trimmed();
}

ImportMemoryDb::RowMap &ImportMemoryDb::tableMap(AllowedTable table)
{
    return m_tables[static_cast<int>(table)];
}

const ImportMemoryDb::RowMap &ImportMemoryDb::tableMap(AllowedTable table) const
{
    QHash<int, RowMap>::const_iterator it = m_tables.constFind(static_cast<int>(table));
    if (it == m_tables.constEnd()) {
        static const RowMap kEmpty;
        return kEmpty;
    }
    return it.value();
}

bool ImportMemoryDb::upsertRow(const ImportRow &row, QString *errorMessage)
{
    const QString pkName = QLatin1String(primaryKeyColumn(row.targetTable()));
    const QString pkValue = normalizePk(row.value(pkName).toString());
    if (pkValue.isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = importTr("主键 %1 不能为空").arg(pkName);
        }
        return false;
    }
    tableMap(row.targetTable()).insert(pkValue, row);
    return true;
}

bool ImportMemoryDb::removeRow(AllowedTable table, const QString &pkValue, QString *errorMessage)
{
    Q_UNUSED(errorMessage);
    return tableMap(table).remove(normalizePk(pkValue)) > 0;
}

QList<ImportRow> ImportMemoryDb::rows(AllowedTable table) const
{
    return tableMap(table).values();
}

int ImportMemoryDb::rowCount(AllowedTable table) const
{
    return tableMap(table).size();
}

bool ImportMemoryDb::contains(AllowedTable table, const QString &pkValue) const
{
    return tableMap(table).contains(normalizePk(pkValue));
}

QVector<AllowedTable> ImportMemoryDb::tablesWithData() const
{
    QVector<AllowedTable> out;
    const AllowedTable all[] = {
        AllowedTable::CfgUnitModel,
        AllowedTable::LdTable61850,
        AllowedTable::VarAssocTable61850,
        AllowedTable::RtAnalog,
        AllowedTable::RtDigital,
        AllowedTable::RtControl,
        AllowedTable::RtPower,
        AllowedTable::ArpSet
    };
    for (int i = 0; i < 8; ++i) {
        if (rowCount(all[i]) > 0) {
            out.append(all[i]);
        }
    }
    return out;
}

} // namespace import
} // namespace arp
