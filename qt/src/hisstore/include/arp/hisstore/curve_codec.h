#ifndef ARP_HISSTORE_CURVE_CODEC_H
#define ARP_HISSTORE_CURVE_CODEC_H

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
class CurveCodec {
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
};

} // namespace hisstore
} // namespace arp

#endif
