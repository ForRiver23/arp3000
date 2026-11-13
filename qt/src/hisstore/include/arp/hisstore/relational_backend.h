#ifndef ARP_HISSTORE_RELATIONAL_BACKEND_H
#define ARP_HISSTORE_RELATIONAL_BACKEND_H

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
 * 所有值都经参数绑定写入。日期占位符在 oracle、dameng 下是 TO_DATE(?, ...)。
 * writeSegments 在 sqlite 驱动上把一批放进一个事务（BEGIN、COMMIT，失败 ROLLBACK）：
 * SQLite 每条自动提交的语句都要落盘一次，一批只提交一次后写库快两个数量级。
 * 其他驱动逐段写、每条自动提交，与以前相同：arp_db 的 ABI 还没有事务接口，
 * oracle 的 Qt 驱动也不认 BEGIN 语句，等 arp_db 提供事务接口后再接上。
 * 清理只删 HTDAYSTORE 中 STOREMODE 对应的 LINKID 的行。
 */
class RelationalBackend : public HistoryBackend {
public:
    explicit RelationalBackend(arp::db::Database *db);

    bool writeSegment(const Segment &segment, QString *error) override;
    bool writeSegments(const QList<Segment> &segments, QString *error) override;
    bool readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                      QList<Segment> *out, QString *error) override;
    bool purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) override;
    bool reconnect(QString *error) override;
    QString backendName() const override;

private:
    arp::db::Database *m_db;
};

} // namespace hisstore
} // namespace arp

#endif
