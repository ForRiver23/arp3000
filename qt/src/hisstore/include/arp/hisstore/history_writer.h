#ifndef ARP_HISSTORE_HISTORY_WRITER_H
#define ARP_HISSTORE_HISTORY_WRITER_H

#include "arp/hisstore/day_record.h"

#include <QList>
#include <QString>

namespace arp {

class ArpDb;

namespace hisstore {

/*
 * 把一天的统计写进 HTDAYSTORE_DATA，主键是 LINKID 加 YMD。
 * 已有这一天的行就更新，没有就插入。ID 与 LINKID 相同。
 * 通过 arp::ArpDb 的 exec 和 query 执行，C ABI 每次只跑一条语句，SQL 里只有数字和固定文本，
 * 没有用户输入，所以不需要转义。日期字面量和二进制字面量按驱动名生成：
 *   sqlite、mysql：'yyyy-MM-dd HH:mm:ss'，二进制用 X'十六进制'；
 *   oracle、dameng：TO_DATE(...)，二进制用 TO_BLOB(HEXTORAW(...))（未在本机验证）。
 * 读回曲线只支持 sqlite 和 mysql（HEX 函数），其他驱动返回错误，由调用方决定是否从空开始。
 */
class HistoryWriter {
public:
    explicit HistoryWriter(arp::ArpDb *db);

    bool writeDay(qint64 linkId, const DayRecord &day, QString *error);

    /* 读当天已有的曲线。found 为假表示没有这一行。 */
    bool readCurve(qint64 linkId, qint64 dayStartMs, QList<double> *values, bool *found,
                   QString *error);

    /* 断开后关闭并重新打开连接。 */
    bool reconnect(QString *error);

private:
    arp::ArpDb *m_db;
};

} // namespace hisstore
} // namespace arp

#endif
