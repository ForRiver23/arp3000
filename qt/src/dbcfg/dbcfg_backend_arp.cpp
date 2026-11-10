#include "dbcfg_backend.h"
#include "dbcfg_connection_ini.h"
#include "dbcfg_i18n.h"

#include <QMutex>
#include <QMutexLocker>
#include <QVector>

#if defined(ARP_DBCFG_WITH_ARP_DB)
#include "arp/db/database.h"
#endif

namespace arp {
namespace dbcfg {

namespace {

#if defined(ARP_DBCFG_WITH_ARP_DB)

QString escapeSqlLiteral(const QString &value)
{
    QString escaped = value;
    escaped.replace(QLatin1Char('\''), QLatin1String("''"));
    return escaped;
}

class DatabaseBackend : public DbCfgBackend {
public:
    explicit DatabaseBackend(const QString &iniPath, const QString &libraryDir)
        : m_iniPath(iniPath)
        , m_libraryDir(libraryDir) {
    }

    bool isLiveDatabase() const { return true; }

    QString displayName() const { return dbcfgTr("已连接的数据库"); }

    void setLocation(const QString &iniPath, const QString &libraryDir)
    {
        m_iniPath = iniPath;
        m_libraryDir = libraryDir;
    }

    bool loadConnectionFields(DbConnectionFields *fields, QString *errorMessage)
    {
        if (fields == 0) {
            if (errorMessage != 0) {
                *errorMessage = dbcfgTr("内部错误。");
            }
            return false;
        }
        if (m_iniPath.isEmpty()) {
            *fields = defaultConnectionFields();
            if (errorMessage != 0) {
                errorMessage->clear();
            }
            return true;
        }
        const ConnectionIniStatus status = readConnectionIni(m_iniPath, fields, errorMessage);
        if (status == ConnectionIniMissing) {
            *fields = defaultConnectionFields();
            if (errorMessage != 0) {
                errorMessage->clear();
            }
            return true;
        }
        return status == ConnectionIniOk;
    }

    bool saveConnectionFields(const DbConnectionFields &fields, QString *errorMessage)
    {
        return writeConnectionIni(m_iniPath, fields, errorMessage);
    }

    bool ensureSession(QString *errorMessage)
    {
        QMutexLocker locker(&m_mutex);
        QString error;
        if (!m_db.loadFromIni(m_iniPath, m_libraryDir, &error)) {
            if (errorMessage != 0) {
                *errorMessage = error;
            }
            return false;
        }
        if (!m_db.isOpen()) {
            if (!m_db.open(&error)) {
                if (errorMessage != 0) {
                    *errorMessage = error;
                }
                return false;
            }
        }
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    bool testConnection(QString *errorMessage)
    {
        arp::db::Database probe;
        QString error;
        if (!probe.loadFromIni(m_iniPath, m_libraryDir, &error)) {
            if (errorMessage != 0) {
                *errorMessage = error;
            }
            return false;
        }
        if (!probe.open(&error)) {
            if (errorMessage != 0) {
                *errorMessage = error;
            }
            return false;
        }
        probe.close();
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    struct QueryContext {
        QStringList columnNames;
        QVector<QStringList> rows;
    };

    static int rowCallback(void *userData, int columnCount, const char *const *columnNames,
                           const char *const *values)
    {
        QueryContext *ctx = reinterpret_cast<QueryContext *>(userData);
        if (columnCount > 0 && ctx->columnNames.isEmpty() && columnNames != 0) {
            for (int i = 0; i < columnCount; ++i) {
                if (columnNames[i] != 0) {
                    ctx->columnNames.append(QString::fromUtf8(columnNames[i]));
                } else {
                    ctx->columnNames.append(QString());
                }
            }
        }
        QStringList row;
        for (int i = 0; i < columnCount; ++i) {
            if (values != 0 && values[i] != 0) {
                row.append(QString::fromUtf8(values[i]));
            } else {
                row.append(QString());
            }
        }
        ctx->rows.append(row);
        return 0;
    }

    bool fetchTablePage(const QString &tableName,
                        int offset,
                        int limit,
                        DbTablePage *page,
                        QString *errorMessage)
    {
        if (page == 0) {
            return false;
        }
        if (!ensureSession(errorMessage)) {
            return false;
        }

        QString sql = QStringLiteral("SELECT * FROM %1").arg(tableName);
        if (limit > 0) {
            sql.append(QStringLiteral(" OFFSET %1 ROWS FETCH NEXT %2 ROWS ONLY").arg(offset).arg(limit));
        }

        QueryContext ctx;
        QString error;
        if (!m_db.query(sql, &rowCallback, &ctx, &error)) {
            if (errorMessage != 0) {
                *errorMessage = error;
            }
            return false;
        }

        page->columnNames = ctx.columnNames;
        page->rows = ctx.rows;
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
        if (columnNames.isEmpty() || rows.isEmpty()) {
            if (errorMessage != 0) {
                *errorMessage = dbcfgTr("没有可写回的数据。");
            }
            return false;
        }
        if (!ensureSession(errorMessage)) {
            return false;
        }

        const QString keyColumn = columnNames.first();
        for (int rowIndex = 0; rowIndex < rows.size(); ++rowIndex) {
            const QStringList &row = rows.at(rowIndex);
            if (row.isEmpty()) {
                continue;
            }
            QStringList setParts;
            for (int col = 1; col < columnNames.size() && col < row.size(); ++col) {
                if (columnNames.at(col).compare(QLatin1String("PASSWORD"), Qt::CaseInsensitive) == 0) {
                    continue;
                }
                const QString value = row.at(col);
                setParts.append(QStringLiteral("%1='%2'")
                                    .arg(columnNames.at(col), escapeSqlLiteral(value)));
            }
            if (setParts.isEmpty()) {
                continue;
            }
            const QString sql = QStringLiteral("UPDATE %1 SET %2 WHERE %3='%4'")
                                    .arg(tableName,
                                         setParts.join(QLatin1String(", ")),
                                         keyColumn,
                                         escapeSqlLiteral(row.first()));
            QString error;
            if (!m_db.exec(sql, &error)) {
                if (errorMessage != 0) {
                    *errorMessage = error;
                }
                return false;
            }
        }
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

private:
    QString m_iniPath;
    QString m_libraryDir;
    arp::db::Database m_db;
    mutable QMutex m_mutex;
};

#endif // ARP_DBCFG_WITH_ARP_DB

} // namespace

DbCfgBackend *createArpLiveBackend(const QString &iniPath, const QString &libraryDir)
{
#if defined(ARP_DBCFG_WITH_ARP_DB)
    DatabaseBackend *backend = new DatabaseBackend(iniPath, libraryDir);
    backend->setLocation(iniPath, libraryDir);
    return backend;
#else
    Q_UNUSED(iniPath);
    Q_UNUSED(libraryDir);
    return 0;
#endif
}

} // namespace dbcfg
} // namespace arp
