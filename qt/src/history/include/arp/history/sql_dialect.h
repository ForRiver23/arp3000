#ifndef ARP_HISTORY_SQL_DIALECT_H
#define ARP_HISTORY_SQL_DIALECT_H

#include "arp/db/database.h"

#include <QDateTime>
#include <QString>

namespace arp {
namespace history {

/*
 * 历史查询用的取值小工具。各库写法不同的地方（日期参数、分页、读日期）只转调 arp_db 的公共方言
 * （arp/db/sql_dialect.h），本类不再自己分库；textOf、longOf、doubleOf 是与库无关的取值换算。
 */
class SqlDialect {
public:
    explicit SqlDialect(const QString &driver = QString());

    /* 日期参数的占位符：oracle、dameng 写 TO_DATE(?, ...)，其余直接 ?。 */
    QString dateSlot() const;
    /* 日期列的文本表达式：oracle、dameng 写 TO_CHAR(col, ...)，其余直接原列。 */
    QString dateText(const QString &column) const;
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
    db::SqlDialect m_dialect;
};

}  // namespace history
}  // namespace arp

#endif
