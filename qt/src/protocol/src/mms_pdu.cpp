#include "arp/protocol/mms_pdu.h"

namespace arp {
namespace protocol {

namespace {

// IEC 61850-8-1 TimeOfEntry（6 字节 BTime6：4 字节当日毫秒 + 2 字节自 1984-01-01 天数）。
const qint64 kEpoch1984Ms = 441763200000LL;

bool decodeBTime6Ms(const QByteArray& bytes, qint64* outMs)
{
    if (outMs == nullptr || bytes.size() != 6) {
        return false;
    }
    const quint32 msOfDay = (static_cast<quint32>(static_cast<quint8>(bytes.at(0))) << 24)
                            | (static_cast<quint32>(static_cast<quint8>(bytes.at(1))) << 16)
                            | (static_cast<quint32>(static_cast<quint8>(bytes.at(2))) << 8)
                            | static_cast<quint32>(static_cast<quint8>(bytes.at(3)));
    const quint16 daysSince1984 =
        static_cast<quint16>((static_cast<quint8>(bytes.at(4)) << 8)
                             | static_cast<quint8>(bytes.at(5)));
    *outMs = kEpoch1984Ms + static_cast<qint64>(daysSince1984) * 86400000LL
             + static_cast<qint64>(msOfDay);
    return true;
}

QByteArray encodeDomainSpecificObjectName(const QString& domainId, const QString& itemId)
{
    QByteArray seq;
    seq.append(BerWriter::encodeTlv(BerUniversal, false, 26, domainId.toUtf8()));
    seq.append(BerWriter::encodeTlv(BerUniversal, false, 26, itemId.toUtf8()));
    return BerWriter::encodeContextConstructed(1, seq);
}

QByteArray encodeSingleVarSpec(const QString& domainId, const QString& itemId)
{
    // VariableSpecification -> name [0] -> ObjectName -> domain-specific [1]
    const QByteArray objName = encodeDomainSpecificObjectName(domainId, itemId);
    const QByteArray varSpec = BerWriter::encodeContextConstructed(0, objName);
    const QByteArray entry = BerWriter::encodeSequence(varSpec);
    return BerWriter::encodeContextConstructed(0, entry);
}

bool decodeObjectName(const BerNode& objNameNode, QString* domainId, QString* itemId)
{
    if (domainId == nullptr || itemId == nullptr) {
        return false;
    }
    if (objNameNode.isContext(0)) {
        *domainId = QString();
        *itemId = objNameNode.asVisibleString();
        return true;
    }
    if (objNameNode.isContext(1) && objNameNode.children.size() >= 2) {
        *domainId = objNameNode.children.at(0).asVisibleString();
        *itemId = objNameNode.children.at(1).asVisibleString();
        return true;
    }
    return false;
}

bool parseLastApplErrorNode(const BerNode& st, MmsLastApplError* applError)
{
    if (applError == nullptr || st.children.size() < 5) {
        return false;
    }
    *applError = MmsLastApplError();
    applError->cntrlObj = st.children.at(0).asVisibleString();
    qint64 errVal = 0;
    if (!st.children.at(1).asInt64(&errVal)) {
        return false;
    }
    applError->error = static_cast<int>(errVal);
    quint64 ctlNumU = 0;
    qint64 ctlNum = 0;
    if (st.children.at(3).asUint64(&ctlNumU)) {
        applError->ctlNum = static_cast<int>(ctlNumU);
    } else if (st.children.at(3).asInt64(&ctlNum)) {
        applError->ctlNum = static_cast<int>(ctlNum);
    }
    qint64 causeVal = 0;
    st.children.at(4).asInt64(&causeVal);
    applError->addCause = static_cast<int>(causeVal);
    return true;
}

bool decodeInformationReportNode(const BerNode& infoRpt, MmsReport* report, bool* isReport,
                                 MmsLastApplError* applError, bool* isApplError,
                                 MmsCommandTermination* cmdTerm, bool* isCmdTerm)
{
    if (isReport != nullptr) {
        *isReport = false;
    }
    if (isApplError != nullptr) {
        *isApplError = false;
    }
    if (isCmdTerm != nullptr) {
        *isCmdTerm = false;
    }
    // InformationReport SEQUENCE { variableAccessSpecification [0], listOfAccessResult [1] }
    QString listDomain;
    QString listName;
    const BerNode* varAccess = infoRpt.findContext(0);
    if (varAccess != nullptr && !varAccess->children.isEmpty()) {
        const BerNode& first = varAccess->children.at(0);
        if (first.isContext(1) && !first.children.isEmpty()) {
            QString dom;
            QString item;
            if (decodeObjectName(first.children.at(0), &dom, &item)) {
                listDomain = dom;
                listName = item;
            }
        } else if (first.isContext(0) && !first.children.isEmpty()) {
            const BerNode& seq = first.children.at(0);
            if (!seq.children.isEmpty() && seq.children.at(0).isContext(0)
                && !seq.children.at(0).children.isEmpty()) {
                QString dom;
                QString item;
                if (decodeObjectName(seq.children.at(0).children.at(0), &dom, &item)) {
                    listDomain = dom;
                    listName = item;
                }
            }
        }
    }
    const BerNode* resultList = infoRpt.findContext(1);
    if (resultList == nullptr) {
        return false;
    }
    // 保留 listOfAccessResult 全部成员（含 AccessResult::failure [0]）以维持与数据集的 1:1 位置对齐，
    // 严禁直接 continue 丢弃失败项导致后续成员整体左移错位。
    const QVector<BerNode>& items = resultList->children;

    if (listName == QStringLiteral("LastApplError") && !items.isEmpty()) {
        if (items.at(0).isContext(0)) {
            return false;
        }
        MmsLastApplError parsed;
        if (parseLastApplErrorNode(items.at(0), &parsed)) {
            if (applError != nullptr) {
                *applError = parsed;
            }
            if (isApplError != nullptr) {
                *isApplError = true;
            }
            return true;
        }
        return false;
    }

    // IEC 61850-8-1 增强安全控制 CommandTermination（$CO$...$Oper）：
    // 正终止仅含 Oper 结构体，负终止附带 LastApplError；不可误判为坏帧或普通报告。
    if (listName.contains(QLatin1String("$CO$")) && listName.endsWith(QLatin1String("$Oper"))
        && !items.isEmpty()) {
        if (items.at(0).isContext(0)) {
            return false;
        }
        MmsCommandTermination parsed;
        parsed.cntrlObj = listDomain.isEmpty() ? listName
                                               : (listDomain + QLatin1Char('/') + listName);
        const BerNode& operNode = items.at(0);
        if (operNode.children.size() >= 3) {
            quint64 ctlNumU = 0;
            qint64 ctlNumI = 0;
            if (operNode.children.at(2).asUint64(&ctlNumU)) {
                parsed.ctlNum = static_cast<int>(ctlNumU);
            } else if (operNode.children.at(2).asInt64(&ctlNumI)) {
                parsed.ctlNum = static_cast<int>(ctlNumI);
            }
        }
        if (items.size() >= 2 && !items.at(1).isContext(0)
            && parseLastApplErrorNode(items.at(1), &parsed.applError)) {
            parsed.hasApplError = true;
        }
        if (cmdTerm != nullptr) {
            *cmdTerm = parsed;
        }
        if (isCmdTerm != nullptr) {
            *isCmdTerm = true;
        }
        return true;
    }

    if (listName != QStringLiteral("RPT") && items.size() < 3) {
        return false;
    }
    if (report == nullptr || isReport == nullptr || items.size() < 3) {
        return false;
    }

    *report = MmsReport();
    int idx = 0;
    const BerNode& rptIdNode = items.at(idx++);
    if (rptIdNode.isContext(0)) {
        return false;
    }
    report->rptId = rptIdNode.asVisibleString();
    const BerNode& optNode = items.at(idx++);
    QByteArray optBytes;
    int optUnused = 0;
    if (optNode.isContext(0) || !optNode.asBitString(&optBytes, &optUnused) || optBytes.isEmpty()) {
        return false;
    }
    const quint8 optHi = static_cast<quint8>(optBytes.at(0));
    const quint8 optLo = optBytes.size() >= 2 ? static_cast<quint8>(optBytes.at(1)) : 0;
    report->optFlds = static_cast<quint16>((optHi << 8) | optLo);

    if ((report->optFlds & kOptFldSeqNum) != 0 && idx < items.size()) {
        const BerNode& node = items.at(idx++);
        if (!node.isContext(0)) {
            quint64 seq = 0;
            node.asUint64(&seq);
            report->seqNum = static_cast<int>(seq);
        }
    }
    if ((report->optFlds & kOptFldTimeOfEntry) != 0 && idx < items.size()) {
        const BerNode& toe = items.at(idx++);
        if (!toe.isContext(0)) {
            if (toe.rawValue.size() == 6) {
                report->hasTimeOfEntry = decodeBTime6Ms(toe.rawValue, &report->timeOfEntryMs);
            } else if (toe.rawValue.size() == 8) {
                report->hasTimeOfEntry = toe.asUtcTimeMs(&report->timeOfEntryMs);
            }
        }
    }
    if ((report->optFlds & kOptFldDataSet) != 0 && idx < items.size()) {
        const BerNode& dsNode = items.at(idx++);
        if (!dsNode.isContext(0)) {
            report->dataSetRef = dsNode.asVisibleString();
        }
    }
    if ((report->optFlds & kOptFldBufOvfl) != 0 && idx < items.size()) {
        const BerNode& boNode = items.at(idx++);
        if (!boNode.isContext(0)) {
            boNode.asBool(&report->bufOvfl);
        }
    }
    if ((report->optFlds & kOptFldEntryId) != 0 && idx < items.size()) {
        const BerNode& eidNode = items.at(idx++);
        if (!eidNode.isContext(0)) {
            report->entryId = eidNode.rawValue;
        }
    }
    if ((report->optFlds & kOptFldConfRev) != 0 && idx < items.size()) {
        const BerNode& revNode = items.at(idx++);
        if (!revNode.isContext(0)) {
            quint64 rev = 0;
            revNode.asUint64(&rev);
            report->confRev = static_cast<quint32>(rev);
        }
    }
    if ((report->optFlds & kOptFldSegmentation) != 0) {
        // SubSeqNum + MoreSegmentsFollow
        if (idx + 2 <= items.size()) {
            const BerNode& subNode = items.at(idx++);
            const BerNode& moreNode = items.at(idx++);
            if (!subNode.isContext(0)) {
                quint64 subSeq = 0;
                subNode.asUint64(&subSeq);
                report->subSeqNum = static_cast<int>(subSeq);
            }
            if (!moreNode.isContext(0)) {
                moreNode.asBool(&report->moreSegmentsFollow);
            }
        }
    }
    if (idx >= items.size()) {
        return false;
    }
    const BerNode& incNode = items.at(idx++);
    int incUnused = 0;
    if (incNode.isContext(0) || !incNode.asBitString(&report->inclusionBits, &incUnused)) {
        return false;
    }
    report->inclusionBitCount = report->inclusionBits.size() * 8 - incUnused;
    for (int bit = 0; bit < report->inclusionBitCount; ++bit) {
        const int byteIdx = bit / 8;
        const int bitShift = 7 - (bit % 8);
        if ((static_cast<quint8>(report->inclusionBits.at(byteIdx)) & (1u << bitShift)) != 0) {
            report->includedIndices0.append(bit);
        }
    }

    const int n = report->includedIndices0.size();
    if ((report->optFlds & kOptFldDataRef) != 0) {
        report->dataRefs.reserve(n);
        for (int i = 0; i < n && idx < items.size(); ++i) {
            const BerNode& refNode = items.at(idx++);
            report->dataRefs.append(refNode.isContext(0) ? QString() : refNode.asVisibleString());
        }
    }
    report->values.reserve(n);
    report->valueFailed.reserve(n);
    report->valueErrors.reserve(n);
    for (int i = 0; i < n && idx < items.size(); ++i) {
        const BerNode& valNode = items.at(idx++);
        report->values.append(valNode);
        int errCode = -1;
        const bool failed = mmsAccessResultFailure(valNode, &errCode);
        report->valueFailed.append(failed);
        report->valueErrors.append(failed ? errCode : -1);
    }
    if ((report->optFlds & kOptFldReasonCode) != 0) {
        report->reasonCodes.reserve(n);
        for (int i = 0; i < n && idx < items.size(); ++i) {
            const BerNode& rNode = items.at(idx++);
            QByteArray rBits;
            int rUnused = 0;
            if (!rNode.isContext(0) && rNode.asBitString(&rBits, &rUnused) && !rBits.isEmpty()) {
                report->reasonCodes.append(static_cast<quint8>(rBits.at(0)));
            } else {
                report->reasonCodes.append(0);
            }
        }
    }
    *isReport = true;
    return true;
}

}  // namespace

int iec61850DbposToScada(const QByteArray& bits, int unusedBits)
{
    const int bitCount = bits.size() * 8 - unusedBits;
    if (bits.isEmpty() || bitCount < 2) {
        return -1;
    }
    const int raw = (static_cast<quint8>(bits.at(0)) >> 6) & 0x03;
    switch (raw) {
        case 0:
            return 2;  // 00b 中间态
        case 1:
            return 0;  // 01b 分位
        case 2:
            return 1;  // 10b 合位
        case 3:
            return 3;  // 11b 坏态
        default:
            return -1;
    }
}

int iec61850QualityToScada(const QByteArray& bits, int unusedBits)
{
    const int bitCount = bits.size() * 8 - unusedBits;
    if (bits.isEmpty() || bitCount < 2) {
        return 0x80;
    }
    const quint8 b0 = static_cast<quint8>(bits.at(0));
    const quint8 b1 = bits.size() >= 2 ? static_cast<quint8>(bits.at(1)) : 0;
    int status = 0;
    // Validity (bits 0..1): 00=Good, 非00=Invalid/Questionable
    if ((b0 & 0xC0) != 0) {
        status |= 0x80;
    }
    // DetailQual: bit2=Overflow(0x20), bit3=OutOfRange(0x10), bit4=BadRef(0x08),
    // bit5=Oscillatory(0x04), bit6=Failure(0x02), bit7=OldData(0x01)
    if ((b0 & 0x20) != 0) {
        status |= 0x01;  // OV
    }
    if ((b0 & 0x1E) != 0) {
        status |= 0x80;  // IV
    }
    if ((b0 & 0x01) != 0) {
        status |= 0x40;  // NT (OldData)
    }
    // Byte 1: bit8=Inconsistent(0x80), bit9=Inaccurate(0x40), bit10=Source/Substituted(0x20),
    // bit11=Test(0x10), bit12=OperatorBlocked(0x08)
    if (bitCount >= 10 && (b1 & 0xC0) != 0) {
        status |= 0x80;  // IV
    }
    if (bitCount >= 11 && (b1 & 0x20) != 0) {
        status |= 0x20;  // SB
    }
    if (bitCount >= 12 && (b1 & 0x10) != 0) {
        status |= 0x100;  // Test (scada::quality::Test，站内标检修而不封锁刷新)
    }
    if (bitCount >= 13 && (b1 & 0x08) != 0) {
        status |= 0x10;  // BL (OperatorBlocked)
    }
    return status;
}

QString rewriteRcbInstanceName(const QString& rcbName, int rcbNo)
{
    if (rcbNo <= 0 || rcbName.isEmpty()) {
        return rcbName;
    }
    if (rcbName.size() >= 2 && rcbName.at(rcbName.size() - 1).isDigit()
        && rcbName.at(rcbName.size() - 2).isDigit()) {
        const QString suffix = QStringLiteral("%1").arg(rcbNo, 2, 10, QLatin1Char('0'));
        return rcbName.left(rcbName.size() - 2) + suffix;
    }
    return rcbName;
}

QString buildRcbRptId(const QString& rcbName, int rcbNo)
{
    const bool buffered = rcbName.contains(QStringLiteral("$BR$"));
    const int lastDollar = rcbName.lastIndexOf(QLatin1Char('$'));
    const QString tail = lastDollar >= 0 ? rcbName.mid(lastDollar + 1) : rcbName;
    const int effectiveNo = rcbNo > 0 ? rcbNo : 1;
    return QStringLiteral("%1%2_%3")
        .arg(buffered ? QStringLiteral("BR") : QStringLiteral("UR"))
        .arg(effectiveNo, 2, 10, QLatin1Char('0'))
        .arg(tail);
}

bool splitMmsObjectRef(const QString& fullRef, QString* domainId, QString* itemId)
{
    if (domainId == nullptr || itemId == nullptr) {
        return false;
    }
    const int slash = fullRef.indexOf(QLatin1Char('/'));
    if (slash <= 0 || slash + 1 >= fullRef.size()) {
        return false;
    }
    *domainId = fullRef.left(slash);
    *itemId = fullRef.mid(slash + 1);
    return true;
}

QString rewriteControlVarName(const QString& mmsVarName, const QString& targetLeaf)
{
    static const char* const kServices[4] = {"$SBOw", "$SBO", "$Oper", "$Cancel"};
    QString base = mmsVarName.trimmed();
    const int coIdx = base.indexOf(QStringLiteral("$CO$"));
    const int searchFrom = coIdx >= 0 ? (coIdx + 3) : 0;
    for (int i = 0; i < 4; ++i) {
        const QString token = QLatin1String(kServices[i]);
        const int pos = base.indexOf(token, searchFrom);
        if (pos >= 0
            && (pos + token.size() == base.size()
                || base.at(pos + token.size()) == QLatin1Char('$'))) {
            base = base.left(pos);
            break;
        }
    }
    return base + QLatin1Char('$') + targetLeaf;
}

QByteArray encodeMmsBool(bool value)
{
    return BerWriter::encodeContextPrimitive(MmsDataBoolean, BerWriter::encodeBoolBytes(value));
}

QByteArray encodeMmsInt(qint64 value)
{
    return BerWriter::encodeContextPrimitive(MmsDataInteger, BerWriter::encodeIntegerBytes(value));
}

QByteArray encodeMmsUnsigned(quint64 value)
{
    return BerWriter::encodeContextPrimitive(MmsDataUnsigned,
                                             BerWriter::encodeUnsignedBytes(value));
}

QByteArray encodeMmsFloat32(float value)
{
    return BerWriter::encodeContextPrimitive(MmsDataFloat, BerWriter::encodeFloat32Bytes(value));
}

QByteArray encodeMmsOctetString(const QByteArray& bytes)
{
    return BerWriter::encodeContextPrimitive(MmsDataOctetString, bytes);
}

QByteArray encodeMmsVisibleString(const QString& text)
{
    return BerWriter::encodeContextPrimitive(MmsDataVisibleString, text.toUtf8());
}

QByteArray encodeMmsBitString(const QByteArray& bits, int unusedBits)
{
    return BerWriter::encodeContextPrimitive(MmsDataBitString,
                                             BerWriter::encodeBitStringBytes(bits, unusedBits));
}

QByteArray encodeMmsUtcTime(qint64 epochMs, quint8 quality)
{
    return BerWriter::encodeContextPrimitive(MmsDataUtcTime,
                                             BerWriter::encodeUtcTimeBytes(epochMs, quality));
}

QByteArray encodeMmsStructure(const QVector<QByteArray>& members)
{
    QByteArray body;
    for (int i = 0; i < members.size(); ++i) {
        body.append(members.at(i));
    }
    return BerWriter::encodeContextConstructed(MmsDataStructure, body);
}

QByteArray encodeMmsAccessFailure(int dataAccessError)
{
    return BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(dataAccessError));
}

bool mmsAccessResultFailure(const BerNode& node, int* errorCode)
{
    if (!node.isContext(0)) {
        return false;
    }
    if (errorCode != nullptr) {
        qint64 errVal = -1;
        *errorCode = node.asInt64(&errVal) ? static_cast<int>(errVal) : -1;
    }
    return true;
}

QByteArray encodeMmsControlStruct(bool ctlBoolVal, int ctlValMode, double numericVal,
                                  quint8 orCat, const QByteArray& orIdent, quint8 ctlNum,
                                  qint64 timeMs, bool test, quint8 check, bool isCancel)
{
    QVector<QByteArray> members;
    if (ctlValMode == 1) {
        members.append(encodeMmsInt(static_cast<qint64>(qRound64(numericVal))));
    } else if (ctlValMode == 2) {
        QVector<QByteArray> mag;
        mag.append(encodeMmsFloat32(static_cast<float>(numericVal)));
        members.append(encodeMmsStructure(mag));
    } else if (ctlValMode == 3) {
        // IEC 61850 Tcmd（BSC 步调节）：2 位 BitString，00=stop(0x00), 01=lower(0x40), 10=higher(0x80)。
        const int cmd = qBound(0, static_cast<int>(qRound64(numericVal)), 2);
        QByteArray tcmdBytes(1, static_cast<char>((cmd & 0x03) << 6));
        members.append(encodeMmsBitString(tcmdBytes, 6));
    } else {
        members.append(encodeMmsBool(ctlBoolVal));
    }
    // Originator { orCat (int8), orIdent (octet-string) }
    QVector<QByteArray> origin;
    origin.append(encodeMmsInt(orCat));
    origin.append(encodeMmsOctetString(orIdent));
    members.append(encodeMmsStructure(origin));
    members.append(encodeMmsUnsigned(ctlNum));
    members.append(encodeMmsUtcTime(timeMs));
    members.append(encodeMmsBool(test));
    if (!isCancel) {
        // Check: 2-bit BitString (bit0=synchrocheck, bit1=interlock-check)
        QByteArray checkBytes(1, static_cast<char>((check & 0x03) << 6));
        members.append(encodeMmsBitString(checkBytes, 6));
    }
    return encodeMmsStructure(members);
}

QByteArray encodeMmsInitiateRequest(qint32 maxPduSize)
{
    QByteArray initDetail;
    // proposedVersionNumber = 1
    initDetail.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(1)));
    // proposedParameterCBB: 11 bits (str1, str2, vnam, valt, vlis)
    initDetail.append(BerWriter::encodeContextPrimitive(
        1, BerWriter::encodeBitStringBytes(QByteArray::fromHex("F100"), 5)));
    // servicesSupportedCalling: 85 bits
    initDetail.append(BerWriter::encodeContextPrimitive(
        2, BerWriter::encodeBitStringBytes(QByteArray::fromHex("EE1C00000408000079EF18"), 3)));

    QByteArray body;
    body.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(maxPduSize)));
    body.append(BerWriter::encodeContextPrimitive(1, BerWriter::encodeIntegerBytes(10)));
    body.append(BerWriter::encodeContextPrimitive(2, BerWriter::encodeIntegerBytes(10)));
    body.append(BerWriter::encodeContextPrimitive(3, BerWriter::encodeIntegerBytes(10)));
    body.append(BerWriter::encodeContextConstructed(4, initDetail));
    return BerWriter::encodeContextConstructed(8, body);  // 0xA8
}

