#include "arp/front/front_runtime.h"

#include "arp/front/control_dispatcher.h"
#include "arp/front/front_log.h"
#include "arp/front/front_monitor.h"
#include "arp/front/iec103_port_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/modbus_tcp_port_channel.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/proto_debug/monitor_channel.h"
#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace front {

FrontRuntime::FrontRuntime(QObject* parent)
    : QObject(parent),
      m_sink(nullptr),
      m_dispatcher(nullptr),
      m_monitor(nullptr),
      m_channels(),
      m_started(false)
{}

FrontRuntime::~FrontRuntime()
{
    delete m_sink;
    m_sink = nullptr;
}

bool FrontRuntime::start(const QString& instanceName, const PortConfigSource& source,
                         QString* error)
{
    if (m_started) {
        return true;
    }
    if (!rtdb::RtdbMng::validInstanceName(instanceName.toStdString())) {
        *error = QStringLiteral("实时库实例名不合法：%1").arg(instanceName);
        return false;
    }
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    const rtdb::WriteStatus attached = db.attachShared(instanceName.toStdString());
    if (attached != rtdb::kOk) {
        *error = QStringLiteral("附着实时库 %1 失败，状态 %2")
                     .arg(instanceName)
                     .arg(static_cast<int>(attached));
        return false;
    }
    m_sink = new RtdbSink(&db);
    m_dispatcher = new ControlDispatcher(&db, this);
    m_monitor = new FrontMonitor(this);
    const QString monitorChannel = proto_debug::monitorChannelName(instanceName);
    QString monitorError;
    if (m_monitor->listen(monitorChannel, &monitorError)) {
        logInfo(QStringLiteral("报文监视通道 %1").arg(monitorChannel));
    } else {
        logError(QStringLiteral("报文监视通道 %1 打不开，报文监视看不到本进程的报文：%2")
                     .arg(monitorChannel)
                     .arg(monitorError));
    }

    QVector<PortConfig> ports;
    if (!source.load(&ports, error)) {
        return false;
    }
    for (int i = 0; i < ports.size(); ++i) {
        const PortConfig& config = ports.at(i);
        PortChannel* channel = nullptr;
        if (config.kind == PortKind::Iec104) {
            channel = new Iec104PortChannel(config, m_sink, this);
        } else if (config.kind == PortKind::ModbusTcp) {
            channel = new ModbusTcpPortChannel(config, m_sink, this);
        } else if (config.kind == PortKind::ModbusRtu) {
            channel = new ModbusRtuPortChannel(config, m_sink, this);
        } else if (config.kind == PortKind::Iec103) {
            channel = new Iec103PortChannel(config, m_sink, this);
        } else {
            logInfo(QStringLiteral("端口 %1 的规约暂不支持，已跳过")
                        .arg(static_cast<qlonglong>(config.port.PORTID)));
            continue;
        }
        QString channelError;
        m_monitor->watch(channel);
        if (channel->start(&channelError)) {
            m_channels.append(channel);
        } else {
            logError(channelError);
            delete channel;
        }
    }
    for (int i = 0; i < m_channels.size(); ++i) {
        m_dispatcher->addChannel(m_channels.at(i));
    }
    m_dispatcher->start();
    m_started = true;
    return true;
}

void FrontRuntime::stop()
{
    if (m_dispatcher != nullptr) {
        m_dispatcher->stop();
    }
    for (int i = 0; i < m_channels.size(); ++i) {
        m_channels.at(i)->stop();
    }
}

int FrontRuntime::channelCount() const
{
    return m_channels.size();
}

}  // namespace front
}  // namespace arp
