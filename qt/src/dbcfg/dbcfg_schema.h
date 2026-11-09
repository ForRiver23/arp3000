#ifndef ARP_DBCFG_SCHEMA_H
#define ARP_DBCFG_SCHEMA_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbcfg {

enum class SchemaColumnKind {
    Text,
    Integer,
    Floating,
    DateTime,
    Binary,
    Unknown
};

struct SchemaColumn {
    QString name;
    SchemaColumnKind kind;
    bool notNull;
};

struct SchemaTable {
    QString name;
    QVector<SchemaColumn> columns;
};

class SchemaCatalog {
public:
    SchemaCatalog();
    bool loadFromOracleStructureSql(const QString &sqlPath, QString *errorMessage);
    bool isLoaded() const;
    QStringList tableNames() const;
    bool tableByName(const QString &name, SchemaTable *table) const;
    QString defaultSqlPath() const;

private:
    bool parseCreateLine(const QString &line, SchemaTable *table, QString *errorMessage);
    static SchemaColumnKind classifyType(const QString &typeToken);

    QVector<SchemaTable> m_tables;
    bool m_loaded;
};

} // namespace dbcfg
} // namespace arp

#endif
