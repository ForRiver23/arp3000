#include "arp/protocol/osi_tpkt.h"

#include "arp/protocol/ber_codec.h"

#include <utility>

namespace arp {
namespace protocol {

namespace {

const quint8 kTpktVersion = 0x03;
const int kTpktHeaderSize = 4;

// 标准 OID：MMS 应用上下文 1.0.9506.2.3、MMS 抽象语法 1.0.9506.2.1、
// ACSE 抽象语法 2.2.1.0.1、BER 传输语法 2.1.1。
QVector<quint32> makeOid(quint32 a, quint32 b, quint32 c, quint32 d, quint32 e = 0,
                         int count = 4)
{
    QVector<quint32> v;
    v.append(a);
    v.append(b);
    if (count >= 3) {
        v.append(c);
    }
    if (count >= 4) {
        v.append(d);
    }
    if (count >= 5) {
        v.append(e);
    }
    return v;
}

QByteArray encodeSessionParam(quint8 code, const QByteArray& val)
{
    QByteArray out;
    out.append(static_cast<char>(code));
    if (val.size() < 255) {
        out.append(static_cast<char>(val.size()));
    } else {
        out.append(static_cast<char>(0xFF));
        out.append(static_cast<char>((val.size() >> 8) & 0xFF));
        out.append(static_cast<char>(val.size() & 0xFF));
    }
    out.append(val);
    return out;
}

// 从 Session CN(0x0D) / AC(0x0E) SPDU 中找到参数码 0xC1（User Data）。
bool extractSessionUserData(const QByteArray& spdu, quint8 expectedSpduId, QByteArray* out)
{
    if (out == nullptr || spdu.size() < 4 || static_cast<quint8>(spdu.at(0)) != expectedSpduId) {
        return false;
    }
    int pos = 1;
    int spduLen = static_cast<quint8>(spdu.at(pos++));
    if (spduLen == 0xFF) {
        if (pos + 2 > spdu.size()) {
            return false;
        }
        spduLen = (static_cast<quint8>(spdu.at(pos)) << 8)
                  | static_cast<quint8>(spdu.at(pos + 1));
        pos += 2;
    }
    const int end = pos + spduLen;
    if (end > spdu.size()) {
        return false;
    }
    while (pos + 2 <= end) {
        const quint8 code = static_cast<quint8>(spdu.at(pos++));
        int len = static_cast<quint8>(spdu.at(pos++));
        if (len == 0xFF) {
            if (pos + 2 > end) {
                return false;
            }
            len = (static_cast<quint8>(spdu.at(pos)) << 8)
                  | static_cast<quint8>(spdu.at(pos + 1));
            pos += 2;
        }
        if (pos + len > end) {
            return false;
        }
        if (code == 0xC1 || code == 0xC2) {
            *out = spdu.mid(pos, len);
            return true;
        }
        pos += len;
    }
    return false;
}

// 在 Presentation CP/CPA 的 User-data (0x61) 中找到单条 PDV-list 的 single-ASN1-type (0xA0) 载荷。
bool extractPdvSingleAsn1(const BerNode& userDataNode, QByteArray* outPayload)
{
    if (outPayload == nullptr || !userDataNode.isApplication(1)) {
        return false;
    }
    for (int i = 0; i < userDataNode.children.size(); ++i) {
        const BerNode& pdv = userDataNode.children.at(i);
        if (pdv.isUniversal(16)) {
            const BerNode* single = pdv.findContext(0);
            if (single != nullptr && !single->rawValue.isEmpty()) {
                *outPayload = single->rawValue;
                return true;
            }
        }
    }
    return false;
}

// 从 ACSE user-information (0xBE) -> EXTERNAL (0x28) -> encoding (0xA0) 取出内嵌的 MMS Initiate PDU。
bool extractAcseUserInfoMms(const BerNode& acseNode, QByteArray* outMms)
{
    const BerNode* userInfo = acseNode.findContext(30);
    if (userInfo == nullptr) {
        return false;
    }
    for (int i = 0; i < userInfo->children.size(); ++i) {
        const BerNode& ext = userInfo->children.at(i);
        if (ext.isUniversal(8)) {
            const BerNode* enc = ext.findContext(0);
            if (enc != nullptr && !enc->rawValue.isEmpty()) {
                *outMms = enc->rawValue;
                return true;
            }
        }
    }
    return false;
}

QByteArray buildAcseUserInfo(const QByteArray& mmsPdu)
{
    QByteArray extContent;
    extContent.append(BerWriter::encodeTlv(BerUniversal, false, 6,
                                           BerWriter::encodeOidBytes(makeOid(2, 1, 1, 0, 0, 3))));
    extContent.append(BerWriter::encodeInteger(3));
    extContent.append(BerWriter::encodeContextConstructed(0, mmsPdu));
    const QByteArray external = BerWriter::encodeTlv(BerUniversal, true, 8, extContent);
    return BerWriter::encodeContextConstructed(30, external);
}

QByteArray buildPdvUserData(int presCtxId, const QByteArray& singleAsn1)
{
    QByteArray pdvContent;
    pdvContent.append(BerWriter::encodeInteger(presCtxId));
    pdvContent.append(BerWriter::encodeContextConstructed(0, singleAsn1));
    return BerWriter::encodeTlv(BerApplication, true, 1, BerWriter::encodeSequence(pdvContent));
}

}  // namespace

OsiAddressParams::OsiAddressParams()
    : localTsel(QByteArray::fromHex("0001"))
    , remoteTsel(QByteArray::fromHex("0001"))
    , localSsel(QByteArray::fromHex("0001"))
    , remoteSsel(QByteArray::fromHex("0001"))
    , localPsel(QByteArray::fromHex("00000001"))
    , remotePsel(QByteArray::fromHex("00000001"))
    , calledApTitle(makeOid(1, 1, 999, 1, 0, 4))
    , calledAeQualifier(12)
    , callingApTitle(makeOid(1, 1, 999, 1, 0, 4))
    , callingAeQualifier(12)
{
}

QByteArray encodeTpkt(const QByteArray& cotpPayload)
{
    const int totalLen = kTpktHeaderSize + cotpPayload.size();
    QByteArray out;
    out.reserve(totalLen);
    out.append(static_cast<char>(kTpktVersion));
    out.append('\x00');
    out.append(static_cast<char>((totalLen >> 8) & 0xFF));
    out.append(static_cast<char>(totalLen & 0xFF));
    out.append(cotpPayload);
    return out;
}

QVector<QByteArray> encodeSegmentedTpktCotpDt(const QByteArray& spduPayload, int maxTpduSize)
{
    // RFC 1006 单 TPKT 帧长度字段为 16 位无符号数（上限 65535），扣除 4 字节 TPKT 头与 3 字节 COTP DT 头。
    const int clampedTpdu = qBound(128, maxTpduSize > 0 ? maxTpduSize : 1024, 65528);
    const int maxChunk = clampedTpdu - 3;
    QVector<QByteArray> frames;
    if (spduPayload.isEmpty()) {
        frames.append(encodeTpkt(encodeCotpDt(spduPayload, true)));
        return frames;
    }
    int offset = 0;
    while (offset < spduPayload.size()) {
        const int chunkLen = qMin(maxChunk, spduPayload.size() - offset);
        const bool eot = (offset + chunkLen) >= spduPayload.size();
        frames.append(encodeTpkt(encodeCotpDt(spduPayload.mid(offset, chunkLen), eot)));
        offset += chunkLen;
    }
    return frames;
}

OsiTpktFramer::OsiTpktFramer()
{
}

void OsiTpktFramer::reset()
{
    m_buffer.clear();
    m_frames.clear();
}

bool OsiTpktFramer::feed(const QByteArray& bytes)
{
    if (bytes.isEmpty()) {
        return true;
    }
    int inOffset = 0;
    while (inOffset < bytes.size()) {
        const int room = kMaxBufferBytes - m_buffer.size();
        if (room <= 0) {
            m_buffer.clear();
            return false;
        }
        const int chunk = qMin(room, bytes.size() - inOffset);
        m_buffer.append(bytes.constData() + inOffset, chunk);
        inOffset += chunk;

        const int total = m_buffer.size();
        int offset = 0;
        while (total - offset >= kTpktHeaderSize) {
            if (static_cast<quint8>(m_buffer.at(offset)) != kTpktVersion) {
                m_buffer.clear();
                return false;
            }
            const int frameLen = (static_cast<quint8>(m_buffer.at(offset + 2)) << 8)
                                 | static_cast<quint8>(m_buffer.at(offset + 3));
            if (frameLen < kTpktHeaderSize + 2 || frameLen > 65535
                || frameLen > kMaxBufferBytes) {
                m_buffer.clear();
                return false;
            }
            if (total - offset < frameLen) {
                break;
            }
            if (m_frames.size() >= 4096u) {
                m_buffer.clear();
                return false;
            }
            m_frames.push_back(m_buffer.mid(offset, frameLen));
            offset += frameLen;
        }
        if (offset >= total) {
            m_buffer.clear();
        } else if (offset > 0) {
            m_buffer.remove(0, offset);
        }
    }
    return true;
}

bool OsiTpktFramer::takeFrame(QByteArray* outFrame)
{
    if (m_frames.empty() || outFrame == nullptr) {
        return false;
    }
    *outFrame = std::move(m_frames.front());
    m_frames.pop_front();
    return true;
}

bool OsiTpktFramer::hasFrames() const
{
    return !m_frames.empty();
}

QByteArray encodeCotpCr(const OsiAddressParams& params, quint16 srcRef)
{
    QByteArray body;
    body.append(static_cast<char>(CotpCr));
    body.append('\x00');
    body.append('\x00');
    body.append(static_cast<char>((srcRef >> 8) & 0xFF));
    body.append(static_cast<char>(srcRef & 0xFF));
    body.append('\x00');  // Class 0
    // TPDU-size: 0xC0 len=1 val=0x0A (1024 bytes)
    body.append(static_cast<char>(0xC0));
    body.append('\x01');
    body.append('\x0A');
    if (!params.localTsel.isEmpty()) {
        body.append(static_cast<char>(0xC1));
        body.append(static_cast<char>(params.localTsel.size()));
        body.append(params.localTsel);
    }
    if (!params.remoteTsel.isEmpty()) {
        body.append(static_cast<char>(0xC2));
        body.append(static_cast<char>(params.remoteTsel.size()));
        body.append(params.remoteTsel);
    }
    QByteArray pdu;
    pdu.append(static_cast<char>(body.size()));
    pdu.append(body);
    return pdu;
}

QByteArray encodeCotpCc(const OsiAddressParams& params, quint16 dstRef, quint16 srcRef)
{
    QByteArray body;
    body.append(static_cast<char>(CotpCc));
    body.append(static_cast<char>((dstRef >> 8) & 0xFF));
    body.append(static_cast<char>(dstRef & 0xFF));
    body.append(static_cast<char>((srcRef >> 8) & 0xFF));
    body.append(static_cast<char>(srcRef & 0xFF));
    body.append('\x00');  // Class 0
    body.append(static_cast<char>(0xC0));
    body.append('\x01');
    body.append('\x0A');
    if (!params.localTsel.isEmpty()) {
        body.append(static_cast<char>(0xC1));
        body.append(static_cast<char>(params.localTsel.size()));
        body.append(params.localTsel);
    }
    if (!params.remoteTsel.isEmpty()) {
        body.append(static_cast<char>(0xC2));
        body.append(static_cast<char>(params.remoteTsel.size()));
        body.append(params.remoteTsel);
    }
    QByteArray pdu;
    pdu.append(static_cast<char>(body.size()));
    pdu.append(body);
    return pdu;
}

QByteArray encodeCotpDt(const QByteArray& spduPayload, bool eot)
{
    QByteArray pdu;
    pdu.reserve(3 + spduPayload.size());
    pdu.append('\x02');
    pdu.append(static_cast<char>(CotpDt));
    pdu.append(static_cast<char>(eot ? 0x80 : 0x00));
    pdu.append(spduPayload);
    return pdu;
}

bool decodeCotp(const QByteArray& tpktPayload, CotpPdu* out)
{
    if (out == nullptr || tpktPayload.size() < 3) {
        return false;
    }
    *out = CotpPdu();
    const int li = static_cast<quint8>(tpktPayload.at(0));
    const int headerLen = li + 1;
    if (li < 2 || headerLen > tpktPayload.size()) {
        return false;
    }
    const quint8 code = static_cast<quint8>(tpktPayload.at(1)) & 0xF0;
    if (code == CotpCr || code == CotpCc) {
        if (headerLen < 7) {
            return false;
        }
        out->type = code == CotpCr ? CotpCr : CotpCc;
        out->dstRef = static_cast<quint16>((static_cast<quint8>(tpktPayload.at(2)) << 8)
                                           | static_cast<quint8>(tpktPayload.at(3)));
        out->srcRef = static_cast<quint16>((static_cast<quint8>(tpktPayload.at(4)) << 8)
                                           | static_cast<quint8>(tpktPayload.at(5)));
        // 解析可选参数 0xC0（TPDU-size，按 ISO 8073 为 2^val 字节，val=7..13 对应 128..8192）。
        int pos = 7;
        while (pos + 2 <= headerLen) {
            const quint8 pCode = static_cast<quint8>(tpktPayload.at(pos++));
            const int pLen = static_cast<quint8>(tpktPayload.at(pos++));
            if (pos + pLen > headerLen) {
                break;
            }
            if (pCode == 0xC0 && pLen == 1) {
                const int exp = static_cast<quint8>(tpktPayload.at(pos));
                if (exp >= 7 && exp <= 13) {
                    out->tpduSize = 1 << exp;
                }
            }
            pos += pLen;
        }
        return true;
    }
    if (code == CotpDr) {
        out->type = CotpDr;
        return true;
    }
    if (code == CotpDt) {
        out->type = CotpDt;
        out->eot = (static_cast<quint8>(tpktPayload.at(2)) & 0x80) != 0;
        out->payload = tpktPayload.mid(headerLen);
        return true;
    }
    return false;
}

QByteArray encodeOsiAssociateRequest(const OsiAddressParams& params,
                                     const QByteArray& mmsInitiateReq)
{
    // 1. ACSE AARQ (Application 0 -> 0x60)
    QByteArray aarqBody;
    aarqBody.append(BerWriter::encodeContextPrimitive(0, QByteArray::fromHex("0780")));
    aarqBody.append(BerWriter::encodeContextConstructed(
        1, BerWriter::encodeTlv(BerUniversal, false, 6,
                                BerWriter::encodeOidBytes(makeOid(1, 0, 9506, 2, 3, 5)))));
    if (!params.calledApTitle.isEmpty()) {
        aarqBody.append(BerWriter::encodeContextConstructed(
            2, BerWriter::encodeTlv(BerUniversal, false, 6,
                                    BerWriter::encodeOidBytes(params.calledApTitle))));
    }
    aarqBody.append(
        BerWriter::encodeContextConstructed(3, BerWriter::encodeInteger(params.calledAeQualifier)));
    if (!params.callingApTitle.isEmpty()) {
        aarqBody.append(BerWriter::encodeContextConstructed(
            6, BerWriter::encodeTlv(BerUniversal, false, 6,
                                    BerWriter::encodeOidBytes(params.callingApTitle))));
    }
    aarqBody.append(BerWriter::encodeContextConstructed(
        7, BerWriter::encodeInteger(params.callingAeQualifier)));
    aarqBody.append(buildAcseUserInfo(mmsInitiateReq));
    const QByteArray aarq = BerWriter::encodeTlv(BerApplication, true, 0, aarqBody);

    // 2. Presentation CP-type (0x31)
    const QByteArray berOid =
        BerWriter::encodeTlv(BerUniversal, false, 6,
                             BerWriter::encodeOidBytes(makeOid(2, 1, 1, 0, 0, 3)));
    QByteArray ctx1;
    ctx1.append(BerWriter::encodeInteger(1));
    ctx1.append(BerWriter::encodeTlv(BerUniversal, false, 6,
                                     BerWriter::encodeOidBytes(makeOid(2, 2, 1, 0, 1, 5))));
    ctx1.append(BerWriter::encodeSequence(berOid));
    QByteArray ctx3;
    ctx3.append(BerWriter::encodeInteger(3));
    ctx3.append(BerWriter::encodeTlv(BerUniversal, false, 6,
                                     BerWriter::encodeOidBytes(makeOid(1, 0, 9506, 2, 1, 5))));
    ctx3.append(BerWriter::encodeSequence(berOid));
    QByteArray ctxList;
    ctxList.append(BerWriter::encodeSequence(ctx1));
    ctxList.append(BerWriter::encodeSequence(ctx3));

    QByteArray normalParams;
    if (!params.localPsel.isEmpty()) {
        normalParams.append(BerWriter::encodeContextPrimitive(1, params.localPsel));
    }
    if (!params.remotePsel.isEmpty()) {
        normalParams.append(BerWriter::encodeContextPrimitive(2, params.remotePsel));
    }
    normalParams.append(BerWriter::encodeContextConstructed(4, ctxList));
    normalParams.append(buildPdvUserData(1, aarq));

    QByteArray cpBody;
    cpBody.append(BerWriter::encodeContextConstructed(
        0, BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(1))));
    cpBody.append(BerWriter::encodeContextConstructed(2, normalParams));
    const QByteArray cpPpdu = BerWriter::encodeTlv(BerUniversal, true, 17, cpBody);

