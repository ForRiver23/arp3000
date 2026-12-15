#ifndef ARP_PROTOCOL_MMS_PDU_H
#define ARP_PROTOCOL_MMS_PDU_H

#include "arp/protocol/export.h"

#include "arp/protocol/ber_codec.h"
#include "arp/protocol/cxx11.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace protocol {

// IEC 61850 MMS PDU 编解码及 NS3000-S 规约值/品质/名称映射辅助。

enum MmsPduKind {
    MmsUnknown = 0,
    MmsInitiateReq = 1,
    MmsInitiateResp = 2,
    MmsConfirmedReq = 3,
    MmsConfirmedResp = 4,
    MmsConfirmedError = 5,
    MmsUnconfirmed = 6,
    MmsReject = 7
};

// MMS Confirmed 服务标签号（ISO 9506-2）。
enum MmsServiceTag {
    MmsServiceGetNameList = 1,
    MmsServiceRead = 4,
    MmsServiceWrite = 5,
    MmsServiceGetVarAccessAttr = 6
};

// MMS Data 成员标签号（ISO 9506-2 Data CHOICE）。
enum MmsDataTag {
    MmsDataArray = 1,
    MmsDataStructure = 2,
    MmsDataBoolean = 3,
    MmsDataBitString = 4,
    MmsDataInteger = 5,
    MmsDataUnsigned = 6,
    MmsDataFloat = 7,
    MmsDataOctetString = 9,
    MmsDataVisibleString = 10,
    MmsDataBcd = 13,
    MmsDataUtcTime = 17
};

// IEC 61850 ReasonForInclusion 位掩码（6 位 BitString 首字节高位对齐）。
const quint8 kReasonDchg = 0x40;
const quint8 kReasonQchg = 0x20;
const quint8 kReasonDupd = 0x10;
const quint8 kReasonIntegrity = 0x08;
const quint8 kReasonGi = 0x04;
const quint8 kReasonAppTrigger = 0x02;

// IEC 61850 OptFlds 位掩码（10 位 BitString 两字节大端编码，与 NS3000-S 0x53 0x40 一致）。
const quint16 kOptFldSeqNum = 0x4000;
const quint16 kOptFldTimeOfEntry = 0x2000;
const quint16 kOptFldReasonCode = 0x1000;
const quint16 kOptFldDataSet = 0x0800;
const quint16 kOptFldDataRef = 0x0400;
const quint16 kOptFldBufOvfl = 0x0200;
const quint16 kOptFldEntryId = 0x0100;
const quint16 kOptFldConfRev = 0x0080;
const quint16 kOptFldSegmentation = 0x0040;

// IEC 61850 Dbpos 双点值映射为 SCADA 4 态（00b->2 中间态, 01b->0 分, 10b->1 合, 11b->3 坏态）。
// 位数不足 2 位返回 -1。
ARP_PROTOCOL_EXPORT int iec61850DbposToScada(const QByteArray& bits, int unusedBits);

// IEC 61850 13 位 Quality 映射为实时库 STATUS 位掩码（IV 0x80 / NT 0x40 / SB 0x20 / BL 0x10 / OV 0x01）。
ARP_PROTOCOL_EXPORT int iec61850QualityToScada(const QByteArray& bits, int unusedBits);

// 按 A/B 网 RCB 编号改写 RCB 尾号（如 LLN0$BR$brcbTrip01 -> LLN0$BR$brcbTrip02）。
ARP_PROTOCOL_EXPORT QString rewriteRcbInstanceName(const QString& rcbName, int rcbNo);

// 生成 NS3000-S 约定的 RptID（BR%02d_<tail> 或 UR%02d_<tail>）。
ARP_PROTOCOL_EXPORT QString buildRcbRptId(const QString& rcbName, int rcbNo);

// 拆分 MMS 全名 "Domain/Item" 为 domainId 与 itemId。
ARP_PROTOCOL_EXPORT bool splitMmsObjectRef(const QString& fullRef, QString* domainId, QString* itemId);

