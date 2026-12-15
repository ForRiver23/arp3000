// arp_front_iec61850_check：IEC 61850 运行态 P0 最小闭环端到端自检（ctest front_iec61850）。
//
// 覆盖 8 大场景：
//   1. 无 CFGCOMMPORT 端口的 UNITTYPE=6 装置自动发现（PORTID=-UNITID）+ SERVERNAME61850->IEDNAME 替换；
//   2. A/B 双网独立建链 + RCB 尾号改写（ARCBNO=1 -> 01, BRCBNO=2 -> 02）+ 8 步 RCB 使能；
//   3. GI 报告只刷新断面不写 SOE（防 GI SOE 风暴），dchg 报告正确写 SOE + Dbpos 4 态 + 13 位品质 + 遥测；
//   4. A/B 双网重复送同一 dchg SOE 只入队一次（跨网去重）；
//   5. BRCB EntryID 原子落盘（QSaveFile）并在新通道重启后作为第 6 步写回设备断点续传；
//   6. SBOw 选择($SBOw)->执行($Oper)成功、Direct 直控成功、以及 LastApplError 拒绝确认；
//   7. A 网断开时 B 网仍保活接收报告，双网全断后所有遥测/遥信点品质置 IV(0x80)；
//   8. FrontMonitor / proto_debug 逐字段解析 61850 TPKT/COTP/OSI/MMS 报文通过。

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/front/config_port_source.h"
#include "arp/front/iec61850_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/rtdb_sink.h"
#include "arp/proto_debug/frame_fields.h"
#include "arp/protocol/ber_codec.h"
#include "arp/protocol/mms_pdu.h"
#include "arp/protocol/osi_tpkt.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QObject>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>

#include <cmath>
#include <cstdio>

namespace {

using namespace arp::front;
using namespace arp::protocol;

const char kProgram[] = "arp_front_iec61850_check";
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

void pumpEvents(int ms = 30)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, SLOT(quit()));
    loop.exec();
}

// 进程内仿真 MMS IED（挂在 MemoryByteTransport 对端，完整响应 COTP CR、OSI AARQ、MMS Write/GetNameList）。
class SimIedSide : public QObject {
public:
    explicit SimIedSide(MemoryByteTransport* transport, QObject* parent = nullptr)
        : QObject(parent)
        , m_rejectNextOper(false)
        , m_holdNextOper(false)
        , m_heldInvokeId(0)
        , m_transport(transport)
    {
        connect(m_transport, &ByteTransport::bytesReceived, this,
                [this](const QByteArray& data) { onBytes(data); });
    }

    QStringList writtenItems;
    QHash<QString, QByteArray> writtenRawValues;
    QHash<QString, BerNode> writtenNodes;
    bool m_rejectNextOper;
    bool m_holdNextOper;
    quint32 m_heldInvokeId;

    void sendLateWriteResponse(quint32 invokeId, bool ok)
    {
        const QByteArray wrResp = encodeMmsWriteResponse(invokeId, ok);
        m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(wrResp), true)));
    }

    void sendReport(const QString& rptId, const QString& dataSetRef, const QByteArray& entryId,
                    const QByteArray& inclusionBits, int incUnused,
                    const QVector<QByteArray>& values, const QVector<quint8>& reasons)
    {
        QVector<QByteArray> items;
        items.append(encodeMmsVisibleString(rptId));
        // OptFlds 0x5980 = SeqNum(0x4000)|ReasonCode(0x1000)|DataSet(0x0800)|EntryID(0x0100)|ConfRev(0x0080)
        items.append(encodeMmsBitString(QByteArray::fromHex("5980"), 6));
        items.append(encodeMmsUnsigned(1));
        items.append(encodeMmsVisibleString(dataSetRef));
        items.append(encodeMmsOctetString(entryId));
        items.append(encodeMmsUnsigned(1));
        items.append(encodeMmsBitString(inclusionBits, incUnused));
        for (int i = 0; i < values.size(); ++i) {
            items.append(values.at(i));
        }
        for (int i = 0; i < reasons.size(); ++i) {
            QByteArray rb(1, static_cast<char>(reasons.at(i)));
            items.append(encodeMmsBitString(rb, 2));
        }
        const QByteArray mms = encodeMmsInformationReport(QStringLiteral("RPT"), items);
        m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(mms), true)));
    }

