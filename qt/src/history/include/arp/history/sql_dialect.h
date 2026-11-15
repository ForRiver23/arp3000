#ifndef ARP_HISTORY_SQL_DIALECT_H
#define ARP_HISTORY_SQL_DIALECT_H

#include "arp/db/database.h"

#include <QDateTime>
#include <QString>

namespace arp {
namespace history {

/*
 * 各库写法不同的地方（适配层）。按 arp::db::Database::driver() 的名字分：oracle、dameng 一类，
 * mysql，其余（sqlite）。这些写法应当由数据配置分道放进 arp_db 公共处（docs/ui/history-query.md
 * 第 6 节第 1、2 条），在那之前历史查询自己带一份；hisstore 的 RelationalBackend 里有同样的日期写法。
 */
class SqlDialect {
public:
    explicit SqlDialect(const QString &driver = QString());

    /* 日期参数的占位符：oracle、dameng 写 TO_DATE(?, ...)，其余直接 ?。 */
    QString dateSlot() const;
    /* 取第 offset 条起的 count 条：sqlite、mysql 用 LIMIT … OFFSET，oracle、dameng 用 ROWNUM 套两层。 */
    QString paged(const QString &sql, int offset, int count) const;
    bool oracleLike() const;

    /* 日期参数按本机时间写成 yyyy-MM-dd HH:mm:ss。 */
    static DbParam dateParam(const QDateTime &time);
    /* 读回的日期列（ISO 或 yyyy-MM-dd HH:mm:ss）加上毫秒；空或认不出时返回无效时间。 */
    static QDateTime timeOf(const DbValue &value, qint64 msec = 0);
    static QString textOf(const DbValue &value);
    static qint64 longOf(const DbValue &value, qint64 fallback = 0);
    static double doubleOf(const DbValue &value, bool *ok = nullptr);

private:
    QString m_driver;
};

}  // namespace history
}  // namespace arp

#endif
