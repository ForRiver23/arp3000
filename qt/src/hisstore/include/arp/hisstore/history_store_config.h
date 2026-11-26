#ifndef ARP_HISSTORE_HISTORY_STORE_CONFIG_H
#define ARP_HISSTORE_HISTORY_STORE_CONFIG_H

#include "arp/hisstore/export.h"

#include <QString>

#include <memory>

namespace arp {

namespace db {
class Database;
}

namespace hisstore {

class HistoryBackend;

/*
 * 历史数据（HTDAYSTORE_DATA）存在哪里。缺省是关系库：与配置库同一个库。
 * 也可以存在 ClickHouse（只存历史数据，配置表仍在配置库）。
 *
 * 配置文件是 conf/history.ini，与 conf/database.ini 放在同一目录（样例 qt/src/hisstore/history.ini.example）。
 * 没有这个文件就用关系库。格式与 database.ini 相同：每行「键=值」，不分段，# 或 ; 开头是注释，
 * 不认识的键、重复的键都报错，不能写口令（口令只从 password_env 指向的环境变量读）。
 *   backend      relational 或 clickhouse，缺省 relational
 *   url          ClickHouse 的 HTTP 接口，http://<主机>:<端口>，端口缺省 8123（只支持 http）
 *   database     ClickHouse 的库名，空时用该用户的缺省库
 *   user         ClickHouse 的用户，空时用服务端的缺省用户
 *   password_env 口令所在的环境变量名，现场用 ARP_DB_PASSWORD；空时不用口令
 *   timeout_ms   连接、等响应的超时，缺省 30000
 * 地址、库名、用户都由部署时填写，仓库里只有样例。
 */
struct ARP_HISSTORE_QUERY_EXPORT HistoryStoreConfig {
    enum class Kind { Relational, ClickHouse };

    Kind kind;
    QString url;
    QString database;
    QString user;
    QString passwordEnv;
    int timeoutMs;

    HistoryStoreConfig();
};

/* 读一个 history.ini。出错时写 error 并返回假，config 不变。 */
ARP_HISSTORE_QUERY_EXPORT bool loadHistoryStoreConfig(const QString &path, HistoryStoreConfig *config, QString *error);

/* 与 database.ini 同一目录的 history.ini 的路径。 */
ARP_HISSTORE_QUERY_EXPORT QString historyStoreConfigBeside(const QString &databaseIniPath);

/* 读与 database.ini 同一目录的 history.ini；没有这个文件时是关系库，返回真。 */
ARP_HISSTORE_QUERY_EXPORT bool loadHistoryStoreBeside(const QString &databaseIniPath, HistoryStoreConfig *config,
                            QString *error);

/*
 * 本进程的历史存放位置。程序启动时（读完 database.ini 之后）设一次；历史查询的工作线程、报表读历史
 * 都按它建后端，不用层层传。没设时是关系库。线程安全。
 */
ARP_HISSTORE_QUERY_EXPORT void setDefaultHistoryStore(const HistoryStoreConfig &config);
ARP_HISSTORE_QUERY_EXPORT HistoryStoreConfig defaultHistoryStore();

/*
 * 按配置建历史后端。configDb 是配置库的连接（关系库后端就用它存取；ClickHouse 后端用它读 HTDAYSTORE
 * 的登记，清理时要知道哪些登记是分钟级、哪些是秒级），只能在打开它的线程里用，后端也只在这个线程用。
 * ClickHouse 的口令在这里从环境变量取。出错时写 error 并返回空。
 */
ARP_HISSTORE_QUERY_EXPORT std::unique_ptr<HistoryBackend> createHistoryBackend(const HistoryStoreConfig &config,
                                                     arp::db::Database *configDb, QString *error);

} // namespace hisstore
} // namespace arp

#endif
