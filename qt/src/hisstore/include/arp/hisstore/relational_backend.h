#ifndef ARP_HISSTORE_RELATIONAL_BACKEND_H
#define ARP_HISSTORE_RELATIONAL_BACKEND_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/history_backend.h"

namespace arp {

namespace db { class Database; }

namespace hisstore {

/*
 * 关系库后端：经 arp::db::Database 写 HTDAYSTORE_DATA，主键 LINKID + YMD，不建表不加列。
 *  - 分钟级：一天一行，YMD 是本地零点，CURVEVALUE 是版本 1 的时段数组（缺数为 NaN），
 *    CLOCKVALUE 是 24 个整点值。
 *  - 秒级：一小时一行，YMD 是整点，CURVEVALUE 是版本 2 的变化点，CLOCKVALUE 为 NULL。
 *  - 统计列 MAXVALUE 等来自段的 stats。
 * 所有值都经参数绑定写入。日期占位符按库的写法（arp/db/sql_dialect.h：Oracle、达梦是 TO_DATE(?, ...)）。
 * 表名列名加双引号（MAXVALUE 在 MySQL 里是保留字）；MySQL 的驱动把会话设成 ANSI_QUOTES，双引号是标识符。
 * writeSegments 把一批放进一个事务（arp::db::Transaction，四种库都支持，失败整批回滚）：
 * 每条自动提交的语句都要落盘或往返一次，一批只提交一次后写库快得多。旧驱动（ABI 版本 2）
 * 没有事务接口，逐段自动提交。
 * 写一段先按主键 UPDATE，受影响 0 行再 INSERT；驱动给不出受影响行数时先 SELECT COUNT。
 * 清理只删 HTDAYSTORE 中 STOREMODE 对应的 LINKID 的行，删掉的行数取 DELETE 的受影响行数。
 * streamSegments 一条语句读多个登记（LINKID IN (...)，按 LINKID、YMD 排序），经 queryEach 逐行解码，
 * 内存里只有当前一段。
 * 本类不加锁：在哪个线程用，就要给它在那个线程打开的 Database（arp_db 的连接只能在打开它的线程用）。
 */
class ARP_HISSTORE_QUERY_EXPORT RelationalBackend : public HistoryBackend {
public:
    explicit RelationalBackend(arp::db::Database *db);

    bool writeSegment(const Segment &segment, QString *error) override;
    bool writeSegments(const QList<Segment> &segments, QString *error) override;
    bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                      QList<Segment> *out, QString *error) override;
    bool streamSegments(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs,
                        SegmentSink *sink, QString *error) override;
    bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) override;
    bool reconnect(QString *error) override;
    QString backendName() const override;

private:
    arp::db::Database *m_db;
};

} // namespace hisstore
} // namespace arp

#endif