QByteArray encodeMmsInitiateResponse(qint32 maxPduSize)
{
    QByteArray initDetail;
    initDetail.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(1)));
    initDetail.append(BerWriter::encodeContextPrimitive(
        1, BerWriter::encodeBitStringBytes(QByteArray::fromHex("F100"), 5)));
    initDetail.append(BerWriter::encodeContextPrimitive(
        2, BerWriter::encodeBitStringBytes(QByteArray::fromHex("EE1C00000408000079EF18"), 3)));

    QByteArray body;
    body.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(maxPduSize)));
    body.append(BerWriter::encodeContextPrimitive(1, BerWriter::encodeIntegerBytes(10)));
    body.append(BerWriter::encodeContextPrimitive(2, BerWriter::encodeIntegerBytes(10)));
    body.append(BerWriter::encodeContextPrimitive(3, BerWriter::encodeIntegerBytes(10)));
    body.append(BerWriter::encodeContextConstructed(4, initDetail));
    return BerWriter::encodeContextConstructed(9, body);  // 0xA9
}

bool decodeMmsInitiateResponse(const QByteArray& mmsPdu, qint32* maxPduSize,
                               qint32* maxServOutstandingCalling)
{
    BerNode root;
    if (!BerReader::decode(mmsPdu, &root) || !root.isContext(9)) {
        return false;
    }
    if (maxPduSize != nullptr) {
        qint64 val = 65000;
        const BerNode* sz = root.findContext(0);
        if (sz != nullptr) {
            sz->asInt64(&val);
        }
        *maxPduSize = static_cast<qint32>(val);
    }
    if (maxServOutstandingCalling != nullptr) {
        qint64 val = 10;
        const BerNode* maxOut = root.findContext(1);
        if (maxOut != nullptr) {
            maxOut->asInt64(&val);
        }
        *maxServOutstandingCalling = static_cast<qint32>(qBound<qint64>(1, val, 64));
    }
    return true;
}

