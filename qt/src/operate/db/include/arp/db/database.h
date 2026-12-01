#ifndef ARP_DB_DATABASE_H
#define ARP_DB_DATABASE_H

/*
 * arp_db 的 C++11 包装，只依赖 Qt 5 Core。
 * 从 ini（或已有的 DatabaseConfig，loadFromConfig）取 driver、library、host、port、database、user、
 * password_env，用 QLibrary 加载 library 指定的模块，调用 arp_db_create(ARP_DB_API_VERSION)。
 * 找不到库、缺少符号或版本不符时直接返回错误，不改试其他库。
 * driver 只作为配置记录，不参与选择库，也不传给 open。
 * 再次 loadFromIni 只有在新库加载成功后才替换当前会话。
 * 口令在 open 时从 password_env 命名的环境变量读取，不写入口令值。
 * password_env 不写或为空时口令是空串，供不用口令的库（SQLite）使用；写了名字而变量未设置则报错。
 * 调用 open 之前需要已经创建 QCoreApplication。
 * 本类不是线程安全的。
 */

#include "arp/db/arp_db_api.h"
#include "arp/db/export.h"
#include "arp/db/sql_dialect.h"

#include <QByteArray>
#include <QLibrary>
#include <QList>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {

/* 连接配置。没有口令字段，口令只在 open 时从 passwordEnv 读出。 */

/*
 * 类型化结果值。NULL、空串、空二进制、整数、浮点用 kind 区分：
 * Null 没有数据；Text 是 UTF-8，空串也是 Text；Bytes 是原始字节，空二进制也是 Bytes；
 * Integer 与 Real 直接保存原生数值，避免整数/浮点列经过文本往返。
 * text() 在 Integer/Real 上按需格式化成字符串，兼容按文本读取的旧调用点。
 */
struct ARP_DB_EXPORT DbValue {
    enum Kind { Null, Text, Bytes, Integer, Real };

    Kind kind;
    QByteArray data;
    qint64 integer;
    double real;

    DbValue();
    bool isNull() const;
    bool isText() const;
    bool isBytes() const;
    bool isInteger() const;
    bool isReal() const;
    bool isNumber() const;
    QString text() const;
    QByteArray bytes() const;
    /* 整数列的值：Integer 直接取，Real 取整，Text 兼容带空白及 NUMBER 读成的「12.0」；其余返回 fallback。 */
    qint64 toInteger(qint64 fallback = 0) const;
    /* 同 toInteger，读得出数时写 *out 并返回 true；NULL、二进制或不是数时 *out 不动、返回 false。 */
    bool readInteger(qint64 *out) const;
    /* 浮点列的值：Real/Integer 直接取，Text 按浮点解析；其余返回 fallback。 */
    double toReal(double fallback = 0.0) const;
    /* 同 toReal，读得出有限实数时写 *out 并返回 true；否则 *out 不动、返回 false。 */
    bool readReal(double *out) const;

    static DbValue nullValue();
    static DbValue textValue(const QString &value);
    static DbValue bytesValue(const QByteArray &value);
    static DbValue integerValue(qint64 value);
    static DbValue realValue(double value);
};

/* 绑定参数，按占位符 ? 的位置顺序给出。 */
struct ARP_DB_EXPORT DbParam {
    enum Kind { Null, Text, Bytes, Integer, Real };

    Kind kind;
    QByteArray data;
    qint64 integer;
    double real;

    DbParam();
    static DbParam nullParam();
    static DbParam text(const QString &value);
    static DbParam bytes(const QByteArray &value);
    static DbParam integerParam(qint64 value);
    static DbParam realParam(double value);
};

/* 一行结果使用连续内存的 QVector，避免 Qt 5 QList 为 sizeof(DbValue) > sizeof(void*) 逐格堆分配。 */
typedef QVector<DbValue> DbRow;

/* 数据库连接，类名 arp::db::Database。 */
namespace db {

/*
 * 逐行接收参数化查询的结果（Database::queryEach）。一行的值只在 onRow 期间有效。
 * onRow 返回 false 时查询提前结束，queryEach 仍返回 true：要报错的接收方自己记下原因。
 */
class DbRowSink {
public:
    virtual ~DbRowSink() {}
    virtual bool onRow(const DbRow &row) = 0;
};

struct DatabaseConfig {
    QString driver;
    QString library;
    QString host;
    int port = 0;
    QString database;
    QString user;
    QString passwordEnv;
};

class ARP_DB_EXPORT Database {
public:
    /* 相对源码根目录的配置样例：qt/src/operate/db/database.ini.example。 */
    static const char kExampleIniPath[];

