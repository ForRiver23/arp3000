/*
 * 各库写法不同的地方，全仓库只在这里写一份（2026-11-17 用户要求连库尽量走统一接口，便于以后扩展和维护）。
 *
 * 约定：各模块写标准 SQL——标识符（表名、列名）用双引号，字符串常量用单引号。四种库都按这个写法接受：
 * Oracle、达梦、SQLite 本来就是；MySQL 的驱动连上后把会话设成 ANSI_QUOTES（db_mysql 驱动里做），
 * 双引号是标识符。所以加引号不用分库，quote() 只是统一转义。
 * 真正要分库的只有下面这些：日期参数、读日期列、分页、一条 IN 列表能放几项。
 * 以后加一种库：在 kindOf 里认出它，在这几个函数里补它的写法，并在 db_dialect 自检里加它的核对。
 */

#ifndef ARP_DB_SQL_DIALECT_H
#define ARP_DB_SQL_DIALECT_H

#include "arp/db/export.h"

#include <QDate>
#include <QDateTime>
#include <QString>

namespace arp {

struct DbParam;
struct DbValue;

namespace db {

class ARP_DB_EXPORT SqlDialect {
public:
    enum class Kind { Sqlite, Oracle, Dameng, MySql, Unknown };

    /* driver 是 database.ini 的 driver（oracle、dameng、mysql、sqlite），大小写不敏感。 */
    explicit SqlDialect(const QString &driver = QString());

    Kind kind() const;
    /* Oracle 与达梦：日期要按格式串转换，分页用 ROWNUM。 */
    bool oracleLike() const;

    /* 标识符加双引号，名字里的双引号重写成两个。 */
    static QString quote(const QString &identifier);

    /*
     * 日期时间参数（DATE 列）的占位：Oracle、达梦写 TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')，不依赖会话的
     * NLS_DATE_FORMAT；MySQL、SQLite 直接收 yyyy-MM-dd HH:mm:ss 文本，写 ?。参数用 dateParam 生成。
     */
    QString dateSlot() const;
    /* 只到日的日期参数：Oracle、达梦写 TO_DATE(?, 'YYYY-MM-DD')，其余 ?。参数是 yyyy-MM-dd。 */
    QString daySlot() const;
    /*
     * 把日期列读成 yyyy-MM-dd HH:mm:ss 文本的表达式：Oracle、达梦写 TO_CHAR(列, 'YYYY-MM-DD HH24:MI:SS')；
     * 其余就是列本身（驱动给出的文本可能带 T，用 dateOf 解析）。column 是已经加好引号的列名或表达式。
     */
    QString dateText(const QString &column) const;
    /* 第 offset 条起的 count 条：Oracle、达梦用 ROWNUM 套两层，其余用 LIMIT … OFFSET。sql 要自带 ORDER BY。 */
    QString paged(const QString &sql, int offset, int count) const;
    /* 一条语句的 IN 列表最多放几项：Oracle 的上限是 1000，SQLite 旧版本的参数上限是 999，统一取 500。 */
    int inListLimit() const;

    /* 日期参数：本机时间写成 yyyy-MM-dd HH:mm:ss；无效时间是 NULL。 */
    static DbParam dateParam(const QDateTime &time);
    /* 只到日的日期参数 yyyy-MM-dd；无效日期是 NULL。 */
    static DbParam dayParam(const QDate &day);
    /*
     * 读回的日期值：yyyy-MM-dd HH:mm:ss、ISO（带 T，Qt 的 Oracle、MySQL 驱动这样给）、带毫秒或只到日都认，
     * 按本机时间解释；空或认不出时返回无效时间。
     */
    static QDateTime dateOf(const DbValue &value);
    static QDateTime dateOf(const QString &text);

private:
    Kind m_kind;
};

} // namespace db
} // namespace arp

#endif
