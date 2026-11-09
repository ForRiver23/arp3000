#ifndef ARP_DB_H
#define ARP_DB_H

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

/* 统一数据库入口。只按配置加载一个驱动库，不链接具体数据库。 */
class ArpDb {
public:
    /* 相对源码根目录的配置样例：qt/src/operate/db/database.ini.example。 */
    static const char kExampleIniPath[];

    ArpDb();
    ~ArpDb();

    static bool loadConfig(const QString &iniPath, ArpDbConfig *config, QString *errorMessage);

    /* 打开前进程中需要已有 QCoreApplication。失败时不改试其他库。 */
    bool open(const ArpDbConfig &config, QString *errorMessage);
    void close();
    bool isOpen() const;

    bool exec(const QString &sql, QString *errorMessage);
    bool query(const QString &sql, ArpDbRowCallback callback, void *userData, QString *errorMessage);

private:
    ArpDb(const ArpDb &) = delete;
    ArpDb &operator=(const ArpDb &) = delete;
    void unloadQuietly();

    QLibrary m_library;
    ArpDbApi *m_api;
    bool m_open;
};

} // namespace arp

#endif
