#ifndef ARP_DBMAINT_SESSION_H
#define ARP_DBMAINT_SESSION_H

#include "arp/db/database.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

class QThread;

namespace arp {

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

/* 从已加载的 arp::db::Database 提取连接克隆配置（不含口令）；用于工作线程独立打开连接。 */
bool extractDatabaseConfig(const arp::db::Database *database, arp::db::DatabaseConfig *config);
/* 是否为单连接 SQLite 内存库（:memory: 或非共享缓存的 mode=memory）。此类库不能另开连接共享数据。 */
bool isSqliteMemoryDatabase(const arp::db::DatabaseConfig &config);

/* 独占一条 arp::db::Database 连接的会话：在当前线程打开、使用并在析构时关闭，绝不跨线程共享。 */
class OwnedDatabaseSession : public Session {
public:
    OwnedDatabaseSession();
    ~OwnedDatabaseSession() override;

    bool open(const arp::db::DatabaseConfig &config, QString *errorMessage);
    void close();

    bool isOpen() const override;
    bool exec(const QString &sql, QString *errorMessage) override;
    bool query(const QString &sql,
               RowCallback callback,
               void *userData,
               QString *errorMessage) override;
    SqlDialect dialect() const override;
    arp::db::Database *database() const override;

private:
    OwnedDatabaseSession(const OwnedDatabaseSession &) = delete;
    OwnedDatabaseSession &operator=(const OwnedDatabaseSession &) = delete;

    std::unique_ptr<arp::db::Database> m_db;
    QString m_driver;
};

/* 仅用于单连接 SQLite 内存库在所属线程串行访问的借用会话：强制校验线程亲和性，拒绝跨线程调用。 */
class BorrowedDatabaseSession : public Session {
public:
    explicit BorrowedDatabaseSession(arp::db::Database *database);

    bool isOpen() const override;
    bool exec(const QString &sql, QString *errorMessage) override;
    bool query(const QString &sql,
               RowCallback callback,
               void *userData,
               QString *errorMessage) override;
    SqlDialect dialect() const override;
    arp::db::Database *database() const override;

private:
    bool sameThread(QString *errorMessage) const;

    arp::db::Database *m_database;
    QThread *m_ownerThread;
};

/*
 * 为界面线程的归档长操作准备独立数据库连接：非内存库且宿主不在事务中时按配置克隆新连接，
 * 避免 processEvents 期间宿主释放连接引发 UAF；内存库或已有事务时安全回退为同线程宿主连接。
 */
class ScopedArchiveDb {
public:
    ScopedArchiveDb(arp::db::Database *hostDb, QString *errorMessage);

    arp::db::Database *database() const;

private:
    ScopedArchiveDb(const ScopedArchiveDb &) = delete;
    ScopedArchiveDb &operator=(const ScopedArchiveDb &) = delete;

    OwnedDatabaseSession m_owned;
    arp::db::Database *m_active;
};

} // namespace dbmaint
} // namespace arp

#endif
