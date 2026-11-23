#include "dbcfg_schema.h"
#include "dbcfg_i18n.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QDir>

namespace arp {
namespace dbcfg {

namespace {

QString trimQuotes(const QString &text) {
    QString value = text.trimmed();
    if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"'))) {
        return value.mid(1, value.size() - 2);
    }
    return value;
}

} // namespace

SchemaCatalog::SchemaCatalog()
    : m_loaded(false) {
}

QString SchemaCatalog::defaultSqlPath() const
{
    const QByteArray overridePath = qgetenv("ARP_SCHEMA_SQL");
    if (!overridePath.isEmpty()) {
        return QString::fromUtf8(overridePath.constData());
    }

    QDir base(QCoreApplication::applicationDirPath());
    const QStringList relatives = QStringList()
        << QStringLiteral("db/ghlxagc-scada/source/oracle_structure.sql")
        << QStringLiteral("../../db/ghlxagc-scada/source/oracle_structure.sql")
        << QStringLiteral("../../../db/ghlxagc-scada/source/oracle_structure.sql")
        << QStringLiteral("../../../../db/ghlxagc-scada/source/oracle_structure.sql");

    for (int i = 0; i < relatives.size(); ++i) {
        const QString candidate = base.absoluteFilePath(relatives.at(i));
        if (QFileInfo::exists(candidate)) {
            return candidate;
        }
    }

    return base.absoluteFilePath(relatives.first());
}

bool SchemaCatalog::loadFromOracleStructureSql(const QString &sqlPath, QString *errorMessage)
{
    m_tables.clear();
    m_loaded = false;

    QFile file(sqlPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        if (errorMessage != 0) {
            *errorMessage = dbcfgTr("无法读取结构文件：%1").arg(sqlPath);
        }
        return false;
    }

    while (!file.atEnd()) {
        QString line = QString::fromUtf8(file.readLine());
        const QString trimmed = line.trimmed();
        if (!trimmed.startsWith(QLatin1String("CREATE TABLE"), Qt::CaseInsensitive)) {
            continue;
        }
        SchemaTable table;
        QString parseError;
        if (!parseCreateLine(trimmed, &table, &parseError)) {
            if (errorMessage != 0) {
                *errorMessage = parseError;
            }
            return false;
        }
        m_tables.append(table);
    }

    if (m_tables.isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = dbcfgTr("结构文件中没有建表语句：%1").arg(sqlPath);
        }
        return false;
    }

    m_loaded = true;
  if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

bool SchemaCatalog::isLoaded() const
{
    return m_loaded;
}

QStringList SchemaCatalog::tableNames() const
{
    QStringList names;
    for (int i = 0; i < m_tables.size(); ++i) {
        names.append(m_tables.at(i).name);
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

bool SchemaCatalog::tableByName(const QString &name, SchemaTable *table) const
{
    for (int i = 0; i < m_tables.size(); ++i) {
        if (m_tables.at(i).name.compare(name, Qt::CaseInsensitive) == 0) {
            *table = m_tables.at(i);
            return true;
        }
    }
    return false;
}

SchemaColumnKind SchemaCatalog::classifyType(const QString &typeToken)
{
    const QString upper = typeToken.trimmed().toUpper();
    if (upper.startsWith(QLatin1String("NUMBER")) || upper == QLatin1String("INTEGER")) {
        if (upper.contains(QLatin1Char(','))) {
            return SchemaColumnKind::Floating;
        }
        return SchemaColumnKind::Integer;
    }
    if (upper.startsWith(QLatin1String("FLOAT"))
        || upper.startsWith(QLatin1String("DOUBLE"))
        || upper.startsWith(QLatin1String("BINARY_FLOAT"))
        || upper.startsWith(QLatin1String("BINARY_DOUBLE"))) {
        return SchemaColumnKind::Floating;
    }
    if (upper.startsWith(QLatin1String("DATE"))
        || upper.startsWith(QLatin1String("TIMESTAMP"))) {
        return SchemaColumnKind::DateTime;
    }
    if (upper.startsWith(QLatin1String("BLOB"))
        || upper.startsWith(QLatin1String("RAW"))
        || upper.startsWith(QLatin1String("CLOB"))) {
        return SchemaColumnKind::Binary;
    }
    if (upper.startsWith(QLatin1String("VARCHAR"))
        || upper.startsWith(QLatin1String("NVARCHAR"))
        || upper.startsWith(QLatin1String("CHAR"))) {
        return SchemaColumnKind::Text;
    }
    return SchemaColumnKind::Unknown;
}

bool SchemaCatalog::parseCreateLine(const QString &line, SchemaTable *table, QString *errorMessage)
{
    const int openParen = line.indexOf(QLatin1Char('('));
    const int closeParen = line.lastIndexOf(QLatin1Char(')'));
    if (openParen < 0 || closeParen <= openParen) {
        if (errorMessage != 0) {
            *errorMessage = dbcfgTr("建表语句格式无效。");
        }
        return false;
    }

    const QString header = line.left(openParen).trimmed();
    static const QRegularExpression tablePattern(
        QStringLiteral("^CREATE\\s+TABLE\\s+\"([^\"]+)\""),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = tablePattern.match(header);
    if (!match.hasMatch()) {
        if (errorMessage != 0) {
            *errorMessage = dbcfgTr("无法解析表名。");
        }
        return false;
    }

    table->name = match.captured(1);
    table->columns.clear();

    const QString body = line.mid(openParen + 1, closeParen - openParen - 1);
    QStringList parts;
    QString current;
    int depth = 0;
    for (int i = 0; i < body.size(); ++i) {
        const QChar ch = body.at(i);
        if (ch == QLatin1Char('(')) {
            ++depth;
        } else if (ch == QLatin1Char(')')) {
            if (depth > 0) {
                --depth;
            }
        }
        if (ch == QLatin1Char(',') && depth == 0) {
            parts.append(current.trimmed());
            current.clear();
            continue;
        }
        current.append(ch);
    }
    if (!current.trimmed().isEmpty()) {
        parts.append(current.trimmed());
    }

    QSet<QString> seenColumns;
    for (int i = 0; i < parts.size(); ++i) {
        const QString piece = parts.at(i).trimmed();
        if (piece.isEmpty()) {
            continue;
        }
        if (piece.startsWith(QLatin1String("CONSTRAINT"), Qt::CaseInsensitive)
            || piece.startsWith(QLatin1String("PRIMARY KEY"), Qt::CaseInsensitive)
            || piece.startsWith(QLatin1String("UNIQUE"), Qt::CaseInsensitive)
            || piece.startsWith(QLatin1String("FOREIGN KEY"), Qt::CaseInsensitive)
            || piece.startsWith(QLatin1String("CHECK"), Qt::CaseInsensitive)) {
            continue;
        }

#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
        const QStringList tokens = piece.split(QLatin1Char(' '), Qt::SkipEmptyParts);
#else
        const QStringList tokens = piece.split(QLatin1Char(' '), QString::SkipEmptyParts);
#endif
        if (tokens.size() < 2) {
            continue;
        }

        SchemaColumn column;
        column.name = trimQuotes(tokens.at(0));
        column.kind = classifyType(tokens.at(1));
        column.notNull = piece.contains(QLatin1String("NOT NULL"), Qt::CaseInsensitive);
        if (column.name.isEmpty() || seenColumns.contains(column.name)) {
            continue;
        }
        seenColumns.insert(column.name);
        table->columns.append(column);
    }

    if (table->columns.isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = dbcfgTr("表 %1 没有列定义。").arg(table->name);
        }
        return false;
    }
    return true;
}

} // namespace dbcfg
} // namespace arp
