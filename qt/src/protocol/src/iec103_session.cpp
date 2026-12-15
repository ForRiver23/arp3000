#include "arp/protocol/iec103_session.h"

#include "byte_util.h"
#include "receive_buffer.h"

#include <cmath>
#include <cstring>

namespace arp {
namespace protocol {

namespace {

static_assert(sizeof(float) == 4, "IEC 60870-5-103 SCL short float is 32 bits");

const int kMaxIec103Frames = 4096;
const int kMaxIec103RxBytes = 8192;

// 被测值 MEA（IEC 60870-5-103 7.2.6.8）：16 位小端，第 1 位 OV、第 2 位 ER、第 3 位保留，
// 第 4..16 位是 13 位有符号码值。码值 = 字 >> 3（算术移位）。
const quint16 kMeaOverflow = 0x0001;
const quint16 kMeaError = 0x0002;
const int kMeaValueShift = 3;

float readFloatLe(const quint8* data)
{
    const quint32 bits = static_cast<quint32>(data[0]) | (static_cast<quint32>(data[1]) << 8)
                         | (static_cast<quint32>(data[2]) << 16)
                         | (static_cast<quint32>(data[3]) << 24);
    float value = 0.0f;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

void appendFloatLe(QByteArray* out, float value)
{
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    appendU32le(out, bits);
}

quint16 packMeasurandChecked(int value, bool errorBit, bool* overflow)
{
    bool ov = false;
    if (value > 4095) {
        value = 4095;
        ov = true;
    } else if (value < -4096) {
        value = -4096;
        ov = true;
    }
    quint16 measurand = static_cast<quint16>((value & 0x1FFF) << kMeaValueShift);
    if (errorBit) {
        measurand = static_cast<quint16>(measurand | kMeaError);
    }
    if (ov) {
        measurand = static_cast<quint16>(measurand | kMeaOverflow);
    }
    if (overflow != 0) {
        *overflow = ov;
    }
    return measurand;
}

int unpackMeasurand(quint16 raw, bool* overflow, bool* errorBit)
{
    if (overflow != 0) {
        *overflow = (raw & kMeaOverflow) != 0;
    }
    if (errorBit != 0) {
        *errorBit = (raw & kMeaError) != 0;
    }
    int value = (raw >> kMeaValueShift) & 0x1FFF;
    if ((value & 0x1000) != 0) {
        value -= 0x2000;
    }
    return value;
}

// 类型 3、9：FUN、INF 之后是 VSQ 个被测值，每个 2 字节。个数取 VSQ 低 7 位，长度必须正好相符。
SessionError unpackMeasurandList(const QByteArray& asdu, quint8 vsq, QVector<Iec103MeasurandValue>* out)
{
    const int count = vsq & 0x7F;
    if (count < 1 || asdu.size() != 6 + 2 * count) {
        return SessionBadLength;
    }
    out->clear();
    for (int i = 0; i < count; ++i) {
        const quint8 rawBytes[2] = {at8(asdu, 6 + 2 * i), at8(asdu, 7 + 2 * i)};
        Iec103MeasurandValue measurand;
        measurand.value = unpackMeasurand(readU16le(rawBytes), &measurand.overflow, &measurand.error);
        out->append(measurand);
    }
    return SessionOk;
}

double readDoubleLe(const quint8* data)
{
    quint64 bits = 0;
    for (int i = 0; i < 8; ++i) {
        bits |= (static_cast<quint64>(data[i]) << (8 * i));
    }
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

bool buildGenericDataAsdu(quint8 commonAddress, int inf, quint8 cot, quint8 rii,
                          const QVector<Iec103GenericItem>& items, bool countBit, bool contBit,
                          QByteArray* asduOut)
{
    if (asduOut == 0 || !fitsOctet(inf) || items.size() > 63) {
        return false;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103GenericData));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, commonAddress);
    appendByte(&asdu, static_cast<quint8>(kIec103FunGeneric));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, rii);
    quint8 ngd = static_cast<quint8>(items.size() & 0x3F);
    if (countBit) {
        ngd = static_cast<quint8>(ngd | 0x40);
    }
    if (contBit) {
        ngd = static_cast<quint8>(ngd | 0x80);
    }
    appendByte(&asdu, ngd);
    for (int i = 0; i < items.size(); ++i) {
        const Iec103GenericItem& it = items.at(i);
        if (it.number > 127) {
            return false;
        }
        const int expectedBytes = (it.dataType == Iec103GddNoData)
                                      ? 0
                                      : (static_cast<int>(it.dataSize) * static_cast<int>(it.number));
        if (it.rawData.size() != expectedBytes) {
            return false;
        }
        appendByte(&asdu, it.group);
        appendByte(&asdu, it.entry);
        appendByte(&asdu, it.kod);
        appendByte(&asdu, it.dataType);
        appendByte(&asdu, it.dataType == Iec103GddNoData ? 0 : it.dataSize);
        const quint8 numByte =
            static_cast<quint8>((it.number & 0x7F) | (it.moreFollows ? 0x80 : 0));
        appendByte(&asdu, numByte);
        if (expectedBytes > 0) {
            asdu.append(it.rawData);
        }
    }
    if (asdu.size() > 253) {
        return false;
    }
    *asduOut = asdu;
    return true;
}

void decodeGenericItemValue(Iec103GenericItem* item)
{
    if (item == 0 || item->dataType == Iec103GddNoData || item->number == 0
        || item->dataSize == 0 || item->rawData.size() < static_cast<int>(item->dataSize)) {
        return;
    }
    const quint8* p = reinterpret_cast<const quint8*>(item->rawData.constData());
    const int sz = static_cast<int>(item->dataSize);
    switch (item->dataType) {
    case Iec103GddAscii:
        item->hasText = true;
        item->textValue = QString::fromLatin1(item->rawData.constData(), item->rawData.size()).trimmed();
        break;
    case Iec103GddBitString:
        if (sz >= 1) {
            item->hasNumeric = true;
            quint64 v = 0;
            for (int i = 0; i < sz && i < 8; ++i) {
                v |= (static_cast<quint64>(p[i]) << (8 * i));
            }
            item->numericValue = static_cast<double>(v);
        }
        break;
    case Iec103GddUint:
    case Iec103GddReplyCode:
        if (sz >= 1 && sz <= 8) {
            quint64 v = 0;
            for (int i = 0; i < sz; ++i) {
                v |= (static_cast<quint64>(p[i]) << (8 * i));
            }
            item->hasNumeric = true;
            item->numericValue = static_cast<double>(v);
        }
        break;
    case Iec103GddInt:
        if (sz >= 1 && sz <= 8) {
            quint64 u = 0;
            for (int i = 0; i < sz; ++i) {
                u |= (static_cast<quint64>(p[i]) << (8 * i));
            }
            qint64 v = 0;
            if (sz < 8 && (p[sz - 1] & 0x80) != 0) {
                u |= (~0ULL << (8 * sz));
            }
            std::memcpy(&v, &u, sizeof(v));
            item->hasNumeric = true;
            item->numericValue = static_cast<double>(v);
        }
        break;
    case Iec103GddUFixed:
        if (sz == 2) {
            const quint16 raw = readU16le(p);
            item->hasNumeric = true;
            item->numericValue = static_cast<double>(raw) / 32768.0;
        }
        break;
    case Iec103GddFixed:
        if (sz == 2) {
            const qint16 raw = static_cast<qint16>(readU16le(p));
            item->hasNumeric = true;
            item->numericValue = static_cast<double>(raw) / 32768.0;
        }
        break;
    case Iec103GddFloat32:
        if (sz == 4) {
            const float f = readFloatLe(p);
            item->hasNumeric = std::isfinite(f);
            item->numericError = !item->hasNumeric;
            item->numericValue = item->hasNumeric ? static_cast<double>(f) : 0.0;
        }
        break;
    case Iec103GddFloat64:
        if (sz == 8) {
            const double d = readDoubleLe(p);
            item->hasNumeric = std::isfinite(d);
            item->numericError = !item->hasNumeric;
            item->numericValue = item->hasNumeric ? d : 0.0;
        }
        break;
    case Iec103GddDpi:
    case Iec103GddTeDpi:
        if (sz >= 1) {
            item->hasDigital = true;
            item->dpi = p[0] & 0x03;
        }
        break;
    case Iec103GddSpi:
        if (sz >= 1) {
            item->hasDigital = true;
            item->dpi = (p[0] & 0x01) != 0 ? 2 : 1;
        }
        break;
    case Iec103GddMea:
        if (sz == 2) {
            const int meaVal = unpackMeasurand(readU16le(p), &item->numericOverflow,
                                               &item->numericError);
            item->hasNumeric = true;
            item->numericValue = static_cast<double>(meaVal);
        }
        break;
    case Iec103GddDpiTime:
        if (sz == 6) {
            item->hasDigital = true;
            item->dpi = p[0] & 0x03;
            const quint8 cp32[4] = {p[1], p[2], p[3], p[4]};
            item->sin = p[5];
            if (decodeCp32(cp32, &item->millisecond, &item->minute, &item->hour,
                           &item->timeInvalid) == SessionOk) {
                item->hasCp32 = true;
            } else {
                item->timeInvalid = true;
            }
        }
        break;
    case Iec103GddDpiRetTime:
        if (sz == 10) {
            item->hasDigital = true;
            item->dpi = p[0] & 0x03;
            item->relativeTime = readU16le(p + 1);
            item->faultNumber = readU16le(p + 3);
            const quint8 cp32[4] = {p[5], p[6], p[7], p[8]};
            item->sin = p[9];
            if (decodeCp32(cp32, &item->millisecond, &item->minute, &item->hour,
                           &item->timeInvalid) == SessionOk) {
                item->hasCp32 = true;
            } else {
                item->timeInvalid = true;
            }
        }
        break;
    default:
        break;
    }
}

}  // namespace

Iec103GenericItem::Iec103GenericItem()
    : group(0)
    , entry(0)
    , kod(Iec103KodActualValue)
    , dataType(Iec103GddNoData)
    , dataSize(0)
    , number(0)
    , moreFollows(false)
    , rawData()
    , hasNumeric(false)
    , numericValue(0.0)
    , numericOverflow(false)
    , numericError(false)
    , hasDigital(false)
    , dpi(0)
    , hasText(false)
    , textValue()
    , hasCp32(false)
    , hour(0)
    , minute(0)
    , millisecond(0)
    , timeInvalid(false)
    , relativeTime(0)
    , faultNumber(0)
    , sin(0)
{
}

Iec103GenericItem Iec103GenericItem::makeFloat32(quint8 group, quint8 entry, float value,
                                                 quint8 kod)
{
    Iec103GenericItem item;
    item.group = group;
    item.entry = entry;
    item.kod = kod;
    item.dataType = Iec103GddFloat32;
    item.dataSize = 4;
    item.number = 1;
    appendFloatLe(&item.rawData, value);
    item.hasNumeric = std::isfinite(value);
    item.numericError = !item.hasNumeric;
    item.numericValue = item.hasNumeric ? static_cast<double>(value) : 0.0;
    return item;
}

Iec103GenericItem Iec103GenericItem::makeInt16(quint8 group, quint8 entry, qint16 value,
                                               quint8 kod)
{
    Iec103GenericItem item;
    item.group = group;
    item.entry = entry;
    item.kod = kod;
    item.dataType = Iec103GddInt;
    item.dataSize = 2;
    item.number = 1;
    appendU16le(&item.rawData, static_cast<quint16>(value));
    item.hasNumeric = true;
    item.numericValue = static_cast<double>(value);
    return item;
}

Iec103GenericItem Iec103GenericItem::makeUint(quint8 group, quint8 entry, quint32 value,
                                              quint8 byteWidth, quint8 kod)
{
    if (byteWidth < 1) {
        byteWidth = 1;
    } else if (byteWidth > 4) {
        byteWidth = 4;
    }
    Iec103GenericItem item;
    item.group = group;
    item.entry = entry;
    item.kod = kod;
    item.dataType = Iec103GddUint;
    item.dataSize = byteWidth;
    item.number = 1;
    for (quint8 i = 0; i < byteWidth; ++i) {
        appendByte(&item.rawData, static_cast<quint8>((value >> (8 * i)) & 0xFF));
    }
    item.hasNumeric = true;
    item.numericValue = static_cast<double>(value);
    return item;
}

Iec103GenericItem Iec103GenericItem::makeDpi(quint8 group, quint8 entry, quint8 dpiValue,
                                             quint8 kod)
{
    Iec103GenericItem item;
    item.group = group;
    item.entry = entry;
    item.kod = kod;
    item.dataType = Iec103GddDpi;
    item.dataSize = 1;
    item.number = 1;
    appendByte(&item.rawData, static_cast<quint8>(dpiValue & 0x03));
    item.hasDigital = true;
    item.dpi = dpiValue & 0x03;
    return item;
}

Iec103GenericItem Iec103GenericItem::makeAscii(quint8 group, quint8 entry, const QByteArray& text,
                                               quint8 kod)
{
    const QByteArray clamped = text.left(240);
    Iec103GenericItem item;
    item.group = group;
    item.entry = entry;
    item.kod = kod;
    item.dataType = clamped.isEmpty() ? static_cast<quint8>(Iec103GddNoData)
                                      : static_cast<quint8>(Iec103GddAscii);
    item.dataSize = static_cast<quint8>(clamped.size());
    item.number = clamped.isEmpty() ? 0 : 1;
    item.rawData = clamped;
    item.hasText = true;
    item.textValue = QString::fromLatin1(clamped.constData(), clamped.size()).trimmed();
    return item;
}

Iec103Frame::Iec103Frame()
    : error(SessionOk)
    , kind(Iec103FrameNone)
    , control(0)
    , linkAddress(0)
    , prm(false)
    , fcbOrAcd(false)
    , fcvOrDfc(false)
    , functionCode(0)
    , asdu()
    , typeId(0)
    , vsq(0)
    , cot(0)
    , commonAddress(0)
    , fun(0)
    , inf(0)
    , role(RoleNone)
    , dpi(-1)
    , scn(-1)
    , measurand(0)
    , shortCircuitLocation(0.0f)
    , measurandValid(false)
    , measurandOverflow(false)
    , measurandError(false)
    , relativeTime(0)
    , faultNumber(0)
    , sinOrRii(0)
    , hasCp32(false)
    , hasCp56(false)
    , hour(0)
    , minute(0)
    , millisecond(0)
    , timeInvalid(false)
    , absoluteTime()
    , ngdCount(0)
    , ngdCounter(false)
    , ngdMoreFollows(false)
    , genericItems()
    , genericQueries()
{
}

Iec103Session::Iec103Session(const ProtocolName& name)
    : Session(name)
    , m_linkAddress(0)
    , m_commonAddress(0)
    , m_linkAddressSet(false)
    , m_commonAddressSet(false)
    , m_fcb(false)
    , m_timeSpec(Qt::UTC)
    , m_frames()
    , m_frameHead(0)
    , m_rx()
{
}

void Iec103Session::setLinkAddress(quint8 address)
{
    m_linkAddress = address;
    m_linkAddressSet = true;
}

void Iec103Session::setCommonAddress(quint8 address)
{
    m_commonAddress = address;
    m_commonAddressSet = true;
}

quint8 Iec103Session::linkAddress() const
{
    return m_linkAddress;
}

quint8 Iec103Session::commonAddress() const
{
    return m_commonAddress;
}

void Iec103Session::setFcb(bool fcb)
{
    m_fcb = fcb;
}

bool Iec103Session::fcb() const
{
    return m_fcb;
}

void Iec103Session::setTimeSpec(Qt::TimeSpec timeSpec)
{
    m_timeSpec = timeSpec == Qt::LocalTime ? Qt::LocalTime : Qt::UTC;
}

Qt::TimeSpec Iec103Session::timeSpec() const
{
    return m_timeSpec;
}

SessionError Iec103Session::buildFixedFrame(quint8 linkAddress, quint8 control, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray frame;
    appendByte(&frame, 0x10);
    appendByte(&frame, control);
    appendByte(&frame, linkAddress);
    appendByte(&frame, static_cast<quint8>(control + linkAddress));
    appendByte(&frame, 0x16);
    *out = frame;
    return SessionOk;
}

SessionError Iec103Session::buildVariableFrame(quint8 linkAddress, quint8 control, const QByteArray& asdu, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (asdu.size() > 253) {
        return SessionBadLength;
    }
    const int length = 2 + asdu.size();
    QByteArray frame;
    appendByte(&frame, 0x68);
    appendByte(&frame, static_cast<quint8>(length));
    appendByte(&frame, static_cast<quint8>(length));
    appendByte(&frame, 0x68);
    appendByte(&frame, control);
    appendByte(&frame, linkAddress);
    frame.append(asdu);
    unsigned sum = static_cast<unsigned>(control) + linkAddress;
    for (int i = 0; i < asdu.size(); ++i) {
        sum += at8(asdu, i);
    }
    appendByte(&frame, static_cast<quint8>(sum & 0xFF));
    appendByte(&frame, 0x16);
    *out = frame;
    return SessionOk;
}

SessionError Iec103Session::requireLink() const
{
    if (!portIsOpen() || !m_linkAddressSet) {
        return SessionNotConfigured;
    }
    if (dualNet().enabled()) {
        return dualNet().hasUpSide() ? SessionOk : SessionNotConfigured;
    }
    if (serialReady() || netReady()) {
        return SessionOk;
    }
    return SessionNotConfigured;
}

SessionError Iec103Session::requireAsdu() const
{
    if (requireLink() != SessionOk || !m_commonAddressSet) {
        return SessionNotConfigured;
    }
    return SessionOk;
}

bool knownPrimaryFc(quint8 functionCode)
{
    switch (functionCode) {
    case Iec103FcReset:
    case Iec103FcResetUser:
    case Iec103FcUserData:
    case Iec103FcUserDataNoReply:
    case Iec103FcRequestLinkStatus:
    case Iec103FcClass1:
    case Iec103FcClass2:
        return true;
    default:
        return false;
    }
}

bool knownSecondaryFc(quint8 functionCode)
{
    switch (functionCode) {
    case Iec103SecAck:
    case Iec103SecNack:
    case Iec103SecUserData:
    case Iec103SecNoData:
    case Iec103SecLinkStatus:
        return true;
    default:
        return false;
    }
}

SessionError Iec103Session::sendPrimary(quint8 functionCode, bool fcv, const QByteArray& asdu, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!knownPrimaryFc(functionCode)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const SessionError ready = asdu.isEmpty() ? requireLink() : requireAsdu();
    if (ready != SessionOk) {
        setLastError(ready);
        return ready;
    }
    if (hasOutstanding()) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    // IEC 60870-5-103 6.2：广播地址 0xFF 必须采用功能码 4（发送/无回答，FCV=0、FCB=0）。
    if (m_linkAddress == 0xFF && functionCode == Iec103FcUserData) {
        functionCode = Iec103FcUserDataNoReply;
        fcv = false;
    } else if (m_linkAddress == 0xFF) {
        fcv = false;
    }
    quint8 control = static_cast<quint8>(0x40 | (functionCode & 0x0F));
    if (fcv) {
        control = static_cast<quint8>(control | 0x10);
        if (m_fcb) {
            control = static_cast<quint8>(control | 0x20);
        }
    }
    QByteArray frame;
    const SessionError error = asdu.isEmpty()
        ? buildFixedFrame(m_linkAddress, control, &frame)
        : buildVariableFrame(m_linkAddress, control, asdu, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    *out = frame;
    m_rx.clear();
    // IEC 60870-5-103 广播链路地址为 0xFF，且功能码 4（传送数据不要求回答）无应答，不挂重发。
    const bool expectReply = m_linkAddress != 0xFF && functionCode != Iec103FcUserDataNoReply;
    if (expectReply) {
        armRetransmit(frame, nowMs);
    }
    if (linkState() != LinkStateUp) {
        setLinkState(LinkStateOpening);
    }
    setLastError(SessionOk);
    return SessionOk;
}

SessionError Iec103Session::sendSecondary(quint8 control, const QByteArray& asdu, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    const SessionError ready = asdu.isEmpty() ? requireLink() : requireAsdu();
    if (ready != SessionOk) {
        setLastError(ready);
        return ready;
    }
    QByteArray frame;
    const SessionError error = asdu.isEmpty()
        ? buildFixedFrame(m_linkAddress, control, &frame)
        : buildVariableFrame(m_linkAddress, control, asdu, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    *out = frame;
    setLastError(SessionOk);
    return SessionOk;
}

SessionError Iec103Session::encodeRequestLinkStatus(qint64 nowMs, QByteArray* out)
{
    return sendPrimary(Iec103FcRequestLinkStatus, false, QByteArray(), nowMs, out);
}

SessionError Iec103Session::encodeResetLink(qint64 nowMs, QByteArray* out)
{
    // 复位命令自身 FCB 为 0；子站复位后期待下一个 FCV=1 的帧 FCB 为 1（IEC 60870-5-2 5.1.2）。
    // 第一个帧若仍为 0，子站按重复帧处理，只回上一次的应答，这一请求（常是总召唤）就丢了。
    const SessionError err = sendPrimary(Iec103FcReset, false, QByteArray(), nowMs, out);
    if (err == SessionOk) {
        m_fcb = true;
    }
    return err;
}

SessionError Iec103Session::encodeClassPoll(int dataClass, qint64 nowMs, QByteArray* out)
{
    if (dataClass != 1 && dataClass != 2) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const quint8 functionCode = dataClass == 1 ? static_cast<quint8>(Iec103FcClass1) : static_cast<quint8>(Iec103FcClass2);
    return sendPrimary(functionCode, true, QByteArray(), nowMs, out);
}

SessionError Iec103Session::encodeGeneralInterrogation(quint8 scn, qint64 nowMs, QByteArray* out)
{
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103GeneralInterrogation));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, 9);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, 255);
    appendByte(&asdu, 0);
    appendByte(&asdu, scn);
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeTimeSync(const QDateTime& time, qint64 nowMs, QByteArray* out)
{
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    quint8 cp56[7];
    const SessionError timeError = encodeCp56(time, m_timeSpec, cp56);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103TimeSync));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, 8);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, 255);
    appendByte(&asdu, 0);
    for (int i = 0; i < 7; ++i) {
        appendByte(&asdu, cp56[i]);
    }
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeGeneralCommand(int fun, int inf, quint8 dco, quint8 rii, qint64 nowMs, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103GeneralCommand));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, 20);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, dco);
    appendByte(&asdu, rii);
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeGenericRead(int inf, quint8 rii,
                                              const QVector<Iec103GenericQuery>& queries,
                                              qint64 nowMs, QByteArray* out)
{
    if (!fitsOctet(inf) || queries.size() > 63) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103GenericCommand));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, static_cast<quint8>(Iec103CotGenericRead));
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(kIec103FunGeneric));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, rii);
    appendByte(&asdu, static_cast<quint8>(queries.size() & 0x3F));
    for (int i = 0; i < queries.size(); ++i) {
        appendByte(&asdu, queries.at(i).group);
        appendByte(&asdu, queries.at(i).entry);
        appendByte(&asdu, queries.at(i).kod);
    }
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeGenericReadSingle(quint8 group, quint8 entry, quint8 kod,
                                                    quint8 rii, qint64 nowMs, QByteArray* out)
{
    QVector<Iec103GenericQuery> queries;
    queries.append(Iec103GenericQuery(group, entry, kod));
    const int inf = (entry == 0) ? static_cast<int>(Iec103InfReadGroupValues)
                                 : static_cast<int>(Iec103InfReadEntryValue);
    return encodeGenericRead(inf, rii, queries, nowMs, out);
}