QByteArray encodeMmsGetNameListRequest(quint32 invokeId, int objectClass,
                                       const QString& domainScope, const QString& continueAfter)
{
    QByteArray svcBody;
    // objectClass [0] -> basicObjectClass [0]
    svcBody.append(BerWriter::encodeContextConstructed(
        0, BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(objectClass))));
    // objectScope [1] -> vmdSpecific [0] NULL | domainSpecific [1] VisibleString
    if (domainScope.isEmpty()) {
        svcBody.append(BerWriter::encodeContextConstructed(
            1, BerWriter::encodeContextPrimitive(0, QByteArray())));
    } else {
        svcBody.append(BerWriter::encodeContextConstructed(
            1, BerWriter::encodeContextPrimitive(1, domainScope.toUtf8())));
    }
    if (!continueAfter.isEmpty()) {
        svcBody.append(BerWriter::encodeContextPrimitive(2, continueAfter.toUtf8()));
    }
    QByteArray reqBody;
    reqBody.append(BerWriter::encodeInteger(invokeId));
    reqBody.append(BerWriter::encodeContextConstructed(MmsServiceGetNameList, svcBody));
    return BerWriter::encodeContextConstructed(0, reqBody);  // 0xA0
}

QByteArray encodeMmsGetNameListResponse(quint32 invokeId, const QStringList& names,
                                        bool moreFollows)
{
    QByteArray idList;
    for (int i = 0; i < names.size(); ++i) {
        idList.append(BerWriter::encodeTlv(BerUniversal, false, 26, names.at(i).toUtf8()));
    }
    QByteArray svcBody;
    svcBody.append(BerWriter::encodeContextConstructed(0, idList));
    svcBody.append(BerWriter::encodeContextPrimitive(1, BerWriter::encodeBoolBytes(moreFollows)));

    QByteArray respBody;
    respBody.append(BerWriter::encodeInteger(invokeId));
    respBody.append(BerWriter::encodeContextConstructed(MmsServiceGetNameList, svcBody));
    return BerWriter::encodeContextConstructed(1, respBody);  // 0xA1
}

