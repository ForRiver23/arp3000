#include "arp/front/serial_transport.h"

namespace arp {
namespace front {

namespace {

// 数据位取值只接受 5 到 8，serialLinkUsable 已经检查过。
QSerialPort::DataBits dataBitsOf(int bits)
{
    switch (bits) {
        case 5:
            return QSerialPort::Data5;
        case 6:
            return QSerialPort::Data6;
        case 7:
            return QSerialPort::Data7;
        default:
            return QSerialPort::Data8;
    }
}

// 停止位编码（CFGCOMMPORT.PARAASYNSTOPBIT）：0=1 位，1=1.5 位，2=2 位。serialLinkUsable 已校验范围。
QSerialPort::StopBits stopBitsOf(int bits)
{
    switch (bits) {
        case protocol::SerialStopBitsOneAndHalf:
            return QSerialPort::OneAndHalfStop;
        case protocol::SerialStopBitsTwo:
            return QSerialPort::TwoStop;
        default:
            return QSerialPort::OneStop;
    }
}

}  // namespace

SerialTransport::SerialTransport(QObject* parent)
    : ByteTransport(parent),
      m_port(new QSerialPort(this)),
      m_reconnectTimer(),
      m_device(),
      m_link(),
      m_reconnectMs(kDefaultReconnectMs),
      m_wanted(false)
{
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, SIGNAL(timeout()), this, SLOT(onReconnectTimer()));
    connect(m_port, SIGNAL(readyRead()), this, SLOT(onReadyRead()));
    connect(m_port, SIGNAL(error(QSerialPort::SerialPortError)), this,
            SLOT(onError(QSerialPort::SerialPortError)));
}

SerialTransport::~SerialTransport()
{
    m_wanted = false;
    m_reconnectTimer.stop();
    if (m_port->isOpen()) {
        m_port->close();
    }
}

void SerialTransport::setDeviceName(const QString& name)
{
    m_device = name;
}

QString SerialTransport::deviceName() const
{
    return m_device;
}

void SerialTransport::setSerialLink(const protocol::SerialLink& link)
{
    m_link = link;
}

const protocol::SerialLink& SerialTransport::serialLink() const
{
    return m_link;
}

void SerialTransport::setReconnectIntervalMs(int ms)
{
    m_reconnectMs = ms;
    if (m_reconnectMs <= 0) {
        m_reconnectTimer.stop();
    }
}

int SerialTransport::reconnectIntervalMs() const
{
    return m_reconnectMs;
}

void SerialTransport::open()
{
    m_wanted = true;
    if (m_port->isOpen()) {
        return;
    }
    openNow();
}

void SerialTransport::openNow()
{
    if (m_port->isOpen()) {
        return;
    }
    if (m_device.isEmpty()) {
        setErrorText(tr("未指定串口设备名"));
        return;
    }
    if (!protocol::serialLinkUsable(m_link)) {
        setErrorText(tr("串口波特率、数据位或停止位取值不合法"));
        return;
    }

    QSerialPort::Parity parity = QSerialPort::NoParity;
    switch (protocol::serialParity(m_link)) {
        case protocol::SerialParityNone:
            parity = QSerialPort::NoParity;
            break;
        case protocol::SerialParityOdd:
            parity = QSerialPort::OddParity;
            break;
        case protocol::SerialParityEven:
            parity = QSerialPort::EvenParity;
            break;
        default:
            setErrorText(tr("串口校验取值不认识，拒绝打开"));
            return;
    }

    m_port->setPortName(m_device);
    m_port->setBaudRate(m_link.PARAASYNBAUD);
    m_port->setDataBits(dataBitsOf(m_link.PARAASYNDATABIT));
    m_port->setStopBits(stopBitsOf(m_link.PARAASYNSTOPBIT));
    m_port->setParity(parity);
    m_port->setFlowControl(QSerialPort::NoFlowControl);
    if (!m_port->open(QIODevice::ReadWrite)) {
        setErrorText(m_port->errorString());
        scheduleReconnect();
        return;
    }
    m_reconnectTimer.stop();
    emit opened();
}

void SerialTransport::scheduleReconnect()
{
    if (!m_wanted || m_reconnectMs <= 0 || m_port->isOpen()) {
        return;
    }
    if (!m_reconnectTimer.isActive()) {
        m_reconnectTimer.start(m_reconnectMs);
    }
}

void SerialTransport::close()
{
    m_wanted = false;
    m_reconnectTimer.stop();
    if (!m_port->isOpen()) {
        return;
    }
    m_port->close();
    emit disconnected();
}

bool SerialTransport::isOpen() const
{
    return m_port->isOpen();
}

qint64 SerialTransport::write(const QByteArray& bytes)
{
    if (!m_port->isOpen()) {
        setErrorText(tr("串口未打开，无法发送"));
        return -1;
    }
    const qint64 written = m_port->write(bytes);
    if (written < 0) {
        setErrorText(m_port->errorString());
    }
    return written;
}

void SerialTransport::onReadyRead()
{
    const QByteArray bytes = m_port->readAll();
    if (!bytes.isEmpty()) {
        emit bytesReceived(bytes);
    }
}

void SerialTransport::onError(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError) {
        return;
    }
    setErrorText(m_port->errorString());
    // 设备被拔出时系统报资源错误，此时链路已经不可用，按断开处理并按重连间隔尝试重新打开。
    if (error == QSerialPort::ResourceError && m_port->isOpen()) {
        m_port->close();
        emit disconnected();
        scheduleReconnect();
    }
}

void SerialTransport::onReconnectTimer()
{
    if (!m_wanted || m_port->isOpen()) {
        return;
    }
    openNow();
}

}  // namespace front
}  // namespace arp
