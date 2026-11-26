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
#include "arp/protocol/modbus_types.h"

namespace arp {
namespace front {

namespace {

// 断线后传输按这个间隔重连。
const int kReconnectMs = 1000;
// 热备升主后的建链宽限期：在此期间保留同步来的热备有效断面，超时仍未建链才置 IV。
const int kHotStandbyGraceMs = 5000;

qint64 pointKey(protocol::PointRole role, int pointId)
{
    return (static_cast<qint64>(role) << 32) | static_cast<quint32>(pointId);
}

qint64 failedPointKey(const PointBinding& point)
{
    // 按（角色，信号号）区分失败点，避免同一端口多台从站共用寄存器地址时互相覆盖。
    return (static_cast<qint64>(point.role) << 48) ^ point.signalId;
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

// 同一条错误日志的最短间隔：装置一直回坏帧时每轮都失败，不能刷屏。
const qint64 kLogThrottleMs = 60000;

// Modbus 异常码的含义（Modbus Application Protocol V1.1b3 第 7 节）。
QString modbusExceptionName(int code)
{
    switch (code) {
        case 1:
            return QStringLiteral("非法功能码");
        case 2:
            return QStringLiteral("非法数据地址");
        case 3:
            return QStringLiteral("非法数据值");
        case 4:
            return QStringLiteral("从站设备故障");
        case 5:
            return QStringLiteral("确认");
        case 6:
            return QStringLiteral("从站设备忙");
        case 8:
            return QStringLiteral("存储奇偶校验错");
        case 10:
            return QStringLiteral("网关路径不可用");
        case 11:
            return QStringLiteral("网关目标设备无应答");
        default:
            return QStringLiteral("未定义");
    }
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
      m_pointsInvalid(false),
      m_hotGraceTimer(new QTimer(this))
{
    m_hotGraceTimer->setSingleShot(true);
    m_hotGraceTimer->setInterval(kHotStandbyGraceMs);
    connect(m_hotGraceTimer, SIGNAL(timeout()), this, SLOT(onHotGraceTimeout()));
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

bool PortChannel::start(QString* error, bool preserveHotImage)
{
    if (m_running) {
        return true;
    }
    if (!createTransports(error)) {
        return false;
    }
    m_running = true;
    m_linkWasUp = false;
    m_pointsInvalid = false;
    if (!buildSession()) {
        *error = name() + QStringLiteral(" 无法建立会话");
        m_running = false;
        return false;
    }
    connectDriver();
    if (preserveHotImage) {
        // 热备升主：保留主机同步过来的有效断面，避免切换瞬间全站刷 IV 风暴；超时仍未建链再置无效。
        m_hotGraceTimer->start();
    } else {
        // 通讯建立（链路通、总召或第一轮轮询）之前，断面上这些点的值是前置上次运行时留下的，或者根本没有：
        // 先置无效（值保持），链路通了由新数据写回有效。前置崩溃重启、装置一开始就不应答时都不留死数据。
        invalidatePoints(QStringLiteral("通讯建立前"));
    }
    m_driver->start();
    return true;
}

void PortChannel::stop(bool invalidateOnStop)
{
    m_running = false;
    m_hotGraceTimer->stop();
    if (m_driver != nullptr) {
        m_driver->stop();
    }
    if (invalidateOnStop) {
        // 前置停了就没人刷新这些点：置无效，不让人机、历史、转发把停住的值当成现场值。
        invalidatePoints(QStringLiteral("端口停止"));
    }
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
    if (!protocol::isNetworkPortType(m_config.port.PORTTYPE)) {
        // 串口/CAN 没有地址，双通道的条件是配置要求双网且给出了 B 侧设备名。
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
    if (protocol::isSerialPortType(m_config.port.PORTTYPE)
        || protocol::isCanPortType(m_config.port.PORTTYPE)) {
        // 串口/CAN：A 侧用 DEVICENAME，双通道时 B 侧用 DEVICENAMEB。参数来自 CFGCOMMPORT 的 PARAASYN* 列。
        if (m_config.deviceName.isEmpty()) {
            *error = name() + QStringLiteral(" 没有串口设备名（本机键 DEVICENAME）");
            return false;
        }
        SerialTransport* serialA = new SerialTransport(this);
        serialA->setDeviceName(m_config.deviceName);
        serialA->setSerialLink(m_config.port.serial);
        serialA->setReconnectIntervalMs(kReconnectMs);
        m_transports[0] = serialA;
        if (dualRequested()) {
            SerialTransport* serialB = new SerialTransport(this);
            serialB->setDeviceName(m_config.deviceNameB);
            serialB->setSerialLink(m_config.port.serial);
            serialB->setReconnectIntervalMs(kReconnectMs);
            m_transports[1] = serialB;
        }
        return true;
    }
    if (!protocol::isNetworkPortType(m_config.port.PORTTYPE)) {
        *error = name()
                 + QStringLiteral(" 端口类型 %1 无法建立传输层（仅支持 COM 2..5、ETH 6、CAN 1）")
                       .arg(m_config.port.PORTTYPE);
        return false;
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
           && protocol::isNetworkPortType(m_config.port.PORTTYPE);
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
        m_hotGraceTimer->stop();
        m_linkWasUp = true;
        m_pointsInvalid = false;
        onLinkUp();
    } else if (state == protocol::LinkStateTimeout) {
        m_hotGraceTimer->stop();
        invalidatePoints(QStringLiteral("通讯中断"));
        scheduleRebuild();
    } else if (state == protocol::LinkStateDown && m_linkWasUp) {
        invalidatePoints(QStringLiteral("通讯中断"));
    }
}

void PortChannel::onHotGraceTimeout()
{
    if (m_running && !m_linkWasUp) {
        invalidatePoints(QStringLiteral("切换后建链超时"));
    }
}

void PortChannel::invalidatePoints(const QString& why)
{
    if (m_pointsInvalid || m_sink == nullptr) {
        return;
    }
    m_pointsInvalid = true;
    m_polledDigital.clear();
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
    if (point.role == protocol::RoleDigital) {
        m_polledDigital.remove(point.signalId);
    }
    if (m_sink != nullptr) {
        m_sink->markInvalid(point.role, point.signalId, QDateTime::currentMSecsSinceEpoch());
    }
}

void PortChannel::writePolledDigital(qint64 yxSignalId, double value, qint64 timeMs)
{
    if (m_sink == nullptr) {
        return;
    }
    // 断面里已经是这个值、品质有效：不再入队。断面也不重写，免得盖掉 scada 回写的品质和未确认标志。
    const QHash<qint64, double>::const_iterator last = m_polledDigital.constFind(yxSignalId);
    if (last != m_polledDigital.constEnd() && last.value() == value) {
        return;
    }
    if (m_sink->writeDigital(yxSignalId, value, 0, timeMs) == rtdb::kOk) {
        m_polledDigital.insert(yxSignalId, value);
    }
}

void PortChannel::logThrottled(qint64 key, const QString& text)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    LogThrottle& entry = m_logThrottle[key];
    if (entry.lastMs != 0 && now - entry.lastMs < kLogThrottleMs) {
        entry.suppressed += 1;
        return;
    }
    QString line = text;
    if (entry.suppressed > 0) {
        line += QStringLiteral("（上一条之后同样的失败另有 %1 次未记）").arg(entry.suppressed);
    }
    entry.lastMs = now;
    entry.suppressed = 0;
    logError(line);
}

void PortChannel::pointReadFailed(const PointBinding& point, const QString& detail)
{
    logThrottled(point.signalId,
                 name() + QStringLiteral(" 信号 %1 读取失败：%2，只置本点无效")
                              .arg(static_cast<qlonglong>(point.signalId))
                              .arg(detail));
    const qint64 key = failedPointKey(point);
    if (m_failedPoints.contains(key)) {
        // 已经置过无效、还没恢复：不每轮重复写断面和队列。
        return;
    }
    m_failedPoints.insert(key, 1);
    markPointInvalid(point);
}

void PortChannel::pointReadOk(const PointBinding& point)
{
    if (m_failedPoints.remove(failedPointKey(point)) > 0) {
        m_logThrottle.remove(point.signalId);
        logInfo(name() + QStringLiteral(" 信号 %1 读取恢复").arg(static_cast<qlonglong>(point.signalId)));
    }
}

void PortChannel::applyModbusRead(const protocol::ModbusMessage& message)
{
    if (message.signalId == 0) {
        // 没有对上请求的应答（Modbus TCP 事务号不对，多是迟到的旧应答）：会话已经丢开它接着等，这里只记一笔。
        logThrottled(0, name() + QStringLiteral(" 收到与当前请求对不上的应答（会话错误 %1），已丢弃")
                                     .arg(static_cast<int>(message.error)));
        return;
    }
    PointBinding point;
    point.role = message.role;
    point.pointId = message.channel;
    point.signalId = message.signalId;
    const QString where = QStringLiteral("点 %1，功能码 %2，地址 %3")
                              .arg(message.channel)
                              .arg(message.function)
                              .arg(message.channel);
    if (message.exception) {
        pointReadFailed(point, QStringLiteral("装置异常应答，异常码 %1（%2）（%3）")
                                   .arg(message.exceptionCode)
                                   .arg(modbusExceptionName(message.exceptionCode))
                                   .arg(where));
        return;
    }
    if (message.error != protocol::SessionOk) {
        pointReadFailed(point, QStringLiteral("应答格式不对，会话错误 %1（%2）")
                                   .arg(static_cast<int>(message.error))
                                   .arg(where));
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (message.role == protocol::RoleDigital && !message.coils.isEmpty()) {
        pointReadOk(point);
        writePolledDigital(message.signalId, message.coils.at(0) ? 1.0 : 0.0, now);
    } else if (message.role == protocol::RoleAnalog && !message.registers.isEmpty()) {
        pointReadOk(point);
        // 遥测每轮都写：按无符号 16 位入库，没有比例系数（现状，未改）。
        if (m_sink != nullptr) {
            m_sink->writeAnalog(message.signalId, static_cast<double>(message.registers.at(0)), 0,
                                now);
        }
    } else if (message.role == protocol::RolePower && !message.registers.isEmpty()) {
        pointReadOk(point);
        if (m_sink != nullptr) {
            m_sink->writePower(message.signalId, static_cast<double>(message.registers.at(0)), 0,
                               now);
        }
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