QByteArray encodeMmsReadRequest(quint32 invokeId, const QString& domainId, const QString& itemId)
{
    QByteArray svcBody;
    // variableAccessSpecification [1] -> listOfVariable [0]
    svcBody.append(
        BerWriter::encodeContextConstructed(1, encodeSingleVarSpec(domainId, itemId)));
    QByteArray reqBody;
    reqBody.append(BerWriter::encodeInteger(invokeId));
    reqBody.append(BerWriter::encodeContextConstructed(MmsServiceRead, svcBody));
    return BerWriter::encodeContextConstructed(0, reqBody);
}

QByteArray encodeMmsReadResponse(quint32 invokeId, const QVector<QByteArray>& encodedValues)
{
    QByteArray list;
    for (int i = 0; i < encodedValues.size(); ++i) {
        list.append(encodedValues.at(i));
    }
    QByteArray svcBody;
    svcBody.append(BerWriter::encodeContextConstructed(1, list));
    QByteArray respBody;
    respBody.append(BerWriter::encodeInteger(invokeId));
    respBody.append(BerWriter::encodeContextConstructed(MmsServiceRead, svcBody));
    return BerWriter::encodeContextConstructed(1, respBody);
}

QByteArray encodeMmsWriteRequest(quint32 invokeId, const QString& domainId, const QString& itemId,
                                 const QByteArray& encodedMmsData)
{
    QByteArray svcBody;
    // variableAccessSpecification -> listOfVariable [0]
    svcBody.append(encodeSingleVarSpec(domainId, itemId));
    // listOfData [0]
    svcBody.append(BerWriter::encodeContextConstructed(0, encodedMmsData));

    QByteArray reqBody;
    reqBody.append(BerWriter::encodeInteger(invokeId));
    reqBody.append(BerWriter::encodeContextConstructed(MmsServiceWrite, svcBody));
    return BerWriter::encodeContextConstructed(0, reqBody);
}

