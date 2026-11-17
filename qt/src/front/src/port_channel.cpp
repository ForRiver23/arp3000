#include "arp/front/port_channel.h"

#include <QtCore/QDateTime>
#include <QtCore/QTimer>

#include "arp/front/front_log.h"
#include "arp/front/rtdb_sink.h"
#include "arp/front/serial_transport.h"
#include "arp/front/session_driver.h"
#include "arp/front/tcp_client_transport.h"
#include "arp/front/tcp_server_transport.h"
#include "arp/protocol/dual_net.h"

namespace arp {
namespace front {

namespace {

// 断线后传输按这个间隔重连。
const int kReconnectMs = 1000;

qint64 pointKey(protocol::PointRole role, int pointId)
{
    return (static_cast<qint64>(role) << 32) | static_cast<quint32>(pointId);
}

QString linkStateName(int state)
{
    switch (state) {
        case protocol::LinkStateDown:
            return QStringLiteral("断开");
        case protocol::LinkStateOpening:
            return QStringLiteral("建立中");
        case protocol::LinkStateUp:
            return QStringLiteral("已连接");
        case protocol::LinkStateStopped:
            return QStringLiteral("已停止");
        case protocol::LinkStateTimeout:
            return QStringLiteral("超时");
        default:
            return QStringLiteral("未知");
    }
}

QString sideName(int netSide)
{
    return netSide == protocol::NetSideB ? QStringLiteral("B") : QStringLiteral("A");
}

}  // namespace

PortChannel::PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : QObject(parent),
      m_driver(nullptr),
      m_config(config),
      m_pointIndex(),
      m_sink(sink),
      m_transports{nullptr, nullptr},
      m_running(false),
      m_rebuildPending(false),
      m_rebuilds(0),
      m_linkWasUp(false),
      m_pointsInvalid(false)
{
    // 同一角色同一点号配了多次时取第一条，与原来的线性查找一致。
    for (int i = m_config.points.size() - 1; i >= 0; --i) {
        const PointBinding& point = m_config.points.at(i);
        m_pointIndex.insert(pointKey(point.role, point.pointId), i);
    }
}

PortChannel::~PortChannel()
{
    delete m_driver;
    m_driver = nullptr;
}

bool PortChannel::start(QString* error)
{
    if (m_running) {
        return true;
    }
    if (!createTransports(error)) {
        return false;
    }
    m_running = true;
    if (!buildSession()) {
        *error = name() + QStringLiteral(" 无法建立会话");
        m_running = false;
        return false;
    }
    connectDriver();
    // 通讯建立（链路通、总召或第一轮轮询）之前，断面上这些点的值是前置上次运行时留下的，或者根本没有：
    // 先置无效（值保持），链路通了由新数据写回有效。前置崩溃重启、装置一开始就不应答时都不留死数据。
    invalidatePoints(QStringLiteral("通讯建立前"));
    m_driver->start();
    return true;
}

void PortChannel::stop()
{
    m_running = false;
    if (m_driver != nullptr) {
        m_driver->stop();
    }
    // 前置停了就没人刷新这些点：置无效，不让人机、历史、转发把停住的值当成现场值。
    invalidatePoints(QStringLiteral("端口停止"));
}

const PortConfig& PortChannel::config() const
{
    return m_config;
}

int PortChannel::linkState() const
{
    return m_driver != nullptr ? m_driver->linkState() : static_cast<int>(protocol::LinkStateDown);
}

int PortChannel::rebuildCount() const
{
    return m_rebuilds;
}

int PortChannel::netSideState(int netSide) const
{
    if (transport(netSide) == nullptr) {
        return -1;
    }
    return m_driver != nullptr && m_driver->sideOpen(netSide) ? 1 : 0;
}

void PortChannel::onLinkUp() {}

bool PortChannel::handleCommand(const ControlBinding& binding, const rtdb::CommandValue& command) {
    Q_UNUSED(binding);
    Q_UNUSED(command);
    return false;
}

const ControlBinding* PortChannel::findControl(qint64 ctrlSignalId) const {
    for (int i = 0; i < m_config.controls.size(); ++i) {
        if (m_config.controls.at(i).ctrlSignalId == ctrlSignalId) {
            return &m_config.controls.at(i);
        }
    }
    return nullptr;
}

void PortChannel::reportControl(qint64 ctrlSignalId, int controlStep, int result) {
    emit controlFinished(ctrlSignalId, controlStep, result);
    if (m_sink != nullptr) {
        m_sink->writeControlResult(ctrlSignalId, controlStep, result,
                                   QDateTime::currentMSecsSinceEpoch());
    }
}

const PortConfig& PortChannel::portConfig() const
{
    return m_config;
}

ByteTransport* PortChannel::transport(int netSide) const
{
    return m_transports[netSide == protocol::NetSideB ? 1 : 0];
}

bool PortChannel::dualRequested() const
{
    if (forwardReceiver()) {
        // 正向隔离只用 A 网一侧。
        return false;
    }
    const protocol::DualNetBinding& binding = m_config.binding;
    const bool asked = binding.doubleNet != 0 || binding.bDoubleNet != 0;
    if (m_config.port.PORTTYPE != 2) {
        // 串口没有地址，双串口的条件是配置要求双网且给出了 B 侧设备名。
        return asked && !m_config.deviceNameB.isEmpty();
    }
    return asked && !m_config.port.net.PARANETADDR.isEmpty() &&
           !m_config.port.net.PARANETADDRB.isEmpty();
}

RtdbSink* PortChannel::sink() const
{
    return m_sink;
}

const PointBinding* PortChannel::findPoint(protocol::PointRole role, int pointId) const
{
    const QHash<qint64, int>::const_iterator found =
        m_pointIndex.constFind(pointKey(role, pointId));
    if (found == m_pointIndex.constEnd()) {
        return nullptr;
    }
    return &m_config.points.at(found.value());
}

void PortChannel::setTransports(ByteTransport* sideA, ByteTransport* sideB)
{
    m_transports[0] = sideA;
    m_transports[1] = sideB;
}

bool PortChannel::createTransports(QString* error)
{
    if (m_transports[0] != nullptr) {
        return true;
    }
    if (m_config.port.PORTTYPE != 2) {
        // 串口：A 侧用 DEVICENAME，双串口时 B 侧用 DEVICENAMEB。参数来自 CFGCOMMPORT 的 PARAASYN* 列。
        if (m_config.deviceName.isEmpty()) {
            *error = name() + QStringLiteral(" 没有串口设备名（本机键 DEVICENAME）");
            return false;
        }
        SerialTransport* serialA = new SerialTransport(this);
        serialA->setDeviceName(m_config.deviceName);
        serialA->setSerialLink(m_config.port.serial);
        m_transports[0] = serialA;
        if (dualRequested()) {
            SerialTransport* serialB = new SerialTransport(this);
            serialB->setDeviceName(m_config.deviceNameB);
            serialB->setSerialLink(m_config.port.serial);
            m_transports[1] = serialB;
        }
        return true;
    }
    const protocol::NetLink& net = m_config.port.net;
    if (forwardReceiver()) {
        // 正向隔离的接收方：隔离装置只许高安全区一侧发起连接，这边监听 PARANETPORT。
        TcpServerTransport* server = new TcpServerTransport(this);
        server->setListenPort(net.PARANETPORT);
        m_transports[0] = server;
        return true;
    }
    const protocol::DualNetBinding& binding = m_config.binding;
    const bool dual = dualRequested();

    // 每侧端口：有 RTUNITINFO 的 PORTA、PORTB 就用它，否则用 PARANETPORT。与 DualNetPath::portFor
    // 一致。
    const int portA = binding.portA > 0 ? binding.portA : net.PARANETPORT;
    TcpClientTransport* sideA = new TcpClientTransport(this);
    sideA->setEndpoint(net.PARANETADDR, portA);
    sideA->setReconnectIntervalMs(kReconnectMs);
    m_transports[0] = sideA;

    if (dual) {
        const int portB = binding.portB > 0 ? binding.portB : net.PARANETPORT;
        TcpClientTransport* sideB = new TcpClientTransport(this);
        sideB->setEndpoint(net.PARANETADDRB, portB);
        sideB->setReconnectIntervalMs(kReconnectMs);
        m_transports[1] = sideB;
    }
    return true;
}

void PortChannel::connectDriver()
{
    connect(m_driver, SIGNAL(linkStateChanged(int)), this, SLOT(onDriverLinkState(int)));
    connect(m_driver, SIGNAL(sideChanged(int, bool)), this, SLOT(onDriverSideChanged(int, bool)));
    connect(m_driver, SIGNAL(sessionErrorRaised(int)), this, SLOT(onDriverSessionError(int)));
    connect(m_driver, SIGNAL(transportError(int, QString)), this,
            SLOT(onDriverTransportError(int, QString)));
    connect(m_driver, SIGNAL(transportDisconnected()), this, SLOT(onDriverTransportDisconnected()));
    connect(m_driver, SIGNAL(yxWritesReady(QVector<arp::protocol::YxFieldWrite>)), this,
            SLOT(onDriverYxWrites(QVector<arp::protocol::YxFieldWrite>)));
    connect(m_driver, SIGNAL(trafficObserved(bool, int, QByteArray)), this,
            SIGNAL(trafficObserved(bool, int, QByteArray)));
}

void PortChannel::scheduleRebuild()
{
    if (m_rebuildPending) {
        return;
    }
    m_rebuildPending = true;
    // 不在驱动自己的信号回调里删除驱动，等本轮事件处理完再重建。
    QTimer::singleShot(0, this, SLOT(rebuildSession()));
}

void PortChannel::rebuildSession()
{
    m_rebuildPending = false;
    if (!m_running) {
        return;
    }
    if (m_driver != nullptr) {
        // 会话判超时或序号错时连接可能还连着：先断开再重连，两端序号才一起从 0 开始。
        // 断开前先解除信号，免得断开通知再排一次重建。
        disconnect(m_driver, nullptr, this, nullptr);
        m_driver->stop();
    }
    delete m_driver;
    m_driver = nullptr;
    destroySession();
    ++m_rebuilds;
    if (!buildSession()) {
        logError(name() + QStringLiteral(" 重建会话失败"));
        m_running = false;
        emit linkStateChanged(linkState());
        return;
    }
    connectDriver();
    logInfo(name() + QStringLiteral(" 会话已重建，序号复位"));
    m_driver->start();
    // 旧驱动的信号已经解除，新会话的状态要另外告诉订阅方。
    emit linkStateChanged(linkState());
}

bool PortChannel::forwardReceiver() const
{
    return m_config.kind == PortKind::Iec104 && m_config.iec104.isolation == Isolation::Forward
           && m_config.port.PORTTYPE == 2;
}

QString PortChannel::name() const
{
    return QStringLiteral("端口 %1").arg(static_cast<qlonglong>(m_config.port.PORTID));
}

void PortChannel::onDriverLinkState(int state)
{
    logInfo(name() + QStringLiteral(" 链路状态：") + linkStateName(state));
    emit linkStateChanged(state);
    if (state == protocol::LinkStateUp) {
        m_linkWasUp = true;
        m_pointsInvalid = false;
        onLinkUp();
    } else if (state == protocol::LinkStateTimeout) {
        invalidatePoints(QStringLiteral("通讯中断"));
        scheduleRebuild();
    } else if (state == protocol::LinkStateDown && m_linkWasUp) {
        invalidatePoints(QStringLiteral("通讯中断"));
    }
}

void PortChannel::invalidatePoints(const QString& why)
{
    if (m_pointsInvalid || m_sink == nullptr) {
        return;
    }
    m_pointsInvalid = true;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    int marked = 0;
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& point = m_config.points.at(i);
        if (point.role == protocol::RoleAnalog || point.role == protocol::RoleDigital
            || point.role == protocol::RolePower) {
            m_sink->markInvalid(point.role, point.signalId, now);
            marked += 1;
        }
    }
    logError(name() + QStringLiteral(" %1，%2 个点置为无效").arg(why).arg(marked));
}

void PortChannel::markPointInvalid(const PointBinding& point)
{
    if (m_sink != nullptr) {
        m_sink->markInvalid(point.role, point.signalId, QDateTime::currentMSecsSinceEpoch());
    }
}

void PortChannel::onDriverSideChanged(int netSide, bool up)
{
    logInfo(name() + QStringLiteral(" 网%1 ").arg(sideName(netSide)) +
            (up ? QStringLiteral("连上") : QStringLiteral("断开")));
}

void PortChannel::onDriverSessionError(int error)
{
    logError(name() + QStringLiteral(" 会话错误 %1").arg(error));
}

void PortChannel::onDriverTransportError(int netSide, const QString& text)
{
    logError(name() + QStringLiteral(" 网%1 传输错误：%2").arg(sideName(netSide)).arg(text));
}

void PortChannel::onDriverTransportDisconnected()
{
    invalidatePoints(QStringLiteral("通讯中断"));
    // 所有侧都断开后会话已经不能用，丢弃并在传输重连后用新会话开始。
    scheduleRebuild();
}

void PortChannel::onDriverYxWrites(const QVector<protocol::YxFieldWrite>& writes)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < writes.size(); ++i) {
        const protocol::YxFieldWrite& write = writes.at(i);
        m_sink->writeDigital(write.yxSignalId, write.realValue, write.status, now);
    }
}

}  // namespace front
}  // namespace arp