SessionError Iec103Session::encodeGenericWrite(int inf, quint8 rii,
                                               const QVector<Iec103GenericItem>& items,
                                               qint64 nowMs, QByteArray* out, bool countBit,
                                               bool contBit)
{
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    if (!buildGenericDataAsdu(m_commonAddress, inf, static_cast<quint8>(Iec103CotGenericWrite),
                              rii, items, countBit, contBit, &asdu)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeGenericData(int inf, quint8 cot, quint8 rii,
                                              const QVector<Iec103GenericItem>& items,
                                              QByteArray* out, bool countBit, bool contBit)
{
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    if (!buildGenericDataAsdu(m_commonAddress, inf, cot, rii, items, countBit, contBit, &asdu)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeSecondaryFixed(quint8 functionCode, bool acd, bool dfc, QByteArray* out)
{
    if (!knownSecondaryFc(functionCode)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 control = static_cast<quint8>(functionCode & 0x0F);
    if (acd) {
        control = static_cast<quint8>(control | 0x20);
    }
    if (dfc) {
        control = static_cast<quint8>(control | 0x10);
    }
    return sendSecondary(control, QByteArray(), out);
}

SessionError Iec103Session::encodeDigitalStatus(int fun, int inf, quint8 dpi, const QDateTime& time, quint8 sin, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 cp32[4];
    const SessionError timeError = encodeCp32(time, m_timeSpec, cp32);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103TimeTagged));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, dpi);
    for (int i = 0; i < 4; ++i) {
        appendByte(&asdu, cp32[i]);
    }
    appendByte(&asdu, sin);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeProtectionEvent(int fun, int inf, quint8 dpi, quint16 relativeTime, quint16 faultNumber,
                                                   const QDateTime& time, quint8 sin, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 cp32[4];
    const SessionError timeError = encodeCp32(time, m_timeSpec, cp32);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103TimeTaggedRelative));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, dpi);
    appendU16le(&asdu, relativeTime);
    appendU16le(&asdu, faultNumber);
    for (int i = 0; i < 4; ++i) {
        appendByte(&asdu, cp32[i]);
    }
    appendByte(&asdu, sin);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeAnalog(int fun, int inf, int measurand, bool errorBit, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const quint16 mea = packMeasurandChecked(measurand, errorBit, 0);
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103Measurand));
    appendByte(&asdu, 0x01);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendU16le(&asdu, mea);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeMeasurandI(int fun, int inf, int measurand, bool errorBit, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const quint16 mea = packMeasurandChecked(measurand, errorBit, 0);
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103MeasurandI));
    appendByte(&asdu, 0x01);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendU16le(&asdu, mea);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeMeasurandRelative(int fun, int inf, int measurand, quint16 relativeTime, quint16 faultNumber,
                                                   const QDateTime& time, quint8 cot, QByteArray* out)
{
    return encodeMeasurandRelative(fun, inf, static_cast<float>(measurand), relativeTime,
                                   faultNumber, time, cot, out);
}