private:
    void onBytes(const QByteArray& bytes)
    {
        if (!m_framer.feed(bytes)) {
            return;
        }
        QByteArray frame;
        while (m_framer.takeFrame(&frame)) {
            CotpPdu cotp;
            if (!decodeCotp(frame.mid(4), &cotp)) {
                continue;
            }
            if (cotp.type == CotpCr) {
                m_transport->write(encodeTpkt(encodeCotpCc(m_osi, cotp.srcRef, 0x0010)));
            } else if (cotp.type == CotpDt) {
                QByteArray initReq;
                if (decodeOsiAssociateRequest(cotp.payload, &initReq)) {
                    const QByteArray aare =
                        encodeOsiAssociateResponse(m_osi, encodeMmsInitiateResponse(), true);
                    m_transport->write(encodeTpkt(encodeCotpDt(aare, true)));
                    continue;
                }
                QByteArray mms;
                if (!decodeOsiData(cotp.payload, &mms)) {
                    continue;
                }
                MmsConfirmedReqInfo req;
                if (!decodeMmsConfirmedRequest(mms, &req)) {
                    continue;
                }
                if (req.serviceTag == MmsServiceGetNameList) {
                    QStringList names;
                    names << QStringLiteral("IED_A_PROT");
                    const QByteArray resp = encodeMmsGetNameListResponse(req.invokeId, names, false);
                    m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(resp), true)));
                } else if (req.serviceTag == MmsServiceWrite) {
                    const QString full = req.domainId + QLatin1Char('/') + req.itemId;
                    writtenItems.append(full);
                    writtenRawValues.insert(full, req.writeData.rawValue);
                    writtenNodes.insert(full, req.writeData);
                    if (m_holdNextOper && req.itemId.endsWith(QStringLiteral("$Oper"))) {
                        m_holdNextOper = false;
                        m_heldInvokeId = req.invokeId;
                        continue;
                    }
                    if (m_rejectNextOper && req.itemId.endsWith(QStringLiteral("$Oper"))) {
                        m_rejectNextOper = false;
                        quint64 reqCtlNum = 1;
                        if (req.writeData.children.size() > 2) {
                            req.writeData.children.at(2).asUint64(&reqCtlNum);
                        }
                        // 先发 LastApplError 拒绝确认（回显本次请求 ctlNum）
                        QVector<QByteArray> lae;
                        lae.append(encodeMmsVisibleString(full));
                        lae.append(encodeMmsInt(3));
                        QVector<QByteArray> orig;
                        orig.append(encodeMmsInt(2));
                        orig.append(encodeMmsOctetString(QByteArray("arp3000")));
                        lae.append(encodeMmsStructure(orig));
                        lae.append(encodeMmsUnsigned(reqCtlNum));
                        lae.append(encodeMmsInt(10));
                        QVector<QByteArray> list;
                        list.append(encodeMmsStructure(lae));
                        const QByteArray laePdu =
                            encodeMmsInformationReport(QStringLiteral("LastApplError"), list);
                        m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(laePdu), true)));
                        continue;
                    }
                    const QByteArray wrResp = encodeMmsWriteResponse(req.invokeId, true);
                    m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(wrResp), true)));
                }
            }
        }
    }

    MemoryByteTransport* m_transport;
    OsiTpktFramer m_framer;
    OsiAddressParams m_osi;
};

