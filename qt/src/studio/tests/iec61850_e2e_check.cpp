// arp_studio_iec61850_e2e_check：从多 IED .scd/.cid/.icd 样板导入 -> 装置实例化 -> 全库校验 ->
// SeqStore/FepBundle -> ConfigPortSource -> Iec61850PortChannel 实收报告与控令端到端回归自检
// （ctest 名 studio_iec61850_e2e）。

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/front/config_port_source.h"
#include "arp/front/fep_bundle.h"
#include "arp/front/iec61850_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/ber_codec.h"
#include "arp/protocol/mms_pdu.h"
#include "arp/protocol/osi_tpkt.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/seqctrl/seq_store.h"
#include "arp/studio/message_log.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "arp/ui/session.h"
#include "database_pages.h"
#include "unit_model.h"

#include <QtCore/QDir>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QObject>
#include <QtCore/QPair>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtWidgets/QApplication>

#include <cmath>
#include <cstdio>

namespace {

using namespace arp::front;
using namespace arp::protocol;
using namespace arp::studio;

const char kProgram[] = "arp_studio_iec61850_e2e_check";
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

void pumpEvents(int ms = 35)
{
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, SLOT(quit()));
    loop.exec();
}

// 从 COTP CR 帧中提取 0xC2（Called/Remote TSEL）原始字节。
QByteArray extractCotpRemoteTsel(const QByteArray& tpktPayload)
{
    if (tpktPayload.size() < 7) {
        return QByteArray();
    }
    const int li = static_cast<quint8>(tpktPayload.at(0));
    const int headerLen = li + 1;
    if (headerLen > tpktPayload.size()) {
        return QByteArray();
    }
    int pos = 7;
    while (pos + 2 <= headerLen) {
        const quint8 code = static_cast<quint8>(tpktPayload.at(pos++));
        const int len = static_cast<quint8>(tpktPayload.at(pos++));
        if (pos + len > headerLen) {
            break;
        }
        if (code == 0xC2) {
            return tpktPayload.mid(pos, len);
        }
        pos += len;
    }
    return QByteArray();
}

// 进程内仿真 MMS IED：捕获 COTP TSEL，响应 AARQ、GetNameList、Read($NumOfSG/$ActSG)、Write，
// 并支持发送普通报告与带 Segmentation(OptFld 0x0040) 的多段报告。
class SimE2eIed : public QObject {
public:
    explicit SimE2eIed(MemoryByteTransport* transport, QObject* parent = nullptr)
        : QObject(parent)
        , numOfSg(6)
        , actSg(1)
        , m_transport(transport)
    {
        connect(m_transport, &ByteTransport::bytesReceived, this,
                [this](const QByteArray& data) { onBytes(data); });
    }

    QByteArray observedRemoteTsel;
    QStringList writtenItems;
    QStringList readItems;
    QHash<QString, QByteArray> writtenRawValues;
    QHash<QString, BerNode> writtenNodes;
    quint32 numOfSg;
    quint32 actSg;

    void sendReport(const QString& rptId, const QString& dataSetRef, const QByteArray& entryId,
                    const QByteArray& inclusionBits, int incUnused,
                    const QVector<QByteArray>& values, const QVector<quint8>& reasons,
                    bool segmented = false, int subSeqNum = 0, bool moreSegmentsFollow = false)
    {
        QVector<QByteArray> items;
        items.append(encodeMmsVisibleString(rptId));
        quint16 optMask = kOptFldSeqNum | kOptFldReasonCode | kOptFldDataSet | kOptFldEntryId
                          | kOptFldConfRev;
        if (segmented) {
            optMask |= kOptFldSegmentation;
        }
        QByteArray optBytes(2, '\0');
        optBytes[0] = static_cast<char>((optMask >> 8) & 0xFF);
        optBytes[1] = static_cast<char>(optMask & 0xFF);
        items.append(encodeMmsBitString(optBytes, 6));
        items.append(encodeMmsUnsigned(1));
        items.append(encodeMmsVisibleString(dataSetRef));
        items.append(encodeMmsOctetString(entryId));
        items.append(encodeMmsUnsigned(1));
        if (segmented) {
            items.append(encodeMmsUnsigned(static_cast<quint64>(subSeqNum)));
            items.append(encodeMmsBool(moreSegmentsFollow));
        }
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
            const QByteArray tpktBody = frame.mid(4);
            CotpPdu cotp;
            if (!decodeCotp(tpktBody, &cotp)) {
                continue;
            }
            if (cotp.type == CotpCr) {
                observedRemoteTsel = extractCotpRemoteTsel(tpktBody);
                m_transport->write(encodeTpkt(encodeCotpCc(m_osi, cotp.srcRef, 0x0020)));
                continue;
            }
            if (cotp.type != CotpDt) {
                continue;
            }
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
                names << QStringLiteral("BAY01_IEDMEAS") << QStringLiteral("BAY01_IEDPROT");
                const QByteArray resp = encodeMmsGetNameListResponse(req.invokeId, names, false);
                m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(resp), true)));
            } else if (req.serviceTag == MmsServiceRead) {
                const QString full = req.domainId + QLatin1Char('/') + req.itemId;
                readItems.append(full);
                QVector<QByteArray> vals;
                if (req.itemId.endsWith(QStringLiteral("$NumOfSG"))) {
                    vals.append(encodeMmsUnsigned(numOfSg));
                } else if (req.itemId.endsWith(QStringLiteral("$ActSG"))) {
                    vals.append(encodeMmsUnsigned(actSg));
                } else {
                    vals.append(encodeMmsUnsigned(0));
                }
                const QByteArray resp = encodeMmsReadResponse(req.invokeId, vals);
                m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(resp), true)));
            } else if (req.serviceTag == MmsServiceWrite) {
                const QString full = req.domainId + QLatin1Char('/') + req.itemId;
                writtenItems.append(full);
                writtenRawValues.insert(full, req.writeData.rawValue);
                writtenNodes.insert(full, req.writeData);
                if (req.itemId.endsWith(QStringLiteral("$ActSG"))) {
                    quint64 v = 0;
                    if (req.writeData.asUint64(&v)) {
                        actSg = static_cast<quint32>(v);
                    }
                }
                const QByteArray resp = encodeMmsWriteResponse(req.invokeId, true);
                m_transport->write(encodeTpkt(encodeCotpDt(encodeOsiData(resp), true)));
            }
        }
    }

    MemoryByteTransport* m_transport;
    OsiTpktFramer m_framer;
    OsiAddressParams m_osi;
};