SessionError Iec103Session::encodeMeasurandRelative(int fun, int inf, float shortCircuitLocation,
                                                    quint16 relativeTime, quint16 faultNumber,
                                                    const QDateTime& time, quint8 cot,
                                                    QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf) || !std::isfinite(shortCircuitLocation)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 cp32[4];
    const SessionError timeError = encodeCp32(time, m_timeSpec, cp32);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    // IEC 60870-5-103 7.3.4 ASDU 4：4 字节 IEEE-754 短浮点 SCL + 2 字节 RET + 2 字节 FAN + 4 字节 CP32（共 18 字节）。
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103MeasurandRelative));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendFloatLe(&asdu, shortCircuitLocation);
    appendU16le(&asdu, relativeTime);
    appendU16le(&asdu, faultNumber);
    for (int i = 0; i < 4; ++i) {
        appendByte(&asdu, cp32[i]);
    }
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeInterrogationEnd(quint8 scn, quint8 cot, QByteArray* out)
{
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103InterrogationEnd));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, 255);
    appendByte(&asdu, 0);
    appendByte(&asdu, scn);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

void Iec103Session::fillControl(Iec103Frame* frame)
{
    frame->prm = (frame->control & 0x40) != 0;
    frame->fcbOrAcd = (frame->control & 0x20) != 0;
    frame->fcvOrDfc = (frame->control & 0x10) != 0;
    frame->functionCode = static_cast<quint8>(frame->control & 0x0F);
}

