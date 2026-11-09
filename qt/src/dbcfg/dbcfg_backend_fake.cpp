#include "dbcfg_backend.h"
#include "dbcfg_i18n.h"
#include "dbcfg_schema.h"

#include <QHash>
#include <QMutex>
#include <QMutexLocker>
#include <QStringList>

namespace arp {
namespace dbcfg {

namespace {

class FakeBackend : public DbCfgBackend {
public:
    FakeBackend() {}

    bool isLiveDatabase() const { return false; }

    QString displayName() const { return dbcfgTr("内存假数据"); }

    bool loadConnectionFields(DbConnectionFields *fields, QString *errorMessage)
    {
        if (fields == 0) {
            if (errorMessage != 0) {
                *errorMessage = dbcfgTr("内部错误。");
            }
            return false;
        }
        fields->driver = QStringLiteral("mysql");
        fields->library = QStringLiteral("arp_db_mysql");
        fields->host.clear();
        fields->port = 0;
        fields->database.clear();
        fields->user.clear();
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    bool saveConnectionFields(const DbConnectionFields &fields, QString *errorMessage)
    {
        Q_UNUSED(fields);
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    bool testConnection(QString *errorMessage)
    {
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    bool fetchTablePage(const QString &tableName,
                        int offset,
                        int limit,
                        DbTablePage *page,
                        QString *errorMessage)
    {
        Q_UNUSED(offset);
        Q_UNUSED(limit);
        if (page == 0) {
            if (errorMessage != 0) {
                *errorMessage = dbcfgTr("内部错误。");
            }
            return false;
        }

        SchemaCatalog catalog;
        QString schemaError;
        const QString sqlPath = catalog.defaultSqlPath();
        if (!catalog.loadFromOracleStructureSql(sqlPath, &schemaError)) {
            if (errorMessage != 0) {
                *errorMessage = schemaError;
            }
            return false;
        }

        SchemaTable table;
        if (!catalog.tableByName(tableName, &table)) {
            if (errorMessage != 0) {
                *errorMessage = dbcfgTr("未知表：%1").arg(tableName);
            }
            return false;
        }

        QMutexLocker locker(&m_mutex);
        if (m_pages.contains(tableName)) {
            *page = m_pages.value(tableName);
            if (errorMessage != 0) {
                errorMessage->clear();
            }
            return true;
        }

        page->columnNames.clear();
        for (int i = 0; i < table.columns.size(); ++i) {
            page->columnNames.append(table.columns.at(i).name);
        }
        page->rows.clear();

        const int rowCount = 3;
        for (int row = 0; row < rowCount; ++row) {
            QStringList line;
            for (int col = 0; col < table.columns.size(); ++col) {
                const SchemaColumn &column = table.columns.at(col);
                if (column.name.compare(QLatin1String("PASSWORD"), Qt::CaseInsensitive) == 0) {
                    line.append(row == 0 ? QStringLiteral("set") : QString());
                    continue;
                }
                switch (column.kind) {
                case SchemaColumnKind::Integer:
                    line.append(QString::number(row + 1));
                    break;
                case SchemaColumnKind::Floating:
                    line.append(QStringLiteral("0"));
                    break;
                case SchemaColumnKind::DateTime:
                    line.append(QStringLiteral("1970-01-01"));
                    break;
                case SchemaColumnKind::Binary:
                    line.append(QString());
                    break;
                default:
                    line.append(dbcfgTr("示例文本"));
                    break;
                }
            }
            page->rows.append(line);
        }

        m_pages.insert(tableName, *page);
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    bool applyTableRows(const QString &tableName,
                        const QStringList &columnNames,
                        const QVector<QStringList> &rows,
                        QString *errorMessage)
    {
        Q_UNUSED(columnNames);
        QMutexLocker locker(&m_mutex);
        DbTablePage page;
        page.columnNames = columnNames;
        page.rows = rows;
        m_pages.insert(tableName, page);
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

private:
    mutable QMutex m_mutex;
    QHash<QString, DbTablePage> m_pages;
};

} // namespace

DbCfgBackend *createFakeBackend()
{
    return new FakeBackend();
}

void destroyBackend(DbCfgBackend *backend)
{
    delete backend;
}

} // namespace dbcfg
} // namespace arp