QByteArray buildMultiIedScdXml()
{
    const char* xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
        "  <Header id=\"ARP_E2E_SCD\" version=\"1\" revision=\"1\"/>\n"
        "  <Communication>\n"
        "    <SubNetwork name=\"SubNetA\" type=\"8-MMS\">\n"
        "      <ConnectedAP iedName=\"OTHER_IED\" apName=\"S1\">\n"
        "        <Address><P type=\"IP\">192.0.2.99</P></Address>\n"
        "      </ConnectedAP>\n"
        "      <ConnectedAP iedName=\"TPL_IED\" apName=\"S1\">\n"
        "        <Address>\n"
        "          <P type=\"IP\">192.0.2.31</P>\n"
        "          <P type=\"IP-SUBNET\">255.255.255.0</P>\n"
        "          <P type=\"OSI-TSEL\">0009</P>\n"
        "          <P type=\"OSI-SSEL\">0007</P>\n"
        "          <P type=\"OSI-PSEL\">00000003</P>\n"
        "          <P type=\"OSI-AP-Title\">1,3,9999,23</P>\n"
        "          <P type=\"OSI-AE-Qualifier\">23</P>\n"
        "        </Address>\n"
        "      </ConnectedAP>\n"
        "    </SubNetwork>\n"
        "    <SubNetwork name=\"SubNetB\" type=\"8-MMS\">\n"
        "      <ConnectedAP iedName=\"TPL_IED\" apName=\"S1\">\n"
        "        <Address>\n"
        "          <P type=\"IP\">198.51.100.31</P>\n"
        "          <P type=\"IP-SUBNET\">255.255.255.0</P>\n"
        "        </Address>\n"
        "      </ConnectedAP>\n"
        "    </SubNetwork>\n"
        "  </Communication>\n"
        "  <IED name=\"OTHER_IED\" type=\"IGNORED_MODEL\" manufacturer=\"OTHER\">\n"
        "    <AccessPoint name=\"S1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"LD0\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"LN_LLN0_OTHER\"/>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "  </IED>\n"
        "  <IED name=\"TPL_IED\" type=\"ARP_E2E_61850\" manufacturer=\"ARP\" desc=\"综合测保装置\">\n"
        "    <AccessPoint name=\"S1\">\n"
        "      <Server>\n"
        "        <LDevice inst=\"MEAS\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"LN_LLN0_MEAS\">\n"
        "            <DataSet name=\"dsAin\" desc=\"遥测数据集\">\n"
        "              <FCDA ldInst=\"MEAS\" prefix=\"\" lnClass=\"MMXU\" lnInst=\"1\" doName=\"PhV\" daName=\"phsA\" fc=\"MX\"/>\n"
        "              <FCDA ldInst=\"MEAS\" prefix=\"\" lnClass=\"MHAI\" lnInst=\"1\" doName=\"HA\" fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsDin\" desc=\"测控遥信数据集\">\n"
        "              <FCDA ldInst=\"MEAS\" prefix=\"\" lnClass=\"GGIO\" lnInst=\"1\" doName=\"Ind1\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsYM\" desc=\"电度数据集\">\n"
        "              <FCDA ldInst=\"MEAS\" prefix=\"\" lnClass=\"MMTR\" lnInst=\"1\" doName=\"TotWh\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <ReportControl name=\"brcbAin\" datSet=\"dsAin\" rptID=\"brcbAin\" confRev=\"1\" buffered=\"true\" intgPd=\"5000\">\n"
        "              <RptEnabled max=\"2\"/>\n"
        "            </ReportControl>\n"
        "            <ReportControl name=\"brcbMeasDin\" datSet=\"dsDin\" rptID=\"brcbMeasDin\" confRev=\"1\" buffered=\"true\" intgPd=\"5000\">\n"
        "              <RptEnabled max=\"4\"/>\n"
        "            </ReportControl>\n"
        "            <ReportControl name=\"urcbFixed\" datSet=\"dsYM\" rptID=\"urcbFixed\" confRev=\"1\" buffered=\"false\" indexed=\"false\" intgPd=\"10000\"/>\n"
        "          </LN0>\n"
        "          <LN prefix=\"\" lnClass=\"MMXU\" inst=\"1\" lnType=\"LN_MMXU\">\n"
        "            <DOI name=\"PhV\" desc=\"相电压\">\n"
        "              <SDI name=\"phsA\" desc=\"A相电压\">\n"
        "                <SDI name=\"sVC\">\n"
        "                  <DAI name=\"scaleFactor\"><Val>0.01</Val></DAI>\n"
        "                  <DAI name=\"offset\"><Val>0.5</Val></DAI>\n"
        "                </SDI>\n"
        "              </SDI>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"MHAI\" inst=\"1\" lnType=\"LN_MHAI\">\n"
        "            <DOI name=\"HA\" desc=\"A相谐波\">\n"
        "              <SDI name=\"phsAHar\" ix=\"2\" desc=\"A相3次谐波\"/>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"GGIO\" inst=\"1\" lnType=\"LN_GGIO\">\n"
        "            <DOI name=\"Ind1\" desc=\"测控开入1\"/>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"MMTR\" inst=\"1\" lnType=\"LN_MMTR\">\n"
        "            <DOI name=\"TotWh\" desc=\"正向有功总电能\">\n"
        "              <DAI name=\"pulsQty\"><Val>0.1</Val></DAI>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"GAPC\" inst=\"1\" lnType=\"LN_GAPC\">\n"
        "            <DOI name=\"Apc1\" desc=\"有功目标设点\"/>\n"
        "            <DOI name=\"Inc1\" desc=\"档位目标设点\"/>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "        <LDevice inst=\"PROT\">\n"
        "          <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"LN_LLN0_PROT\">\n"
        "            <DataSet name=\"dsRelayAin\" desc=\"保护测量数据集\">\n"
        "              <FCDA ldInst=\"PROT\" prefix=\"\" lnClass=\"MMXU\" lnInst=\"2\" doName=\"Hz\" fc=\"MX\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsDin\" desc=\"保护遥信数据集\">\n"
        "              <FCDA ldInst=\"PROT\" prefix=\"\" lnClass=\"XCBR\" lnInst=\"1\" doName=\"Pos\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <DataSet name=\"dsTripInfo\" desc=\"保护动作事件集\">\n"
        "              <FCDA ldInst=\"PROT\" prefix=\"\" lnClass=\"PTRC\" lnInst=\"1\" doName=\"Tr\" fc=\"ST\"/>\n"
        "            </DataSet>\n"
        "            <ReportControl name=\"brcbRelayAin\" datSet=\"dsRelayAin\" rptID=\"brcbRelayAin\" confRev=\"1\" buffered=\"true\" intgPd=\"5000\">\n"
        "              <RptEnabled max=\"2\"/>\n"
        "            </ReportControl>\n"
        "            <ReportControl name=\"brcbProtDin\" datSet=\"dsDin\" rptID=\"brcbProtDin\" confRev=\"1\" buffered=\"true\" intgPd=\"5000\">\n"
        "              <RptEnabled max=\"4\"/>\n"
        "            </ReportControl>\n"
        "            <ReportControl name=\"brcbTrip\" datSet=\"dsTripInfo\" rptID=\"brcbTrip\" confRev=\"1\" buffered=\"true\" intgPd=\"5000\">\n"
        "              <RptEnabled max=\"2\"/>\n"
        "            </ReportControl>\n"
        "            <SettingControl numOfSGs=\"6\" actSG=\"1\"/>\n"
        "          </LN0>\n"
        "          <LN prefix=\"\" lnClass=\"MMXU\" inst=\"2\" lnType=\"LN_MMXU_HZ\">\n"
        "            <DOI name=\"Hz\" desc=\"保护频率\"/>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"XCBR\" inst=\"1\" lnType=\"LN_XCBR\">\n"
        "            <DOI name=\"Pos\" desc=\"断路器双点位置\"/>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"PTRC\" inst=\"1\" lnType=\"LN_PTRC\">\n"
        "            <DOI name=\"Tr\" desc=\"保护总出口动作\"/>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"CSWI\" inst=\"1\" lnType=\"LN_CSWI\">\n"
        "            <DOI name=\"Pos\" desc=\"断路器遥控\">\n"
        "              <DAI name=\"ctlModel\"><Val>sbo-with-enhanced-security</Val></DAI>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "          <LN prefix=\"\" lnClass=\"ATCC\" inst=\"1\" lnType=\"LN_ATCC\">\n"
        "            <DOI name=\"TapChg\" desc=\"主变有载调压\">\n"
        "              <DAI name=\"ctlModel\"><Val>direct-with-normal-security</Val></DAI>\n"
        "            </DOI>\n"
        "          </LN>\n"
        "        </LDevice>\n"
        "      </Server>\n"
        "    </AccessPoint>\n"
        "  </IED>\n"
        "  <DataTypeTemplates>\n"
        "    <LNodeType id=\"LN_LLN0_OTHER\" lnClass=\"LLN0\">\n"
        "      <DO name=\"Beh\" type=\"DO_ENS\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_LLN0_MEAS\" lnClass=\"LLN0\">\n"
        "      <DO name=\"Beh\" type=\"DO_ENS\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_LLN0_PROT\" lnClass=\"LLN0\">\n"
        "      <DO name=\"Beh\" type=\"DO_ENS\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_MMXU\" lnClass=\"MMXU\">\n"
        "      <DO name=\"PhV\" type=\"DO_WYE\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_MHAI\" lnClass=\"MHAI\">\n"
        "      <DO name=\"HA\" type=\"DO_HMV\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_GGIO\" lnClass=\"GGIO\">\n"
        "      <DO name=\"Ind1\" type=\"DO_SPS\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_MMTR\" lnClass=\"MMTR\">\n"
        "      <DO name=\"TotWh\" type=\"DO_BCR\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_GAPC\" lnClass=\"GAPC\">\n"
        "      <DO name=\"Apc1\" type=\"DO_APC\"/>\n"
        "      <DO name=\"Inc1\" type=\"DO_INC\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_MMXU_HZ\" lnClass=\"MMXU\">\n"
        "      <DO name=\"Hz\" type=\"DO_MV\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_XCBR\" lnClass=\"XCBR\">\n"
        "      <DO name=\"Pos\" type=\"DO_DPS\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_PTRC\" lnClass=\"PTRC\">\n"
        "      <DO name=\"Tr\" type=\"DO_ACT\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_CSWI\" lnClass=\"CSWI\">\n"
        "      <DO name=\"Pos\" type=\"DO_DPC\"/>\n"
        "    </LNodeType>\n"
        "    <LNodeType id=\"LN_ATCC\" lnClass=\"ATCC\">\n"
        "      <DO name=\"TapChg\" type=\"DO_BSC\"/>\n"
        "    </LNodeType>\n"
        "    <DOType id=\"DO_ENS\" cdc=\"ENS\">\n"
        "      <DA name=\"stVal\" bType=\"INT32\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_MV\" cdc=\"MV\">\n"
        "      <DA name=\"mag\" bType=\"Struct\" type=\"DA_AnalogueValue\" fc=\"MX\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"MX\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"MX\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_CMV\" cdc=\"CMV\">\n"
        "      <DA name=\"cVal\" bType=\"Struct\" type=\"DA_Vector\" fc=\"MX\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"MX\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"MX\"/>\n"
        "      <DA name=\"sVC\" bType=\"Struct\" type=\"DA_ScaledValueConfig\" fc=\"CF\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_WYE\" cdc=\"WYE\">\n"
        "      <SDO name=\"phsA\" type=\"DO_CMV\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_HMV\" cdc=\"HMV\">\n"
        "      <SDO name=\"phsAHar\" type=\"DO_CMV\" count=\"3\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_SPS\" cdc=\"SPS\">\n"
        "      <DA name=\"stVal\" bType=\"BOOLEAN\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_DPS\" cdc=\"DPS\">\n"
        "      <DA name=\"stVal\" bType=\"Dbpos\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_ACT\" cdc=\"ACT\">\n"
        "      <DA name=\"general\" bType=\"BOOLEAN\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_BCR\" cdc=\"BCR\">\n"
        "      <DA name=\"actVal\" bType=\"INT64\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "      <DA name=\"pulsQty\" bType=\"FLOAT32\" fc=\"CF\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_DPC\" cdc=\"DPC\">\n"
        "      <DA name=\"stVal\" bType=\"Dbpos\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "      <DA name=\"ctlModel\" bType=\"Enum\" fc=\"CF\"/>\n"
        "      <DA name=\"SBOw\" bType=\"Struct\" type=\"DA_DPC_Oper\" fc=\"CO\"/>\n"
        "      <DA name=\"Oper\" bType=\"Struct\" type=\"DA_DPC_Oper\" fc=\"CO\"/>\n"
        "      <DA name=\"Cancel\" bType=\"Struct\" type=\"DA_DPC_Cancel\" fc=\"CO\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_BSC\" cdc=\"BSC\">\n"
        "      <DA name=\"valWTr\" bType=\"Struct\" type=\"DA_ValWithTrans\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "      <DA name=\"ctlModel\" bType=\"Enum\" fc=\"CF\"/>\n"
        "      <DA name=\"Oper\" bType=\"Struct\" type=\"DA_BSC_Oper\" fc=\"CO\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_APC\" cdc=\"APC\">\n"
        "      <DA name=\"mxVal\" bType=\"Struct\" type=\"DA_AnalogueValue\" fc=\"MX\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"MX\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"MX\"/>\n"
        "      <DA name=\"ctlModel\" bType=\"Enum\" fc=\"CF\"/>\n"
        "      <DA name=\"SBOw\" bType=\"Struct\" type=\"DA_APC_Oper\" fc=\"CO\"/>\n"
        "      <DA name=\"Oper\" bType=\"Struct\" type=\"DA_APC_Oper\" fc=\"CO\"/>\n"
        "      <DA name=\"Cancel\" bType=\"Struct\" type=\"DA_APC_Cancel\" fc=\"CO\"/>\n"
        "    </DOType>\n"
        "    <DOType id=\"DO_INC\" cdc=\"INC\">\n"
        "      <DA name=\"stVal\" bType=\"INT32\" fc=\"ST\"/>\n"
        "      <DA name=\"q\" bType=\"Quality\" fc=\"ST\"/>\n"
        "      <DA name=\"t\" bType=\"Timestamp\" fc=\"ST\"/>\n"
        "      <DA name=\"ctlModel\" bType=\"Enum\" fc=\"CF\"/>\n"
        "      <DA name=\"Oper\" bType=\"Struct\" type=\"DA_INC_Oper\" fc=\"CO\"/>\n"
        "    </DOType>\n"
        "    <DAType id=\"DA_AnalogueValue\">\n"
        "      <BDA name=\"f\" bType=\"FLOAT32\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_Vector\">\n"
        "      <BDA name=\"mag\" bType=\"Struct\" type=\"DA_AnalogueValue\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_ScaledValueConfig\">\n"
        "      <BDA name=\"scaleFactor\" bType=\"FLOAT32\"/>\n"
        "      <BDA name=\"offset\" bType=\"FLOAT32\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_ValWithTrans\">\n"
        "      <BDA name=\"posVal\" bType=\"INT8\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_Originator\">\n"
        "      <BDA name=\"orCat\" bType=\"Enum\"/>\n"
        "      <BDA name=\"orIdent\" bType=\"Octet64\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_DPC_Oper\">\n"
        "      <BDA name=\"ctlVal\" bType=\"BOOLEAN\"/>\n"
        "      <BDA name=\"origin\" bType=\"Struct\" type=\"DA_Originator\"/>\n"
        "      <BDA name=\"ctlNum\" bType=\"INT8U\"/>\n"
        "      <BDA name=\"T\" bType=\"Timestamp\"/>\n"
        "      <BDA name=\"Test\" bType=\"BOOLEAN\"/>\n"
        "      <BDA name=\"Check\" bType=\"Check\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_DPC_Cancel\">\n"
        "      <BDA name=\"ctlVal\" bType=\"BOOLEAN\"/>\n"
        "      <BDA name=\"origin\" bType=\"Struct\" type=\"DA_Originator\"/>\n"
        "      <BDA name=\"ctlNum\" bType=\"INT8U\"/>\n"
        "      <BDA name=\"T\" bType=\"Timestamp\"/>\n"
        "      <BDA name=\"Test\" bType=\"BOOLEAN\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_BSC_Oper\">\n"
        "      <BDA name=\"ctlVal\" bType=\"Tcmd\"/>\n"
        "      <BDA name=\"origin\" bType=\"Struct\" type=\"DA_Originator\"/>\n"
        "      <BDA name=\"ctlNum\" bType=\"INT8U\"/>\n"
        "      <BDA name=\"T\" bType=\"Timestamp\"/>\n"
        "      <BDA name=\"Test\" bType=\"BOOLEAN\"/>\n"
        "      <BDA name=\"Check\" bType=\"Check\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_APC_Oper\">\n"
        "      <BDA name=\"setMag\" bType=\"Struct\" type=\"DA_AnalogueValue\"/>\n"
        "      <BDA name=\"origin\" bType=\"Struct\" type=\"DA_Originator\"/>\n"
        "      <BDA name=\"ctlNum\" bType=\"INT8U\"/>\n"
        "      <BDA name=\"T\" bType=\"Timestamp\"/>\n"
        "      <BDA name=\"Test\" bType=\"BOOLEAN\"/>\n"
        "      <BDA name=\"Check\" bType=\"Check\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_APC_Cancel\">\n"
        "      <BDA name=\"setMag\" bType=\"Struct\" type=\"DA_AnalogueValue\"/>\n"
        "      <BDA name=\"origin\" bType=\"Struct\" type=\"DA_Originator\"/>\n"
        "      <BDA name=\"ctlNum\" bType=\"INT8U\"/>\n"
        "      <BDA name=\"T\" bType=\"Timestamp\"/>\n"
        "      <BDA name=\"Test\" bType=\"BOOLEAN\"/>\n"
        "    </DAType>\n"
        "    <DAType id=\"DA_INC_Oper\">\n"
        "      <BDA name=\"ctlVal\" bType=\"INT32\"/>\n"
        "      <BDA name=\"origin\" bType=\"Struct\" type=\"DA_Originator\"/>\n"
        "      <BDA name=\"ctlNum\" bType=\"INT8U\"/>\n"
        "      <BDA name=\"T\" bType=\"Timestamp\"/>\n"
        "      <BDA name=\"Test\" bType=\"BOOLEAN\"/>\n"
        "      <BDA name=\"Check\" bType=\"Check\"/>\n"
        "    </DAType>\n"
        "  </DataTypeTemplates>\n"
        "</SCL>\n";
    return QByteArray(xml);
}