// 将控制变量名尾部 $SBOw/$Oper/$Cancel 改写为 targetLeaf（"SBOw"/"Oper"/"Cancel"）。
ARP_PROTOCOL_EXPORT QString rewriteControlVarName(const QString& mmsVarName, const QString& targetLeaf);

// MMS Data 编码辅助。
ARP_PROTOCOL_EXPORT QByteArray encodeMmsBool(bool value);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsInt(qint64 value);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsUnsigned(quint64 value);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsFloat32(float value);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsOctetString(const QByteArray& bytes);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsVisibleString(const QString& text);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsBitString(const QByteArray& bits, int unusedBits);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsUtcTime(qint64 epochMs, quint8 quality = 0x0A);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsStructure(const QVector<QByteArray>& members);
// 编码 MMS AccessResult::failure [0] IMPLICIT DataAccessError。
ARP_PROTOCOL_EXPORT QByteArray encodeMmsAccessFailure(int dataAccessError);
// 判断 MMS AccessResult BER 节点是否为 failure [0]；若是则可选输出 DataAccessError 错误码。
ARP_PROTOCOL_EXPORT bool mmsAccessResultFailure(const BerNode& node, int* errorCode = nullptr);

// 编码 IEC 61850 控制结构体（$SBOw/$Oper 6 成员，$Cancel 5 成员）。
// ctlValMode: 0=bool(SPC/DPC), 1=int(INC/ISC), 2=float32(APC AnalogueValue), 3=Tcmd 2-bit BitString(BSC)。
ARP_PROTOCOL_EXPORT QByteArray encodeMmsControlStruct(bool ctlBoolVal, int ctlValMode, double numericVal,
                                  quint8 orCat, const QByteArray& orIdent, quint8 ctlNum,
                                  qint64 timeMs, bool test, quint8 check, bool isCancel);

// MMS PDU 编码。
ARP_PROTOCOL_EXPORT QByteArray encodeMmsInitiateRequest(qint32 maxPduSize = 65000);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsInitiateResponse(qint32 maxPduSize = 65000);
ARP_PROTOCOL_EXPORT bool decodeMmsInitiateResponse(const QByteArray& mmsPdu, qint32* maxPduSize,
                                                   qint32* maxServOutstandingCalling = nullptr);

ARP_PROTOCOL_EXPORT QByteArray encodeMmsGetNameListRequest(quint32 invokeId, int objectClass = 9,
                                       const QString& domainScope = QString(),
                                       const QString& continueAfter = QString());
ARP_PROTOCOL_EXPORT QByteArray encodeMmsGetNameListResponse(quint32 invokeId, const QStringList& names,
                                        bool moreFollows = false);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsReadRequest(quint32 invokeId, const QString& domainId, const QString& itemId);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsReadResponse(quint32 invokeId, const QVector<QByteArray>& encodedValues);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsWriteRequest(quint32 invokeId, const QString& domainId, const QString& itemId,
                                 const QByteArray& encodedMmsData);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsWriteResponse(quint32 invokeId, bool success, int dataAccessError = 0);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsGetVarAccessAttrRequest(quint32 invokeId, const QString& domainId,
                                            const QString& itemId);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsGetVarAccessAttrResponse(quint32 invokeId, const QByteArray& typeSpecTlv);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsConfirmedError(quint32 invokeId, int errorClass, int errorCode);
ARP_PROTOCOL_EXPORT QByteArray encodeMmsInformationReport(const QString& listName,
                                      const QVector<QByteArray>& encodedValues);
// 编码 IEC 61850-8-1 增强安全控制 CommandTermination InformationReport（Domain/Item 为 $CO$...$Oper）。
// optionalLastApplError 非空时作为第二项附带，构成否定终止（CommandTermination-）。
ARP_PROTOCOL_EXPORT QByteArray encodeMmsCommandTermination(
    const QString& domainId, const QString& itemId, const QByteArray& operStruct,
    const QByteArray& optionalLastApplError = QByteArray());