    Database();
    ~Database();

    static bool loadConfig(const QString &iniPath, DatabaseConfig *config, QString *errorMessage);

    bool loadFromIni(const QString &iniPath, QString *errorMessage);
    bool loadFromIni(const QString &iniPath, const QString &libraryDir, QString *errorMessage);
    /*
     * 按配置对象装载，不经文件（另一个线程按宿主连接的配置另开连接时用）。规则与 loadFromIni 相同：
     * driver、library 不能为空，port 在 0 到 65535，password_env 是合法的环境变量名；口令仍只在 open 时
     * 从 passwordEnv 命名的环境变量读。library 是相对路径且 libraryDir 不空时按 libraryDir 解析。
     * loadFromIni 解析完配置文件后调的就是它。
     */
    bool loadFromConfig(const DatabaseConfig &config, const QString &libraryDir, QString *errorMessage);

    bool open(QString *errorMessage);
    void close();
    bool isOpen() const;

    bool exec(const QString &sql, QString *errorMessage);
    /* 逐条执行一个脚本文件。每条语句以行末分号结束，空行和 -- 注释跳过。statementCount 可为空。 */
    bool execScript(const QString &path, int *statementCount, QString *errorMessage);
    bool query(const QString &sql, ArpDbRowCallback callback, void *userData, QString *errorMessage);

    /* 当前装载的 ABI 版本（未加载时为 0，已加载为 ARP_DB_API_VERSION = 4）。 */
    int apiVersion() const;
    bool execParams(const QString &sql, const QList<DbParam> &params, QString *errorMessage);
    bool queryRows(const QString &sql, const QList<DbParam> &params, QList<DbRow> *rows,
                   QString *errorMessage);
    /* 与 queryRows 相同，但逐行复用缓冲交给 sink，不把整个结果装进内存（大表的装载、备份和导出用）。 */
    bool queryEach(const QString &sql, const QList<DbParam> &params, DbRowSink *sink,
                   QString *errorMessage);

    /*
     * 事务与受影响行数。
     * 事务按连接，不支持嵌套。commitTransaction 失败时驱动已回滚，返回后不在事务里。
     * close() 时还有进行中的事务，驱动先回滚。
     * Oracle、达梦、MySQL 的 DDL 会隐式提交，事务里只放 INSERT、UPDATE、DELETE。
     * 用法见 arp/db/transaction.h 的 Transaction（析构时自动回滚）。
     */
    bool supportsTransactions() const;
    bool inTransaction() const;
    bool beginTransaction(QString *errorMessage);
    bool commitTransaction(QString *errorMessage);
    bool rollbackTransaction(QString *errorMessage);
    /*
     * 与上面的 execParams 相同，另给出受影响行数（affectedRows 可为空）。
     * 行数只对 INSERT、UPDATE、DELETE 有意义；UPDATE 按匹配条件的行数计，值没变的行也算；
     * 数据库给不出时是 -1。
     */
    bool execParams(const QString &sql, const QList<DbParam> &params, qint64 *affectedRows,
                    QString *errorMessage);

    QString driver() const;
    /* 这条连接所在库的写法差别（arp/db/sql_dialect.h），按 driver 定。 */
    SqlDialect dialect() const;
    QString libraryName() const;
    /* 实际装载的驱动库文件：按库目录、当前目录解析过的路径（带目录的相对路径转成绝对路径；
     * 只给库名、靠系统搜索的保持原样）。别处按同一配置另开连接时把它填进 DatabaseConfig::library。
     * 没装载时为空。 */
    QString libraryPath() const;
    QString host() const;
    int port() const;
    QString databaseName() const;
    QString user() const;
    QString passwordEnv() const;

private:
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;
    void releaseSession();
    bool transactionReady(QString *errorMessage) const;

    QLibrary *m_library;
    ArpDbApi *m_api;
    int m_apiVersion;
    bool m_inTransaction;
    ArpDbConnection *m_connection;
    QString m_driver;
    QString m_libraryName;
    QString m_libraryPath;
    QString m_host;
    int m_port;
    QString m_database;
    QString m_user;
    QString m_passwordEnv;
    bool m_loaded;
};

} // namespace db

} // namespace arp

#endif  // ARP_DB_DATABASE_H
