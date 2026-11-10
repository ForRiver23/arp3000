#include "check_config.h"

#include <QtCore/QTextStream>
#include <QtNetwork/QHostAddress>
#include <cstdio>

namespace arp {
namespace front {

namespace {

void writeTo(FILE* stream, const QString& text)
{
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text;
    out.flush();
}

}  // namespace

protocol::ProtocolName iec104CheckName()
{
    protocol::ProtocolName value;
    value.protocolsId = 2;
    value.protocolId = kCheckIec104ProtocolId;
    value.protocolName = QString::fromLatin1("IEC 60870-5-104");
    value.realProtocolId = QString::fromLatin1("IEC60870-5-104");
    value.tagInfo = QString::fromLatin1("104");
    return value;
}

protocol::ProtocolName modbusTcpCheckName()
{
    protocol::ProtocolName value;
    value.protocolsId = 4;
    value.protocolId = kCheckModbusProtocolId;
    value.protocolName = QString::fromLatin1("Modbus TCP");
    value.realProtocolId = QString::fromLatin1("MODBUS-TCP");
    value.tagInfo = QString::fromLatin1("TCP");
    return value;
}

protocol::CommPortLink checkPortFor(quint16 serverPort, qint64 protocolId)
{
    protocol::CommPortLink port;
    port.portId = 1;
    port.portLogicId = 1;
    port.ifOpened = 1;
    port.portUsage = 1;
    port.nodeAliaId = 1;
    port.siteId = 1;
    port.portInSectId = 1;
    port.portType = 2;
    port.portProtocolId = protocolId;
    port.pollingIntv = 1000;
    port.idleIntv = 500;
    port.net.paraNetPort = serverPort;
    port.net.useBackup = false;
    port.net.primaryAddr = QHostAddress(QHostAddress::LocalHost).toString();
    return port;
}

void writeStdout(const QString& text)
{
    writeTo(stdout, text);
}

void writeStderrLine(const QString& text)
{
    writeErrorLine(kCheckProgramName, text);
}

void writeErrorLine(const char* program, const QString& text)
{
    writeTo(stderr,
            QString::fromLatin1(program) + QStringLiteral(": ") + text + QStringLiteral("\n"));
}

}  // namespace front
}  // namespace arp
