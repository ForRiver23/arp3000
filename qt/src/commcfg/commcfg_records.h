#ifndef ARP_COMMCFG_RECORDS_H
#define ARP_COMMCFG_RECORDS_H

#include <QString>
#include <QVector>

namespace arp {
namespace commcfg {

struct ProtocolRow {
    int id;
    int protocolId;
    QString protocolName;
};

struct StdProtocolRow {
    int protocolId;
    QString protocolName;
};

struct PortModelRow {
    int id;
    QString portName;
    int portType;
    int portProtocolId;
    QString paraNetAddr;
    QString paraNetMask;
    QString paraNetGate;
    int paraNetPort;
};

struct CfgCommPortRow {
    int portId;
    QString portName;
    int portType;
    int portProtocolId;
    QString paraNetAddr;
    QString paraNetAddrB;
    QString paraNetMask;
    QString paraNetGate;
    int boundNet;
    int mainSlave;
    int ifUseFloatIp;
    int paraNetPort;
    int ifOpened;
    int portInSectId;
    int slavePortInSectId;
};

struct RtNodeInfoRow {
    int nodeId;
    QString nodeName;
    QString nodeIp1;
    QString nodeIp2;
    int bDoubleNet;
    int card1Status;
    int card2Status;
};

struct RtUnitInfoRow {
    int unitId;
    QString unitName;
    int doubleNet;
    QString ipA;
    QString ipB;
    int portA;
    int portB;
    int mainPortInSectId;
    int slavePortInSectId;
    int aChannelUsingYxId;
    int bChannelUsingYxId;
    int aYxId;
    int bYxId;
    int aYxStatus;
    int bYxStauts;
};

struct SysInfoTableRow {
    int netMode;
    int aNetYxId;
    int bNetYxId;
};

struct CommCfgSnapshot {
    QVector<ProtocolRow> protocols;
    QVector<StdProtocolRow> stdProtocols;
    QVector<PortModelRow> portModels;
    QVector<CfgCommPortRow> commPorts;
    QVector<RtNodeInfoRow> nodes;
    QVector<RtUnitInfoRow> units;
    SysInfoTableRow sysInfo;
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_RECORDS_H
