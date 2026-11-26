#include "arp/front/testing/check_config.h"

#include "arp/core/cli.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>
#include <QtCore/QTextStream>

#include <string>
#include <vector>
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
    port.PORTID = 1;
    port.PORTLOGICID = 1;
    port.IFOPENED = 1;
    port.PORTUSAGE = protocol::CommPortUsageAcquisition;
    port.NODEALIAID = 1;
    port.SITEID = 1;
    port.PORTINSECTID = 1;
    port.PORTTYPE = protocol::CommPortTypeNetwork;
    port.PORTPROTOCOLID = protocolId;
    port.POLLINGINTV = 1000;
    port.IDLEINTV = 500;
    port.net.PARANETPORT = serverPort;
    port.net.useBackup = false;
    port.net.PARANETADDR = QHostAddress(QHostAddress::LocalHost).toString();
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

bool parseCheckArguments(const char *program, const char *usage, int *exitCode)
{
    arp::core::Cli cli(program, usage);
    std::vector<std::string> args;
    const QStringList qtArgs = QCoreApplication::arguments();
    for (int i = 0; i < qtArgs.size(); ++i) {
        args.push_back(qtArgs.at(i).toStdString());
    }
    return cli.parse(args, exitCode) == arp::core::CliAction::Run;
}

void writeErrorLine(const char* program, const QString& text)
{
    writeTo(stderr,
            QString::fromLatin1(program) + QStringLiteral(": ") + text + QStringLiteral("\n"));
}

}  // namespace front
}  // namespace arp