bool writeDbIni(const QString& iniPath, const QString& dbPath)
{
    QFile f(iniPath);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QString text;
    text += QStringLiteral("driver=sqlite\n");
    text += QStringLiteral("library=") + QString::fromUtf8(ARP_E2E_DB_DRIVER) + QLatin1Char('\n');
    text += QStringLiteral("host=\nport=0\n");
    text += QStringLiteral("database=") + dbPath + QLatin1Char('\n');
    text += QStringLiteral("user=\n");
    f.write(text.toUtf8());
    f.close();
    return true;
}

bool seedBaseTables(const QString& iniPath, const QString& dbPath)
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
    if (!db.execScript(QString::fromUtf8(ARP_E2E_DB_SCHEMA), &stmts, &err)) {
        return false;
    }
    const QStringList sqls = QStringList()
        << QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (1, '测试站', 1)")
        << QStringLiteral("INSERT INTO CFGBAY (BAYID, SITEID, BAYNAME, ABNORMALFLASHFLAG) "
                          "VALUES (1, 1, '1号主变间隔', 0)")
        << QStringLiteral("INSERT INTO RTNODEINFO (NODEID, NODENAME, NODEALIAID, NODEALIANAME, "
                          "SITEID, NODETYPE, NODEIP1, NODEIP2, HOSTSLAVEPROP) "
                          "VALUES (1, '前置机1', 1, '采集节点1', 1, 1, '192.0.2.10', '198.51.100.10', 0)")
        << QStringLiteral("INSERT INTO SYSINFOTABLE (ID, SERVERMODE, CONTROLSTATE, OPERTIMEOUT) "
                          "VALUES (1, 0, 0, 5)");
    for (int i = 0; i < sqls.size(); ++i) {
        if (!db.exec(sqls.at(i), &err)) {
            std::fprintf(stderr, "%s: seed SQL(%d) 失败: %s\n", kProgram, i,
                         err.toUtf8().constData());
            return false;
        }
    }
    db.close();
    return true;
}