QByteArray encodeMmsWriteResponse(quint32 invokeId, bool success, int dataAccessError)
{
    QByteArray item = success ? BerWriter::encodeContextPrimitive(1, QByteArray())
                              : BerWriter::encodeContextPrimitive(
                                    0, BerWriter::encodeIntegerBytes(dataAccessError));
    QByteArray respBody;
    respBody.append(BerWriter::encodeInteger(invokeId));
    respBody.append(BerWriter::encodeContextConstructed(MmsServiceWrite, item));
    return BerWriter::encodeContextConstructed(1, respBody);
}

QByteArray encodeMmsGetVarAccessAttrRequest(quint32 invokeId, const QString& domainId,
                                            const QString& itemId)
{
    const QByteArray name =
        BerWriter::encodeContextConstructed(0, encodeDomainSpecificObjectName(domainId, itemId));
    QByteArray reqBody;
    reqBody.append(BerWriter::encodeInteger(invokeId));
    reqBody.append(BerWriter::encodeContextConstructed(MmsServiceGetVarAccessAttr, name));
    return BerWriter::encodeContextConstructed(0, reqBody);
}

QByteArray encodeMmsGetVarAccessAttrResponse(quint32 invokeId, const QByteArray& typeSpecTlv)
{
    QByteArray svcBody;
    svcBody.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeBoolBytes(false)));
    svcBody.append(BerWriter::encodeContextConstructed(2, typeSpecTlv));
    QByteArray respBody;
    respBody.append(BerWriter::encodeInteger(invokeId));
    respBody.append(BerWriter::encodeContextConstructed(MmsServiceGetVarAccessAttr, svcBody));
    return BerWriter::encodeContextConstructed(1, respBody);
}

