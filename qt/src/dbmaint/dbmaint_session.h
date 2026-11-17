#ifndef ARP_DBMAINT_SESSION_H
#define ARP_DBMAINT_SESSION_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {

namespace db {
class Database;
}

namespace dbmaint {

struct SqlValue {
    bool isNull;
    QString text;

    SqlValue()
        : isNull(true) {
    }

    static SqlValue null()
    {
        return SqlValue();
    }

    static SqlValue fromText(const QString &text)
    {
        SqlValue value;
        value.isNull = false;
        value.text = text;
        return value;
    }
};

struct SqlResult {
    QStringList columns;
    QVector<QVector<SqlValue> > rows;
};

/* 与 arp_db 查询回调同一形状：返回 0 继续，非 0 停止。指针只在回调期间有效。 */
typedef int (*RowCallback)(
    void *userData,
    int columnCount,
    const char *const *columnNames,
    const char *const *values);

/*
 * 生成语句时用的方言（日期字面量的写法）。内存实现解析 Oracle 的 TO_DATE，所以默认是 Oracle。
 * 连真库时按 arp_db 的公共方言换算（dialectOf）：Oracle、达梦写 TO_DATE，SQLite、MySQL 直接写文本。
 */
enum SqlDialect {
    SqlDialectOracle = 0,
    SqlDialectSqlite = 1,
    SqlDialectMysql = 2
};

/* 按连接的驱动名换算（arp/db/sql_dialect.h）。 */
SqlDialect sessionDialectOf(const QString &driver);

/* 写库只走 exec。形状对齐 arp_db：exec(sql, error)。内存实现和 arp::db::Database 会话都实现它。 */
class Session {
public:
    virtual ~Session() {}
    virtual bool isOpen() const = 0;
    virtual bool exec(const QString &sql, QString *errorMessage) = 0;
    virtual bool query(const QString &sql,
                       RowCallback callback,
                       void *userData,
                       QString *errorMessage) = 0;
    virtual SqlDialect dialect() const { return SqlDialectOracle; }
    /* 背后的 arp_db 连接。改配置表要经在线修改统一入口记版本，入口只认这个连接；
     * 内存会话（演示、自检）没有，返回空，照旧只写数据。 */
    virtual arp::db::Database *database() const { return 0; }
};

bool collectQuery(Session *session,
                  const QString &sql,
                  SqlResult *result,
                  int maxRows,
                  QString *errorMessage);

class MemorySession : public Session {
public:
    MemorySession();
    ~MemorySession();

    bool isOpen() const;
    bool exec(const QString &sql, QString *errorMessage);
    bool query(const QString &sql,
               RowCallback callback,
               void *userData,
               QString *errorMessage);

    int rowCount(const QString &table) const;
    QStringList tableNames() const;

private:
    struct Data;
    Data *d;

    MemorySession(const MemorySession &);
    MemorySession &operator=(const MemorySession &);
};

class LibrarySession : public Session {
public:
    LibrarySession();
    ~LibrarySession();

    bool loadIni(const QString &iniPath, QString *errorMessage);
    bool open(QString *errorMessage);
    void close();

    bool isOpen() const;
    bool exec(const QString &sql, QString *errorMessage);
    bool query(const QString &sql,
               RowCallback callback,
               void *userData,
               QString *errorMessage);
    bool execScript(const QString &path, QString *errorMessage);
    SqlDialect dialect() const;
    arp::db::Database *database() const;

    QString driverName() const;
    QString host() const;
    QString databaseName() const;
    QString userName() const;
    QString libraryPath() const;

private:
    struct Data;
    Data *d;

    LibrarySession(const LibrarySession &);
    LibrarySession &operator=(const LibrarySession &);
};

} // namespace dbmaint
} // namespace arp

#endif
