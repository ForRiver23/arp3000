// arp_protocol_iec61850_vectors_check：IEC 61850 BER、TPKT/COTP/OSI、MMS PDU、
// Dbpos/Quality/LevelPath、A/B 双网 RCB 8 步使能与 SBOw/LastApplError 状态机自检。

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/protocol/ber_codec.h"
#include "arp/protocol/iec61850_session.h"
#include "arp/protocol/mms_pdu.h"
#include "arp/protocol/osi_tpkt.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>

#include <cmath>
#include <cstdio>

namespace {

using namespace arp::protocol;

const char kProgram[] = "arp_protocol_iec61850_vectors_check";
int gTotal = 0;
int gFailed = 0;

void check(bool ok, const char* label)
{
    ++gTotal;
    if (!ok) {
        ++gFailed;
        std::fprintf(stderr, "%s: 失败: %s\n", kProgram, label);
    }
}

void testBerAndLevelPath()
{
    // 1. 整型、无符号、浮点、BitString、UtcTime、不定长构造节点
    const QByteArray intTlv = BerWriter::encodeInteger(-129);
    BerNode node;
    check(BerReader::decode(intTlv, &node) && node.isUniversal(2), "BER 负整数解码");
    qint64 i64 = 0;
    check(node.asInt64(&i64) && i64 == -129, "BER 负整数值 -129");

    const QByteArray fltTlv = encodeMmsFloat32(220.5f);
    check(BerReader::decode(fltTlv, &node) && node.isContext(MmsDataFloat), "MMS Float 解码");
    double fval = 0.0;
    check(node.asFloat32(&fval) && std::fabs(fval - 220.5) < 1e-4, "MMS Float 220.5");

    const qint64 tMs = 1730000000500LL;
    const QByteArray utcTlv = encodeMmsUtcTime(tMs);
    qint64 decodedMs = 0;
    check(BerReader::decode(utcTlv, &node) && node.asUtcTimeMs(&decodedMs)
              && std::llabs(decodedMs - tMs) <= 1,
          "MMS UtcTime 8 字节编解码");

    // 不定长构造体 0x30 0x80 <02 01 07> 0x00 0x00
    const QByteArray indef = QByteArray::fromHex("30800201070000");
    check(BerReader::decode(indef, &node) && node.constructed && node.children.size() == 1,
          "BER 不定长构造体解码");
    check(node.children.at(0).asInt64(&i64) && i64 == 7, "BER 不定长子节点值");

    // 2. 16 位拆分层级路径（含 >255 越界场景：260 = 4 + (1<<8) -> 0 起下标 259）
    Iec61850LevelPath path;
    check(parseIec61850LevelPath(QStringLiteral("4,1,1,2"), &path) && path.valid
              && path.fcdaIndex0 == 259 && path.memberPath.size() == 2
              && path.memberPath.at(0) == 1 && path.memberPath.at(1) == 2,
          "LevelPath 16 位拆分 (4,1,1,2 -> idx0=259)");
    check(!parseIec61850LevelPath(QStringLiteral("0,0,1"), &path), "LevelPath 0,0 非法拒绝");
    check(!parseIec61850LevelPath(QStringLiteral("1"), &path), "LevelPath 少于两段拒绝");

    // 3. Dbpos 4 态映射
    check(iec61850DbposToScada(QByteArray::fromHex("00"), 6) == 2, "Dbpos 00b -> 2(中间态)");
    check(iec61850DbposToScada(QByteArray::fromHex("40"), 6) == 0, "Dbpos 01b -> 0(分)");
    check(iec61850DbposToScada(QByteArray::fromHex("80"), 6) == 1, "Dbpos 10b -> 1(合)");
    check(iec61850DbposToScada(QByteArray::fromHex("C0"), 6) == 3, "Dbpos 11b -> 3(坏态)");

    // 4. 13 位 Quality 映射
    check(iec61850QualityToScada(QByteArray::fromHex("0000"), 3) == 0, "Quality 正常 -> 0");
    check((iec61850QualityToScada(QByteArray::fromHex("4000"), 3) & 0x80) != 0,
          "Quality Invalid -> 0x80");
    check((iec61850QualityToScada(QByteArray::fromHex("2000"), 3) & 0x01) != 0,
          "Quality Overflow -> 0x01");
    check((iec61850QualityToScada(QByteArray::fromHex("0100"), 3) & 0x40) != 0,
          "Quality OldData -> 0x40");
    check((iec61850QualityToScada(QByteArray::fromHex("0020"), 3) & 0x20) != 0,
          "Quality Substituted -> 0x20");
    check(iec61850QualityToScada(QByteArray::fromHex("0010"), 3) == 0x100,
          "Quality Test(bit11) -> 0x100(scada::quality::Test，不混入 BL 0x10)");
    check((iec61850QualityToScada(QByteArray::fromHex("0008"), 3) & 0x10) != 0,
          "Quality OperatorBlocked -> 0x10");

    // 5. RCB 尾号与 RptID 改写
    check(rewriteRcbInstanceName(QStringLiteral("LLN0$BR$brcbTrip01"), 2)
              == QStringLiteral("LLN0$BR$brcbTrip02"),
          "RCB 尾号 01->02");
    check(buildRcbRptId(QStringLiteral("LLN0$BR$brcbTrip02"), 2)
              == QStringLiteral("BR02_brcbTrip02"),
          "BRCB RptID");
    check(buildRcbRptId(QStringLiteral("LLN0$RP$urcbAin01"), 1) == QStringLiteral("UR01_urcbAin01"),
          "URCB RptID");
    check(rewriteControlVarName(QStringLiteral("IED1CTRL/CSWI1$CO$Pos$SBOw"),
                                QStringLiteral("Oper"))
              == QStringLiteral("IED1CTRL/CSWI1$CO$Pos$Oper"),
          "控制变量 $SBOw -> $Oper");
}

void testOsiAndMmsRoundtrip()
{
    OsiAddressParams params;
    const QByteArray crTpkt = encodeTpkt(encodeCotpCr(params, 0x0011));
    OsiTpktFramer framer;
    // 分两片喂入测试粘包/半包重组
    check(framer.feed(crTpkt.left(3)) && !framer.hasFrames(), "TPKT 半包暂不产出");
    check(framer.feed(crTpkt.mid(3)) && framer.hasFrames(), "TPKT 补齐产出完整帧");
    QByteArray outFrame;
    check(framer.takeFrame(&outFrame) && outFrame == crTpkt, "TPKT 取出帧一致");
    CotpPdu cotp;
    check(decodeCotp(outFrame.mid(4), &cotp) && cotp.type == CotpCr && cotp.srcRef == 0x0011,
          "COTP CR 解码");

    const QByteArray initReq = encodeMmsInitiateRequest(32000);
    const QByteArray aarqSpdu = encodeOsiAssociateRequest(params, initReq);
    QByteArray decodedInitReq;
    check(decodeOsiAssociateRequest(aarqSpdu, &decodedInitReq) && decodedInitReq == initReq,
          "OSI CN/AARQ 往返");

    const QByteArray initResp = encodeMmsInitiateResponse(32000);
    const QByteArray aareSpdu = encodeOsiAssociateResponse(params, initResp, true);
    bool accepted = false;
    QByteArray decodedInitResp;
    qint32 maxPdu = 0;
    check(decodeOsiAssociateResponse(aareSpdu, &accepted, &decodedInitResp) && accepted
              && decodeMmsInitiateResponse(decodedInitResp, &maxPdu) && maxPdu == 32000,
          "OSI AC/AARE + MMS InitiateResp 往返");

    // COMM-20: OSI AARE 拒绝关联帧不携带可选 user-information (0xBE) 时必须正常解码出 accepted=false。
    const QByteArray rejSpdu = encodeOsiAssociateResponse(params, QByteArray(), false);
    bool rejAccepted = true;
    QByteArray rejMms = QByteArray("dirty");
    check(decodeOsiAssociateResponse(rejSpdu, &rejAccepted, &rejMms) && !rejAccepted
              && rejMms.isEmpty(),
          "COMM-20: OSI AARE 拒绝帧无 0xBE user-information 正常解码 accepted=false");

    // 编码一条含 OptFlds、EntryID、Inclusion、双点结构值、ReasonCode(dchg) 的 MMS InformationReport
    QVector<QByteArray> rptItems;
    rptItems.append(encodeMmsVisibleString(QStringLiteral("BR01_brcbTrip01")));
    // OptFlds 0x5980 = SeqNum(0x4000)|ReasonCode(0x1000)|DataSet(0x0800)|EntryID(0x0100)|ConfRev(0x0080)
    rptItems.append(encodeMmsBitString(QByteArray::fromHex("5980"), 6));
    rptItems.append(encodeMmsUnsigned(7));                                // SeqNum
    rptItems.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/LLN0$dsTrip")));
    const QByteArray eid = QByteArray::fromHex("000000000000002A");
    rptItems.append(encodeMmsOctetString(eid));
    rptItems.append(encodeMmsUnsigned(1));                                // ConfRev
    rptItems.append(encodeMmsBitString(QByteArray::fromHex("80"), 7));    // Inclusion: idx 0
    QVector<QByteArray> doMembers;
    doMembers.append(encodeMmsBitString(QByteArray::fromHex("80"), 6));   // stVal=10b(合)
    doMembers.append(encodeMmsBitString(QByteArray::fromHex("0000"), 3)); // q=Good
    doMembers.append(encodeMmsUtcTime(1730000001234LL));                  // t
    rptItems.append(encodeMmsStructure(doMembers));
    rptItems.append(encodeMmsBitString(QByteArray::fromHex("40"), 2));    // reason=dchg

    const QByteArray rptPdu = encodeMmsInformationReport(QStringLiteral("RPT"), rptItems);
    const QByteArray dataSpdu = encodeOsiData(rptPdu);
    QByteArray unwrappedMms;
    check(decodeOsiData(dataSpdu, &unwrappedMms) && unwrappedMms == rptPdu, "OSI Data 往返");

    MmsPduKind kind = MmsUnknown;
    MmsReport report;
    bool isReport = false;
    check(decodeMmsPdu(unwrappedMms, &kind, nullptr, nullptr, &report, &isReport, nullptr, nullptr)
              && kind == MmsUnconfirmed && isReport,
          "MMS InformationReport 解码");
    check(report.rptId == QStringLiteral("BR01_brcbTrip01") && report.seqNum == 7
              && report.dataSetRef == QStringLiteral("IED1PROT/LLN0$dsTrip")
              && report.entryId == eid && report.includedIndices0.size() == 1
              && report.includedIndices0.at(0) == 0 && report.values.size() == 1
              && report.valueFailed.size() == 1 && !report.isValueFailed(0)
              && report.reasonCodes.size() == 1 && report.reasonCodes.at(0) == kReasonDchg,
          "MMS Report 全字段校验");

    // COMM-02: Report 中间/首部含 AccessResult::failure [0] 时必须保留失败占位，维持与数据集 1:1 下标对齐。
    QVector<QByteArray> failRptItems;
    failRptItems.append(encodeMmsVisibleString(QStringLiteral("BR01_brcbTrip01")));
    // OptFlds 0x5D80 = SeqNum|ReasonCode|DataSet|DataRef|EntryID|ConfRev
    failRptItems.append(encodeMmsBitString(QByteArray::fromHex("5D80"), 6));
    failRptItems.append(encodeMmsUnsigned(8));
    failRptItems.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/LLN0$dsTrip")));
    failRptItems.append(encodeMmsOctetString(eid));
    failRptItems.append(encodeMmsUnsigned(1));
    // Inclusion: 3 位全 1 (idx 0, 1, 2) -> 0xE0, unused=5
    failRptItems.append(encodeMmsBitString(QByteArray::fromHex("E0"), 5));
    // DataRef x 3
    failRptItems.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/MMXU1$MX$A$phsA")));
    failRptItems.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/XCBR1$ST$Pos")));
    failRptItems.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/MMXU1$MX$TotW")));
    // Values x 3: idx 0 = failure [0] (DataAccessError=3), idx 1 = Dbpos 10b, idx 2 = Float 220.5
    failRptItems.append(encodeMmsAccessFailure(3));
    failRptItems.append(encodeMmsStructure(doMembers));
    QVector<QByteArray> analogMembers;
    QVector<QByteArray> magMembers;
    magMembers.append(encodeMmsFloat32(220.5f));
    analogMembers.append(encodeMmsStructure(magMembers));
    analogMembers.append(encodeMmsBitString(QByteArray::fromHex("0000"), 3));
    failRptItems.append(encodeMmsStructure(analogMembers));
    // ReasonCode x 3
    failRptItems.append(encodeMmsBitString(QByteArray::fromHex("40"), 2));  // dchg
    failRptItems.append(encodeMmsBitString(QByteArray::fromHex("20"), 2));  // qchg
    failRptItems.append(encodeMmsBitString(QByteArray::fromHex("04"), 2));  // gi

    const QByteArray failRptPdu = encodeMmsInformationReport(QStringLiteral("RPT"), failRptItems);
    MmsReport failReport;
    bool failIsReport = false;
    check(decodeMmsPdu(failRptPdu, &kind, nullptr, nullptr, &failReport, &failIsReport, nullptr,
                       nullptr)
              && kind == MmsUnconfirmed && failIsReport,
          "COMM-02: 含 AccessResult::failure [0] 的 MMS Report 解码成功");
    check(failReport.includedIndices0.size() == 3 && failReport.values.size() == 3
              && failReport.valueFailed.size() == 3 && failReport.valueErrors.size() == 3
              && failReport.dataRefs.size() == 3 && failReport.reasonCodes.size() == 3,
          "COMM-02: failure [0] 占位保持 includedIndices0/dataRefs/values/reasonCodes 1:1 对齐");
    check(failReport.isValueFailed(0) && failReport.valueErrorCode(0) == 3
              && !failReport.isValueFailed(1) && !failReport.isValueFailed(2),
          "COMM-02: 仅 idx 0 标记为访问失败(错误码 3)，后续成员未错位");
    QByteArray dbBits;
    int dbUnused = 0;
    double analogVal = 0.0;
    check(!failReport.values.at(1).children.isEmpty()
              && failReport.values.at(1).children.at(0).asBitString(&dbBits, &dbUnused)
              && iec61850DbposToScada(dbBits, dbUnused) == 1
              && failReport.values.at(2).nodeAtPath(QVector<int>() << 1 << 1) != nullptr
              && failReport.values.at(2).nodeAtPath(QVector<int>() << 1 << 1)->asFloat32(&analogVal)
              && std::fabs(analogVal - 220.5) < 1e-3,
          "COMM-02: idx 1 双点值与 idx 2 遥测浮点均保持原下标精确解码");
    check(failReport.reasonCodes.at(0) == kReasonDchg
              && failReport.reasonCodes.at(1) == kReasonQchg
              && failReport.reasonCodes.at(2) == kReasonGi,
          "COMM-02: ReasonCode 序列不因 failure [0] 左移错位");
}

void testDualNetRcbAndControlStateMachine()
{
    ProtocolName pname;
    pname.protocolId = 61850;
    pname.protocolName = QStringLiteral("IEC 61850");
    Iec61850ClientSession session(pname);

    CommPortLink link;
    link.IFOPENED = 1;
    link.PORTTYPE = CommPortTypeNetwork;
    link.net.PARANETADDR = QStringLiteral("192.0.2.10");
    link.net.PARANETADDRB = QStringLiteral("192.0.2.11");
    link.net.PARANETPORT = 102;
    session.setCommPort(link);

    DualNetBinding dual;
    dual.doubleNet = 1;
    dual.bDoubleNet = 1;
    dual.doubleMainOrMainSlave = 1;
    session.setDualNet(dual);

    Iec61850SessionConfig cfg;
    cfg.iedName = QStringLiteral("IED1");
    cfg.aRcbNo = 1;
    cfg.bRcbNo = 2;
    cfg.keepaliveIntervalMs = 5000;
    cfg.requestTimeoutMs = 1000;
    cfg.keepaliveFailLimit = 3;
    Iec61850RcbConfig rcb;
    rcb.ldName = QStringLiteral("IED1PROT");
    rcb.rcbName = QStringLiteral("LLN0$BR$brcbTrip01");
    rcb.dataSetName = QStringLiteral("dsTrip");
    rcb.buffered = true;
    cfg.rcbs.append(rcb);
    session.setConfig(cfg);

    QHash<QString, QByteArray> savedEids;
    savedEids.insert(QStringLiteral("IED1PROT/LLN0$BR$brcbTrip01"),
                     QByteArray::fromHex("0102030405060708"));
    session.setInitialEntryIds(savedEids);

    // 1. 两侧上线，分别走 CR -> CC -> AARQ -> AARE -> 8 步 RCB 使能
    const OsiAddressParams osi;
    QStringList aSteps;
    QStringList bSteps;
    auto driveSide = [&](int sideId, QStringList* writtenItems) {
        SessionTick upTick = session.notePathUp(sideId, 1000);
        check(upTick.sendFrames.size() == 1 && upTick.netSides.at(0) == sideId,
              "notePathUp 发出本侧 COTP CR");
        // 回 CC
        check(session.feed(encodeTpkt(encodeCotpCc(osi, 1, 2)), 1010, sideId) == SessionOk,
              "喂入 COTP CC");
        QVector<QByteArray> out;
        QVector<int> outSides;
        session.takeOutgoing(&out, &outSides);
        check(out.size() == 1 && outSides.at(0) == sideId, "CC 后发出 AARQ");
        // 回 AARE
        const QByteArray aare = encodeOsiAssociateResponse(osi, encodeMmsInitiateResponse(), true);
        check(session.feed(encodeTpkt(encodeCotpDt(aare, true)), 1020, sideId) == SessionOk,
              "喂入 AARE");
        for (int guard = 0; guard < 16; ++guard) {
            session.takeOutgoing(&out, &outSides);
            if (out.isEmpty()) {
                break;
            }
            CotpPdu cotp;
            QByteArray mms;
            MmsConfirmedReqInfo req;
            check(decodeCotp(out.at(0).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
                      && decodeMmsConfirmedRequest(mms, &req)
                      && req.serviceTag == MmsServiceWrite,
                  "RCB 使能发出 MMS Write");
            writtenItems->append(req.itemId);
            const QByteArray wrResp = encodeMmsWriteResponse(req.invokeId, true);
            check(session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(wrResp), true)),
                               1030 + guard * 10, sideId)
                      == SessionOk,
                  "喂入 RCB WriteResponse");
        }
    };

    driveSide(NetSideA, &aSteps);
    driveSide(NetSideB, &bSteps);

    // A 网带 EntryID 共 8 步，且尾号 01；B 网无 EntryID 共 7 步，且尾号 02！
    check(aSteps.size() == 8
              && aSteps.at(0) == QStringLiteral("LLN0$BR$brcbTrip01$RptEna")
              && aSteps.at(5) == QStringLiteral("LLN0$BR$brcbTrip01$EntryID")
              && aSteps.at(7) == QStringLiteral("LLN0$BR$brcbTrip01$GI"),
          "A 网 8 步 RCB 使能含 EntryID 断点续传");
    check(bSteps.size() == 7
              && bSteps.at(0) == QStringLiteral("LLN0$BR$brcbTrip02$RptEna")
              && bSteps.at(6) == QStringLiteral("LLN0$BR$brcbTrip02$GI"),
          "B 网尾号 02 独立 RCB 使能");
    check(session.sideReady(NetSideA) && session.sideReady(NetSideB)
              && session.linkState() == LinkStateUp,
          "双网关联就绪");

    // 2. SBOw 遥控：Select($SBOw) -> 成功 -> Execute($Oper) -> LastApplError 否定
    check(session.requestControl(101, QStringLiteral("IED1CTRL/CSWI1$CO$Pos$SBOw"), 1, true, 0,
                                 0.0, 0x03, 2000),
          "发起 SBOw 选择");
    QVector<QByteArray> out;
    QVector<int> outSides;
    session.takeOutgoing(&out, &outSides);
    check(out.size() == 1, "发出 SBOw 写请求");
    CotpPdu cotp;
    QByteArray mms;
    MmsConfirmedReqInfo req;
    check(decodeCotp(out.at(0).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
              && decodeMmsConfirmedRequest(mms, &req)
              && req.itemId == QStringLiteral("CSWI1$CO$Pos$SBOw"),
          "SBOw 选择变量名正确");
    session.feed(
        encodeTpkt(encodeCotpDt(encodeOsiData(encodeMmsWriteResponse(req.invokeId, true)), true)),
        2010, outSides.at(0));
    Iec61850ControlEvent ctrlEv;
    check(session.takeControlEvent(&ctrlEv) && ctrlEv.success && ctrlEv.controlStep == 1,
          "SBOw 选择正确认");

    check(session.requestControl(101, QStringLiteral("IED1CTRL/CSWI1$CO$Pos$SBOw"), 2, true, 0,
                                 0.0, 0x03, 2020),
          "发起 SBOw 执行");
    session.takeOutgoing(&out, &outSides);
    check(decodeCotp(out.at(0).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
              && decodeMmsConfirmedRequest(mms, &req)
              && req.itemId == QStringLiteral("CSWI1$CO$Pos$Oper"),
          "SBOw 执行自动改写为 $Oper");
    // 模拟设备发 LastApplError(addCause=10 Blocked-by-interlocking)
    QVector<QByteArray> laeMembers;
    laeMembers.append(encodeMmsVisibleString(QStringLiteral("IED1CTRL/CSWI1$CO$Pos")));
    laeMembers.append(encodeMmsInt(3));
    QVector<QByteArray> orig;
    orig.append(encodeMmsInt(2));
    orig.append(encodeMmsOctetString(QByteArray("arp3000")));
    laeMembers.append(encodeMmsStructure(orig));
    laeMembers.append(encodeMmsUnsigned(1));
    laeMembers.append(encodeMmsInt(10));
    QVector<QByteArray> laeList;
    laeList.append(encodeMmsStructure(laeMembers));
    const QByteArray laePdu = encodeMmsInformationReport(QStringLiteral("LastApplError"), laeList);
    session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(laePdu), true)), 2030, outSides.at(0));
    check(session.takeControlEvent(&ctrlEv) && !ctrlEv.success && ctrlEv.addCause == 10,
          "LastApplError 拒绝执行并带回 addCause=10");

    // 3. 并发请求隔离：保活 GetNameList 在途时发起遥控，互不覆盖且乱序回包均准确匹配 invokeId。
    const SessionTick kaTick = session.onTick(7100);
    quint32 kaInvokeA = 0;
    for (int i = 0; i < kaTick.sendFrames.size(); ++i) {
        if (kaTick.netSides.at(i) == NetSideA) {
            CotpPdu c;
            QByteArray m;
            MmsConfirmedReqInfo r;
            if (decodeCotp(kaTick.sendFrames.at(i).mid(4), &c) && decodeOsiData(c.payload, &m)
                && decodeMmsConfirmedRequest(m, &r) && r.serviceTag == MmsServiceGetNameList) {
                kaInvokeA = r.invokeId;
            }
        }
    }
    check(kaInvokeA != 0, "并发隔离: 触发 A 网周期保活 GetNameList");
    // 保活尚未回包时直接发起直控 $Oper，必须成功且不覆盖保活请求。
    check(session.requestControl(102, QStringLiteral("IED1CTRL/CSWI1$CO$Pos$Oper"), 0, true, 0,
                                 0.0, 0x03, 7120),
          "并发隔离: 保活在途时仍可并发下发遥控");
    session.takeOutgoing(&out, &outSides);
    check(out.size() == 1 && outSides.at(0) == NetSideA, "并发隔离: 发出直控 MMS Write");
    MmsConfirmedReqInfo ctrlReq;
    check(decodeCotp(out.at(0).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
              && decodeMmsConfirmedRequest(mms, &ctrlReq) && ctrlReq.invokeId != kaInvokeA,
          "并发隔离: 遥控分配独立 invokeId");
    // 先回遥控 WriteResponse，再回较早发出的保活 GetNameListResponse。
    session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(encodeMmsWriteResponse(ctrlReq.invokeId, true)),
                                         true)),
                 7140, NetSideA);
    check(session.takeControlEvent(&ctrlEv) && ctrlEv.success && ctrlEv.ctrlSignalId == 102,
          "并发隔离: 遥控先回包立即确认");
    QStringList vmdNames;
    vmdNames << QStringLiteral("IED1PROT");
    session.feed(
        encodeTpkt(encodeCotpDt(encodeOsiData(encodeMmsGetNameListResponse(kaInvokeA, vmdNames)),
                                true)),
        7160, NetSideA);
    // 推进到保活超时窗口之外，A 网绝不误判保活超时断链。
    session.onTick(8300);
    check(session.sideReady(NetSideA), "并发隔离: 保活响应正确匹配未触发误超时");

    // 4. 增强安全控制 CommandTermination+ / CommandTermination- 与对象前缀防串扰。
    const QByteArray operStruct =
        encodeMmsControlStruct(true, 0, 0.0, 2, QByteArray("arp3000"), 3, 1730000002000LL, false,
                               0x03, false);
    const QByteArray ctPosPdu = encodeMmsCommandTermination(
        QStringLiteral("IED1CTRL"), QStringLiteral("CSWI1$CO$Pos$Oper"), operStruct);
    MmsPduKind ctKind = MmsUnknown;
    MmsCommandTermination ctInfo;
    bool isCt = false;
    check(decodeMmsPdu(ctPosPdu, &ctKind, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                       &ctInfo, &isCt)
              && ctKind == MmsUnconfirmed && isCt && !ctInfo.hasApplError
              && ctInfo.cntrlObj == QStringLiteral("IED1CTRL/CSWI1$CO$Pos$Oper")
              && ctInfo.ctlNum == 3,
          "CommandTermination+ 编解码完整");
    check(session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(ctPosPdu), true)), 8310, NetSideA)
              == SessionOk
              && session.lastError() == SessionOk,
          "CommandTermination+ 不再误报 SessionBadFrame");

    // 再发一次直控 -> WriteResponse(ok) -> 先喂无关对象的 LastApplError（应忽略）-> 再喂本对象 CommandTermination-。
    check(session.requestControl(103, QStringLiteral("IED1CTRL/CSWI1$CO$Pos$Oper"), 0, false, 0,
                                 0.0, 0x03, 8400),
          "CommandTermination-: 发起第二次直控");
    session.takeOutgoing(&out, &outSides);
    check(decodeCotp(out.at(0).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
              && decodeMmsConfirmedRequest(mms, &ctrlReq),
          "CommandTermination-: 解码直控 Write");
    session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(encodeMmsWriteResponse(ctrlReq.invokeId, true)),
                                         true)),
                 8410, NetSideA);
    check(session.takeControlEvent(&ctrlEv) && ctrlEv.success && ctrlEv.ctrlSignalId == 103,
          "CommandTermination-: WriteResponse 确认");
    QVector<QByteArray> wrongObjLae;
    wrongObjLae.append(encodeMmsVisibleString(QStringLiteral("IED1CTRL/CSWI9$CO$Pos")));
    wrongObjLae.append(encodeMmsInt(3));
    wrongObjLae.append(encodeMmsStructure(orig));
    wrongObjLae.append(encodeMmsUnsigned(1));
    wrongObjLae.append(encodeMmsInt(12));
    QVector<QByteArray> wrongList;
    wrongList.append(encodeMmsStructure(wrongObjLae));
    session.feed(encodeTpkt(encodeCotpDt(
                     encodeOsiData(encodeMmsInformationReport(QStringLiteral("LastApplError"), wrongList)),
                     true)),
                 8420, NetSideA);
    check(!session.takeControlEvent(&ctrlEv), "无关对象的 LastApplError 不误伤当前控制");

    QVector<QByteArray> wrongCtlNumLae;
    wrongCtlNumLae.append(encodeMmsVisibleString(QStringLiteral("IED1CTRL/CSWI1$CO$Pos")));
    wrongCtlNumLae.append(encodeMmsInt(3));
    wrongCtlNumLae.append(encodeMmsStructure(orig));
    wrongCtlNumLae.append(encodeMmsUnsigned(99));
    wrongCtlNumLae.append(encodeMmsInt(12));
    QVector<QByteArray> wrongCtlNumList;
    wrongCtlNumList.append(encodeMmsStructure(wrongCtlNumLae));
    session.feed(encodeTpkt(encodeCotpDt(
                     encodeOsiData(
                         encodeMmsInformationReport(QStringLiteral("LastApplError"), wrongCtlNumList)),
                     true)),
                 8425, NetSideA);
    check(!session.takeControlEvent(&ctrlEv), "ctlNum 不匹配的旧 LastApplError 不误伤当前控制");

    QVector<QByteArray> negLae;
    negLae.append(encodeMmsVisibleString(QStringLiteral("IED1CTRL/CSWI1$CO$Pos")));
    negLae.append(encodeMmsInt(3));
    negLae.append(encodeMmsStructure(orig));
    negLae.append(encodeMmsUnsigned(3));
    negLae.append(encodeMmsInt(11));
    const QByteArray ctNegPdu = encodeMmsCommandTermination(
        QStringLiteral("IED1CTRL"), QStringLiteral("CSWI1$CO$Pos$Oper"), operStruct,
        encodeMmsStructure(negLae));
    session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(ctNegPdu), true)), 8430, NetSideA);
    check(session.takeControlEvent(&ctrlEv) && !ctrlEv.success && ctrlEv.ctrlSignalId == 103
              && ctrlEv.addCause == 11,
          "CommandTermination- 准确补报增强安全控制否定 addCause=11");

    // 5. BRCB BufOvfl=true 缓存溢出自动补发 $GI=1，并在冷却窗口内防重复 GI 风暴。
    QVector<QByteArray> ovflItems;
    ovflItems.append(encodeMmsVisibleString(QStringLiteral("BR01_brcbTrip01")));
    // OptFlds 0x5B80 = SeqNum|ReasonCode|DataSet|BufOvfl(0x0200)|EntryID|ConfRev
    ovflItems.append(encodeMmsBitString(QByteArray::fromHex("5B80"), 6));
    ovflItems.append(encodeMmsUnsigned(10));
    ovflItems.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/LLN0$dsTrip")));
    ovflItems.append(encodeMmsBool(true));  // BufOvfl = true
    ovflItems.append(encodeMmsOctetString(QByteArray::fromHex("0102030405060709")));
    ovflItems.append(encodeMmsUnsigned(1));
    ovflItems.append(encodeMmsBitString(QByteArray::fromHex("80"), 7));
    ovflItems.append(encodeMmsBool(true));
    ovflItems.append(encodeMmsBitString(QByteArray::fromHex("40"), 2));
    const QByteArray ovflRpt = encodeMmsInformationReport(QStringLiteral("RPT"), ovflItems);
    session.takeOutgoing(&out, &outSides);
    session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(ovflRpt), true)), 8500, NetSideA);
    session.takeOutgoing(&out, &outSides);
    bool sentOvflGi = false;
    for (int i = 0; i < out.size(); ++i) {
        CotpPdu c;
        QByteArray m;
        MmsConfirmedReqInfo r;
        if (decodeCotp(out.at(i).mid(4), &c) && decodeOsiData(c.payload, &m)
            && decodeMmsConfirmedRequest(m, &r) && r.serviceTag == MmsServiceWrite
            && r.itemId == QStringLiteral("LLN0$BR$brcbTrip01$GI")) {
            sentOvflGi = true;
        }
    }
    check(sentOvflGi, "BRCB BufOvfl=true 自动触发 $GI=1 补召对账");
    // 100ms 后再收一条 BufOvfl=true 报告，冷却期内不得重复发 GI 风暴。
    session.feed(encodeTpkt(encodeCotpDt(encodeOsiData(ovflRpt), true)), 8600, NetSideA);
    session.takeOutgoing(&out, &outSides);
    check(out.isEmpty(), "BRCB BufOvfl 连续到达在冷却期内防重复 GI 风暴");

    // 6. IEC 61850 定值区控制块（SGCB）选择校验 NumOfSG、写 ActSG 与读回返校（含返校不一致与越界拒绝）。
    {
        const QString sgRef = QStringLiteral("IED1PROT/LLN0$SP$SGCB$ActSG");
        // 6a. 选择目标区 3 -> 发出 Read NumOfSG -> 返回 8 -> 选择通过。
        check(session.requestControl(301, sgRef, 1 /* Selected */, true, 1, 3.0, 0, 8700),
              "SGCB 选择发送 Read NumOfSG");
        session.takeOutgoing(&out, &outSides);
        MmsConfirmedReqInfo sgReq;
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &sgReq)
                  && sgReq.serviceTag == MmsServiceRead
                  && sgReq.domainId == QStringLiteral("IED1PROT")
                  && sgReq.itemId == QStringLiteral("LLN0$SP$SGCB$NumOfSG"),
              "SGCB 选择请求报文为 Read IED1PROT/LLN0$SP$SGCB$NumOfSG");
        QVector<QByteArray> numVals;
        numVals.append(encodeMmsUnsigned(8));
        session.feed(encodeTpkt(encodeCotpDt(
                         encodeOsiData(encodeMmsReadResponse(sgReq.invokeId, numVals)), true)),
                     8710, NetSideA);
        check(session.takeControlEvent(&ctrlEv) && ctrlEv.success && ctrlEv.ctrlSignalId == 301
                  && ctrlEv.controlStep == 1,
              "SGCB 选择在目标区<=NumOfSG 时通过");

        // 6b. 执行切换到 3 区 -> Write ActSG=3 -> WriteResponse(ok) -> 自动 Read ActSG 返校=3 -> 成功。
        check(session.requestControl(301, sgRef, 2 /* Executing */, true, 1, 3.0, 0, 8720),
              "SGCB 执行发送 Write ActSG=3");
        session.takeOutgoing(&out, &outSides);
        quint64 writtenSg = 0;
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &sgReq)
                  && sgReq.serviceTag == MmsServiceWrite
                  && sgReq.itemId == QStringLiteral("LLN0$SP$SGCB$ActSG")
                  && sgReq.writeData.asUint64(&writtenSg) && writtenSg == 3u,
              "SGCB 执行报文写入 Unsigned(3) 到 LLN0$SP$SGCB$ActSG");
        session.feed(encodeTpkt(encodeCotpDt(
                         encodeOsiData(encodeMmsWriteResponse(sgReq.invokeId, true)), true)),
                     8730, NetSideA);
        session.takeOutgoing(&out, &outSides);
        MmsConfirmedReqInfo verifyReq;
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &verifyReq)
                  && verifyReq.serviceTag == MmsServiceRead
                  && verifyReq.itemId == QStringLiteral("LLN0$SP$SGCB$ActSG"),
              "SGCB 写确认后自动发 Read ActSG 返校");
        QVector<QByteArray> actVals;
        actVals.append(encodeMmsUnsigned(3));
        session.feed(encodeTpkt(encodeCotpDt(
                         encodeOsiData(encodeMmsReadResponse(verifyReq.invokeId, actVals)), true)),
                     8740, NetSideA);
        Iec61850SgEvent sgEv;
        check(session.takeControlEvent(&ctrlEv) && ctrlEv.success && ctrlEv.ctrlSignalId == 301
                  && session.takeSgEvent(&sgEv) && sgEv.success && sgEv.activeSg == 3u,
              "SGCB 返校一致确认切换成功并输出 Iec61850SgEvent");

        // 6c. 越界区号 12 > NumOfSG(8) 在选择阶段即拒绝。
        check(session.requestControl(302, sgRef, 1 /* Selected */, true, 1, 12.0, 0, 8750),
              "SGCB 越界选择发 Read NumOfSG");
        session.takeOutgoing(&out, &outSides);
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &sgReq),
              "SGCB 越界选择请求解码");
        session.feed(encodeTpkt(encodeCotpDt(
                         encodeOsiData(encodeMmsReadResponse(sgReq.invokeId, numVals)), true)),
                     8760, NetSideA);
        check(session.takeControlEvent(&ctrlEv) && !ctrlEv.success && ctrlEv.ctrlSignalId == 302,
              "SGCB 目标区号超过 NumOfSG 时选择拒绝");

        // 6d. 写成功后返校读回旧区号(1 != 4) 必须判失败。
        check(session.requestSelectActiveSg(303, QStringLiteral("IED1PROT"),
                                            QStringLiteral("LLN0$SP$SGCB"), 4u, 8770),
              "requestSelectActiveSg 直接发 Write ActSG=4");
        session.takeOutgoing(&out, &outSides);
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &sgReq),
              "requestSelectActiveSg 写请求解码");
        session.feed(encodeTpkt(encodeCotpDt(
                         encodeOsiData(encodeMmsWriteResponse(sgReq.invokeId, true)), true)),
                     8780, NetSideA);
        session.takeOutgoing(&out, &outSides);
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &verifyReq),
              "requestSelectActiveSg 返校读请求解码");
        QVector<QByteArray> badAct;
        badAct.append(encodeMmsUnsigned(1));
        session.feed(encodeTpkt(encodeCotpDt(
                         encodeOsiData(encodeMmsReadResponse(verifyReq.invokeId, badAct)), true)),
                     8790, NetSideA);
        check(session.takeSgEvent(&sgEv) && !sgEv.success && sgEv.activeSg == 1u,
              "SGCB 返校不一致(期望4 实读1) 严格判失败");
    }

    // 7. COMM-08 回归：等待 CommandTermination 期间拒绝并发控制覆盖 m_recentControl，notePathDown 清理并回报失败；
    //    写只读 $RptID 失败时自动回读采用装置原 RptID；未启用或静默超时的单块 RCB 局部重订不阻塞 AssocReady、不连坐健康 RCB。
    {
        Iec61850ClientSession s2(pname);
        CommPortLink singleLink;
        singleLink.IFOPENED = 1;
        singleLink.PORTTYPE = CommPortTypeNetwork;
        singleLink.net.PARANETADDR = QStringLiteral("192.0.2.61");
        singleLink.net.PARANETPORT = 102;
        s2.setCommPort(singleLink);

        Iec61850SessionConfig cfg2 = cfg;
        cfg2.awaitCommandTermination = true;
        cfg2.rcbSilentTimeoutMs = 5000;
        cfg2.rcbs.clear();
        Iec61850RcbConfig rcb0;
        rcb0.ldName = QStringLiteral("IED1PROT");
        rcb0.rcbName = QStringLiteral("LLN0$BR$brcbHealthy01");
        rcb0.dataSetName = QStringLiteral("dsHealthy");
        rcb0.buffered = true;
        cfg2.rcbs.append(rcb0);
        Iec61850RcbConfig rcb1;
        rcb1.ldName = QStringLiteral("IED1PROT");
        rcb1.rcbName = QStringLiteral("LLN0$UR$urcbFlaky01");
        rcb1.dataSetName = QStringLiteral("dsFlaky");
        rcb1.buffered = false;
        cfg2.rcbs.append(rcb1);
        s2.setConfig(cfg2);

        SessionTick tUp = s2.notePathUp(NetSideA, 100);
        check(tUp.sendFrames.size() == 1, "COMM-08: 单网建链发 CR");
        s2.feed(encodeTpkt(encodeCotpCc(osi, 1, 2)), 110, NetSideA);
        s2.takeOutgoing(&out, &outSides);
        s2.feed(encodeTpkt(encodeCotpDt(
                    encodeOsiAssociateResponse(osi, encodeMmsInitiateResponse(), true), true)),
                120, NetSideA);

        // 驱动两块 RCB 初次使能：rcb0 的 $RptID 写失败触发回读 "IED_NATIVE_BR01" 并启用成功；rcb1 的 $RptEna=1 写失败。
        bool sawReadBackRptId = false;
        for (int guard = 0; guard < 32; ++guard) {
            s2.takeOutgoing(&out, &outSides);
            if (out.isEmpty()) {
                break;
            }
            MmsConfirmedReqInfo req;
            check(decodeCotp(out.at(0).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
                      && decodeMmsConfirmedRequest(mms, &req),
                  "COMM-08: 解码初次 RCB 请求");
            if (req.serviceTag == MmsServiceWrite
                && req.itemId == QStringLiteral("LLN0$BR$brcbHealthy01$RptID")) {
                // 模拟只读 $RptID 写拒绝
                s2.feed(encodeTpkt(encodeCotpDt(
                            encodeOsiData(encodeMmsWriteResponse(req.invokeId, false, 3)), true)),
                        130 + guard, NetSideA);
            } else if (req.serviceTag == MmsServiceRead
                       && req.itemId == QStringLiteral("LLN0$BR$brcbHealthy01$RptID")) {
                sawReadBackRptId = true;
                QVector<QByteArray> vals;
                vals.append(encodeMmsVisibleString(QStringLiteral("IED_NATIVE_BR01")));
                s2.feed(encodeTpkt(encodeCotpDt(
                            encodeOsiData(encodeMmsReadResponse(req.invokeId, vals)), true)),
                        130 + guard, NetSideA);
            } else if (req.serviceTag == MmsServiceWrite
                       && req.itemId == QStringLiteral("LLN0$UR$urcbFlaky01$RptEna")) {
                bool enaVal = false;
                if (req.writeData.asBool(&enaVal) && enaVal) {
                    // 初次启用 rcb1 失败
                    s2.feed(encodeTpkt(encodeCotpDt(
                                encodeOsiData(encodeMmsWriteResponse(req.invokeId, false, 2)), true)),
                            130 + guard, NetSideA);
                } else {
                    s2.feed(encodeTpkt(encodeCotpDt(
                                encodeOsiData(encodeMmsWriteResponse(req.invokeId, true)), true)),
                            130 + guard, NetSideA);
                }
            } else {
                s2.feed(encodeTpkt(encodeCotpDt(
                            encodeOsiData(encodeMmsWriteResponse(req.invokeId, true)), true)),
                        130 + guard, NetSideA);
            }
        }
        check(sawReadBackRptId && s2.sideReady(NetSideA),
              "COMM-08: 只读 $RptID 写失败后自动 Read 回读装置原生 RptID 并进入 AssocReady");

        // 用回读的原生 RptID "IED_NATIVE_BR01" 喂报告，验证映射命中（持续刷新 rcb0 lastReportMs）。
        QVector<QByteArray> nativeRpt;
        nativeRpt.append(encodeMmsVisibleString(QStringLiteral("IED_NATIVE_BR01")));
        nativeRpt.append(encodeMmsBitString(QByteArray::fromHex("5980"), 6));
        nativeRpt.append(encodeMmsUnsigned(1));
        nativeRpt.append(encodeMmsVisibleString(QStringLiteral("IED1PROT/LLN0$dsHealthy")));
        nativeRpt.append(encodeMmsOctetString(QByteArray::fromHex("0102030405060711")));
        nativeRpt.append(encodeMmsUnsigned(1));
        nativeRpt.append(encodeMmsBitString(QByteArray::fromHex("80"), 7));
        nativeRpt.append(encodeMmsBool(true));
        nativeRpt.append(encodeMmsBitString(QByteArray::fromHex("40"), 2));
        s2.feed(encodeTpkt(encodeCotpDt(
                    encodeOsiData(encodeMmsInformationReport(QStringLiteral("RPT"), nativeRpt)),
                    true)),
                3500, NetSideA);
        Iec61850ReportEvent rptEv;
        check(s2.takeReport(&rptEv) && rptEv.report.rptId == QStringLiteral("IED_NATIVE_BR01"),
              "COMM-08: 原生 RptID 报告正常投递");

        // 推进到 5500ms（超过 rcbSilentTimeoutMs=5000）：rcb0 在 3500ms 收到过报告健康无虞，
        // 未成功启用的 rcb1 必须触发单块局部重订，且保持 sideReady=true、绝不触碰健康 rcb0！
        SessionTick retryTick = s2.onTick(5500);
        check(s2.sideReady(NetSideA), "COMM-08: 局部重订未启用 RCB 期间保持 AssocReady 不阻塞遥控");
        bool touchedHealthyRcb0 = false;
        bool retriedFlakyRcb1 = false;
        QVector<QByteArray> stepFrames = retryTick.sendFrames;
        for (int guard = 0; guard < 16 && !stepFrames.isEmpty(); ++guard) {
            for (int f = 0; f < stepFrames.size(); ++f) {
                MmsConfirmedReqInfo req;
                if (decodeCotp(stepFrames.at(f).mid(4), &cotp) && decodeOsiData(cotp.payload, &mms)
                    && decodeMmsConfirmedRequest(mms, &req)) {
                    if (req.itemId.startsWith(QStringLiteral("LLN0$BR$brcbHealthy01"))) {
                        touchedHealthyRcb0 = true;
                    }
                    if (req.itemId == QStringLiteral("LLN0$UR$urcbFlaky01$RptEna")) {
                        retriedFlakyRcb1 = true;
                    }
                    s2.feed(encodeTpkt(encodeCotpDt(
                                encodeOsiData(encodeMmsWriteResponse(req.invokeId, true)), true)),
                            5510 + guard, NetSideA);
                }
            }
            QVector<int> dummySides;
            s2.takeOutgoing(&stepFrames, &dummySides);
        }
        check(retriedFlakyRcb1 && !touchedHealthyRcb0,
              "COMM-08: 未启用 RCB 被自动重试启用且绝不连坐禁用健康 RCB");

        // 验证 awaitCommandTermination=true 时：WriteResponse 回来进入 awaitingTermination 期间拒绝并发新控制，
        // 且 notePathDown 立即清理等待态并上报失败事件。
        check(s2.requestControl(401, QStringLiteral("IED1CTRL/CSWI1$CO$Pos$Oper"), 0, true, 0, 0.0,
                                0x00, 6000),
              "COMM-08: 发起需等待 CommandTermination 的增强安全直控");
        s2.takeOutgoing(&out, &outSides);
        check(out.size() == 1 && decodeCotp(out.at(0).mid(4), &cotp)
                  && decodeOsiData(cotp.payload, &mms) && decodeMmsConfirmedRequest(mms, &ctrlReq),
              "COMM-08: 解码增强安全直控 Write");
        s2.feed(encodeTpkt(encodeCotpDt(
                    encodeOsiData(encodeMmsWriteResponse(ctrlReq.invokeId, true)), true)),
                6010, NetSideA);
        check(!s2.takeControlEvent(&ctrlEv) && s2.hasOutstanding(),
              "COMM-08: awaitCommandTermination 期间 WriteResponse 后仍处于在途等待态");
        check(!s2.requestControl(402, QStringLiteral("IED1CTRL/CSWI2$CO$Pos$Oper"), 0, true, 0, 0.0,
                                 0x00, 6020),
              "COMM-08: awaitingTermination 期间严格拒绝并发遥控覆写 m_recentControl");
        s2.notePathDown(NetSideA, 6030);
        check(s2.takeControlEvent(&ctrlEv) && !ctrlEv.success && ctrlEv.ctrlSignalId == 401
                  && !s2.hasOutstanding(),
              "COMM-08: notePathDown 清理 awaitingTermination 状态并回报控制失败");
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgram,
                       "用法：arp_protocol_iec61850_vectors_check [--help | --version]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QCoreApplication app(argc, argv);
    testBerAndLevelPath();
    testOsiAndMmsRoundtrip();
    testDualNetRcbAndControlStateMachine();
    std::printf("%s: 通过 %d / %d 项\n", kProgram, gTotal - gFailed, gTotal);
    return gFailed == 0 ? 0 : 1;
}