QByteArray encodeMmsConfirmedError(quint32 invokeId, int errorClass, int errorCode)
{
    QByteArray errClassNode = BerWriter::encodeContextConstructed(
        0, BerWriter::encodeContextPrimitive(static_cast<quint32>(errorClass),
                                             BerWriter::encodeIntegerBytes(errorCode)));
    QByteArray body;
    body.append(BerWriter::encodeContextPrimitive(0, BerWriter::encodeIntegerBytes(invokeId)));
    body.append(BerWriter::encodeContextConstructed(2, errClassNode));
    return BerWriter::encodeContextConstructed(2, body);  // 0xA2
}

QByteArray encodeMmsInformationReport(const QString& listName,
                                      const QVector<QByteArray>& encodedValues)
{
    // variableAccessSpecification [0] -> variableListName [1] -> vmd-specific [0] VisibleString
    const QByteArray vmdName = BerWriter::encodeContextPrimitive(0, listName.toUtf8());
    const QByteArray varListName = BerWriter::encodeContextConstructed(1, vmdName);
    const QByteArray varAccess = BerWriter::encodeContextConstructed(0, varListName);
    QByteArray resItems;
    for (int i = 0; i < encodedValues.size(); ++i) {
        resItems.append(encodedValues.at(i));
    }
    QByteArray infoBody;
    infoBody.append(varAccess);
    infoBody.append(BerWriter::encodeContextConstructed(1, resItems));
    // Unconfirmed-PDU [3] -> InformationReport [0]
    return BerWriter::encodeContextConstructed(3,
                                               BerWriter::encodeContextConstructed(0, infoBody));
}

