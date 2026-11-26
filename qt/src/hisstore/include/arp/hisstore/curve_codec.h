#ifndef ARP_HISSTORE_CURVE_CODEC_H
#define ARP_HISSTORE_CURVE_CODEC_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/history_point.h"

#include <QByteArray>
#include <QList>

namespace arp {
namespace hisstore {

/*
 * 曲线与整点值的二进制编码，用于 HTDAYSTORE_DATA.CURVEVALUE 和 CLOCKVALUE。
 * 版本 1，QDataStream，版本 Qt_5_0，大端，依次为：
 *   qint32 魔数 0x43525631（"CRV1"）
 *   qint32 版本，当前为 1
 *   qint32 点数 N，0 <= N <= 10000
 *   N 个 double。缺数用 NaN，不是 0。
 * 解码时魔数、版本、点数和长度任一不符就整体失败，不做部分解码。
 * 报表和画面以后读这种格式时，用本类，不要另写解码。
 */
class ARP_HISSTORE_QUERY_EXPORT CurveCodec {
public:
    enum {
        kMagic = 0x43525631,
        kVersion = 1,
        kMaxPoints = 10000
    };

    static QByteArray encode(const QList<double> &values);
    static bool decode(const QByteArray &blob, QList<double> *values);

    static double missingValue();
    static bool isMissing(double value);

    /*
     * 版本 2：秒级变化点。魔数与版本 1 相同，版本号为 2，之后是：
     *   qint32 点数 N
     *   N 组 { qint32 相对段起点的毫秒偏移, double 值, qint32 品质 }
     * 偏移必须在 [0, 2^31) 内。编码时超出范围返回空。
     */
    enum { kVersionChanges = 2 };
    static QByteArray encodeChanges(const QList<HistoryPoint> &points, qint64 baseMs);
    static bool decodeChanges(const QByteArray &blob, qint64 baseMs, QList<HistoryPoint> *points);
};

} // namespace hisstore
} // namespace arp

#endif
