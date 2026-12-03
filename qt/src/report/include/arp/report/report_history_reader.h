#ifndef ARP_REPORT_REPORT_HISTORY_READER_H
#define ARP_REPORT_REPORT_HISTORY_READER_H

#include "arp/report/export.h"
#include "arp/hisstore/energy_delta.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/registration_list.h"
#include "arp/report/report_schema.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

#include <memory>

namespace arp {

namespace db {
class Database;
}

namespace hisstore {
class HistoryQuery;
class HistoryBackend;
}

namespace report {

class PrefetchBackend;

/*
 * 报表读历史的适配层。登记用 hisstore 共用的登记清单（RegistrationList），数据经 hisstore 按本进程的历史存放位置建的后端（关系库或 ClickHouse，history_store_config.h）
 * 读 HTDAYSTORE_DATA（CURVEVALUE 用 hisstore 的 CurveCodec 解码），查询用 HistoryQuery
 * 的阶梯保持语义，所以报表与画面、hisstore 的查询结果一致。本类只读，不写历史。
 */
class ARP_REPORT_EXPORT ReportHistoryReader {
public:
    explicit ReportHistoryReader(arp::db::Database *db);
    ~ReportHistoryReader();

    /* 全部遥测、遥脉登记，按厂站、间隔、设备、点名排序。第一次调用时从库里读，之后用缓存。 */
    bool registrations(QList<HTDAYSTORE> *out, QString *error);

    /*
     * 单元格对应的登记：linkId 不为 0 时按 HTDAYSTORE.ID 找；否则按 SIGID、SIGTYPE 找，
     * 同一个点有分钟级和秒级两条登记时用分钟级（长期保留，适合报表）。found 为假表示没有登记。
     */
    bool resolve(qint64 linkId, qint64 signalId, int sigType, HTDAYSTORE *out, bool *found, QString *error);

    /* 把 [fromMs, toMs) 要用的段一次读进来，之后的查询不再逐个时段读库。 */
    bool prefetch(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs, QString *error);
    /* 同上，多个登记（同一存储方式、同一范围）一次读。 */
    bool prefetch(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs, QString *error);

    /* timeMs 时刻的值（该时刻之前最后一个点）。没有点或品质不可用时 ok 为假。 */
    bool valueAt(qint64 linkId, int storeMode, qint64 timeMs, double *value, bool *ok, QString *error);

    /* 遥脉表底在 (fromMs, toMs] 上的增量和回零段（hisstore 的 energyDelta：回零或换表那段不计入，不猜量程）。 */
    bool energyDelta(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs, hisstore::EnergyDelta *out,
                     QString *error);

    /* [fromMs, toMs) 上的聚合：最大、最小、时间加权平均、可用时长。 */
    bool aggregate(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                   hisstore::HistoryAggregate *out, QString *error);

private:
    ReportHistoryReader(const ReportHistoryReader &) = delete;
    ReportHistoryReader &operator=(const ReportHistoryReader &) = delete;

    bool loadRegistrations(QString *error);

    arp::db::Database *m_db;
    std::unique_ptr<hisstore::HistoryBackend> m_backend;
    // 历史后端没建起来的原因（例如 ClickHouse 的口令环境变量没设），读历史时报给调用方。
    QString m_backendError;
    std::unique_ptr<PrefetchBackend> m_prefetch;
    std::unique_ptr<hisstore::HistoryQuery> m_query;
    bool m_loaded;
    hisstore::RegistrationList m_registrations;
};

} // namespace report
} // namespace arp

#endif