QByteArray encodeMmsCommandTermination(const QString& domainId, const QString& itemId,
                                       const QByteArray& operStruct,
                                       const QByteArray& optionalLastApplError)
{
    QByteArray varEntries;
    const QByteArray operName = encodeDomainSpecificObjectName(domainId, itemId);
    varEntries.append(BerWriter::encodeSequence(BerWriter::encodeContextConstructed(0, operName)));
    QByteArray resItems;
    resItems.append(operStruct);
    if (!optionalLastApplError.isEmpty()) {
        const QByteArray laeName =
            BerWriter::encodeContextPrimitive(0, QByteArrayLiteral("LastApplError"));
        varEntries.append(
            BerWriter::encodeSequence(BerWriter::encodeContextConstructed(0, laeName)));
        resItems.append(optionalLastApplError);
    }
    const QByteArray listOfVar = BerWriter::encodeContextConstructed(0, varEntries);
    const QByteArray varAccess = BerWriter::encodeContextConstructed(0, listOfVar);
    QByteArray infoBody;
    infoBody.append(varAccess);
    infoBody.append(BerWriter::encodeContextConstructed(1, resItems));
    return BerWriter::encodeContextConstructed(3,
                                               BerWriter::encodeContextConstructed(0, infoBody));
}

bool decodeMmsPdu(const QByteArray& mmsPdu, MmsPduKind* kind, MmsConfirmedRespInfo* resp,
                  MmsConfirmedErrorInfo* err, MmsReport* report, bool* isReport,
                  MmsLastApplError* applError, bool* isApplError)
{
    return decodeMmsPdu(mmsPdu, kind, resp, err, report, isReport, applError, isApplError, nullptr,
                        nullptr);
}

bool decodeMmsPdu(const QByteArray& mmsPdu, MmsPduKind* kind, MmsConfirmedRespInfo* resp,
                  MmsConfirmedErrorInfo* err, MmsReport* report, bool* isReport,
                  MmsLastApplError* applError, bool* isApplError, MmsCommandTermination* cmdTerm,
                  bool* isCmdTerm)
{
    if (kind != nullptr) {
        *kind = MmsUnknown;
    }
    if (isReport != nullptr) {
        *isReport = false;
    }
    if (isApplError != nullptr) {
        *isApplError = false;
    }
    if (isCmdTerm != nullptr) {
        *isCmdTerm = false;
    }
    BerNode root;
    if (!BerReader::decode(mmsPdu, &root) || root.tagClass != BerContext) {
        return false;
    }
    if (root.tagNumber == 8) {
        if (kind != nullptr) {
            *kind = MmsInitiateReq;
        }
        return true;
    }
    if (root.tagNumber == 9) {
        if (kind != nullptr) {
            *kind = MmsInitiateResp;
        }
        return true;
    }
    if (root.tagNumber == 0) {
        if (kind != nullptr) {
            *kind = MmsConfirmedReq;
        }
        return true;
    }
    if (root.tagNumber == 4) {
        if (kind != nullptr) {
            *kind = MmsReject;
        }
        return true;
    }
    if (root.tagNumber == 1) {
        if (kind != nullptr) {
            *kind = MmsConfirmedResp;
        }
        if (resp != nullptr && root.children.size() >= 2) {
            *resp = MmsConfirmedRespInfo();
            quint64 inv = 0;
            root.children.at(0).asUint64(&inv);
            resp->invokeId = static_cast<quint32>(inv);
            const BerNode& svc = root.children.at(1);
            resp->serviceTag = static_cast<int>(svc.tagNumber);
            if (svc.tagNumber == MmsServiceGetNameList) {
                const BerNode* list = svc.findContext(0);
                if (list != nullptr) {
                    for (int i = 0; i < list->children.size(); ++i) {
                        resp->nameList.append(list->children.at(i).asVisibleString());
                    }
                }
                const BerNode* mf = svc.findContext(1);
                if (mf != nullptr) {
                    mf->asBool(&resp->moreFollows);
                }
            } else if (svc.tagNumber == MmsServiceRead) {
                const BerNode* list = svc.findContext(1);
                if (list != nullptr) {
                    resp->readResults = list->children;
                }
            } else if (svc.tagNumber == MmsServiceWrite) {
                if (!svc.children.isEmpty()) {
                    const BerNode& first = svc.children.at(0);
                    if (first.isContext(1)) {
                        resp->writeOk = true;
                        resp->dataAccessError = -1;
                    } else if (first.isContext(0)) {
                        qint64 code = 0;
                        first.asInt64(&code);
                        resp->writeOk = false;
                        resp->dataAccessError = static_cast<int>(code);
                    }
                }
            } else if (svc.tagNumber == MmsServiceGetVarAccessAttr) {
                const BerNode* ts = svc.findContext(2);
                if (ts != nullptr && !ts->children.isEmpty()) {
                    resp->typeSpec = ts->children.at(0);
                }
            }
        }
        return true;
    }
    if (root.tagNumber == 2) {
        if (kind != nullptr) {
            *kind = MmsConfirmedError;
        }
        if (err != nullptr) {
            *err = MmsConfirmedErrorInfo();
            const BerNode* invNode = root.findContext(0);
            if (invNode != nullptr) {
                quint64 inv = 0;
                invNode->asUint64(&inv);
                err->invokeId = static_cast<quint32>(inv);
            }
            const BerNode* svcErr = root.findContext(2);
            if (svcErr != nullptr) {
                const BerNode* errCls = svcErr->findContext(0);
                if (errCls != nullptr && !errCls->children.isEmpty()) {
                    err->errorClass = static_cast<int>(errCls->children.at(0).tagNumber);
                    qint64 code = 0;
                    errCls->children.at(0).asInt64(&code);
                    err->errorCode = static_cast<int>(code);
                }
            }
        }
        return true;
    }
    if (root.tagNumber == 3) {
        if (kind != nullptr) {
            *kind = MmsUnconfirmed;
        }
        const BerNode* infoRpt = root.findContext(0);
        if (infoRpt != nullptr) {
            return decodeInformationReportNode(*infoRpt, report, isReport, applError, isApplError,
                                               cmdTerm, isCmdTerm);
        }
        return true;
    }
    return false;
}

