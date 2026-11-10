#include "loopback_check.h"

#include <QtCore/QCoreApplication>

#include "arp/front/iec104_front_driver.h"
#include "arp/front/modbus_tcp_front_driver.h"
#include "arp/front/tcp_client_transport.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"
#include "arp/front/testing/check_config.h"
#include "arp/front/testing/peer_server.h"

namespace arp {
namespace front {

namespace {

// 保持寄存器读取的起始点与个数。仿真对端中 0..15 号保持寄存器的值为 100..115。
const int kHoldingFirst = 0;
const int kHoldingCount = 10;
const int kHoldingBase = 100;
// 输入寄存器 4 号的值为 0x1234。
const int kInputChannel = 4;
const int kInputValue = 0x1234;
// 遥信点与遥测点，对应仿真对端发出的信息体地址。
const quint32 kDigitalPointId = 1001;
const quint32 kAnalogPointId = 1003;
const int kAnalogPointValue = 1000;
// 站总召唤的激活确认与结束帧的传送原因。
const int kCotActivationConfirm = 7;
const int kCotActivationTermination = 10;

const quint32 kSignalInvalidBit = 0x80;

const protocol::Iec104Apdu* findIec104(const QVector<protocol::Iec104Apdu>& apdus, int typeId,
                                       int cot)
{
    for (int i = 0; i < apdus.size(); ++i) {
        if (apdus.at(i).typeId == typeId && apdus.at(i).cot == cot) {
            return &apdus.at(i);
        }
    }
    return nullptr;
}

}  // namespace

LoopbackCheck::LoopbackCheck(QObject* parent)
    : QObject(parent),
      m_iecPeer(new PeerServer(PeerServer::Kind::Iec104, this)),
      m_modbusPeer(new PeerServer(PeerServer::Kind::ModbusTcp, this)),
      m_iecSession(new protocol::Iec104Session(iec104CheckName())),
      m_modbusSession(new protocol::ModbusTcpSession(modbusTcpCheckName())),
      m_iecTransport(new TcpClientTransport(this)),
      m_modbusTransport(new TcpClientTransport(this)),
      m_iecDriver(new Iec104FrontDriver(m_iecSession, m_iecTransport, nullptr, this)),
      m_modbusDriver(new ModbusTcpFrontDriver(m_modbusSession, m_modbusTransport, nullptr, this)),
      m_timeout(),
      m_stage(Stage::IecWaitEnd),
      m_giSent(false),
      m_iecApdus()
{
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(kCheckTotalTimeoutMs);
    connect(&m_timeout, SIGNAL(timeout()), this, SLOT(onTimeout()));

    connect(m_iecDriver, SIGNAL(linkStateChanged(int)), this, SLOT(onIecLinkChanged(int)));
    connect(m_iecDriver, SIGNAL(apduReceived(arp::protocol::Iec104Apdu)), this,
            SLOT(onIecApdu(arp::protocol::Iec104Apdu)));
    connect(m_iecDriver, SIGNAL(sessionErrorRaised(int)), this, SLOT(onSessionError(int)));
    connect(m_iecDriver, SIGNAL(transportError(int, QString)), this,
            SLOT(onTransportError(int, QString)));

    connect(m_modbusDriver, SIGNAL(transportOpened()), this, SLOT(onModbusOpened()));
    connect(m_modbusDriver, SIGNAL(messageReceived(arp::protocol::ModbusMessage)), this,
            SLOT(onModbusMessage(arp::protocol::ModbusMessage)));
    connect(m_modbusDriver, SIGNAL(sessionErrorRaised(int)), this, SLOT(onSessionError(int)));
    connect(m_modbusDriver, SIGNAL(transportError(int, QString)), this,
            SLOT(onTransportError(int, QString)));
}

LoopbackCheck::~LoopbackCheck()
{
    delete m_iecSession;
    delete m_modbusSession;
}

bool LoopbackCheck::start()
{
    if (!m_iecPeer->listen() || !m_modbusPeer->listen()) {
        writeStderrLine(QStringLiteral("cannot listen on the loopback address"));
        return false;
    }
    configureLinks();
    m_timeout.start();
    m_iecDriver->start();
    return true;
}

void LoopbackCheck::configureLinks()
{
    const protocol::CommPortLink iecPort = checkPortFor(m_iecPeer->port(), kCheckIec104ProtocolId);
    m_iecSession->setCommPort(iecPort);
    m_iecSession->setCommonAddress(static_cast<quint16>(kCheckCommonAddress));
    m_iecTransport->setEndpointFromNetLink(iecPort.net);
    m_iecTransport->setReconnectIntervalMs(0);

    const protocol::CommPortLink modbusPort =
        checkPortFor(m_modbusPeer->port(), kCheckModbusProtocolId);
    m_modbusSession->setCommPort(modbusPort);
    m_modbusTransport->setEndpointFromNetLink(modbusPort.net);
    m_modbusTransport->setReconnectIntervalMs(0);
}

void LoopbackCheck::fail(const QString& reason)
{
    if (m_stage == Stage::Done || m_stage == Stage::Failed) {
        return;
    }
    m_stage = Stage::Failed;
    m_timeout.stop();
    m_iecDriver->stop();
    m_modbusDriver->stop();
    writeStderrLine(reason);
    QCoreApplication::exit(1);
}

void LoopbackCheck::onTimeout()
{
    fail(QStringLiteral("timed out after %1 seconds").arg(kCheckTotalTimeoutMs / 1000));
}

void LoopbackCheck::onSessionError(int error)
{
    fail(QStringLiteral("session reported error %1").arg(error));
}

void LoopbackCheck::onTransportError(int netSide, const QString& text)
{
    // 只作诊断输出；是否失败由会话结果和超时决定。
    writeStderrLine(QStringLiteral("note: side %1 transport: %2").arg(netSide).arg(text));
}

void LoopbackCheck::onIecLinkChanged(int state)
{
    if (m_stage != Stage::IecWaitEnd || m_giSent) {
        return;
    }
    if (state != static_cast<int>(protocol::LinkStateUp)) {
        return;
    }
    m_giSent = true;
    writeStdout(QStringLiteral("iec104: link up after STARTDT\n"));
    if (!m_iecDriver->generalInterrogation(static_cast<quint8>(kCheckGiQualifier))) {
        fail(QStringLiteral("general interrogation could not be encoded or written"));
    }
}

void LoopbackCheck::onIecApdu(const protocol::Iec104Apdu& apdu)
{
    if (m_stage != Stage::IecWaitEnd) {
        return;
    }
    m_iecApdus.append(apdu);
    const bool isGiEnd = apdu.format == protocol::Iec104FormatI &&
                         apdu.typeId == protocol::C_IC_NA_1 &&
                         apdu.cot == kCotActivationTermination;
    if (isGiEnd) {
        // 结束帧之后不再接收，核对放到下一轮事件循环里做，避免在收包回调中关闭链路。
        m_stage = Stage::IecVerify;
        QTimer::singleShot(0, this, SLOT(onIecVerify()));
    }
}

void LoopbackCheck::onIecVerify()
{
    if (m_stage != Stage::IecVerify) {
        return;
    }
    if (!verifyIec104()) {
        return;
    }
    m_iecDriver->stop();
    m_stage = Stage::ModbusHolding;
    m_modbusDriver->start();
}

bool LoopbackCheck::verifyIec104()
{
    return checkGiConfirm() && checkDigitalPoint() && checkAnalogPoint() && checkGiEnd();
}

bool LoopbackCheck::checkGiConfirm()
{
    const protocol::Iec104Apdu* confirm =
        findIec104(m_iecApdus, protocol::C_IC_NA_1, kCotActivationConfirm);
    if (confirm == nullptr) {
        fail(QStringLiteral("no activation confirmation for general interrogation"));
        return false;
    }
    if (confirm->infoByte != kCheckGiQualifier) {
        fail(QStringLiteral("activation confirmation carries the wrong qualifier"));
        return false;
    }
    writeStdout(QStringLiteral("iec104: general interrogation confirmed, qualifier %1\n")
                    .arg(static_cast<int>(confirm->infoByte)));
    return true;
}

bool LoopbackCheck::checkDigitalPoint()
{
    const protocol::Iec104Apdu* digital = findIec104(m_iecApdus, protocol::M_SP_NA_1, 20);
    if (digital == nullptr || digital->pointId != kDigitalPointId ||
        digital->role != protocol::RoleDigital) {
        fail(QStringLiteral("digital point 1001 is missing or has the wrong role"));
        return false;
    }
    const bool on = (digital->infoByte & 0x01) != 0;
    const bool invalid = (digital->infoByte & kSignalInvalidBit) != 0;
    if (!on || invalid) {
        fail(QStringLiteral("digital point 1001 is not 'on' with valid quality"));
        return false;
    }
    writeStdout(
        QStringLiteral("iec104: digital point %1 = on, quality valid\n").arg(kDigitalPointId));
    return true;
}

bool LoopbackCheck::checkAnalogPoint()
{
    const protocol::Iec104Apdu* analog = findIec104(m_iecApdus, protocol::M_ME_NA_1, 20);
    if (analog == nullptr || analog->pointId != kAnalogPointId ||
        analog->role != protocol::RoleAnalog) {
        fail(QStringLiteral("analog point 1003 is missing or has the wrong role"));
        return false;
    }
    if (!analog->hasInteger || analog->integerValue != kAnalogPointValue) {
        fail(QStringLiteral("analog point 1003 value is not 1000"));
        return false;
    }
    writeStdout(QStringLiteral("iec104: analog point %1 = %2\n")
                    .arg(kAnalogPointId)
                    .arg(static_cast<int>(analog->integerValue)));
    return true;
}

bool LoopbackCheck::checkGiEnd()
{
    if (findIec104(m_iecApdus, protocol::C_IC_NA_1, kCotActivationTermination) == nullptr) {
        fail(QStringLiteral("no general interrogation termination"));
        return false;
    }
    writeStdout(QStringLiteral("iec104: general interrogation terminated\n"));
    return true;
}

void LoopbackCheck::onModbusOpened()
{
    if (m_stage != Stage::ModbusHolding) {
        return;
    }
    if (!sendHoldingRead()) {
        fail(QStringLiteral("holding register read could not be encoded or written"));
    }
}

bool LoopbackCheck::sendHoldingRead()
{
    protocol::ModbusRequest request;
    const protocol::SessionError bound = protocol::ModbusRtuSession::bindRead(
        protocol::ModbusRtuSession::analogPoint(0, 501), protocol::ModbusReadHoldingRegisters,
        static_cast<quint8>(kCheckModbusSlave), static_cast<quint16>(kHoldingCount), &request);
    if (bound != protocol::SessionOk) {
        return false;
    }
    return m_modbusDriver->sendRequest(request);
}

bool LoopbackCheck::sendInputRead()
{
    protocol::ModbusRequest request;
    const protocol::SessionError bound = protocol::ModbusRtuSession::bindRead(
        protocol::ModbusRtuSession::powerPoint(kInputChannel, 602),
        protocol::ModbusReadInputRegisters, static_cast<quint8>(kCheckModbusSlave),
        static_cast<quint16>(1), &request);
    if (bound != protocol::SessionOk) {
        return false;
    }
    return m_modbusDriver->sendRequest(request);
}

void LoopbackCheck::onModbusMessage(const protocol::ModbusMessage& message)
{
    if (m_stage == Stage::ModbusHolding) {
        if (checkHoldingRegisters(message)) {
            m_stage = Stage::ModbusInput;
            QTimer::singleShot(0, this, SLOT(onModbusNext()));
        }
    } else if (m_stage == Stage::ModbusInput) {
        if (checkInputRegister(message)) {
            m_stage = Stage::Done;
            QTimer::singleShot(0, this, SLOT(onAllDone()));
        }
    }
}

bool LoopbackCheck::checkHoldingRegisters(const protocol::ModbusMessage& message)
{
    if (message.error != protocol::SessionOk || message.exception) {
        fail(QStringLiteral("holding register read returned an error or exception"));
        return false;
    }
    if (message.function != protocol::ModbusReadHoldingRegisters ||
        message.registers.size() != kHoldingCount) {
        fail(QStringLiteral("holding register read returned the wrong function or count"));
        return false;
    }
    QString values;
    for (int i = 0; i < kHoldingCount; ++i) {
        const int value = message.registers.at(i);
        if (value != kHoldingBase + i) {
            fail(QStringLiteral("holding register %1 value %2, expected %3")
                     .arg(kHoldingFirst + i)
                     .arg(value)
                     .arg(kHoldingBase + i));
            return false;
        }
        values += QStringLiteral(" %1").arg(value);
    }
    writeStdout(QStringLiteral("modbus tcp: holding registers %1..%2 =%3\n")
                    .arg(kHoldingFirst)
                    .arg(kHoldingFirst + kHoldingCount - 1)
                    .arg(values));
    return true;
}

bool LoopbackCheck::checkInputRegister(const protocol::ModbusMessage& message)
{
    if (message.error != protocol::SessionOk || message.exception) {
        fail(QStringLiteral("input register read returned an error or exception"));
        return false;
    }
    if (message.function != protocol::ModbusReadInputRegisters || message.registers.size() != 1) {
        fail(QStringLiteral("input register read returned the wrong function or count"));
        return false;
    }
    if (message.registers.at(0) != kInputValue) {
        fail(QStringLiteral("input register %1 value mismatch, expected 0x%2")
                 .arg(kInputChannel)
                 .arg(kInputValue, 4, 16, QLatin1Char('0')));
        return false;
    }
    writeStdout(QStringLiteral("modbus tcp: input register %1 = 0x%2\n")
                    .arg(kInputChannel)
                    .arg(message.registers.at(0), 4, 16, QLatin1Char('0')));
    return true;
}

void LoopbackCheck::onModbusNext()
{
    if (m_stage != Stage::ModbusInput) {
        return;
    }
    if (!sendInputRead()) {
        fail(QStringLiteral("input register read could not be encoded or written"));
    }
}

void LoopbackCheck::onAllDone()
{
    if (m_stage != Stage::Done) {
        return;
    }
    m_timeout.stop();
    m_iecDriver->stop();
    m_modbusDriver->stop();
    writeStdout(
        QStringLiteral("PASS: front loopback check (IEC 60870-5-104 and Modbus TCP over TCP)\n"));
    QCoreApplication::exit(0);
}

}  // namespace front
}  // namespace arp