    // 3. Session CN SPDU (0x0D)
    QByteArray spduBody;
    // Connect/Accept Item (0x05): Protocol Options (0x13:0x00) + Version Number (0x16:0x02)
    QByteArray connAccept;
    connAccept.append(encodeSessionParam(0x13, QByteArray(1, '\x00')));
    connAccept.append(encodeSessionParam(0x16, QByteArray(1, '\x02')));
    spduBody.append(encodeSessionParam(0x05, connAccept));
    // Session Requirement (0x14): Duplex (0x00 0x02)
    spduBody.append(encodeSessionParam(0x14, QByteArray::fromHex("0002")));
    if (!params.localSsel.isEmpty()) {
        spduBody.append(encodeSessionParam(0x33, params.localSsel));
    }
    if (!params.remoteSsel.isEmpty()) {
        spduBody.append(encodeSessionParam(0x34, params.remoteSsel));
    }
    spduBody.append(encodeSessionParam(0xC1, cpPpdu));
    return encodeSessionParam(0x0D, spduBody);
}

QByteArray encodeOsiAssociateResponse(const OsiAddressParams& params,
                                      const QByteArray& mmsInitiateResp, bool accepted)
{
    // 1. ACSE AARE (Application 1 -> 0x61)
    QByteArray aareBody;
    aareBody.append(BerWriter::encodeContextPrimitive(0, QByteArray::fromHex("0780")));
    aareBody.append(BerWriter::encodeContextConstructed(
        1, BerWriter::encodeTlv(BerUniversal, false, 6,
                                BerWriter::encodeOidBytes(makeOid(1, 0, 9506, 2, 3, 5)))));
    aareBody.append(BerWriter::encodeContextConstructed(
        2, BerWriter::encodeInteger(accepted ? 0 : 1)));
    aareBody.append(BerWriter::encodeContextConstructed(
        3, BerWriter::encodeContextConstructed(1, BerWriter::encodeInteger(0))));
    if (!mmsInitiateResp.isEmpty()) {
        aareBody.append(buildAcseUserInfo(mmsInitiateResp));
    }
    const QByteArray aare = BerWriter::encodeTlv(BerApplication, true, 1, aareBody);

    // 2. Presentation CPA-PPDU (0x31)
    const QByteArray berOid =
        BerWriter::encodeTlv(BerUniversal, false, 6,
                             BerWriter::encodeOidBytes(makeOid(2, 1, 1, 0, 0, 3)));
    QByteArray resItem;
    resItem.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(0)));
    resItem.append(BerWriter::encodeContextPrimitive(1, berOid));
    QByteArray resList;
    resList.append(BerWriter::encodeSequence(resItem));
    resList.append(BerWriter::encodeSequence(resItem));

    QByteArray normalParams;
    if (!params.remotePsel.isEmpty()) {
        normalParams.append(BerWriter::encodeContextPrimitive(3, params.remotePsel));
    }
    normalParams.append(BerWriter::encodeContextConstructed(5, resList));
    normalParams.append(buildPdvUserData(1, aare));

    QByteArray cpaBody;
    cpaBody.append(BerWriter::encodeContextConstructed(
        0, BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(1))));
    cpaBody.append(BerWriter::encodeContextConstructed(2, normalParams));
    const QByteArray cpaPpdu = BerWriter::encodeTlv(BerUniversal, true, 17, cpaBody);

    // 3. Session AC SPDU (0x0E)
    QByteArray spduBody;
    QByteArray connAccept;
    connAccept.append(encodeSessionParam(0x13, QByteArray(1, '\x00')));
    connAccept.append(encodeSessionParam(0x16, QByteArray(1, '\x02')));
    spduBody.append(encodeSessionParam(0x05, connAccept));
    spduBody.append(encodeSessionParam(0x14, QByteArray::fromHex("0002")));
    spduBody.append(encodeSessionParam(0xC1, cpaPpdu));
    return encodeSessionParam(0x0E, spduBody);
}