void Iec103Session::decodeAsdu(Iec103Frame* frame) const
{
    const QByteArray& asdu = frame->asdu;
    if (asdu.size() < 6) {
        frame->error = SessionBadLength;
        return;
    }
    frame->typeId = at8(asdu, 0);
    frame->vsq = at8(asdu, 1);
    frame->cot = at8(asdu, 2);
    frame->commonAddress = at8(asdu, 3);
    frame->fun = at8(asdu, 4);
    frame->inf = at8(asdu, 5);
    if (m_commonAddressSet && frame->commonAddress != m_commonAddress
        && frame->commonAddress != 0xFF) {
        frame->error = SessionUnexpected;
        return;
    }
    if (frame->typeId == Iec103TimeTagged) {
        if (asdu.size() != 12) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleDigital;
        frame->dpi = at8(asdu, 6) & 0x03;
        const quint8 cp32[4] = {at8(asdu, 7), at8(asdu, 8), at8(asdu, 9), at8(asdu, 10)};
        frame->sinOrRii = at8(asdu, 11);
        const SessionError timeError = decodeCp32(cp32, &frame->millisecond, &frame->minute, &frame->hour, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->timeInvalid = true;
            frame->hasCp32 = false;
        } else {
            frame->hasCp32 = true;
        }
    } else if (frame->typeId == Iec103TimeTaggedRelative) {
        if (asdu.size() != 16) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleProtection;
        frame->dpi = at8(asdu, 6) & 0x03;
        const quint8 ret[2] = {at8(asdu, 7), at8(asdu, 8)};
        const quint8 fan[2] = {at8(asdu, 9), at8(asdu, 10)};
        frame->relativeTime = readU16le(ret);
        frame->faultNumber = readU16le(fan);
        const quint8 cp32[4] = {at8(asdu, 11), at8(asdu, 12), at8(asdu, 13), at8(asdu, 14)};
        frame->sinOrRii = at8(asdu, 15);
        const SessionError timeError = decodeCp32(cp32, &frame->millisecond, &frame->minute, &frame->hour, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->timeInvalid = true;
            frame->hasCp32 = false;
        } else {
            frame->hasCp32 = true;
        }
    } else if (frame->typeId == Iec103MeasurandI || frame->typeId == Iec103Measurand) {
        const SessionError listError = unpackMeasurandList(asdu, frame->vsq, &frame->measurands);
        if (listError != SessionOk) {
            frame->error = listError;
            return;
        }
        frame->role = RoleAnalog;
        frame->measurand = frame->measurands.at(0).value;
        frame->measurandOverflow = frame->measurands.at(0).overflow;
        frame->measurandError = frame->measurands.at(0).error;
        frame->measurandValid = true;
    } else if (frame->typeId == Iec103MeasurandRelative) {
        if (asdu.size() != 18) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleAnalog;
        const quint8 sclBytes[4] = {at8(asdu, 6), at8(asdu, 7), at8(asdu, 8), at8(asdu, 9)};
        frame->shortCircuitLocation = readFloatLe(sclBytes);
        frame->measurandValid = std::isfinite(frame->shortCircuitLocation);
        frame->measurandError = !frame->measurandValid;
        frame->measurandOverflow = false;
        frame->measurand = frame->measurandValid ? static_cast<int>(qRound(frame->shortCircuitLocation)) : 0;
        const quint8 ret[2] = {at8(asdu, 10), at8(asdu, 11)};
        const quint8 fan[2] = {at8(asdu, 12), at8(asdu, 13)};
        frame->relativeTime = readU16le(ret);
        frame->faultNumber = readU16le(fan);
        const quint8 cp32[4] = {at8(asdu, 14), at8(asdu, 15), at8(asdu, 16), at8(asdu, 17)};
        const SessionError timeError = decodeCp32(cp32, &frame->millisecond, &frame->minute, &frame->hour, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->timeInvalid = true;
            frame->hasCp32 = false;
        } else {
            frame->hasCp32 = true;
        }
    } else if (frame->typeId == Iec103GeneralCommand) {
        if (asdu.size() != 8) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleCommand;
        frame->dpi = at8(asdu, 6);
        frame->sinOrRii = at8(asdu, 7);
    } else if (frame->typeId == Iec103TimeSync) {
        if (asdu.size() != 13) {
            frame->error = SessionBadLength;
            return;
        }
        quint8 cp56[7];
        for (int i = 0; i < 7; ++i) {
            cp56[i] = at8(asdu, 6 + i);
        }
        const SessionError timeError = decodeCp56(cp56, m_timeSpec, &frame->absoluteTime, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->error = timeError;
            return;
        }
        frame->hasCp56 = true;
        frame->hour = frame->absoluteTime.time().hour();
        frame->minute = frame->absoluteTime.time().minute();
        frame->millisecond = frame->absoluteTime.time().second() * 1000 + frame->absoluteTime.time().msec();
    } else if (frame->typeId == Iec103GeneralInterrogation || frame->typeId == Iec103InterrogationEnd) {
        if (asdu.size() != 7) {
            frame->error = SessionBadLength;
            return;
        }
        frame->scn = at8(asdu, 6);
    } else if (frame->typeId == Iec103GenericData) {
        if (asdu.size() < 8) {
            frame->error = SessionBadLength;
            return;
        }
        frame->sinOrRii = at8(asdu, 6);
        const quint8 ngd = at8(asdu, 7);
        frame->ngdCount = static_cast<quint8>(ngd & 0x3F);
        frame->ngdCounter = (ngd & 0x40) != 0;
        frame->ngdMoreFollows = (ngd & 0x80) != 0;
        int offset = 8;
        frame->genericItems.clear();
        frame->genericItems.reserve(frame->ngdCount);
        for (int i = 0; i < static_cast<int>(frame->ngdCount); ++i) {
            if (offset + 6 > asdu.size()) {
                frame->error = SessionBadLength;
                return;
            }
            Iec103GenericItem item;
            item.group = at8(asdu, offset);
            item.entry = at8(asdu, offset + 1);
            item.kod = at8(asdu, offset + 2);
            item.dataType = at8(asdu, offset + 3);
            item.dataSize = at8(asdu, offset + 4);
            const quint8 numByte = at8(asdu, offset + 5);
            item.number = static_cast<quint8>(numByte & 0x7F);
            item.moreFollows = (numByte & 0x80) != 0;
            offset += 6;
            const int gidBytes = (item.dataType == Iec103GddNoData)
                                     ? 0
                                     : (static_cast<int>(item.dataSize)
                                        * static_cast<int>(item.number));
            if (gidBytes < 0 || offset + gidBytes > asdu.size()) {
                frame->error = SessionBadLength;
                return;
            }
            if (gidBytes > 0) {
                item.rawData = asdu.mid(offset, gidBytes);
                offset += gidBytes;
            }
            decodeGenericItemValue(&item);
            frame->genericItems.append(item);
        }
        if (offset != asdu.size()) {
            frame->error = SessionBadLength;
            return;
        }
        if (!frame->genericItems.isEmpty()) {
            if (frame->genericItems.at(0).hasDigital) {
                frame->role = RoleDigital;
            } else if (frame->genericItems.at(0).hasNumeric) {
                frame->role = RoleAnalog;
            }
        }
    } else if (frame->typeId == Iec103GenericCommand) {
        if (asdu.size() < 8) {
            frame->error = SessionBadLength;
            return;
        }
        frame->sinOrRii = at8(asdu, 6);
        const quint8 nog = static_cast<quint8>(at8(asdu, 7) & 0x3F);
        frame->ngdCount = nog;
        if (asdu.size() != 8 + 3 * static_cast<int>(nog)) {
            frame->error = SessionBadLength;
            return;
        }
        frame->genericQueries.clear();
        frame->genericQueries.reserve(nog);
        int offset = 8;
        for (int i = 0; i < static_cast<int>(nog); ++i) {
            frame->genericQueries.append(
                Iec103GenericQuery(at8(asdu, offset), at8(asdu, offset + 1), at8(asdu, offset + 2)));
            offset += 3;
        }
    }
}

