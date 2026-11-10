#ifndef ARP_DB_H
#define ARP_DB_H

/*
 * arp_db 的 C++11 包装，只依赖 Qt 5 Core。
 * 从 ini 读取 driver、library、host、port、database、user、password_env，
 * 用 QLibrary 加载 library 指定的模块并调用 arp_db_create(1)。
 * 找不到库、缺少符号或版本不符时直接返回错误，不改试其他库。
 * driver 只作为配置记录，不参与选择库，也不传给 open。
 * 再次 loadFromIni 只有在新库加载成功后才替换当前会话。
 * 口令在 open 时从 password_env 命名的环境变量读取，不写入口令值。
 * password_env 不写或为空时口令是空串，供不用口令的库（SQLite）使用；写了名字而变量未设置则报错。
 * 调用 open 之前需要已经创建 QCoreApplication。
 * 本类不是线程安全的。
 */

#include "arp_db_api.h"

#include <QLibrary>
#include <QString>

namespace arp {

/* 连接配置。没有口令字段，口令只在 open 时从 passwordEnv 读出。 */
struct ArpDbConfig {
    QString driver;
    QString library;
    QString host;
    int port = 0;
    QString database;
    QString user;
    QString passwordEnv;
};

class ArpDb {
public:
    /* 相对源码根目录的配置样例：qt/src/operate/db/database.ini.example。 */
    static const char kExampleIniPath[];

    ArpDb();
    ~ArpDb();

    static bool loadConfig(const QString &iniPath, ArpDbConfig *config, QString *errorMessage);

    bool loadFromIni(const QString &iniPath, QString *errorMessage);
    bool loadFromIni(const QString &iniPath, const QString &libraryDir, QString *errorMessage);

    bool open(QString *errorMessage);
    void close();
    bool isOpen() const;

    bool exec(const QString &sql, QString *errorMessage);
    /* 逐条执行一个脚本文件。每条语句以行末分号结束，空行和 -- 注释跳过。statementCount 可为空。 */
    bool execScript(const QString &path, int *statementCount, QString *errorMessage);
    bool query(const QString &sql, ArpDbRowCallback callback, void *userData, QString *errorMessage);

    QString driver() const;
    QString libraryName() const;
    QString host() const;
    int port() const;
    QString databaseName() const;
    QString user() const;
    QString passwordEnv() const;

private:
    ArpDb(const ArpDb &) = delete;
    ArpDb &operator=(const ArpDb &) = delete;
    void releaseSession();

    QLibrary *m_library;
    ArpDbApi *m_api;
    ArpDbConnection *m_connection;
    QString m_driver;
    QString m_libraryName;
    QString m_host;
    int m_port;
    QString m_database;
    QString m_user;
    QString m_passwordEnv;
    bool m_loaded;
};

} // namespace arp

#endif