QByteArray buildCmvStruct(float val, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> mag;
    mag.append(encodeMmsFloat32(val));
    QVector<QByteArray> cVal;
    cVal.append(encodeMmsStructure(mag));
    QVector<QByteArray> cmv;
    cmv.append(encodeMmsStructure(cVal));
    cmv.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    cmv.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(cmv);
}

QByteArray buildMvStruct(float val, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> mag;
    mag.append(encodeMmsFloat32(val));
    QVector<QByteArray> mv;
    mv.append(encodeMmsStructure(mag));
    mv.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    mv.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(mv);
}

QByteArray buildHmvArrayStruct(float h0, float h1, float h2, const QByteArray& qualHex, qint64 tMs)
{
    QByteArray arrContent;
    arrContent.append(buildCmvStruct(h0, qualHex, tMs));
    arrContent.append(buildCmvStruct(h1, qualHex, tMs));
    arrContent.append(buildCmvStruct(h2, qualHex, tMs));
    QVector<QByteArray> hmv;
    hmv.append(BerWriter::encodeContextConstructed(MmsDataArray, arrContent));
    return encodeMmsStructure(hmv);
}

QByteArray buildSpsOrActStruct(bool val, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> st;
    st.append(encodeMmsBool(val));
    st.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    st.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(st);
}

QByteArray buildDbposStruct(const QByteArray& dbposHex, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> st;
    st.append(encodeMmsBitString(QByteArray::fromHex(dbposHex), 6));
    st.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    st.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(st);
}

QByteArray buildBcrStruct(qint64 actVal, const QByteArray& qualHex, qint64 tMs)
{
    QVector<QByteArray> st;
    st.append(encodeMmsInt(actVal));
    st.append(encodeMmsBitString(QByteArray::fromHex(qualHex), 3));
    st.append(encodeMmsUtcTime(tMs));
    return encodeMmsStructure(st);
}

qint64 findSignalIdByMmsSubstr(const StudioStore& store, const QString& table,
                               const QString& mmsNeedle)
{
    for (int r = 0; r < store.rowCount(table); ++r) {
        if (store.cell(table, r, QStringLiteral("MMSVARNAME")).contains(mmsNeedle)) {
            return store.primaryKeyOf(table, r).toLongLong();
        }
    }
    return 0;
}