struct MmsReport {
    QString rptId;
    quint16 optFlds;
    int seqNum;
    bool hasTimeOfEntry;
    qint64 timeOfEntryMs;
    QString dataSetRef;
    bool bufOvfl;
    QByteArray entryId;
    quint32 confRev;
    int subSeqNum;
    bool moreSegmentsFollow;
    QByteArray inclusionBits;
    int inclusionBitCount;
    QVector<int> includedIndices0;
    QVector<QString> dataRefs;
    QVector<BerNode> values;
    // 与 values 1:1 下标对齐：对应成员为 AccessResult::failure [0] 时置 true，valueErrors 存错误码（正常项为 -1）。
    QVector<bool> valueFailed;
    QVector<int> valueErrors;
    QVector<quint8> reasonCodes;

    bool isValueFailed(int index) const
    {
        if (index < 0 || index >= values.size()) {
            return true;
        }
        if (index < valueFailed.size() && valueFailed.at(index)) {
            return true;
        }
        return values.at(index).isContext(0);
    }

    int valueErrorCode(int index) const
    {
        if (index >= 0 && index < valueErrors.size()) {
            return valueErrors.at(index);
        }
        int code = -1;
        if (index >= 0 && index < values.size() && mmsAccessResultFailure(values.at(index), &code)) {
            return code;
        }
        return -1;
    }

    MmsReport()
        : optFlds(0)
        , seqNum(0)
        , hasTimeOfEntry(false)
        , timeOfEntryMs(0)
        , bufOvfl(false)
        , confRev(0)
        , subSeqNum(0)
        , moreSegmentsFollow(false)
        , inclusionBitCount(0)
    {
    }
};

struct MmsLastApplError {
    QString cntrlObj;
    int error;
    int ctlNum;
    int addCause;

    MmsLastApplError()
        : error(0)
        , ctlNum(0)
        , addCause(0)
    {
    }
};

// IEC 61850-8-1 增强安全控制 CommandTermination（正终止仅带 Oper 结构，负终止附带 LastApplError）。
struct MmsCommandTermination {
    QString cntrlObj;
    int ctlNum;
    bool hasApplError;
    MmsLastApplError applError;

    MmsCommandTermination()
        : ctlNum(0)
        , hasApplError(false)
    {
    }
};

struct MmsConfirmedRespInfo {
    quint32 invokeId;
    int serviceTag;
    bool writeOk;
    int dataAccessError;
    bool moreFollows;
    QStringList nameList;
    QVector<BerNode> readResults;
    BerNode typeSpec;

    MmsConfirmedRespInfo()
        : invokeId(0)
        , serviceTag(0)
        , writeOk(false)
        , dataAccessError(-1)
        , moreFollows(false)
    {
    }
};

struct MmsConfirmedErrorInfo {
    quint32 invokeId;
    int errorClass;
    int errorCode;

    MmsConfirmedErrorInfo()
        : invokeId(0)
        , errorClass(0)
        , errorCode(0)
    {
    }
};

struct MmsConfirmedReqInfo {
    quint32 invokeId;
    int serviceTag;
    int objectClass;
    QString domainId;
    QString itemId;
    BerNode writeData;

    MmsConfirmedReqInfo()
        : invokeId(0)
        , serviceTag(0)
        , objectClass(0)
    {
    }
};

ARP_PROTOCOL_EXPORT bool decodeMmsPdu(const QByteArray& mmsPdu, MmsPduKind* kind, MmsConfirmedRespInfo* resp,
                  MmsConfirmedErrorInfo* err, MmsReport* report, bool* isReport,
                  MmsLastApplError* applError, bool* isApplError);

ARP_PROTOCOL_EXPORT bool decodeMmsPdu(const QByteArray& mmsPdu, MmsPduKind* kind, MmsConfirmedRespInfo* resp,
                  MmsConfirmedErrorInfo* err, MmsReport* report, bool* isReport,
                  MmsLastApplError* applError, bool* isApplError,
                  MmsCommandTermination* cmdTerm, bool* isCmdTerm);

ARP_PROTOCOL_EXPORT bool decodeMmsConfirmedRequest(const QByteArray& mmsPdu, MmsConfirmedReqInfo* out);

}  // namespace protocol
}  // namespace arp

#endif
