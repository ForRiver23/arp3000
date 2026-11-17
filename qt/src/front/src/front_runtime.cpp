#include "arp/front/front_runtime.h"

#include "dispatch_wf.h"

#include "arp/front/control_dispatcher.h"
#include "arp/front/front_log.h"
#include "arp/front/front_monitor.h"
#include "arp/front/iec103_port_channel.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/modbus_tcp_port_channel.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/proto_debug/monitor_channel.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/wf/wf_config.h"

#include <QtCore/QDateTime>
#include <QtCore/QTimer>

namespace arp {
namespace front {

namespace {

// 现场数据心跳的周期。人机按停了超过 realtime::kDataSilentMs（10 秒）判前置停了。
const int kBeatMs = 1000;

}  // namespace

FrontRuntime::FrontRuntime(QObject* parent)
    : QObject(parent),
      m_sink(nullptr),
      m_dispatcher(nullptr),
      m_monitor(nullptr),
      m_channels(),
      m_forwards(),
      m_beat(new QTimer(this)),
      m_started(false)
{
    m_beat->setInterval(kBeatMs);
    connect(m_beat, SIGNAL(timeout()), this, SLOT(onBeat()));
}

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
    QVector<PortConfig> forwards;
    if (!source.loadChannels(&ports, &forwards, error)) {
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
    startForwards(forwards, source);
    onBeat();
    m_beat->start();
    m_started = true;
    return true;
}

void FrontRuntime::onBeat()
{
    rtdb::RtdbMng::instance().beatData(QDateTime::currentMSecsSinceEpoch());
}

// 调度转发通道读写的是同一个实时库；起不来的只写日志，不影响采集。
// 调度遥控要经五防：五防配置与端口配置同一个来源，读不出时调度遥控一律按五防不可用拒绝。
void FrontRuntime::startForwards(const QVector<PortConfig>& forwards,
                                 const PortConfigSource& source)
{
    if (!forwards.isEmpty()) {
        m_wf.reset(new DispatchWf(&rtdb::RtdbMng::instance()));
        wf::WfTables tables;
        QString wfError;
        if (source.loadWfTables(&tables, &wfError)) {
            m_wf->load(tables);
            logInfo(m_wf->summary());
        } else {
            m_wf->fail(wfError);
            logError(m_wf->summary());
        }
    }
    for (int i = 0; i < forwards.size(); ++i) {
        const PortConfig& config = forwards.at(i);
        const qlonglong id = static_cast<qlonglong>(config.DIAODUID);
        if (config.kind != PortKind::Iec104) {
            logInfo(QStringLiteral("调度通道 %1 的规约暂不支持，已跳过").arg(id));
            continue;
        }
        const bool sender = config.iec104.isolation == Isolation::Forward;
        if (config.port.net.PARANETPORT < 0) {
            logError(QStringLiteral("调度通道 %1 没有端口号，已跳过").arg(id));
            continue;
        }
        Iec104ForwardChannel* forward =
            new Iec104ForwardChannel(config, &rtdb::RtdbMng::instance(), this);
        forward->setWf(m_wf->checker(), m_wf->view());
        QString error;
        if (!forward->start(&error)) {
            logError(QStringLiteral("调度通道 %1：%2").arg(id).arg(error));
            delete forward;
            continue;
        }
        m_forwards.append(forward);
        logInfo(QStringLiteral("调度通道 %1 已启动：%2，转发点 %3 个，遥控 %4 个")
                    .arg(id)
                    .arg(sender ? QStringLiteral("正向隔离上送 %1:%2")
                                      .arg(config.port.net.PARANETADDR)
                                      .arg(config.port.net.PARANETPORT)
                                : QStringLiteral("监听端口 %1").arg(forward->listenPort()))
                    .arg(config.points.size())
                    .arg(config.controls.size()));
    }
}

void FrontRuntime::stop()
{
    // 先停心跳：各端口停下时把点置无效，人机随后也看到心跳停了。
    m_beat->stop();
    if (m_dispatcher != nullptr) {
        m_dispatcher->stop();
    }
    for (int i = 0; i < m_forwards.size(); ++i) {
        m_forwards.at(i)->stop();
    }
    for (int i = 0; i < m_channels.size(); ++i) {
        m_channels.at(i)->stop();
    }
}

int FrontRuntime::channelCount() const
{
    return m_channels.size();
}

const QVector<Iec104ForwardChannel*>& FrontRuntime::forwardChannels() const
{
    return m_forwards;
}

}  // namespace front
}  // namespace arp