void runEndToEnd()
{
    QTemporaryDir tempDir;
    check(tempDir.isValid(), "创建临时测试目录");
    if (!tempDir.isValid()) {
        return;
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("studio_61850_e2e.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("studio_61850_e2e.ini"));
    const QString scdPath = QDir(tempDir.path()).filePath(QStringLiteral("substation_e2e.scd"));
    const QString entryDir = QDir(tempDir.path()).filePath(QStringLiteral("entryids"));

    {
        QFile scdFile(scdPath);
        check(scdFile.open(QIODevice::WriteOnly | QIODevice::Truncate), "写入多 IED .scd 样板文件");
        const QByteArray scdBytes = buildMultiIedScdXml();
        scdFile.write(scdBytes);
        scdFile.close();

        QStringList ieds;
        QString scanErr;
        check(listSclIeds(scdBytes, &ieds, &scanErr) && ieds.size() == 2
                  && ieds.at(0) == QStringLiteral("OTHER_IED")
                  && ieds.at(1) == QStringLiteral("TPL_IED"),
              "listSclIeds 识别出 .scd 中全部 2 台 IED");
    }

    check(seedBaseTables(iniPath, dbPath), "初始化 SQLite 配置库基线表");

    // 1. StudioStore + importUnitModel(.scd, targetIedName="TPL_IED")
    StudioStore store;
    MessageLog log;
    StudioContext ctx(&store, &log);
    arp::ui::Session session;
    session.begin(QStringLiteral("maint"), arp::ui::Role::Maintenance);
    ctx.setSession(session, SessionOrigin::Local);

    QString err;
    check(store.connectDb(iniPath, &err), "StudioStore 连接 SQLite 配置库");
    QString modelId;
    check(importUnitModel(&ctx, scdPath, &modelId, &err, QStringLiteral("TPL_IED")),
          "importUnitModel 按指定目标 IED(TPL_IED) 导入多 IED .scd 样板");
    const int modelRow = store.findRow(QStringLiteral("CFGUNITMODEL"),
                                       QStringLiteral("UNITMODELID"), modelId);
    check(modelRow >= 0
              && store.cell(QStringLiteral("CFGUNITMODEL"), modelRow,
                            QStringLiteral("SERVERNAME61850"))
                     == QStringLiteral("TPL_IED"),
          "CFGUNITMODEL.SERVERNAME61850 记录目标 IED 名称 TPL_IED");

    // 2. createUnitRecord 实例化装置（校验双网 IP + OSI Selector 预填 + 五遥/保护事件/遥脉/定值区生点）
    NewUnitRequest newReq;
    newReq.name = QStringLiteral("1号主变测保");
    newReq.bayId = QStringLiteral("1");
    newReq.modelId = modelId;
    newReq.generate = true;
    QString unitId;
    int createdPoints = 0;
    check(createUnitRecord(&ctx, QStringLiteral("1"), newReq, &unitId, &createdPoints, &err)
              && createdPoints > 0,
          "createUnitRecord 按 .scd 样板一键实例化装置并生成全部五遥点");

    const int unitRow = store.findRow(QStringLiteral("RTUNITINFO"),
                                      QStringLiteral("UNITID"), unitId);
    check(unitRow >= 0
              && store.cell(QStringLiteral("RTUNITINFO"), unitRow, QStringLiteral("IPA"))
                     == QStringLiteral("192.0.2.31")
              && store.cell(QStringLiteral("RTUNITINFO"), unitRow, QStringLiteral("IPB"))
                     == QStringLiteral("198.51.100.31")
              && store.cell(QStringLiteral("RTUNITINFO"), unitRow, QStringLiteral("DOUBLENET"))
                     == QStringLiteral("1"),
          "createUnitRecord 自动预填 TPL_IED A/B 双网地址");
    const QString initResInfo =
        store.cell(QStringLiteral("RTUNITINFO"), unitRow, QStringLiteral("RESINFO"));
    check(initResInfo.contains(QStringLiteral("OSITSEL=0009"))
              && initResInfo.contains(QStringLiteral("OSIAPTITLE=1,3,9999,23"))
              && initResInfo.contains(QStringLiteral("OSIAEQUAL=23")),
          "createUnitRecord 自动写入 CID/SCD 自定义 OSI Selector/AP-Title 到 RESINFO");

    // 3. 将装置实例 IEDNAME 改为 BAY01_IED（同步替换五遥点表与 YTSTOPMMSVARNAME，验证整套前缀替换链路）
    {
        store.beginBatch();
        QHash<QString, QString> uCells;
        uCells.insert(QStringLiteral("IEDNAME"), QStringLiteral("BAY01_IED"));
        uCells.insert(QStringLiteral("NODEALIAID"), QStringLiteral("1"));
        uCells.insert(QStringLiteral("RESINFO"),
                      initResInfo
                          + QStringLiteral(";ARCBNO=1;BRCBNO=2;ENTRYIDDIR=%1").arg(entryDir));
        store.updateCells(QStringLiteral("RTUNITINFO"), unitRow, uCells, &err);

        const char* const kTables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
        for (int ti = 0; ti < 5; ++ti) {
            const QString t = QLatin1String(kTables[ti]);
            for (int r = 0; r < store.rowCount(t); ++r) {
                if (store.cell(t, r, QStringLiteral("UNITID")) != unitId) {
                    continue;
                }
                QHash<QString, QString> pCells;
                const QString oldMms = store.cell(t, r, QStringLiteral("MMSVARNAME"));
                if (!oldMms.isEmpty()) {
                    pCells.insert(QStringLiteral("MMSVARNAME"),
                                  replaceMmsIedPrefix(oldMms, QStringLiteral("TPL_IED"),
                                                      QStringLiteral("BAY01_IED")));
                }
                if (t == QStringLiteral("RTCONTROL")) {
                    const QString oldStop = store.cell(t, r, QStringLiteral("YTSTOPMMSVARNAME"));
                    if (!oldStop.isEmpty()) {
                        pCells.insert(QStringLiteral("YTSTOPMMSVARNAME"),
                                      replaceMmsIedPrefix(oldStop, QStringLiteral("TPL_IED"),
                                                          QStringLiteral("BAY01_IED")));
                    }
                }
                if (!pCells.isEmpty()) {
                    store.updateCells(t, r, pCells, &err);
                }
            }
        }
        store.syncUnit61850Assoc(unitId, &err);
        check(store.endBatch(&err), "更新装置 IEDNAME=BAY01_IED 并同步 VARASSOC/SOEASSOC");
    }

    // 4. 全库静态校验（含 DB.61850 对 RTANALOG / RTDIGITAL / RTPOWER 的完备性检查）零错误
    DatabaseRepairReport repairReport;
    check(repairDatabaseConfig(&store, &repairReport, &err), "repairDatabaseConfig 重算 SEQINNODE");
    const QVector<ValidationIssue> issues = validateDatabaseConfig(&store);
    int errorIssues = 0;
    for (int i = 0; i < issues.size(); ++i) {
        if (issues.at(i).level == MessageLevel::Error) {
            ++errorIssues;
            std::fprintf(stderr, "%s: 校验错误[%s]: %s\n", kProgram,
                         issues.at(i).ruleId.toUtf8().constData(),
                         issues.at(i).text.toUtf8().constData());
        }
    }
    check(errorIssues == 0, "validateDatabaseConfig 静态校验 0 错误（含 RTPOWER 61850 映射校验）");

    // 查出各测试点主键
    const qint64 ycPhsAId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTANALOG"), QStringLiteral("MMXU1$MX$PhV$phsA"));
    const qint64 ycHar2Id =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTANALOG"),
                                QStringLiteral("MHAI1$MX$HA$phsAHar[2]"));
    const qint64 ycRelayHzId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTANALOG"), QStringLiteral("MMXU2$MX$Hz"));
    const qint64 yxMeasIndId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTDIGITAL"), QStringLiteral("GGIO1$ST$Ind1"));
    const qint64 yxProtPosId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTDIGITAL"), QStringLiteral("XCBR1$ST$Pos"));
    const qint64 yxProtTripId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTDIGITAL"), QStringLiteral("PTRC1$ST$Tr"));
    const qint64 ymTotWhId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTPOWER"), QStringLiteral("MMTR1$ST$TotWh"));
    const qint64 ykPosId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTCONTROL"), QStringLiteral("CSWI1$CO$Pos"));
    const qint64 ykTapId =
        findSignalIdByMmsSubstr(store, QStringLiteral("RTCONTROL"),
                                QStringLiteral("ATCC1$CO$TapChg"));
    const qint64 ysApcId =
        findSignalIdByMmsSubstr(store, QStringLiteral("ARPSET"), QStringLiteral("GAPC1$CO$Apc1"));
    const qint64 ysIncId =
        findSignalIdByMmsSubstr(store, QStringLiteral("ARPSET"), QStringLiteral("GAPC1$CO$Inc1"));
    const qint64 ysSgcbId =
        findSignalIdByMmsSubstr(store, QStringLiteral("ARPSET"), QStringLiteral("LLN0$SP$SGCB$ActSG"));

    check(ycPhsAId > 0 && ycHar2Id > 0 && ycRelayHzId > 0,
          "生点完备：普通遥测(PhV.phsA)、数组展开遥测(phsAHar[2])、保护测量(dsRelayAin Hz) 均入 RTANALOG");
    check(yxMeasIndId > 0 && yxProtPosId > 0 && yxProtTripId > 0,
          "生点完备：测控单点(Ind1)、保护双点(XCBR1.Pos)、保护出口事件(PTRC1.Tr) 均入 RTDIGITAL");
    check(ymTotWhId > 0 && ykPosId > 0 && ykTapId > 0 && ysApcId > 0 && ysIncId > 0
              && ysSgcbId > 0,
          "生点完备：电度遥脉(TotWh)、双点遥控(Pos)、有载调压(TapChg)、浮点/整数设点及自动定值区切换均生成");

    // 5. 验证顺控定值区目录加载（模板级 DEVICEID=0 的 SGCBTABLE61850 展开到实例装置并剥除重复 LDNAME/）
    {
        arp::seqctrl::SeqCatalog seqCat;
        check(arp::seqctrl::SeqStore::loadCatalog(store.database(), &seqCat, &err),
              "SeqStore::loadCatalog 加载顺控与 SGCB 目录");
        const qint64 uidNum = unitId.toLongLong();
        const arp::seqctrl::SgcbMeta sgcb = seqCat.sgcbsByUnit.value(uidNum);
        check(seqCat.sgcbsByUnit.contains(uidNum)
                  && sgcb.ldName == QStringLiteral("BAY01_IEDPROT")
                  && sgcb.sgcbName == QStringLiteral("LLN0$SP$SGCB"),
              "SeqStore 正确将模板级 SGCB 展开到装置实例并规整为干净 LLN0$SP$SGCB");
    }

    // 6. 验证 FepBundle 导出与二进制加解密往返保留 OSI/RCB/VARASSOC/SOEASSOC/Control 全部信息
    FepBundle unpackedBundle;
    {
        FepBundle rawBundle;
        check(FepBundle::exportFromDatabase(iniPath, 1, QStringLiteral("e2e"),
                                            QStringLiteral("iec61850_e2e"), &rawBundle, &err),
              "FepBundle::exportFromDatabase 导出节点 1 配置包");
        const QByteArray encoded = rawBundle.encode();
        check(!encoded.isEmpty() && FepBundle::decode(encoded, &unpackedBundle, &err),
              "FepBundle 二进制加密签名往返解码成功");
    }
    check(unpackedBundle.ports.size() == 1
              && unpackedBundle.ports.at(0).kind == PortKind::Iec61850,
          "FepBundle 包含自动发现的 IEC 61850 装置通道");
    if (unpackedBundle.ports.isEmpty()) {
        return;
    }
    const PortConfig cfg = unpackedBundle.ports.at(0);
    check(cfg.iec61850.osi.remoteTsel == QByteArray::fromHex("0009")
              && cfg.iec61850.osi.remoteSsel == QByteArray::fromHex("0007")
              && cfg.iec61850.osi.remotePsel == QByteArray::fromHex("00000003")
              && cfg.iec61850.osi.calledAeQualifier == 23u
              && cfg.iec61850.osi.calledApTitle.size() == 4
              && cfg.iec61850.osi.calledApTitle.at(2) == 9999u,
          "FepBundle 往返完整保留自定义 OSI TSEL/SSEL/PSEL/AP-Title/AE-Qualifier");

    // 7. 启动进程内 RtdbMng + Iec61850PortChannel + 双网仿真 IED
    arp::rtdb::RtdbMng& rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 64;
    cap.digitalPoints = 64;
    cap.powerPoints = 32;
    cap.ycQueue = 256;
    cap.yxQueue = 256;
    cap.ymQueue = 64;
    cap.soeQueue = 256;
    cap.controlResultQueue = 64;
    cap.controlDownQueue = 64;
    check(rtdb.open(cap) == arp::rtdb::kOk, "初始化进程内 RtdbMng");
    RtdbSink sink(&rtdb);

    MemoryByteTransport clientA;
    MemoryByteTransport serverA;
    MemoryByteTransport::pair(&clientA, &serverA);
    MemoryByteTransport clientB;
    MemoryByteTransport serverB;
    MemoryByteTransport::pair(&clientB, &serverB);
    SimE2eIed iedA(&serverA);
    SimE2eIed iedB(&serverB);
    serverA.open();
    serverB.open();

    Iec61850PortChannel channel(cfg, &sink);
    channel.setTransports(&clientA, &clientB);

    QVector<QPair<int, int> > ctrlResults;
    QObject::connect(&channel, &PortChannel::controlFinished,
                     [&ctrlResults](qint64, int step, int result) {
                         ctrlResults.append(qMakePair(step, result));
                     });

    check(channel.start(&err), "启动 Iec61850PortChannel");
    pumpEvents(100);
    check(channel.linkState() == LinkStateUp, "双网握手并完成全部去重 RCB 使能后链路 Up");
    check(iedA.observedRemoteTsel == QByteArray::fromHex("0009")
              && iedB.observedRemoteTsel == QByteArray::fromHex("0009"),
          "双网 COTP CR 报文均携带 .scd 配置的自定义 Remote TSEL(0x0009)");

    // 校验 <RptEnabled max="4"/> 展开的 brcbMeasDin01..04 去重后在 A 网仅使能一次 brcbMeasDin01，
    // 且 indexed="false" 的 urcbFixed 不追加 01/02 后缀！
    int measDinAEnableCount = 0;
    bool sawUrcbFixedExact = false;
    bool sawUrcbFixedNumbered = false;
    for (int i = 0; i < iedA.writtenItems.size(); ++i) {
        const QString& item = iedA.writtenItems.at(i);
        if (item == QStringLiteral("BAY01_IEDMEAS/LLN0$BR$brcbMeasDin01$RptEna")) {
            ++measDinAEnableCount;
        }
        if (item == QStringLiteral("BAY01_IEDMEAS/LLN0$RP$urcbFixed$RptEna")) {
            sawUrcbFixedExact = true;
        }
        if (item.startsWith(QStringLiteral("BAY01_IEDMEAS/LLN0$RP$urcbFixed0"))) {
            sawUrcbFixedNumbered = true;
        }
    }
    // 1 个 RCB 使能流程写 2 次 $RptEna（StepDisable=false + StepEnable=true）；未去重时会写 8 次。
    check(measDinAEnableCount == 2,
          "RptEnabled max=4 展开行在单侧去重成功：brcbMeasDin01 仅执行 1 轮使能（不反复关开 4 轮）");
    check(sawUrcbFixedExact && !sawUrcbFixedNumbered,
          "indexed=false 无索引 URCB 保持原名 LLN0$RP$urcbFixed，未被错误拼接 01 后缀");

    // 8. 实收报告验证：遥测换算 + SDO count 数组展开 + 保护测量 + 跨 LD 同短名 dsDin 隔离 + 保护动作 SOE + 遥脉
    const qint64 tBase = 1730100000100LL;
    {
        // 8a. MEAS/LLN0$dsAin：FCDA 0 = PhV.phsA(raw 10000 * 0.01 + 0.5 = 100.5)，
        // FCDA 1 = HA.phsAHar[0..2](ix=2 -> 第 3 项 3.75)
        QVector<QByteArray> ainVals;
        ainVals.append(buildCmvStruct(10000.0f, "0000", tBase));
        ainVals.append(buildHmvArrayStruct(1.25f, 2.50f, 3.75f, "0000", tBase));
        QVector<quint8> ainReasons;
        ainReasons << kReasonDchg << kReasonDchg;
        iedA.sendReport(QStringLiteral("BR01_brcbAin01"),
                        QStringLiteral("BAY01_IEDMEAS/LLN0$dsAin"),
                        QByteArray::fromHex("0000000000000101"),
                        QByteArray::fromHex("C0"), 6, ainVals, ainReasons);

        // 8b. PROT/LLN0$dsRelayAin：保护测量 MMXU2.Hz = 50.02
        QVector<QByteArray> rlyVals;
        rlyVals.append(buildMvStruct(50.02f, "0000", tBase + 10));
        QVector<quint8> rlyReasons;
        rlyReasons << kReasonDchg;
        iedA.sendReport(QStringLiteral("BR01_brcbRelayAin01"),
                        QStringLiteral("BAY01_IEDPROT/LLN0$dsRelayAin"),
                        QByteArray::fromHex("0000000000000102"),
                        QByteArray::fromHex("80"), 7, rlyVals, rlyReasons);

        // 8c. 跨 LD 同短名 dsDin 隔离：先发 MEAS/LLN0$dsDin(Ind1=true)，再发 PROT/LLN0$dsDin(Pos=01b 分=0)
        QVector<QByteArray> measDinVals;
        measDinVals.append(buildSpsOrActStruct(true, "0000", tBase + 20));
        QVector<quint8> dinReasons;
        dinReasons << kReasonDchg;
        iedA.sendReport(QStringLiteral("BR01_brcbMeasDin01"),
                        QStringLiteral("BAY01_IEDMEAS/LLN0$dsDin"),
                        QByteArray::fromHex("0000000000000103"),
                        QByteArray::fromHex("80"), 7, measDinVals, dinReasons);

        QVector<QByteArray> protDinVals;
        protDinVals.append(buildDbposStruct("40", "0000", tBase + 30));  // 01b -> 0(分)
        iedA.sendReport(QStringLiteral("BR01_brcbProtDin01"),
                        QStringLiteral("BAY01_IEDPROT/LLN0$dsDin"),
                        QByteArray::fromHex("0000000000000104"),
                        QByteArray::fromHex("80"), 7, protDinVals, dinReasons);

        // 8d. 分段报告 EntryID 推进保护：先发 moreSegmentsFollow=true(eid=0201)，再发末段 false(eid=0202)
        QVector<QByteArray> tripSeg1Vals;
        tripSeg1Vals.append(buildSpsOrActStruct(true, "0000", tBase + 40));
        iedA.sendReport(QStringLiteral("BR01_brcbTrip01"),
                        QStringLiteral("BAY01_IEDPROT/LLN0$dsTripInfo"),
                        QByteArray::fromHex("0000000000000201"),
                        QByteArray::fromHex("80"), 7, tripSeg1Vals, dinReasons,
                        true, 0, true);

        // 8e. MEAS/LLN0$dsYM：电度遥脉 MMTR1.TotWh actVal=12345 * pulsQty(0.1) = 1234.5
        QVector<QByteArray> ymVals;
        ymVals.append(buildBcrStruct(12345, "0000", tBase + 50));
        iedA.sendReport(QStringLiteral("UR01_urcbFixed"),
                        QStringLiteral("BAY01_IEDMEAS/LLN0$dsYM"),
                        QByteArray(), QByteArray::fromHex("80"), 7, ymVals, dinReasons);
        pumpEvents(60);
    }

    arp::rtdb::AnalogValue ycVal;
    check(rtdb.readYc(ycPhsAId, &ycVal) && std::fabs(ycVal.REALVALUE - 100.5) < 1e-2,
          "实收 dsAin 遥测 PhV.phsA 应用 sVC 系数偏移换算 (10000*0.01+0.5=100.5)");
    check(rtdb.readYc(ycHar2Id, &ycVal) && std::fabs(ycVal.REALVALUE - 3.75) < 1e-3,
          "实收 dsAin 数组 SDO phsAHar[2] 命中第 3 元素 3.75");
    check(rtdb.readYc(ycRelayHzId, &ycVal) && std::fabs(ycVal.REALVALUE - 50.02) < 1e-2,
          "实收保护测量 dsRelayAin MMXU2.Hz=50.02 写入实时库");

    arp::rtdb::DigitalValue yxMeas;
    arp::rtdb::DigitalValue yxProt;
    arp::rtdb::DigitalValue yxTrip;
    check(rtdb.readYx(yxMeasIndId, &yxMeas) && yxMeas.REALVALUE == 1.0
              && rtdb.readYx(yxProtPosId, &yxProt) && yxProt.REALVALUE == 0.0,
          "跨 LD 同短名数据集(MEAS/dsDin=1 vs PROT/dsDin=0)严格按完整域隔离，互不串写");
    check(rtdb.readYx(yxProtTripId, &yxTrip) && yxTrip.REALVALUE == 1.0,
          "保护动作事件 dsTripInfo PTRC1.Tr=1 写入 RTDIGITAL 实时断面");

    bool sawTripSoe = false;
    arp::rtdb::SoeValue soeOut;
    while (rtdb.popSoe(&soeOut)) {
        if (soeOut.YXSIGNALID == yxProtTripId && soeOut.REALVALUE == 1.0) {
            sawTripSoe = true;
        }
    }
    check(sawTripSoe, "保护动作事件 PTRC1.Tr dchg 报告生成 SOE 事件");

    arp::rtdb::PowerValue ymVal;
    check(rtdb.readPower(ymTotWhId, &ymVal) && std::fabs(ymVal.REALVALUE - 1234.5) < 1e-3,
          "实收 dsYM 电度遥脉 MMTR1.TotWh 应用 pulsQty=0.1 换算 (12345*0.1=1234.5)");

    // 校验 moreSegmentsFollow=true 时尚未落盘 eid=0201，发送末段 moreSegmentsFollow=false(eid=0202) 后落盘 0202
    const QString eidFile =
        QDir(entryDir).filePath(QStringLiteral("unit_%1_entryids.dat").arg(unitId));
    {
        QFile ef(eidFile);
        QByteArray preBytes;
        if (ef.open(QIODevice::ReadOnly)) {
            preBytes = ef.readAll();
            ef.close();
        }
        check(!preBytes.contains("0000000000000201"),
              "分段报告保护：moreSegmentsFollow=true 未完结分片不提前推进持久化 EntryID");

        QVector<QByteArray> emptyVals;
        QVector<quint8> emptyReasons;
        iedA.sendReport(QStringLiteral("BR01_brcbTrip01"),
                        QStringLiteral("BAY01_IEDPROT/LLN0$dsTripInfo"),
                        QByteArray::fromHex("0000000000000202"),
                        QByteArray::fromHex("00"), 7, emptyVals, emptyReasons,
                        true, 1, false);
        pumpEvents(1150);  // 等待 EntryID 1000ms 防抖落盘定时器提交
        QByteArray postBytes;
        if (ef.open(QIODevice::ReadOnly)) {
            postBytes = ef.readAll();
            ef.close();
        }
        check(postBytes.contains("0000000000000202") && !postBytes.contains("0000000000000201"),
              "分段报告保护：末段 moreSegmentsFollow=false 到达后正确持久化最终 EntryID");
    }

    // 9. 实发控令验证：
    // 9a. SBOw 双点遥控（DB 中 MMSVARNAME 含 $SBOw$ctlVal，发出时必须剥为干净 $SBOw / $Oper）
    const ControlBinding* cbPos =
        channel.findControl(arp::rtdb::SetpointTargetControl, ykPosId);
    check(cbPos != nullptr, "找到 CSWI1.Pos SBOw 双点遥控绑定");
    if (cbPos != nullptr) {
        arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
        cmd.CTRLSIGNALID = ykPosId;
        cmd.CONTROLTYPE = arp::scada::control_type::DoublePoint;
        cmd.OPERTYPE = arp::scada::oper_type::Close;
        cmd.controlStep = arp::scada::control_phase::Selected;
        ctrlResults.clear();
        check(channel.handleCommand(*cbPos, cmd), "发起 CSWI1.Pos SBOw 选择");
        pumpEvents(40);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && iedA.writtenItems.contains(
                         QStringLiteral("BAY01_IEDPROT/CSWI1$CO$Pos$SBOw")),
              "CSWI1.Pos 选择写干净路径 BAY01_IEDPROT/CSWI1$CO$Pos$SBOw（无 $ctlVal 残留）");

        cmd.controlStep = arp::scada::control_phase::Executing;
        ctrlResults.clear();
        check(channel.handleCommand(*cbPos, cmd), "发起 CSWI1.Pos SBOw 执行");
        pumpEvents(40);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && iedA.writtenItems.contains(
                         QStringLiteral("BAY01_IEDPROT/CSWI1$CO$Pos$Oper")),
              "CSWI1.Pos 执行改写干净路径 BAY01_IEDPROT/CSWI1$CO$Pos$Oper 成功");
    }

    // 9b. ATCC1.TapChg 有载调压步调节（升档 Tcmd=10b/0x80、降档 Tcmd=01b/0x40、急停 Tcmd=00b/0x00）
    const ControlBinding* cbTap =
        channel.findControl(arp::rtdb::SetpointTargetControl, ykTapId);
    check(cbTap != nullptr && cbTap->controlType == arp::scada::control_type::RegulatingStep,
          "找到 ATCC1.TapChg 步调节(CONTROLTYPE=7)绑定");
    if (cbTap != nullptr) {
        const QString tapOperKey = QStringLiteral("BAY01_IEDPROT/ATCC1$CO$TapChg$Oper");
        const int ops[3] = {
            arp::scada::oper_type::Close,
            arp::scada::oper_type::Trip,
            arp::scada::oper_type::Stop
        };
        const quint8 expectedBits[3] = {0x80, 0x40, 0x00};
        const char* const opLabels[3] = {
            "ATCC1.TapChg 升档写 Tcmd=10b(0x80)",
            "ATCC1.TapChg 降档写 Tcmd=01b(0x40)",
            "ATCC1.TapChg 急停剥除 $cStopVal_Ex 并写 Tcmd=00b(0x00)"
        };
        for (int oi = 0; oi < 3; ++oi) {
            arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
            cmd.CTRLSIGNALID = ykTapId;
            cmd.CONTROLTYPE = arp::scada::control_type::RegulatingStep;
            cmd.OPERTYPE = ops[oi];
            cmd.controlStep = arp::scada::control_phase::Executing;
            ctrlResults.clear();
            check(channel.handleCommand(*cbTap, cmd), opLabels[oi]);
            pumpEvents(40);
            const BerNode tapNode = iedA.writtenNodes.contains(tapOperKey)
                                        ? iedA.writtenNodes.value(tapOperKey)
                                        : iedB.writtenNodes.value(tapOperKey);
            QByteArray tcmdBits;
            int unused = 0;
            const bool decoded = !tapNode.children.isEmpty()
                                 && tapNode.children.at(0).asBitString(&tcmdBits, &unused);
            check(ctrlResults.size() == 1
                      && ctrlResults.at(0).second == arp::scada::control_result::Success
                      && decoded && unused == 6 && tcmdBits.size() == 1
                      && static_cast<quint8>(tcmdBits.at(0)) == expectedBits[oi],
                  opLabels[oi]);
        }
    }

    // 9c. ARPSET 浮点设点 GAPC1.Apc1(SBOw$setMag$f -> Float32 52.5) 与整数设点 GAPC1.Inc1(Oper$ctlVal -> Int 42)
    const ControlBinding* cbApc =
        channel.findControl(arp::rtdb::SetpointTargetArpSet, ysApcId);
    const ControlBinding* cbInc =
        channel.findControl(arp::rtdb::SetpointTargetArpSet, ysIncId);
    check(cbApc != nullptr && cbInc != nullptr, "找到 ARPSET 浮点(Apc1)与整数(Inc1)设点绑定");
    if (cbApc != nullptr && cbInc != nullptr) {
        arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
        cmd.CTRLSIGNALID = ysApcId;
        cmd.targetKind = arp::rtdb::SetpointTargetArpSet;
        cmd.CONTROLTYPE = arp::scada::control_type::SetpointScaled;  // 故意传旧缺省 5，验证通道按绑定类型(6)发浮点
        cmd.SETTINGVALUE = 52.5;
        cmd.controlStep = arp::scada::control_phase::Selected;
        ctrlResults.clear();
        check(channel.handleCommand(*cbApc, cmd), "发起 GAPC1.Apc1 SBOw 浮点设点选择");
        pumpEvents(40);
        cmd.controlStep = arp::scada::control_phase::Executing;
        ctrlResults.clear();
        check(channel.handleCommand(*cbApc, cmd), "发起 GAPC1.Apc1 SBOw 浮点设点执行");
        pumpEvents(40);
        const QString apcOperKey = QStringLiteral("BAY01_IEDMEAS/GAPC1$CO$Apc1$Oper");
        const BerNode apcNode = iedA.writtenNodes.contains(apcOperKey)
                                    ? iedA.writtenNodes.value(apcOperKey)
                                    : iedB.writtenNodes.value(apcOperKey);
        double apcFloat = 0.0;
        const bool apcOk = !apcNode.children.isEmpty()
                           && !apcNode.children.at(0).children.isEmpty()
                           && apcNode.children.at(0).children.at(0).asFloat32(&apcFloat);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && apcOk && std::fabs(apcFloat - 52.5) < 1e-3,
              "ARPSET GAPC1.Apc1 按 $f 叶子自动编码为 AnalogueValue Float32(52.5)");

        cmd.CTRLSIGNALID = ysIncId;
        cmd.SETTINGVALUE = 42.0;
        cmd.controlStep = arp::scada::control_phase::Executing;
        ctrlResults.clear();
        check(channel.handleCommand(*cbInc, cmd), "发起 GAPC1.Inc1 整数设点执行");
        pumpEvents(40);
        const QString incOperKey = QStringLiteral("BAY01_IEDMEAS/GAPC1$CO$Inc1$Oper");
        const BerNode incNode = iedA.writtenNodes.contains(incOperKey)
                                    ? iedA.writtenNodes.value(incOperKey)
                                    : iedB.writtenNodes.value(incOperKey);
        qint64 incVal = 0;
        const bool incOk = !incNode.children.isEmpty()
                           && incNode.children.at(0).asInt64(&incVal);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && incOk && incVal == 42,
              "ARPSET GAPC1.Inc1 按 $ctlVal 叶子编码为 Integer(42)");
    }

    // 9d. 自动生成的 ARPSET「定值区切换」（LLN0$SP$SGCB$ActSG）：选择读 $NumOfSG=6，执行写 $ActSG=3 并回读确认
    const ControlBinding* cbSgcb =
        channel.findControl(arp::rtdb::SetpointTargetArpSet, ysSgcbId);
    check(cbSgcb != nullptr, "找到自动生成的 ARPSET 定值区切换绑定");
    if (cbSgcb != nullptr) {
        arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue::empty();
        cmd.CTRLSIGNALID = ysSgcbId;
        cmd.targetKind = arp::rtdb::SetpointTargetArpSet;
        cmd.CONTROLTYPE = arp::scada::control_type::SetpointScaled;
        cmd.SETTINGVALUE = 3.0;
        cmd.controlStep = arp::scada::control_phase::Selected;
        ctrlResults.clear();
        check(channel.handleCommand(*cbSgcb, cmd), "发起定值区切换预选（读 $NumOfSG 校验上限）");
        pumpEvents(40);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && iedA.readItems.contains(
                         QStringLiteral("BAY01_IEDPROT/LLN0$SP$SGCB$NumOfSG")),
              "定值区切换预选成功读取 BAY01_IEDPROT/LLN0$SP$SGCB$NumOfSG(6)");

        cmd.controlStep = arp::scada::control_phase::Executing;
        ctrlResults.clear();
        check(channel.handleCommand(*cbSgcb, cmd), "发起定值区切换执行（写 $ActSG=3 + 回读核验）");
        pumpEvents(50);
        check(ctrlResults.size() == 1
                  && ctrlResults.at(0).second == arp::scada::control_result::Success
                  && iedA.actSg == 3u
                  && iedA.writtenItems.contains(
                         QStringLiteral("BAY01_IEDPROT/LLN0$SP$SGCB$ActSG"))
                  && iedA.readItems.contains(
                         QStringLiteral("BAY01_IEDPROT/LLN0$SP$SGCB$ActSG")),
              "定值区切换执行成功写 $ActSG=3 并完成 $ActSG 回读一致确认");
    }

    channel.stop();
    rtdb.close();
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgram, "用法：arp_studio_iec61850_e2e_check [--help | --version]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QApplication app(argc, argv);
    runEndToEnd();
    std::printf("%s: 通过 %d / %d 项\n", kProgram, gTotal - gFailed, gTotal);
    return gFailed == 0 ? 0 : 1;
}
