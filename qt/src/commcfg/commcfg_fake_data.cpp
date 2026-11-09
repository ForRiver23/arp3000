#include "commcfg_fake_data.h"
#include "commcfg_field_names.h"

namespace commcfg {

CommCfgSnapshot buildFakeCommCfgSnapshot()
{
    CommCfgSnapshot snap;

    ProtocolRow p1;
    p1.id = 1;
    p1.protocolId = 103;
    p1.protocolName = QString::fromUtf8("IEC 103");
    snap.protocols.append(p1);

    ProtocolRow p2;
    p2.id = 2;
    p2.protocolId = 104;
    p2.protocolName = QString::fromUtf8("IEC 104");
    snap.protocols.append(p2);

    ProtocolRow p3;
    p3.id = 3;
    p3.protocolId = 301;
    p3.protocolName = QString::fromUtf8("Modbus RTU");
    snap.protocols.append(p3);

    ProtocolRow p4;
    p4.id = 4;
    p4.protocolId = 302;
    p4.protocolName = QString::fromUtf8("Modbus TCP");
    snap.protocols.append(p4);

    ProtocolRow p5;
    p5.id = 5;
    p5.protocolId = 400;
    p5.protocolName = QString::fromUtf8("CAN");
    snap.protocols.append(p5);

    StdProtocolRow sp1;
    sp1.protocolId = 104;
    sp1.protocolName = QString::fromUtf8("IEC 104");
    snap.stdProtocols.append(sp1);

    StdProtocolRow sp2;
    sp2.protocolId = 103;
    sp2.protocolName = QString::fromUtf8("IEC 103");
    snap.stdProtocols.append(sp2);

    PortModelRow pm1;
    pm1.id = 1;
    pm1.portName = QString::fromUtf8("网口模板-甲");
    pm1.portType = 2;
    pm1.portProtocolId = 104;
    pm1.paraNetAddr = QString::fromUtf8(kAddressPlaceholder);
    pm1.paraNetMask = QString::fromUtf8(kAddressPlaceholder);
    pm1.paraNetGate = QString::fromUtf8(kAddressPlaceholder);
    pm1.paraNetPort = 2404;
    snap.portModels.append(pm1);

    PortModelRow pm2;
    pm2.id = 2;
    pm2.portName = QString::fromUtf8("串口模板-乙");
    pm2.portType = 1;
    pm2.portProtocolId = 301;
    pm2.paraNetAddr = QString::fromUtf8(kAddressPlaceholder);
    pm2.paraNetMask = QString::fromUtf8(kAddressPlaceholder);
    pm2.paraNetGate = QString::fromUtf8(kAddressPlaceholder);
    pm2.paraNetPort = 0;
    snap.portModels.append(pm2);

    CfgCommPortRow cp1;
    cp1.portId = 101;
    cp1.portName = QString::fromUtf8("端口-主链路");
    cp1.portType = 2;
    cp1.portProtocolId = 104;
    cp1.paraNetAddr = QString::fromUtf8(kAddressPlaceholder);
    cp1.paraNetAddrB = QString::fromUtf8(kAddressPlaceholder);
    cp1.paraNetMask = QString::fromUtf8(kAddressPlaceholder);
    cp1.paraNetGate = QString::fromUtf8(kAddressPlaceholder);
    cp1.boundNet = 0;
    cp1.mainSlave = 1;
    cp1.ifUseFloatIp = 0;
    cp1.paraNetPort = 2404;
    cp1.ifOpened = 1;
    cp1.portInSectId = 10;
    cp1.slavePortInSectId = 11;
    snap.commPorts.append(cp1);

    CfgCommPortRow cp2;
    cp2.portId = 102;
    cp2.portName = QString::fromUtf8("端口-备链路");
    cp2.portType = 2;
    cp2.portProtocolId = 302;
    cp2.paraNetAddr = QString::fromUtf8(kAddressPlaceholder);
    cp2.paraNetAddrB = QString::fromUtf8(kAddressPlaceholder);
    cp2.paraNetMask = QString::fromUtf8(kAddressPlaceholder);
    cp2.paraNetGate = QString::fromUtf8(kAddressPlaceholder);
    cp2.boundNet = 1;
    cp2.mainSlave = 0;
    cp2.ifUseFloatIp = 1;
    cp2.paraNetPort = 502;
    cp2.ifOpened = 1;
    cp2.portInSectId = 20;
    cp2.slavePortInSectId = 21;
    snap.commPorts.append(cp2);

    RtNodeInfoRow n1;
    n1.nodeId = 1;
    n1.nodeName = QString::fromUtf8("前置节点-示例");
    n1.nodeIp1 = QString::fromUtf8(kAddressPlaceholder);
    n1.nodeIp2 = QString::fromUtf8(kAddressPlaceholder);
    n1.bDoubleNet = 1;
    n1.card1Status = 1;
    n1.card2Status = 0;
    snap.nodes.append(n1);

    RtUnitInfoRow u1;
    u1.unitId = 1001;
    u1.unitName = QString::fromUtf8("装置-双网");
    u1.doubleNet = 1;
    u1.ipA = QString::fromUtf8(kAddressPlaceholder);
    u1.ipB = QString::fromUtf8(kAddressPlaceholder);
    u1.portA = 2404;
    u1.portB = 2405;
    u1.mainPortInSectId = 10;
    u1.slavePortInSectId = 11;
    u1.aChannelUsingYxId = 30001;
    u1.bChannelUsingYxId = 30002;
    u1.aYxId = 31001;
    u1.bYxId = 31002;
    u1.aYxStatus = 1;
    u1.bYxStauts = 0;
    snap.units.append(u1);

    RtUnitInfoRow u2;
    u2.unitId = 1002;
    u2.unitName = QString::fromUtf8("装置-单网");
    u2.doubleNet = 0;
    u2.ipA = QString::fromUtf8(kAddressPlaceholder);
    u2.ipB = QString::fromUtf8(kAddressPlaceholder);
    u2.portA = 502;
    u2.portB = 0;
    u2.mainPortInSectId = 20;
    u2.slavePortInSectId = 0;
    u2.aChannelUsingYxId = 30011;
    u2.bChannelUsingYxId = 0;
    u2.aYxId = 31011;
    u2.bYxId = 0;
    u2.aYxStatus = 1;
    u2.bYxStauts = 0;
    snap.units.append(u2);

    snap.sysInfo.netMode = 1;
    snap.sysInfo.aNetYxId = 20001;
    snap.sysInfo.bNetYxId = 20002;

    return snap;
}

} // namespace commcfg