bool decodeOsiAssociateRequest(const QByteArray& spdu, QByteArray* mmsInitiateReq)
{
    if (mmsInitiateReq == nullptr) {
        return false;
    }
    QByteArray cpBytes;
    if (!extractSessionUserData(spdu, 0x0D, &cpBytes)) {
        return false;
    }
    BerNode cpNode;
    if (!BerReader::decode(cpBytes, &cpNode)) {
        return false;
    }
    const BerNode* normal = cpNode.findContext(2);
    if (normal == nullptr) {
        return false;
    }
    const BerNode* userData = normal->findChild(BerApplication, 1);
    QByteArray aarqBytes;
    if (userData == nullptr || !extractPdvSingleAsn1(*userData, &aarqBytes)) {
        return false;
    }
    BerNode aarq;
    if (!BerReader::decode(aarqBytes, &aarq) || !aarq.isApplication(0)) {
        return false;
    }
    return extractAcseUserInfoMms(aarq, mmsInitiateReq);
}

bool decodeOsiAssociateResponse(const QByteArray& spdu, bool* accepted,
                                QByteArray* mmsInitiateResp)
{
    if (accepted == nullptr || mmsInitiateResp == nullptr) {
        return false;
    }
    QByteArray cpaBytes;
    if (!extractSessionUserData(spdu, 0x0E, &cpaBytes)) {
        return false;
    }
    BerNode cpaNode;
    if (!BerReader::decode(cpaBytes, &cpaNode)) {
        return false;
    }
    const BerNode* normal = cpaNode.findContext(2);
    if (normal == nullptr) {
        return false;
    }
    const BerNode* userData = normal->findChild(BerApplication, 1);
    QByteArray aareBytes;
    if (userData == nullptr || !extractPdvSingleAsn1(*userData, &aareBytes)) {
        return false;
    }
    BerNode aare;
    if (!BerReader::decode(aareBytes, &aare) || !aare.isApplication(1)) {
        return false;
    }
    qint64 resVal = 1;
    const BerNode* resNode = aare.findContext(2);
    if (resNode != nullptr && !resNode->children.isEmpty()) {
        resNode->children.at(0).asInt64(&resVal);
    } else if (resNode != nullptr) {
        resNode->asInt64(&resVal);
    }
    *accepted = (resVal == 0);
    if (!extractAcseUserInfoMms(aare, mmsInitiateResp)) {
        if (*accepted) {
            return false;
        }
        // ACSE AARE 拒绝关联（result != 0）时 user-information (0xBE) 为可选字段，允许不携带内嵌 MMS PDU。
        mmsInitiateResp->clear();
    }
    return true;
}

QByteArray encodeOsiData(const QByteArray& mmsPdu)
{
    QByteArray out;
    out.append('\x01');
    out.append('\x00');
    out.append('\x01');
    out.append('\x00');
    out.append(buildPdvUserData(3, mmsPdu));
    return out;
}

bool decodeOsiData(const QByteArray& spdu, QByteArray* mmsPdu)
{
    if (mmsPdu == nullptr || spdu.size() < 4) {
        return false;
    }
    int offset = 0;
    if (spdu.size() >= 4 && static_cast<quint8>(spdu.at(0)) == 0x01
        && static_cast<quint8>(spdu.at(1)) == 0x00 && static_cast<quint8>(spdu.at(2)) == 0x01
        && static_cast<quint8>(spdu.at(3)) == 0x00) {
        offset = 4;
    } else if (static_cast<quint8>(spdu.at(0)) == 0x01
               && static_cast<quint8>(spdu.at(1)) == 0x00) {
        offset = 2;
    } else {
        return false;
    }
    BerNode userData;
    if (!BerReader::decode(spdu.mid(offset), &userData)) {
        return false;
    }
    return extractPdvSingleAsn1(userData, mmsPdu);
}

}  // namespace protocol
}  // namespace arp
