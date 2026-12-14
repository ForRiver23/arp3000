#include "arp/protocol/iec104_asdu.h"

#include "arp/protocol/cp56time.h"
#include "byte_util.h"

#include <cstring>

namespace arp {
namespace protocol {

namespace {

static_assert(sizeof(float) == 4, "IEC 60870-5-104 short float is 32 bits");

const int kHeaderSize = 6;
const int kAddressSize = 3;
const int kCp56Size = 7;

quint32 readU32le(const quint8* data)
{
    return static_cast<quint32>(data[0]) | (static_cast<quint32>(data[1]) << 8)
           | (static_cast<quint32>(data[2]) << 16) | (static_cast<quint32>(data[3]) << 24);
}

float readFloat(const quint8* data)
{
    const quint32 bits = readU32le(data);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void appendFloat(QByteArray* out, float value)
{
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    appendU32le(out, bits);
}

// VTI：低 7 位是 -64..63 的补码，第 8 位是瞬变位。
qint16 stepValue(quint8 vti)
{
    const int raw = vti & 0x7F;
    return static_cast<qint16>(raw >= 0x40 ? raw - 0x80 : raw);
}

void readTime(const quint8* data, Qt::TimeSpec timeSpec, Iec104Object* object)
{
    bool invalid = false;
    const SessionError error = decodeCp56(data, timeSpec, &object->absoluteTime, &invalid);
    object->hasTime = error == SessionOk;
    object->timeInvalid = invalid || error != SessionOk;
    if (!object->hasTime) {
        object->absoluteTime = QDateTime();
    }
}

void setInfo(Iec104Object* object, quint8 value)
{
    object->infoByte = value;
    object->hasInfoByte = true;
}

void setInteger(Iec104Object* object, const quint8* data)
{
    object->integerValue = static_cast<qint16>(readU16le(data));
    object->hasInteger = true;
}

void setCounter(Iec104Object* object, const quint8* data)
{
    object->counterValue = static_cast<qint32>(readU32le(data));
    object->hasCounter = true;
}

void setReal(Iec104Object* object, const quint8* data)
{
    object->realValue = readFloat(data);
    object->hasReal = true;
}

// 按类型解一个信息元素（不含地址）。长度已经由调用方按 iec104ElementSize 核过。
void decodeElement(int typeId, const quint8* e, Qt::TimeSpec timeSpec, Iec104Object* object)
{
    switch (typeId) {
        case M_SP_NA_1:
        case M_DP_NA_1:
        case C_SC_NA_1:
        case C_DC_NA_1:
        case C_RC_NA_1:
        case M_EI_NA_1:
        case C_IC_NA_1:
        case C_CI_NA_1:
        case C_RP_NA_1:
            setInfo(object, e[0]);
            break;
        case M_SP_TB_1:
        case M_DP_TB_1:
        case C_SC_TA_1:
        case C_DC_TA_1:
        case C_RC_TA_1:
            setInfo(object, e[0]);
            readTime(e + 1, timeSpec, object);
            break;
        case M_ST_NA_1:
        case M_ST_TB_1:
            object->integerValue = stepValue(e[0]);
            object->hasInteger = true;
            object->transient = (e[0] & 0x80) != 0;
            setInfo(object, e[1]);
            if (typeId == M_ST_TB_1) {
                readTime(e + 2, timeSpec, object);
            }
            break;
        case M_BO_NA_1:
        case M_BO_TB_1:
            setCounter(object, e);
            setInfo(object, e[4]);
            if (typeId == M_BO_TB_1) {
                readTime(e + 5, timeSpec, object);
            }
            break;
        case C_BO_NA_1:
        case C_BO_TA_1:
            setCounter(object, e);
            if (typeId == C_BO_TA_1) {
                readTime(e + 4, timeSpec, object);
            }
            break;
        case M_ME_NA_1:
        case M_ME_NB_1:
        case M_ME_TD_1:
        case M_ME_TE_1:
        case C_SE_NA_1:
        case C_SE_NB_1:
        case C_SE_TA_1:
        case C_SE_TB_1:
            setInteger(object, e);
            setInfo(object, e[2]);
            if (iec104HasCp56(typeId)) {
                readTime(e + 3, timeSpec, object);
            }
            break;
        case M_ME_ND_1:
            setInteger(object, e);
            break;
        case M_ME_NC_1:
        case M_ME_TF_1:
        case C_SE_NC_1:
        case C_SE_TC_1:
            setReal(object, e);
            setInfo(object, e[4]);
            if (iec104HasCp56(typeId)) {
                readTime(e + 5, timeSpec, object);
            }
            break;
        case M_IT_NA_1:
        case M_IT_TB_1:
            setCounter(object, e);
            setInfo(object, e[4]);
            if (typeId == M_IT_TB_1) {
                readTime(e + 5, timeSpec, object);
            }
            break;
        case C_CS_NA_1:
            readTime(e, timeSpec, object);
            break;
        case C_TS_TA_1:
            object->integerValue = static_cast<qint16>(readU16le(e));
            object->hasInteger = true;
            readTime(e + 2, timeSpec, object);
            break;
        default:
            break;
    }
}

SessionError appendTime(const Iec104Object& object, Qt::TimeSpec timeSpec, QByteArray* out)
{
    quint8 cp56[kCp56Size];
    const SessionError error = encodeCp56(object.absoluteTime, timeSpec, cp56);
    if (error != SessionOk) {
        return error;
    }
    if (object.timeInvalid) {
        cp56[2] = static_cast<quint8>(cp56[2] | 0x80);
    }
    out->append(reinterpret_cast<const char*>(cp56), kCp56Size);
    return SessionOk;
}

}  // namespace

Iec104AsduHeader::Iec104AsduHeader()
    : typeId(0)
    , vsq(0)
    , count(0)
    , sequence(false)
    , cot(0)
    , negative(false)
    , test(false)
    , originator(0)
    , commonAddress(0)
{
}

Iec104Object::Iec104Object()
    : pointId(0)
    , infoByte(0)
    , hasInfoByte(false)
    , integerValue(0)
    , hasInteger(false)
    , realValue(0.0f)
    , hasReal(false)
    , counterValue(0)
    , hasCounter(false)
    , transient(false)
    , hasTime(false)
    , timeInvalid(false)
    , absoluteTime()
{
}

int iec104ElementSize(int typeId)
{
    switch (typeId) {
        case M_SP_NA_1:
        case M_DP_NA_1:
        case C_SC_NA_1:
        case C_DC_NA_1:
        case C_RC_NA_1:
        case M_EI_NA_1:
        case C_IC_NA_1:
        case C_CI_NA_1:
        case C_RP_NA_1:
            return 1;
        case C_RD_NA_1:
            return 0;
        case M_ST_NA_1:
        case M_ME_ND_1:
            return 2;
        case M_ME_NA_1:
        case M_ME_NB_1:
        case C_SE_NA_1:
        case C_SE_NB_1:
            return 3;
        case C_BO_NA_1:
            return 4;
        case M_BO_NA_1:
        case M_ME_NC_1:
        case M_IT_NA_1:
        case C_SE_NC_1:
            return 5;
        case C_CS_NA_1:
            return kCp56Size;
        case M_SP_TB_1:
        case M_DP_TB_1:
        case C_SC_TA_1:
        case C_DC_TA_1:
        case C_RC_TA_1:
            return 1 + kCp56Size;
        case M_ST_TB_1:
        case C_TS_TA_1:
            return 2 + kCp56Size;
        case M_ME_TD_1:
        case M_ME_TE_1:
        case C_SE_TA_1:
        case C_SE_TB_1:
            return 3 + kCp56Size;
        case C_BO_TA_1:
            return 4 + kCp56Size;
        case M_BO_TB_1:
        case M_ME_TF_1:
        case M_IT_TB_1:
        case C_SE_TC_1:
            return 5 + kCp56Size;
        default:
            return -1;
    }
}

bool iec104HasCp56(int typeId)
{
    return (typeId >= M_SP_TB_1 && typeId <= M_IT_TB_1)
           || (typeId >= C_SC_TA_1 && typeId <= C_BO_TA_1) || typeId == C_CS_NA_1
           || typeId == C_TS_TA_1;
}

bool iec104IsCommand(int typeId)
{
    return typeId >= C_SC_NA_1 && typeId <= C_BO_TA_1;
}

SessionError decodeIec104Asdu(const quint8* data, int size, Qt::TimeSpec timeSpec,
                              Iec104AsduHeader* header, QVector<Iec104Object>* objects)
{
    if (header == 0 || objects == 0) {
        return SessionRejected;
    }
    objects->clear();
    *header = Iec104AsduHeader();
    if (data == 0 || size < kHeaderSize) {
        return SessionBadLength;
    }
    header->typeId = data[0];
    header->vsq = data[1];
    header->count = data[1] & 0x7F;
    header->sequence = (data[1] & 0x80) != 0;
    header->cot = static_cast<quint8>(data[2] & 0x3F);
    header->negative = (data[2] & kIec104CotNegative) != 0;
    header->test = (data[2] & kIec104CotTest) != 0;
    header->originator = data[3];
    header->commonAddress = readU16le(data + 4);
    const int element = iec104ElementSize(header->typeId);
    if (element < 0) {
        return SessionUnexpected;
    }
    if (header->count < 1) {
        return SessionBadLength;
    }
    if (header->sequence && header->count > 1
        && (iec104HasCp56(header->typeId) || iec104IsCommand(header->typeId))) {
        return SessionBadFrame;
    }
    // SQ=1：一个地址加 N 个信息元素；SQ=0：N 个（地址+信息元素）。
    // 长度必须正好相等，多一字节少一字节都不用。
    const int expected = header->sequence ? kHeaderSize + kAddressSize + header->count * element
                                          : kHeaderSize + header->count * (kAddressSize + element);
    if (size != expected) {
        return SessionBadLength;
    }
    objects->resize(header->count);
    const quint8* cursor = data + kHeaderSize;
    quint32 address = 0;
    for (int i = 0; i < header->count; ++i) {
        Iec104Object& object = (*objects)[i];
        if (!header->sequence || i == 0) {
            address = readU24le(cursor);
            cursor += kAddressSize;
        } else {
            address = (address + 1) & 0xFFFFFFu;
        }
        object.pointId = address;
        decodeElement(header->typeId, cursor, timeSpec, &object);
        cursor += element;
    }
    return SessionOk;
}

SessionError appendIec104Element(int typeId, const Iec104Object& object, Qt::TimeSpec timeSpec,
                                 QByteArray* out)
{
    if (out == 0 || iec104ElementSize(typeId) < 0) {
        return SessionRejected;
    }
    switch (typeId) {
        case M_SP_NA_1:
        case M_DP_NA_1:
        case C_SC_NA_1:
        case C_DC_NA_1:
        case C_RC_NA_1:
        case M_EI_NA_1:
        case C_IC_NA_1:
        case C_CI_NA_1:
        case C_RP_NA_1:
            appendByte(out, object.infoByte);
            return SessionOk;
        case C_RD_NA_1:
            return SessionOk;
        case M_ST_NA_1:
        case M_ST_TB_1:
            appendByte(out, static_cast<quint8>((object.integerValue & 0x7F)
                                                | (object.transient ? 0x80 : 0x00)));
            appendByte(out, object.infoByte);
            break;
        case M_BO_NA_1:
        case M_BO_TB_1:
        case M_IT_NA_1:
        case M_IT_TB_1:
            appendU32le(out, static_cast<quint32>(object.counterValue));
            appendByte(out, object.infoByte);
            break;
        case C_BO_NA_1:
        case C_BO_TA_1:
            appendU32le(out, static_cast<quint32>(object.counterValue));
            break;
        case M_ME_NA_1:
        case M_ME_NB_1:
        case M_ME_TD_1:
        case M_ME_TE_1:
        case C_SE_NA_1:
        case C_SE_NB_1:
        case C_SE_TA_1:
        case C_SE_TB_1:
            appendU16le(out, static_cast<quint16>(object.integerValue));
            appendByte(out, object.infoByte);
            break;
        case M_ME_ND_1:
            appendU16le(out, static_cast<quint16>(object.integerValue));
            return SessionOk;
        case M_ME_NC_1:
        case M_ME_TF_1:
        case C_SE_NC_1:
        case C_SE_TC_1:
            appendFloat(out, object.realValue);
            appendByte(out, object.infoByte);
            break;
        case M_SP_TB_1:
        case M_DP_TB_1:
        case C_SC_TA_1:
        case C_DC_TA_1:
        case C_RC_TA_1:
            appendByte(out, object.infoByte);
            break;
        case C_TS_TA_1:
            appendU16le(out, static_cast<quint16>(object.integerValue));
            break;
        default:
            break;
    }
    if (iec104HasCp56(typeId)) {
        return appendTime(object, timeSpec, out);
    }
    return SessionOk;
}

Iec104AsduBuilder::Iec104AsduBuilder(int typeId, quint8 cot, quint16 commonAddress, bool sequence,
                                     Qt::TimeSpec timeSpec, quint8 originator)
    : m_typeId(typeId)
    , m_cot(cot)
    , m_originator(originator)
    , m_commonAddress(commonAddress)
    , m_sequence(sequence)
    , m_timeSpec(timeSpec)
    , m_count(0)
    , m_lastPoint(0)
    , m_body()
{
}

bool Iec104AsduBuilder::fits(const Iec104Object& object) const
{
    const int element = iec104ElementSize(m_typeId);
    if (element < 0 || m_count >= kIec104MaxObjects || object.pointId > 0xFFFFFFu) {
        return false;
    }
    // IEC 60870-5-101/104 规定带 CP56Time2a 时标的 ASDU 只能用 SQ=0，不得压缩地址。
    if (m_sequence && iec104HasCp56(m_typeId)) {
        return false;
    }
    if (m_sequence && m_count > 0 && object.pointId != ((m_lastPoint + 1) & 0xFFFFFFu)) {
        return false;
    }
    const int grow = (m_sequence && m_count > 0) ? element : kAddressSize + element;
    return kHeaderSize + m_body.size() + grow <= kIec104MaxAsdu;
}

bool Iec104AsduBuilder::append(const Iec104Object& object)
{
    if (!fits(object)) {
        return false;
    }
    QByteArray piece;
    if (!m_sequence || m_count == 0) {
        appendByte(&piece, static_cast<quint8>(object.pointId & 0xFF));
        appendByte(&piece, static_cast<quint8>((object.pointId >> 8) & 0xFF));
        appendByte(&piece, static_cast<quint8>((object.pointId >> 16) & 0xFF));
    }
    if (appendIec104Element(m_typeId, object, m_timeSpec, &piece) != SessionOk) {
        return false;
    }
    m_body.append(piece);
    m_lastPoint = object.pointId;
    ++m_count;
    return true;
}

int Iec104AsduBuilder::count() const
{
    return m_count;
}

QByteArray Iec104AsduBuilder::asdu() const
{
    QByteArray out;
    if (m_count == 0) {
        return out;
    }
    out.reserve(kHeaderSize + m_body.size());
    appendByte(&out, static_cast<quint8>(m_typeId));
    appendByte(&out, static_cast<quint8>((m_sequence ? 0x80 : 0x00) | (m_count & 0x7F)));
    appendByte(&out, m_cot);
    appendByte(&out, m_originator);
    appendU16le(&out, m_commonAddress);
    out.append(m_body);
    return out;
}

}  // namespace protocol
}  // namespace arp