void Iec103Session::noteResponse(const Iec103Frame& frame)
{
    if (!hasOutstanding()) {
        return;
    }
    if (frame.kind != Iec103FrameSingle && frame.prm) {
        return;
    }
    const QByteArray request = outstandingFrame();
    bool fcv = false;
    if (request.size() >= 5 && at8(request, 0) == 0x10) {
        fcv = (at8(request, 1) & 0x10) != 0;
    } else if (request.size() >= 6 && at8(request, 0) == 0x68) {
        fcv = (at8(request, 4) & 0x10) != 0;
    }
    clearRetransmit();
    // 子站回 NACK（功能码 1，链路忙/未接受）时不得翻转 FCB，否则后续重发会被当成新帧或重复帧。
    const bool nack = frame.kind != Iec103FrameSingle && frame.functionCode == Iec103SecNack;
    if (fcv && !nack) {
        m_fcb = !m_fcb;
    }
    if (linkState() != LinkStateStopped) {
        setLinkState(LinkStateUp);
    }
}

SessionError Iec103Session::feed(const QByteArray& bytes, int netSide)
{
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    m_rx.append(bytes);
    const int size = m_rx.size();
    int pos = 0;
    SessionError status = SessionOk;
    while (pos < size) {
        const int used = parseFrameAt(pos);
        if (used == 0) {
            status = SessionNeedMore;
            break;
        }
        pos += used;
    }
    consumeFront(&m_rx, pos);
    if (m_rx.size() > kMaxIec103RxBytes) {
        m_rx.clear();
    }
    setLastError(status);
    return status;
}

