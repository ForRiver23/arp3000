#ifndef ARP_HISSTORE_QUERY_WORKER_H
#define ARP_HISSTORE_QUERY_WORKER_H

#include "arp/hisstore/export.h"

#include <QObject>
#include <QString>
#include <QtGlobal>

#include <atomic>
#include <functional>

namespace arp {

namespace db {
class Database;
}

namespace hisstore {

class HistoryBackend;

/*
 * 工作线程里一个查询能用的东西：历史后端，同一条连接上的配置库（用给定后端时为空指针），
 * 以及这个查询是否已被新的查询取代（长查询在分桶的 BucketSink 里看它，提前停下）。
 */
class ARP_HISSTORE_QUERY_EXPORT QueryContext {
public:
    QueryContext(HistoryBackend *backend, arp::db::Database *database, quint64 ticket,
                 const std::atomic<quint64> *latest);

    HistoryBackend *backend() const;
    arp::db::Database *database() const;
    bool cancelled() const;

private:
    HistoryBackend *m_backend;
    arp::db::Database *m_database;
    quint64 m_ticket;
    const std::atomic<quint64> *m_latest;
};

/*
 * 历史查询的工作线程：界面线程交查询（submit），工作线程跑，跑完发 finished（接收方在界面线程时
 * 经事件循环送到），界面不卡。
 *  - 连接：useDatabase 记下界面线程那条连接的配置（驱动库、主机、端口、库名、用户、口令环境变量名；
 *    不记口令），工作线程自己开一条连接，在工作线程里打开、用、关——arp_db 的连接只能在打开它的
 *    线程里用；驱动的连接名带驱动状态的地址和进程内的原子序号，各线程各开一条也不重名。
 *    第一次跑查询时开；查询失败后下一次重开；换了配置也重开。界面线程那条连接不受影响。
 *  - useBackend：直接用给定的后端（内存后端、自检），这时没有配置库；调用方保证查询期间不另外动它。
 *  - 只留最新的：交新查询时还没开始的旧查询作废（不跑，也不发 finished）；正在跑的旧查询跑完
 *    发 finished，调用方按 ticket 认出是旧的、丢掉；它的 QueryContext::cancelled() 变真，
 *    分桶查询会提前停下。
 *  - wait：等某个查询跑完或作废（界面以外的调用方、自检用；界面线程里等就又卡了）。返回时这个查询的
 *    finished 已经发出（接收方在别的线程时已排进它的事件队列）。
 * 析构时作废全部查询，等正在跑的那个停下，关掉工作线程的连接。
 * 连接配置经一个只在工作线程里存在片刻的临时配置文件交给 arp_db（Database 只能从配置文件装载），
 * 文件里没有口令，装载后即删。
 */
class ARP_HISSTORE_QUERY_EXPORT QueryWorker : public QObject {
    Q_OBJECT

public:
    typedef std::function<bool(const QueryContext &context, QString *error)> Job;

    explicit QueryWorker(QObject *parent = nullptr);
    ~QueryWorker() override;

    /* source 为空表示没有接入数据库，之后的查询都报这个。 */
    void useDatabase(const arp::db::Database *source);
    void useBackend(HistoryBackend *backend);
    bool hasSource() const;

    quint64 submit(const Job &job);
    /* timeoutMs 为负时一直等。返回假表示超时。 */
    bool wait(quint64 ticket, int timeoutMs = -1);
    /* 有查询在跑或在等。 */
    bool isBusy() const;
    /*
     * 最近跑完的那个查询的结果：ticket 正是它时给出 ok、error 并返回真。wait 之后同步取结果用
     * （finished 要回到事件循环才送到）。
     */
    bool lastResult(quint64 ticket, bool *ok, QString *error) const;

signals:
    void finished(quint64 ticket, bool ok, const QString &error);

private:
    QueryWorker(const QueryWorker &) = delete;
    QueryWorker &operator=(const QueryWorker &) = delete;

    class Thread;
    Thread *m_thread;
};

} // namespace hisstore
} // namespace arp

#endif
