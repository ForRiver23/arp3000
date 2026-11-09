#include "dbcfg_backend.h"
#include "dbcfg_i18n.h"

#include <QFile>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>
#include <QVector>

#if defined(ARP_DBCFG_WITH_ARP_DB)
#include "arp_db.h"
#endif

namespace arp {
namespace dbcfg {

namespace {

const char kPasswordEnv[] = "ARP_DB_PASSWORD";

QString escapeSqlLiteral(const QString &value)
{
    QString escaped = value;
    escaped.replace(QLatin1Char('\''), QLatin1String("''"));
    return escaped;
}

#if defined(ARP_DBCFG_WITH_ARP_DB)

class ArpDbBackend : public DbCfgBackend {
public:
    explicit ArpDbBackend(const QString &iniPath, const QString &libraryDir)
        : m_iniPath(iniPath)
        , m_libraryDir(libraryDir) {
    }

    bool isLiveDatabase() const { return true; }

    QString displayName() const { return dbcfgTr("数据库"); }

    bool loadConnectionFields(DbConnectionFields *fields, QString *errorMessage)
    {
        arp::ArpDbConfig config;
        QString error;
        if (!arp::ArpDb::loadConfig(m_iniPath, &config, &error)) {
            if (errorMessage != 0) {
                *errorMessage = error;
            }
            return false;
        }
        if (fields == 0) {
            return false;
        }
        fields->driver = config.driver;
        fields->library = config.library;
        fields->host = config.host;
        fields->port = config.port;
        fields->database = config.database;
        fields->user = config.user;
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
    }

    bool saveConnectionFields(const DbConnectionFields &fields, QString *errorMessage)
    {
        QFile file(m_iniPath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            if (errorMessage != 0) {
                *errorMessage = dbcfgTr("无法写入配置文件。");
            }
            return false;
        }
        QTextStream out(&file);
        out.setCodec("UTF-8");
        out << "driver=" << fields.driver << '\n';
        out << "library=" << fields.library << '\n';
        out << "host=" << fields.host << '\n';
        out << "port=" << fields.port << '\n';
        out << "database=" << fields.database << '\n';
        out << "user=" << fields.user << '\n';
        out << "password_env=" << QLatin1String(kPasswordEnv) << '\n';
        if (errorMessage != 0) {
            errorMessage->clear();
        }
        return true;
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
        return ensureSession(errorMessage);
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
    arp::ArpDb m_db;
    mutable QMutex m_mutex;
};

#endif // ARP_DBCFG_WITH_ARP_DB

} // namespace

DbCfgBackend *createArpDbBackend(const QString &iniPath, const QString &libraryDir)
{
#if defined(ARP_DBCFG_WITH_ARP_DB)
    return new ArpDbBackend(iniPath, libraryDir);
#else
    Q_UNUSED(iniPath);
    Q_UNUSED(libraryDir);
    return createFakeBackend();
#endif
}

} // namespace dbcfg
} // namespace arp
