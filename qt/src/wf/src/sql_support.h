#ifndef ARP_WF_SQL_SUPPORT_H
#define ARP_WF_SQL_SUPPORT_H

#include "arp/db/database.h"
#include "arp/db/transaction.h"

#include <QDateTime>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {
namespace sql {

// 日期列：Oracle、达梦写入用 TO_DATE、读出用 TO_CHAR；其他驱动直接收发 yyyy-MM-dd HH:mm:ss 文本
// （与 arp_operate_modify、standby 的做法一致）。
QString dateSlot(const db::Database &db);
QString dateColumn(const db::Database &db, const char *column);

// 当前时刻，去掉毫秒：库里的 DATE 只到秒，写进去再读回来才对得上。
QDateTime nowToSecond();

// 参数：无效时间、空串写 NULL（空串按 Oracle 的习惯就是 NULL）。
DbParam dateParam(const QDateTime &when);
DbParam textParam(const QString &text);
DbParam integerParam(qint64 value);

// 读出：NULL 读成 0、空串、无效时间。NUMBER 有的驱动读成「12.0」。
qint64 integerOf(const DbValue &cell);
QString textOf(const DbValue &cell);
QDateTime dateOf(const DbValue &cell);

// 按顺序取一行的各列。
class Cells {
public:
    explicit Cells(const DbRow &row) : m_row(row), m_at(0) {}

    qint64 integer() { return integerOf(next()); }
    QString text() { return textOf(next()); }
    QDateTime date() { return dateOf(next()); }

private:
    const DbValue &next();

    const DbRow &m_row;
    int m_at;
};

// 表里某一整数列的最大值；表空时为 0。
bool maxOf(db::Database *db, const QString &table, const QString &column, qint64 *out,
           QString *error);

// 库支持事务时把多条语句放进一个事务；不支持（旧驱动）时逐条提交。
class Batch {
public:
    explicit Batch(db::Database *db);

    Batch(const Batch &) = delete;
    Batch &operator=(const Batch &) = delete;

    bool begin(QString *error);
    bool commit(QString *error);

private:
    db::Database *m_db;
    db::Transaction m_transaction;
    bool m_used;
};

}  // namespace sql
}  // namespace wf
}  // namespace arp

#endif
