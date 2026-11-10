#ifndef ARP_COMMCFG_FIELD_NAMES_H
#define ARP_COMMCFG_FIELD_NAMES_H

#include <Qt>

namespace arp {
namespace commcfg {

/* 仅供模型内部绑定。界面表头读 DisplayRole，不读这个角色。 */
enum CommCfgItemRole {
    CommCfgColumnKeyRole = Qt::UserRole + 32
};

const char kProtocolsProtocolName[] = "PROTOCOLNAME";

const char kStdProtocolName[] = "PROTOCOLNAME";

const char kPortModelPortName[] = "PORTNAME";
const char kPortModelParaNetMask[] = "PARANETMASK";
const char kPortModelParaNetGate[] = "PARANETGATE";
const char kPortModelParaNetPort[] = "PARANETPORT";

const char kCfgCommPortPortName[] = "PORTNAME";
const char kCfgCommPortPortType[] = "PORTTYPE";
const char kCfgCommPortPortProtocolId[] = "PORTPROTOCOLID";
const char kCfgCommPortParaNetAddr[] = "PARANETADDR";
const char kCfgCommPortParaNetAddrB[] = "PARANETADDRB";
const char kCfgCommPortParaNetMask[] = "PARANETMASK";
const char kCfgCommPortParaNetGate[] = "PARANETGATE";
const char kCfgCommPortBoundNet[] = "BOUNDNET";
const char kCfgCommPortMainSlave[] = "MAINSLAVE";
const char kCfgCommPortIfUseFloatIp[] = "IFUSEFLOATIP";
const char kCfgCommPortParaNetPort[] = "PARANETPORT";
const char kCfgCommPortIfOpened[] = "IFOPENED";
const char kCfgCommPortPortInSectId[] = "PORTINSECTID";
const char kCfgCommPortSlavePortInSectId[] = "SLAVEPORTINSECTID";

const char kRtNodeInfoNodeName[] = "NODENAME";
const char kRtNodeInfoNodeIp1[] = "NODEIP1";
const char kRtNodeInfoNodeIp2[] = "NODEIP2";
const char kRtNodeInfoBDoubleNet[] = "BDOUBLENET";
const char kRtNodeInfoCard1Status[] = "CARD1STATUS";
const char kRtNodeInfoCard2Status[] = "CARD2STATUS";

const char kRtUnitInfoUnitName[] = "UNITNAME";
const char kRtUnitInfoDoubleNet[] = "DOUBLENET";
const char kRtUnitInfoIpA[] = "IPA";
const char kRtUnitInfoIpB[] = "IPB";
const char kRtUnitInfoPortA[] = "PORTA";
const char kRtUnitInfoPortB[] = "PORTB";
const char kRtUnitInfoMainPortInSectId[] = "MAINPORTINSECTID";
const char kRtUnitInfoSlavePortInSectId[] = "SLAVEPORTINSECTID";
const char kRtUnitInfoAChannelUsingYxId[] = "ACHANNELUSINGYXID";
const char kRtUnitInfoBChannelUsingYxId[] = "BCHANNELUSINGYXID";
const char kRtUnitInfoAYxId[] = "AYXID";
const char kRtUnitInfoBYxId[] = "BYXID";
const char kRtUnitInfoAYxStatus[] = "AYXSTATUS";
const char kRtUnitInfoBYxStauts[] = "BYXSTAUTS";

const char kSysInfoNetMode[] = "NETMODE";
const char kSysInfoANetYxId[] = "ANETYXID";
const char kSysInfoBNetYxId[] = "BNETYXID";

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_FIELD_NAMES_H