bool writeDbIni(const QString& iniPath, const QString& dbPath)
{
    QFile f(iniPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QString text;
    text += QStringLiteral("driver=sqlite\n");
    text += QStringLiteral("library=") + QString::fromUtf8(ARP_FRONT_DB_DRIVER) + QLatin1Char('\n');
    text += QStringLiteral("host=\nport=0\n");
    text += QStringLiteral("database=") + dbPath + QLatin1Char('\n');
    text += QStringLiteral("user=\n");
    f.write(text.toUtf8());
    f.close();
    return true;
}

bool prepareSqliteFixture(const QString& iniPath, const QString& dbPath, const QString& entryDir)
{
    if (!writeDbIni(iniPath, dbPath)) {
        return false;
    }
    arp::db::Database db;
    QString err;
    if (!db.loadFromIni(iniPath, &err) || !db.open(&err)) {
        return false;
    }
    int stmts = 0;
    if (!db.execScript(QString::fromUtf8(ARP_FRONT_DB_SCHEMA), &stmts, &err)) {
        return false;
    }
    // 插入：厂站、间隔、模板(UNITTYPE=6, SERVERNAME61850='TPL_IED')、无端口双网装置(IEDNAME='IED_A_')、
    // 1 遥测 + 2 遥信 + 2 遥控(SBOw + Direct) + RCBTABLE61850 + VARASSOCTABLE61850 + SOEASSOCTABLE61850。
    const QString unitRes = QStringLiteral("ARCBNO=1;BRCBNO=2;ENTRYIDDIR=%1").arg(entryDir);
    const QStringList sqls = QStringList()
        << QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (1, '测试站', 1)")
        << QStringLiteral("INSERT INTO CFGBAY (BAYID, SITEID, BAYNAME, ABNORMALFLASHFLAG) "
                          "VALUES (1, 1, '测试间隔1', 0)")
        << QStringLiteral("INSERT INTO SYSINFOTABLE (ID, SERVERMODE, CONTROLSTATE, OPERTIMEOUT) "
                          "VALUES (1, 0, 0, 5)")
        << QStringLiteral(
               "INSERT INTO CFGUNITMODEL (UNITMODELID, UNITMODELNAME, BHEVENTTERMINALSTART, "
               "BHSELFTERMINALSTART, UNITTYPE, SUPPORTOPERPROP, VIRTUALFLAG, COMPANYNAME, "
               "SERVERNAME61850) VALUES (10, '合成61850模型', 0, 0, 6, 0, 0, '合成厂', 'TPL_IED')")
        << QStringLiteral(
               "INSERT INTO RTUNITINFO (UNITID, UNITNAME, SITEID, BAYID, UNITMODELID, UNITOPERPROP, "
               "RETURNTYPE, POWERON, DOUBLENET, IPA, IPB, PORTA, PORTB, IEDNAME, RESINFO) "
               "VALUES (100, '61850装置1', 1, 1, 10, 0, 0, 1, 1, '192.0.2.21', '192.0.2.22', "
               "102, 102, 'IED_A_', '%1')").arg(unitRes)
        << QStringLiteral(
               "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, "
               "SIGNALGRADE, TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, ALARMAVAILBLE, "
               "ALARMTOP, ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, "
               "ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, SCALE, "
               "SCOPE, YCMAXVALUE, SEQINNODE, MMSVARNAME) "
               "VALUES (1001, 'A相电压', 1, 1, 0, 0, 0, 1, 100, 10, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
               "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, "
               "'TPL_IEDMEAS/MMXU1$MX$PhV$phsA$cVal$mag$f')")
        << QStringLiteral(
               "INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, PROPERTY, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, ALARMFLAGOPEN, "
               "ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF, SEQINNODE, "
               "MMSVARNAME) VALUES (2001, '断路器位置', 1, 1, 1, 0, 2, 1, 100, 10, 2, 1, 0, 0, 0, "
               "0, 0, 0, 1, 'TPL_IEDPROT/XCBR1$ST$Pos$stVal')")
        << QStringLiteral(
               "INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, PROPERTY, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, ALARMFLAGOPEN, "
               "ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF, SEQINNODE, "
               "MMSVARNAME) VALUES (2002, '保护动作', 1, 1, 1, 0, 1, 1, 100, 10, 1, 2, 0, 0, 0, "
               "0, 0, 0, 2, 'TPL_IEDPROT/PTRC1$ST$Tr$general')")
        << QStringLiteral(
               "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
               "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
               "CONTROLTYPE, OPERTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, "
               "NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, MMSVARNAME) "
               "VALUES (3001, '断路器SBOw遥控', 1, 1, 1, 1, 100, 10, 1, 1, 0, 1, 1, 0, 1, 1, 0, "
               "0, 0, 'TPL_IEDCTRL/CSWI1$CO$Pos$SBOw')")
        << QStringLiteral(
               "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
               "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
               "CONTROLTYPE, OPERTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, "
               "NEEDCHECKSTATE, NEEDWFCHECK, YKALLOWSTOP, MMSVARNAME) "
               "VALUES (3002, '复归直控', 1, 1, 1, 1, 100, 10, 2, 2, 0, 0, 1, 0, 2, 2, 0, 0, 0, "
               "'TPL_IEDCTRL/GGIO1$CO$SPCSO1$Oper')")
        << QStringLiteral(
               "INSERT INTO RCBTABLE61850 (ID, MODELID, LDNAME, RCBNAME, DATASETNAME) "
               "VALUES (1, 10, 'TPL_IEDPROT', 'LLN0$BR$brcbTrip01', 'TPL_IEDPROT/LLN0$dsTrip')")
        << QStringLiteral(
               "INSERT INTO VARASSOCTABLE61850 (ID, SCADALINKID, DEVICEID, MODELID, APPDATATYPE, "
               "MMSVARNAME, MMSDATATYPE, DATASETNAME, MMSLEVEL) "
               "VALUES (1, 1001, 100, 10, 1, 'TPL_IEDMEAS/MMXU1$MX$PhV$phsA$cVal$mag$f', "
               "3, 'TPL_IEDPROT/LLN0$dsTrip', '1,0,1,1,1')")
        << QStringLiteral(
               "INSERT INTO VARASSOCTABLE61850 (ID, SCADALINKID, DEVICEID, MODELID, APPDATATYPE, "
               "MMSVARNAME, MMSDATATYPE, DATASETNAME, MMSLEVEL) "
               "VALUES (2, 2001, 100, 10, 2, 'TPL_IEDPROT/XCBR1$ST$Pos$stVal', "
               "16, 'TPL_IEDPROT/LLN0$dsTrip', '2,0,1')")
        << QStringLiteral(
               "INSERT INTO SOEASSOCTABLE61850 (ID, SCADALINKID, DEVICEID, MODELID, DATASETNAME, "
               "STATEIDX, STVALLEVEL, QLEVEL, TLEVEL) "
               "VALUES (1, 2001, 100, 10, 'TPL_IEDPROT/LLN0$dsTrip', 0, '2,0,1', '2,0,2', '2,0,3')")
        << QStringLiteral(
               "INSERT INTO SOEASSOCTABLE61850 (ID, SCADALINKID, DEVICEID, MODELID, DATASETNAME, "
               "STATEIDX, STVALLEVEL, QLEVEL, TLEVEL) "
               "VALUES (2, 2002, 100, 10, 'TPL_IEDPROT/LLN0$dsTrip', 0, '3,0,1', '3,0,2', '3,0,3')");
    for (int i = 0; i < sqls.size(); ++i) {
        if (!db.exec(sqls.at(i), &err)) {
            std::fprintf(stderr, "%s: SQL 失败(%d): %s\n", kProgram, i, err.toUtf8().constData());
            return false;
        }
    }
    db.close();
    return true;
}

QByteArray buildSampleAnalogStruct(float val, const QByteArray& qualHex, qint64 tMs)
{
    // cVal { mag { f } } -> 1,1,1; q; t
    QVector<QByteArray> mag;
    mag.append(encodeMmsFloat32(val));
    QVector<QByteArray> cVal;
    cVal.append(encodeMmsStructure(mag));
    QVector<QByteArray> doStruct;
    doStruct.append(encodeMmsStructure(cVal));
    doStruct.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    doStruct.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(doStruct);
}

QByteArray buildSampleDbposStruct(const QByteArray& dbposHex, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> doStruct;
    doStruct.append(encodeMmsBitString(QByteArray::fromHex(dbposHex), 6));
    doStruct.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    doStruct.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(doStruct);
}

QByteArray buildSampleSpsStruct(bool v, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> doStruct;
    doStruct.append(encodeMmsBool(v));
    doStruct.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    doStruct.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(doStruct);
}

void runEndToEnd()
{
    QTemporaryDir tempDir;
    check(tempDir.isValid(), "创建临时目录");
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("iec61850_e2e.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("iec61850_e2e.ini"));
    const QString entryDir = QDir(tempDir.path()).filePath(QStringLiteral("entryids"));
    check(prepareSqliteFixture(iniPath, dbPath, entryDir), "准备 SQLite 61850 夹具");

    // 场景 1：ConfigPortSource 自动发现无端口 61850 装置 + IEDNameReplace
    ConfigPortSource source(iniPath);
    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    QString err;
    check(source.loadChannels(&ports, &forwards, &err), "ConfigPortSource 装载 61850 夹具");
    check(ports.size() == 1 && ports.at(0).kind == PortKind::Iec61850
              && ports.at(0).port.PORTID == -101,
          "场景1: 无 CFGCOMMPORT 的 UNITTYPE=6 装置合成负 PORTID=-(UNITID+1)=-101");
    if (ports.isEmpty()) {
        return;
    }
    const PortConfig cfg = ports.at(0);
    check(cfg.iec61850.rcbs.size() == 1
              && cfg.iec61850.rcbs.at(0).ldName == QStringLiteral("IED_A_PROT")
              && cfg.iec61850.rcbs.at(0).dataSetName == QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
          "场景1: RCB LDNAME/DATASETNAME 完成 SERVERNAME61850->IEDNAME 替换");
    check(cfg.iec61850.controls.size() == 2
              && cfg.iec61850.controls.at(0).mmsVarName
                     == QStringLiteral("IED_A_CTRL/CSWI1$CO$Pos$SBOw"),
          "场景1: RTCONTROL.MMSVARNAME 完成 IEDNAME 替换");

    // 初始化进程内实时库
    arp::rtdb::RtdbMng& rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 64;
    cap.digitalPoints = 64;
    cap.powerPoints = 16;
    cap.ycQueue = 256;
    cap.yxQueue = 256;
    cap.soeQueue = 256;
    cap.controlResultQueue = 64;
    cap.controlDownQueue = 64;
    check(rtdb.open(cap) == arp::rtdb::kOk, "初始化进程内实时库");
    RtdbSink sink(&rtdb);

    // 场景 2：A/B 双网独立建链 + RCB 尾号改写 + 7 步使能（首次无 EntryID）
    MemoryByteTransport clientA;
    MemoryByteTransport serverA;
    MemoryByteTransport::pair(&clientA, &serverA);
    MemoryByteTransport clientB;
    MemoryByteTransport serverB;
    MemoryByteTransport::pair(&clientB, &serverB);
    SimIedSide iedA(&serverA);
    SimIedSide iedB(&serverB);
    serverA.open();
    serverB.open();

    Iec61850PortChannel channel(cfg, &sink);
    channel.setTransports(&clientA, &clientB);

    QVector<QByteArray> observedFrames;
    QObject::connect(&channel, &PortChannel::trafficObserved,
                     [&observedFrames](bool, int, const QByteArray& bytes) {
                         observedFrames.append(bytes);
                     });
    QVector<QPair<int, int>> ctrlResults;
    QObject::connect(&channel, &PortChannel::controlFinished,
                     [&ctrlResults](qint64, int step, int result) {
                         ctrlResults.append(qMakePair(step, result));
                     });

    check(channel.start(&err), "启动 Iec61850PortChannel");
    pumpEvents(80);
    check(channel.linkState() == LinkStateUp, "场景2: 双网握手并完成 RCB 使能后链路 Up");
    check(iedA.writtenItems.size() == 7
              && iedA.writtenItems.contains(QStringLiteral("IED_A_PROT/LLN0$BR$brcbTrip01$RptEna"))
              && iedA.writtenItems.contains(QStringLiteral("IED_A_PROT/LLN0$BR$brcbTrip01$GI")),
          "场景2: A 网使用尾号 01 完成 7 步使能");
    check(iedA.writtenRawValues.value(QStringLiteral("IED_A_PROT/LLN0$BR$brcbTrip01$OptFlds"))
              == QByteArray::fromHex("067BC0"),
          "场景2: OptFlds 写入 10 位完整掩码 0x7BC0（含 TimeOfEntry/DataSet/ConfRev）");
    check(iedB.writtenItems.size() == 7
              && iedB.writtenItems.contains(QStringLiteral("IED_A_PROT/LLN0$BR$brcbTrip02$RptEna"))
              && iedB.writtenItems.contains(QStringLiteral("IED_A_PROT/LLN0$BR$brcbTrip02$GI")),
          "场景2: B 网使用尾号 02 完成独立 7 步使能");

    // 场景 8：验证报文监视层对 61850 帧的逐字段解析
    bool parsedAny61850 = false;
    for (int i = 0; i < observedFrames.size(); ++i) {
        const arp::proto_debug::FrameFields ff = arp::proto_debug::parseFrameFields(
            arp::proto_debug::FrameProtocol::Iec61850, observedFrames.at(i), true);
        if (ff.ok && ff.protocol == QStringLiteral("IEC 61850")) {
            parsedAny61850 = true;
            break;
        }
    }
    check(parsedAny61850, "场景8: proto_debug 逐字段解析 61850 真实流量帧成功");

    // 场景 3：GI 报告刷新断面但不入 SOE 队列（防 GI SOE 风暴）
    const qint64 tGi = 1730001000100LL;
    const QByteArray eid1 = QByteArray::fromHex("00000000000000A1");
    QVector<QByteArray> giVals;
    giVals.append(buildSampleAnalogStruct(110.25f, "0000", tGi));      // idx 0: 遥测 1001
    giVals.append(buildSampleDbposStruct("80", "0000", tGi));          // idx 1: Dbpos 10b->1(合)
    giVals.append(buildSampleSpsStruct(true, "0000", tGi));            // idx 2: 单点 1
    QVector<quint8> giReasons;
    giReasons << kReasonGi << kReasonGi << kReasonGi;
    // Inclusion 3 bits = 11100000 = 0xE0, unused = 5
    iedA.sendReport(QStringLiteral("BR01_brcbTrip01"), QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                    eid1, QByteArray::fromHex("E0"), 5, giVals, giReasons);
    pumpEvents(40);

    arp::rtdb::AnalogValue ycVal;
    arp::rtdb::DigitalValue yxPos;
    check(rtdb.readYc(1001, &ycVal) && std::fabs(ycVal.REALVALUE - 110.25) < 1e-3
              && ycVal.STATUS == 0,
          "场景3: GI 报告更新遥测 1001=110.25 品质 0");
    check(rtdb.readYx(2001, &yxPos) && yxPos.REALVALUE == 1.0 && yxPos.STATUS == 0,
          "场景3: GI 报告更新双点遥信 2001(Dbpos 10b->1 合)");
    arp::rtdb::SoeValue soeOut;
    check(!rtdb.popSoe(&soeOut), "场景3: GI 报告不写 SOE（防 GI SOE 风暴）");

    // 场景 3b + 场景 4：dchg 报告写 Dbpos 中间态(00b->2) + 13 位品质(Substituted 0x20)，且 A/B 双网重发去重
    arp::rtdb::DigitalValue yxDrain;
    while (rtdb.popYx(&yxDrain)) {
    }
    const qint64 tDchg = 1730001002345LL;
    const QByteArray eid2 = QByteArray::fromHex("00000000000000A2");
    QVector<QByteArray> dchgVals;
    dchgVals.append(buildSampleDbposStruct("00", "0020", tDchg));  // idx 1: 00b->2(中间态), SB=0x20
    QVector<quint8> dchgReasons;
    dchgReasons << kReasonDchg;
    // Inclusion bit 1 = 01000000 = 0x40, unused = 5
    iedA.sendReport(QStringLiteral("BR01_brcbTrip01"), QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                    eid2, QByteArray::fromHex("40"), 5, dchgVals, dchgReasons);
    iedB.sendReport(QStringLiteral("BR02_brcbTrip02"), QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                    eid2, QByteArray::fromHex("40"), 5, dchgVals, dchgReasons);
    pumpEvents(40);

    check(rtdb.readYx(2001, &yxPos) && yxPos.REALVALUE == 2.0 && (yxPos.STATUS & 0x20) != 0
              && (yxPos.STATUS & 0x80) != 0,
          "场景3: dchg 报告更新 Dbpos 中间态(2) 同时置 IV(0x80) 与 SB(0x20)");
    check(rtdb.popYx(&yxDrain) && yxDrain.YXSIGNALID == 2001 && !rtdb.popYx(&yxDrain),
          "场景4: A/B 双网重复 dchg 仅向 kQueueYx 入队一次");
    check(rtdb.popSoe(&soeOut) && soeOut.YXSIGNALID == 2001 && soeOut.REALVALUE == 2.0
              && soeOut.CURRENTTIMETAG == tDchg,
          "场景3/4: dchg 报告正确入 SOE 队列");
    check(!rtdb.popSoe(&soeOut), "场景4: A/B 双网重复 dchg SOE 去重成功");

    // 场景 3c（COMM-02 回归）：Report 含 AccessResult::failure [0] 时按无效品质处理且不左移后续成员。
    {
        const qint64 tFail1 = tDchg + 100;
        QVector<QByteArray> failVals1;
        failVals1.append(encodeMmsAccessFailure(10));                    // idx 0: 遥测 1001 访问失败
        failVals1.append(buildSampleDbposStruct("40", "0000", tFail1));  // idx 1: Dbpos 01b->0(分)
        failVals1.append(buildSampleSpsStruct(false, "0000", tFail1));   // idx 2: 单点 2002->0
        QVector<quint8> failReasons1;
        failReasons1 << kReasonGi << kReasonGi << kReasonGi;
        iedA.sendReport(QStringLiteral("BR01_brcbTrip01"), QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                        eid2, QByteArray::fromHex("E0"), 5, failVals1, failReasons1);
        pumpEvents(40);

        arp::rtdb::AnalogValue ycAfter;
        arp::rtdb::DigitalValue yx2001After;
        arp::rtdb::DigitalValue yx2002After;
        check(rtdb.readYc(1001, &ycAfter) && (ycAfter.STATUS & 0x80) != 0,
              "COMM-02: idx 0 AccessResult::failure 将遥测 1001 置无效品质");
        check(rtdb.readYx(2001, &yx2001After) && yx2001After.REALVALUE == 0.0
                  && yx2001After.STATUS == 0,
              "COMM-02: idx 1 遥信 2001 未受 idx 0 失败影响，准确更新为分位(0)且品质正常");
        check(rtdb.readYx(2002, &yx2002After) && yx2002After.REALVALUE == 0.0
                  && yx2002After.STATUS == 0,
              "COMM-02: idx 2 遥信 2002 未左移丢失，准确更新为 0 且品质正常");

        // 反向验证：idx 1（SOE 绑定双点遥信 2001）访问失败，idx 0 与 idx 2 正常刷新。
        const qint64 tFail2 = tDchg + 200;
        QVector<QByteArray> failVals2;
        failVals2.append(buildSampleAnalogStruct(333.5f, "0000", tFail2));  // idx 0: 遥测 1001=333.5
        failVals2.append(encodeMmsAccessFailure(3));                         // idx 1: 遥信 2001 失败
        failVals2.append(buildSampleSpsStruct(true, "0000", tFail2));        // idx 2: 单点 2002->1
        iedA.sendReport(QStringLiteral("BR01_brcbTrip01"), QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                        eid2, QByteArray::fromHex("E0"), 5, failVals2, failReasons1);
        pumpEvents(40);

        check(rtdb.readYc(1001, &ycAfter) && std::fabs(ycAfter.REALVALUE - 333.5) < 1e-3
                  && ycAfter.STATUS == 0,
              "COMM-02: idx 0 遥测 1001 恢复为 333.5 且品质正常");
        check(rtdb.readYx(2001, &yx2001After) && (yx2001After.STATUS & 0x80) != 0,
              "COMM-02: idx 1 SOE 遥信 2001 访问失败置无效品质");
        check(rtdb.readYx(2002, &yx2002After) && yx2002After.REALVALUE == 1.0
                  && yx2002After.STATUS == 0,
              "COMM-02: idx 2 遥信 2002 未受 idx 1 失败影响，准确更新为 1 且品质正常");
    }

    // 场景 6：SBOw 未选执行拒控(NotSelected)、选择->执行成功、Direct 直控成功、LastApplError 否定确认
    const ControlBinding* b3001 = channel.findControl(3001);
    const ControlBinding* b3002 = channel.findControl(3002);
    check(b3001 != nullptr && b3002 != nullptr, "场景6: 找到 SBOw(3001) 与 Direct(3002) 控制绑定");
    arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
    cmd.CTRLSIGNALID = 3001;
    cmd.CONTROLTYPE = arp::scada::control_type::DoublePoint;
    cmd.OPERTYPE = arp::scada::oper_type::Close;
    cmd.controlStep = arp::scada::control_phase::Executing;
    ctrlResults.clear();
    check(channel.handleCommand(*b3001, cmd), "场景6: 未先选择直接执行 SBOw");
    pumpEvents(40);
    check(ctrlResults.size() == 1
              && ctrlResults.at(0).first == arp::scada::control_phase::Executing
              && ctrlResults.at(0).second == arp::scada::control_result::NotSelected,
          "场景6: SBOw 未先选择直接执行被回报 NotSelected");

    cmd.controlStep = arp::scada::control_phase::Selected;
    ctrlResults.clear();
    check(channel.handleCommand(*b3001, cmd), "场景6: 发出 SBOw 选择");
    pumpEvents(40);
    check(ctrlResults.size() == 1
              && ctrlResults.at(0).first == arp::scada::control_phase::Selected
              && ctrlResults.at(0).second == arp::scada::control_result::Success,
          "场景6: SBOw 选择写 $SBOw 成功确认");

    cmd.controlStep = arp::scada::control_phase::Executing;
    ctrlResults.clear();
    check(channel.handleCommand(*b3001, cmd), "场景6: 发出 SBOw 执行");
    pumpEvents(40);
    check(ctrlResults.size() == 1
              && ctrlResults.at(0).first == arp::scada::control_phase::Executing
              && ctrlResults.at(0).second == arp::scada::control_result::Success
              && iedA.writtenItems.contains(QStringLiteral("IED_A_CTRL/CSWI1$CO$Pos$Oper")),
          "场景6: SBOw 执行改写 $Oper 成功");

    // Direct 直控 + LastApplError 拒绝
    cmd.CTRLSIGNALID = 3002;
    cmd.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    cmd.controlStep = arp::scada::control_phase::Idle;
    iedA.m_rejectNextOper = true;
    iedB.m_rejectNextOper = true;
    ctrlResults.clear();
    check(channel.handleCommand(*b3002, cmd), "场景6: 发出直控（模拟 LastApplError 拒绝）");
    pumpEvents(40);
    check(ctrlResults.size() == 1
              && ctrlResults.at(0).second == arp::scada::control_result::Rejected,
          "场景6: LastApplError 正确回报 Rejected");

    // 场景 7：A 网选择 SBOw 后 A 网断开，执行必须回报 NotSelected 且禁止跨网在 B 网发送 $Oper；
    // 同时 B 网继续保活收报，双网全断后所有点品质置 IV(0x80)。
    cmd.CTRLSIGNALID = 3001;
    cmd.CONTROLTYPE = arp::scada::control_type::DoublePoint;
    cmd.OPERTYPE = arp::scada::oper_type::Close;
    cmd.controlStep = arp::scada::control_phase::Selected;
    ctrlResults.clear();
    check(channel.handleCommand(*b3001, cmd), "场景7a: 双网在线时在 A 网发起 SBOw 选择");
    pumpEvents(40);
    check(ctrlResults.size() == 1
              && ctrlResults.at(0).second == arp::scada::control_result::Success,
          "场景7a: A 网 SBOw 选择成功");

    serverA.close();
    clientA.close();
    pumpEvents(40);
    check(channel.linkState() == LinkStateUp, "场景7: A 网断开后 B 网保活，链路仍为 Up");

    cmd.controlStep = arp::scada::control_phase::Executing;
    ctrlResults.clear();
    check(channel.handleCommand(*b3001, cmd), "场景7a: A 网断开后对原选择点尝试执行");
    pumpEvents(40);
    check(ctrlResults.size() == 1
              && ctrlResults.at(0).second == arp::scada::control_result::NotSelected
              && !iedB.writtenItems.contains(QStringLiteral("IED_A_CTRL/CSWI1$CO$Pos$Oper")),
          "场景7a: A 网断开自动作废 SBOw 选择，拒绝跨 B 网盲发 $Oper");
    QVector<QByteArray> bVals;
    bVals.append(buildSampleAnalogStruct(221.5f, "0000", tDchg + 1000));
    QVector<quint8> bReasons;
    bReasons << kReasonDchg;
    iedB.sendReport(QStringLiteral("BR02_brcbTrip02"), QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                    QByteArray::fromHex("00000000000000A3"), QByteArray::fromHex("80"), 5, bVals,
                    bReasons);
    pumpEvents(40);
    check(rtdb.readYc(1001, &ycVal) && std::fabs(ycVal.REALVALUE - 221.5) < 1e-3,
          "场景7: 仅 B 网在线时正常接收更新遥测 1001=221.5");

    serverB.close();
    clientB.close();
    pumpEvents(40);
    check(rtdb.readYc(1001, &ycVal) && (ycVal.STATUS & 0x80) != 0
              && rtdb.readYx(2001, &yxPos) && (yxPos.STATUS & 0x80) != 0,
          "场景7: 双网全断后遥测与遥信品质全部置 IV(0x80)");
    channel.stop();

    // 场景 5：EntryID 原子落盘文件存在，新通道重启后自动把持久化 EntryID 作为第 6 步写回设备！
    const QString eidFile = QDir(entryDir).filePath(QStringLiteral("unit_100_entryids.dat"));
    check(QFile::exists(eidFile), "场景5: EntryID 原子落盘文件已生成");

    MemoryByteTransport clientA2;
    MemoryByteTransport serverA2;
    MemoryByteTransport::pair(&clientA2, &serverA2);
    MemoryByteTransport clientB2;
    MemoryByteTransport serverB2;
    MemoryByteTransport::pair(&clientB2, &serverB2);
    SimIedSide iedA2(&serverA2);
    SimIedSide iedB2(&serverB2);
    serverA2.open();
    serverB2.open();

    // P1-4 回归：给 61850 遥测点 1001 挂工程量换算系数，验证报告解码后写入换算值。
    PortConfig cfg2 = cfg;
    for (int i = 0; i < cfg2.points.size(); ++i) {
        if (cfg2.points.at(i).role == arp::protocol::RoleAnalog
            && cfg2.points.at(i).signalId == 1001) {
            cfg2.points[i].analogTimesPara = 2.0;
            cfg2.points[i].analogAddPara = 1.0;
            cfg2.points[i].analogPtOrCt = 5.0;
        }
    }
    // 将单点遥信 2002 的品质绑定设为 DA 级独立 FCDA #4（'4,0'），验证纯 qchg 报告消费 m_lastDigital61850Val 缓存。
    for (int i = 0; i < cfg2.iec61850.soes.size(); ++i) {
        if (cfg2.iec61850.soes.at(i).scadaLinkId == 2002) {
            cfg2.iec61850.soes[i].qLevel = QStringLiteral("4,0");
        }
    }
    Iec61850PortChannel channel2(cfg2, &sink);
    channel2.setTransports(&clientA2, &clientB2);
    check(channel2.start(&err), "场景5: 启动重启后的新通道");
    pumpEvents(80);
    const QString aEntryKey = QStringLiteral("IED_A_PROT/LLN0$BR$brcbTrip01$EntryID");
    check(iedA2.writtenItems.size() == 8 && iedA2.writtenItems.contains(aEntryKey)
              && iedA2.writtenRawValues.value(aEntryKey) == eid2,
          "场景5: 重启后自动从落盘文件载入 EntryID 并执行 8 步断点续传写入");
    {
        const qint64 tEng = 1730001006000LL;
        QVector<QByteArray> engVals;
        engVals.append(buildSampleAnalogStruct(10.0f, "0000", tEng));
        QVector<quint8> engReasons;
        engReasons << kReasonGi;
        iedA2.sendReport(QStringLiteral("BR01_brcbTrip01"),
                         QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                         QByteArray::fromHex("00000000000000A3"),
                         QByteArray::fromHex("80"), 7, engVals, engReasons);
        pumpEvents(40);
        arp::rtdb::AnalogValue engYc;
        check(rtdb.readYc(1001, &engYc) && std::fabs(engYc.REALVALUE - 105.0) < 1e-3,
              "场景5b: IEC 61850 遥测统一应用 RTANALOG 工程量换算 (10*2+1)*5=105");
    }

    // COMM-09 回归：(1) 缺省 checkBits 为 0x00（不硬编码强启 0x03 同期检定），且可按配置设 0x02/0x03；
    // (2) 过期的乱序报告被 acceptReportTime() 拒收前绝不污染 m_lastDigital61850Val/Quality 缓存；
    // (3) 控制超时同步取消底层在途 MMS 请求，迟到回执被丢弃不再产生重复 ControlResult。
    {
        // 先发新时标 tNew 使单点遥信 2002=1，再发倒退超过容忍窗的旧时标 tStale(2002=0)，随后发仅 qchg(检修位) 新报告：
        // 2002 的值必须保持 1.0，不得被拒收的陈旧报告污染成 0.0！
        const qint64 tNew = 1730002000000LL;
        QVector<QByteArray> valsNew;
        valsNew.append(buildSampleSpsStruct(true, "0000", tNew));
        QVector<quint8> rsnDchg;
        rsnDchg << kReasonDchg;
        iedA2.sendReport(QStringLiteral("BR01_brcbTrip01"),
                         QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                         QByteArray::fromHex("00000000000000B1"),
                         QByteArray::fromHex("20"), 5, valsNew, rsnDchg);
        pumpEvents(40);
        arp::rtdb::DigitalValue yx2002;
        check(rtdb.readYx(2002, &yx2002) && yx2002.REALVALUE == 1.0,
              "COMM-09: 新时标报告将单点遥信 2002 置 1");

        const qint64 tStale = tNew - 120000;  // 倒退 120s > kReportTimeBacktrackToleranceMs(5s)
        QVector<QByteArray> valsStale;
        valsStale.append(buildSampleSpsStruct(false, "0000", tStale));
        iedA2.sendReport(QStringLiteral("BR01_brcbTrip01"),
                         QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                         QByteArray::fromHex("00000000000000B2"),
                         QByteArray::fromHex("20"), 5, valsStale, rsnDchg);
        pumpEvents(40);

        // 仅含 DA 级品质 FCDA #4（inclusionBits=0x10 -> bit3 -> FCDA index 3 -> 1-based '4'）的纯 qchg 报告：
        QVector<QByteArray> valsQchg;
        valsQchg.append(encodeMmsBitString(QByteArray::fromHex("0010"), 3));  // Test=0x100
        QVector<quint8> rsnQchg;
        rsnQchg << kReasonQchg;
        iedA2.sendReport(QStringLiteral("BR01_brcbTrip01"),
                         QStringLiteral("IED_A_PROT/LLN0$dsTrip"),
                         QByteArray::fromHex("00000000000000B3"),
                         QByteArray::fromHex("10"), 4, valsQchg, rsnQchg);
        pumpEvents(40);
        check(rtdb.readYx(2002, &yx2002) && yx2002.REALVALUE == 1.0
                  && (yx2002.STATUS & 0x100) != 0,
              "COMM-09: 被 acceptReportTime 拒收的陈旧报告绝不污染值缓存（后续仅 qchg 报告仍保持 1.0）");
    }
    channel2.stop();

    // 验证缺省 checkBits=0x00 与控制超时取消底层在途请求 + 丢弃迟到回执。
    {
        MemoryByteTransport clientA3;
        MemoryByteTransport serverA3;
        MemoryByteTransport::pair(&clientA3, &serverA3);
        SimIedSide iedA3(&serverA3);
        serverA3.open();

        PortConfig cfg3 = cfg;
        cfg3.binding.doubleNet = 0;
        cfg3.binding.bDoubleNet = 0;
        cfg3.port.net.PARANETADDRB.clear();
        cfg3.controlTimeoutMs = 120;
        Iec61850PortChannel channel3(cfg3, &sink);
        QObject::connect(&channel3, &PortChannel::controlFinished,
                         [&ctrlResults](qint64, int step, int res) {
                             ctrlResults.append(qMakePair(step, res));
                         });
        channel3.setTransports(&clientA3, nullptr);
        check(channel3.start(&err), "COMM-09: 启动短控制超时通道");
        pumpEvents(80);

        const ControlBinding* cbDirect = channel3.findControl(3002);
        check(cbDirect != nullptr, "COMM-09: 找到直控点 3002");
        arp::rtdb::CommandValue c3 = arp::rtdb::CommandValue::empty();
        c3.CTRLSIGNALID = 3002;
        c3.CONTROLTYPE = arp::scada::control_type::SinglePoint;
        c3.OPERTYPE = arp::scada::oper_type::Close;
        c3.controlStep = arp::scada::control_phase::Idle;

        // 第一次直控：对端立即应答，核对缺省 Check BitString 为 0x00（非硬编码 0xC0/0x03）。
        ctrlResults.clear();
        check(channel3.handleCommand(*cbDirect, c3), "COMM-09: 下发缺省 checkBits 直控");
        pumpEvents(40);
        const BerNode operNode =
            iedA3.writtenNodes.value(QStringLiteral("IED_A_CTRL/GGIO1$CO$SPCSO1$Oper"));
        QByteArray chkBits;
        int chkUnused = 0;
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && operNode.children.size() == 6
                  && operNode.children.at(5).asBitString(&chkBits, &chkUnused)
                  && chkUnused == 6 && chkBits.size() == 1
                  && static_cast<quint8>(chkBits.at(0)) == 0x00,
              "COMM-09: 缺省 Check BitString 为 0x00（不硬编码强启同期检定）");

        // 第二次直控：对端挂起不回包，等待 120ms 控制超时 -> 迟到回包到达不得产生第二条回执，且后续新控制立即可发！
        ctrlResults.clear();
        iedA3.m_holdNextOper = true;
        check(channel3.handleCommand(*cbDirect, c3), "COMM-09: 下发将超时的直控");
        pumpEvents(220);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Timeout,
              "COMM-09: 120ms 后准时上报控制 Timeout");
        iedA3.sendLateWriteResponse(iedA3.m_heldInvokeId, true);
        pumpEvents(40);
        check(ctrlResults.size() == 1,
              "COMM-09: 超时后迟到的 MMS WriteResponse 被安全丢弃，不产生幽灵重复回执");
        check(channel3.handleCommand(*cbDirect, c3), "COMM-09: 超时清理后立即可发下一条直控");
        pumpEvents(40);
        check(ctrlResults.size() == 2
                  && ctrlResults.at(1).second == arp::scada::control_result::Success,
              "COMM-09: 超时取消底层请求后下一条直控正常执行成功");
        channel3.stop();
    }

    // 场景 9：61850 Tcmd 2-bit 步调节编码、归一化/浮点设点编码、以及 >1024 字节 COTP DT 分段重组。
    {
        const QByteArray tcmdRaw = encodeMmsControlStruct(false, 3, 2.0, 2, QByteArray("arp3000"),
                                                          1, 1730001005000LL, false, 0x03, false);
        BerNode tcmdNode;
        int consumed = 0;
        check(BerReader::decode(tcmdRaw, &tcmdNode, &consumed) && !tcmdNode.children.isEmpty(),
              "场景9: Tcmd 步调节控制结构 BER 解码成功");
        QByteArray tcmdBits;
        int tcmdUnused = 0;
        check(tcmdNode.children.at(0).asBitString(&tcmdBits, &tcmdUnused) && tcmdUnused == 6
                  && tcmdBits.size() == 1 && static_cast<quint8>(tcmdBits.at(0)) == 0x80,
              "场景9: Tcmd Higher(2) 正确编码为 2-bit BitString(0x80, unused=6)");

        const QByteArray spRaw = encodeMmsControlStruct(false, 2, 0.5, 2, QByteArray("arp3000"),
                                                        2, 1730001005000LL, false, 0x03, false);
        BerNode spNode;
        check(BerReader::decode(spRaw, &spNode, &consumed) && !spNode.children.isEmpty()
                  && !spNode.children.at(0).children.isEmpty(),
              "场景9: 设点 AnalogueValue 结构 BER 解码成功");
        double spFloat = 0.0;
        check(spNode.children.at(0).children.at(0).asFloat32(&spFloat)
                  && std::fabs(spFloat - 0.5) < 1e-4,
              "场景9: 归一化/浮点设点编码为 Float32(0.5) 不再整数截断为 0");

        QByteArray bigSpdu(3000, '\0');
        for (int i = 0; i < bigSpdu.size(); ++i) {
            bigSpdu[i] = static_cast<char>((i * 37 + 11) & 0xFF);
        }
        const QVector<QByteArray> segFrames = encodeSegmentedTpktCotpDt(bigSpdu, 1024);
        OsiTpktFramer framer;
        for (int i = 0; i < segFrames.size(); ++i) {
            framer.feed(segFrames.at(i));
        }
        QByteArray reassembled;
        QByteArray frame;
        int segCount = 0;
        bool sawEot = false;
        while (framer.takeFrame(&frame)) {
            CotpPdu pdu;
            if (frame.size() <= 4 || !decodeCotp(frame.mid(4), &pdu) || pdu.type != CotpDt) {
                break;
            }
            reassembled.append(pdu.payload);
            ++segCount;
            if (pdu.eot) {
                sawEot = true;
            }
        }
        check(segFrames.size() >= 3 && segCount == segFrames.size() && sawEot
                  && reassembled == bigSpdu,
              "场景9: 3000 字节 SPDU 经 COTP DT 多段分段与 TPKT 解帧重组完整一致");
    }

    rtdb.close();
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgram, "用法：arp_front_iec61850_check [--help | --version]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QCoreApplication app(argc, argv);
    runEndToEnd();
    std::printf("%s: 通过 %d / %d 项\n", kProgram, gTotal - gFailed, gTotal);
    return gFailed == 0 ? 0 : 1;
}
