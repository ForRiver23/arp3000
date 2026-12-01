#ifndef ARP_PROTOCOL_OSI_TPKT_H
#define ARP_PROTOCOL_OSI_TPKT_H

#include "arp/protocol/export.h"

#include "arp/protocol/cxx11.h"

#include <QtCore/QByteArray>
#include <QtCore/QVector>
#include <QtGlobal>

#include <deque>

namespace arp {
namespace protocol {

// RFC 1006 TPKT + ISO 8073 COTP + Lean-T OSI Session/Presentation/ACSE 编解码。

enum CotpType {
    CotpUnknown = 0,
    CotpCr = 0xE0,
    CotpCc = 0xD0,
    CotpDr = 0x80,
    CotpDt = 0xF0
};

struct ARP_PROTOCOL_EXPORT OsiAddressParams {
    QByteArray localTsel;
    QByteArray remoteTsel;
    QByteArray localSsel;
    QByteArray remoteSsel;
    QByteArray localPsel;
    QByteArray remotePsel;
    QVector<quint32> calledApTitle;
    quint32 calledAeQualifier;
    QVector<quint32> callingApTitle;
    quint32 callingAeQualifier;

    OsiAddressParams();
};

struct CotpPdu {
    CotpType type;
    quint16 dstRef;
    quint16 srcRef;
    bool eot;
    int tpduSize;
    QByteArray payload;

    CotpPdu()
        : type(CotpUnknown)
        , dstRef(0)
        , srcRef(0)
        , eot(true)
        , tpduSize(1024)
    {
    }
};

// 将一条 COTP PDU 封装为 RFC 1006 TPKT 帧（0x03 0x00 lenHi lenLo + payload）。
ARP_PROTOCOL_EXPORT QByteArray encodeTpkt(const QByteArray& cotpPayload);
// 将可能超过单 TPDU / 64KB 上限的 SPDU 按 ISO 8073 COTP DT 分段并逐片封装为 TPKT 帧（末片 EOT=1）。
ARP_PROTOCOL_EXPORT QVector<QByteArray> encodeSegmentedTpktCotpDt(const QByteArray& spduPayload,
                                                                  int maxTpduSize = 1024);

// 从 TCP 字节流中按 RFC 1006 切分完整的 TPKT 帧（含 4 字节头）。
class ARP_PROTOCOL_EXPORT OsiTpktFramer {
public:
    static const int kMaxBufferBytes = 262144;

    OsiTpktFramer();
    void reset();
    // 喂入新字节；遇到非法 TPKT 头或超长帧返回 false 并清空缓冲。
    bool feed(const QByteArray& bytes);
    bool takeFrame(QByteArray* outFrame);
    bool hasFrames() const;

private:
    QByteArray m_buffer;
    std::deque<QByteArray> m_frames;
};

ARP_PROTOCOL_EXPORT QByteArray encodeCotpCr(const OsiAddressParams& params, quint16 srcRef = 0x0001);
ARP_PROTOCOL_EXPORT QByteArray encodeCotpCc(const OsiAddressParams& params, quint16 dstRef, quint16 srcRef = 0x0002);
ARP_PROTOCOL_EXPORT QByteArray encodeCotpDt(const QByteArray& spduPayload, bool eot = true);
ARP_PROTOCOL_EXPORT bool decodeCotp(const QByteArray& tpktPayload, CotpPdu* out);

// Lean-T OSI 关联（Session CN/AC + Presentation CP/CPA + ACSE AARQ/AARE + MMS Initiate）。
ARP_PROTOCOL_EXPORT QByteArray encodeOsiAssociateRequest(const OsiAddressParams& params,
                                     const QByteArray& mmsInitiateReq);
ARP_PROTOCOL_EXPORT QByteArray encodeOsiAssociateResponse(const OsiAddressParams& params,
                                      const QByteArray& mmsInitiateResp, bool accepted = true);
ARP_PROTOCOL_EXPORT bool decodeOsiAssociateRequest(const QByteArray& spdu, QByteArray* mmsInitiateReq);
ARP_PROTOCOL_EXPORT bool decodeOsiAssociateResponse(const QByteArray& spdu, bool* accepted,
                                QByteArray* mmsInitiateResp);

// Lean-T OSI 数据传送（Session GT/DT 01 00 01 00 + Presentation 0x61 + MMS PDU）。
ARP_PROTOCOL_EXPORT QByteArray encodeOsiData(const QByteArray& mmsPdu);
ARP_PROTOCOL_EXPORT bool decodeOsiData(const QByteArray& spdu, QByteArray* mmsPdu);

}  // namespace protocol
}  // namespace arp

#endif
