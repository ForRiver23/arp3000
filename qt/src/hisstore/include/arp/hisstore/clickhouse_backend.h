#ifndef ARP_HISSTORE_CLICKHOUSE_BACKEND_H
#define ARP_HISSTORE_CLICKHOUSE_BACKEND_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/history_backend.h"
#include "arp/hisstore/history_store_config.h"

#include <QList>
#include <QString>
#include <QtGlobal>

#include <functional>

namespace arp {
namespace hisstore {

struct ClickHouseEndpoint;

/*
 * ClickHouse 后端：经 HTTP 接口存取 HTDAYSTORE_DATA（建表脚本 db/ghlxagc-scada/clickhouse/01_schema.sql，
 * ReplacingMergeTree，排序键 LINKID、YMD）。表和列与关系库相同，一行的内容与关系库后端逐字节一样
 * （同一份换算，src/segment_row.h）：分钟级一天一行，秒级一小时一行。
 *  - 写：一批段一条 INSERT ... FORMAT RowBinary。写之前整批先换算，有一段不合法整批不发，一段也不留；
 *    发出的一批在 ClickHouse 里是一个数据块，要么全进要么全不进。同一段再写一次是覆盖：
 *    表按排序键去重，留最后写入的一行。
 *  - 读：SELECT ... FINAL（读的时候就按排序键去重），FORMAT RowBinary，边收边解，内存里只有当前一段；
 *    多个登记一条语句读（LINKID IN (...)，一条最多 kLinksPerQuery 个）。
 *  - 清理：ClickHouse 里没有登记表，哪些登记是秒级、哪些是分钟级由 links 从配置库的 HTDAYSTORE 取。
 *    先数一下要删的段，再 ALTER TABLE ... DELETE，等删完才返回（mutations_sync=1）。
 *  - 时刻都按 Unix 纪元秒收发（RowBinary 的 DateTime、SQL 里的 toDateTime(秒)），与服务端时区无关。
 * HTTP 是阻塞式的，不需要事件循环，任何线程都能用；一个对象同一时刻只在一个线程里用。
 */
class ARP_HISSTORE_QUERY_EXPORT ClickHouseBackend : public HistoryBackend {
public:
    /* 某种存储方式（分钟级、秒级）的全部登记号（HTDAYSTORE.ID）。 */
    typedef std::function<bool(int storeMode, QList<qint64> *linkIds, QString *error)> LinkSource;

    static const int kLinksPerQuery = 500;

    /* config 的 url 要是 http://<主机>[:<端口>]（createHistoryBackend 先核对）；password 已从环境变量取出。 */
    ClickHouseBackend(const HistoryStoreConfig &config, const QString &password,
                      const LinkSource &links);

    bool writeSegment(const Segment &segment, QString *error) override;
    bool writeSegments(const QList<Segment> &segments, QString *error) override;
    bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                      QList<Segment> *out, QString *error) override;
    bool streamSegments(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs,
                        SegmentSink *sink, QString *error) override;
    bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) override;
    /* HTTP 没有长连接要重连，这里只试一下服务端在不在（SELECT 1）。 */
    bool reconnect(QString *error) override;
    QString backendName() const override;

    /* 执行一条不返回行的语句（建表、建库、删库），部署和自检用。 */
    bool execute(const QString &sql, QString *error);

    /* url 能不能用：http、有主机。不能用时写 error。 */
    static bool checkUrl(const QString &url, QString *error);

private:
    ClickHouseEndpoint endpoint() const;

    QString m_host;
    quint16 m_port;
    QString m_database;
    QString m_user;
    QString m_password;
    int m_timeoutMs;
    LinkSource m_links;
};

} // namespace hisstore
} // namespace arp

#endif