bool decodeMmsConfirmedRequest(const QByteArray& mmsPdu, MmsConfirmedReqInfo* out)
{
    if (out == nullptr) {
        return false;
    }
    *out = MmsConfirmedReqInfo();
    BerNode root;
    if (!BerReader::decode(mmsPdu, &root) || !root.isContext(0) || root.children.size() < 2) {
        return false;
    }
    quint64 inv = 0;
    if (!root.children.at(0).asUint64(&inv)) {
        return false;
    }
    out->invokeId = static_cast<quint32>(inv);
    const BerNode& svc = root.children.at(1);
    out->serviceTag = static_cast<int>(svc.tagNumber);

    if (svc.tagNumber == MmsServiceGetNameList) {
        const BerNode* oc = svc.findContext(0);
        if (oc != nullptr && !oc->children.isEmpty()) {
            qint64 v = 0;
            oc->children.at(0).asInt64(&v);
            out->objectClass = static_cast<int>(v);
        }
        const BerNode* scope = svc.findContext(1);
        if (scope != nullptr && !scope->children.isEmpty() && scope->children.at(0).isContext(1)) {
            out->domainId = scope->children.at(0).asVisibleString();
        }
        return true;
    }
    if (svc.tagNumber == MmsServiceRead) {
        const BerNode* vas = svc.findContext(1);
        if (vas != nullptr && !vas->children.isEmpty() && vas->children.at(0).isContext(0)
            && !vas->children.at(0).children.isEmpty()) {
            const BerNode& seq = vas->children.at(0).children.at(0);
            if (!seq.children.isEmpty() && seq.children.at(0).isContext(0)
                && !seq.children.at(0).children.isEmpty()) {
                return decodeObjectName(seq.children.at(0).children.at(0), &out->domainId,
                                        &out->itemId);
            }
        }
        return false;
    }
    if (svc.tagNumber == MmsServiceWrite) {
        if (svc.children.size() >= 2) {
            const BerNode& listVar = svc.children.at(0);
            if (listVar.isContext(0) && !listVar.children.isEmpty()) {
                const BerNode& seq = listVar.children.at(0);
                if (!seq.children.isEmpty() && seq.children.at(0).isContext(0)
                    && !seq.children.at(0).children.isEmpty()) {
                    decodeObjectName(seq.children.at(0).children.at(0), &out->domainId,
                                     &out->itemId);
                }
            }
            const BerNode& dataList = svc.children.at(1);
            if (dataList.isContext(0) && !dataList.children.isEmpty()) {
                out->writeData = dataList.children.at(0);
            }
            return !out->itemId.isEmpty();
        }
        return false;
    }
    if (svc.tagNumber == MmsServiceGetVarAccessAttr) {
        const BerNode* name = svc.findContext(0);
        if (name != nullptr && !name->children.isEmpty()) {
            return decodeObjectName(name->children.at(0), &out->domainId, &out->itemId);
        }
        return false;
    }
    return false;
}

}  // namespace protocol
}  // namespace arp