int Iec103Session::parseFrameAt(int pos)
{
    const quint8* data = reinterpret_cast<const quint8*>(m_rx.constData()) + pos;
    const int avail = m_rx.size() - pos;
    const quint8 first = data[0];
    if (first == 0xE5) {
        Iec103Frame frame;
        frame.kind = Iec103FrameSingle;
        if (m_frames.size() - m_frameHead < kMaxIec103Frames) {
            m_frames.append(frame);
        }
        noteResponse(frame);
        return 1;
    }
    if (first == 0x10) {
        if (avail < 5) {
            return 0;
        }
        if (data[4] != 0x16) {
            return 1;
        }
        Iec103Frame frame;
        frame.kind = Iec103FrameFixed;
        frame.control = data[1];
        frame.linkAddress = data[2];
        fillControl(&frame);
        const quint8 sum = static_cast<quint8>(frame.control + frame.linkAddress);
        if (sum != data[3]) {
            frame.error = SessionBadChecksum;
        } else if (m_linkAddressSet && frame.linkAddress != m_linkAddress) {
            frame.error = SessionUnexpected;
        }
        if (m_frames.size() - m_frameHead < kMaxIec103Frames) {
            m_frames.append(frame);
        }
        if (frame.error == SessionOk) {
            noteResponse(frame);
        }
        return frame.error == SessionBadChecksum ? 1 : 5;
    }
    if (first == 0x68) {
        if (avail < 4) {
            return 0;
        }
        const quint8 length = data[1];
        if (length != data[2] || data[3] != 0x68 || length < 2) {
            return 1;
        }
        const int total = 6 + static_cast<int>(length);
        if (avail < total) {
            return 0;
        }
        if (data[total - 1] != 0x16) {
            return 1;
        }
        Iec103Frame frame;
        frame.kind = Iec103FrameVariable;
        frame.control = data[4];
        frame.linkAddress = data[5];
        fillControl(&frame);
        frame.asdu = m_rx.mid(pos + 6, length - 2);
        unsigned sum = static_cast<unsigned>(frame.control) + frame.linkAddress;
        for (int i = 0; i < frame.asdu.size(); ++i) {
            sum += at8(frame.asdu, i);
        }
        const bool checksumOk = static_cast<quint8>(sum & 0xFF) == data[total - 2];
        if (!checksumOk) {
            frame.error = SessionBadChecksum;
        } else if (m_linkAddressSet && frame.linkAddress != m_linkAddress) {
            frame.error = SessionUnexpected;
        } else {
            decodeAsdu(&frame);
        }
        const bool linkOk = checksumOk && frame.error != SessionUnexpected;
        if (m_frames.size() - m_frameHead < kMaxIec103Frames) {
            m_frames.append(frame);
        }
        if (linkOk && frame.error != SessionBadChecksum) {
            noteResponse(frame);
        }
        // 校验失败可能是噪声里的假 68 L L 68：按 1 字节重同步，避免吞掉紧随其后的真帧。
        return checksumOk ? total : 1;
    }
    // 不是任何帧的起始字节：跳到下一个可能的起始字节（E5、10、68），不逐字节删除。
    int skip = 1;
    while (skip < avail && data[skip] != 0xE5 && data[skip] != 0x10 && data[skip] != 0x68) {
        ++skip;
    }
    return skip;
}

bool Iec103Session::takeFrame(Iec103Frame* out)
{
    return takeQueued(&m_frames, &m_frameHead, out);
}

SessionTick Iec103Session::onTick(qint64 nowMs)
{
    return tickRetransmit(nowMs);
}

void Iec103Session::cancelOutstanding()
{
    m_rx.clear();
    clearRetransmit();
}

}  // namespace protocol
}  // namespace arp
