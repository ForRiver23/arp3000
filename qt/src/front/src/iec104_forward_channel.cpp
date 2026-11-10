#include "arp/front/iec104_forward_channel.h"

#include "arp/front/front_log.h"
#include "arp/scada/records.h"

#include <QtCore/QDateTime>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpSocket>

#include <vector>

namespace arp {
namespace front {

namespace {

// 断面变化检查的周期（毫秒）。
const int kScanMs = 100;
// 每次扫描最多读的 SOE 条数。
const int kSoeBatch = 256;
// 子站的规约名字，与主站侧一致，只用于会话内部标识。
const int kIec104ProtocolId = 104;

}  // namespace

Iec104ForwardChannel::Iec104ForwardChannel(const PortConfig& config, rtdb::RtdbMng* db, QObject* parent)
    : QObject(parent)
    , m_config(config)
    , m_db(db)
    , m_server()
    , m_scanTimer()
    , m_links()
    , m_states()
    , m_sessionPort()
    , m_soeCursor()
{
    m_scanTimer.setInterval(kScanMs);
    connect(&m_scanTimer, SIGNAL(timeout()), this, SLOT(onScanTimer()));
    connect(&m_server, SIGNAL(newConnection()), this, SLOT(onNewConnection()));
}

Iec104ForwardChannel::~Iec104ForwardChannel()
{
    stop();
}

bool Iec104ForwardChannel::start(QString* error)
{
    if (m_server.isListening()) {
        return true;
    }
    if (m_db == 0) {
        *error = QStringLiteral("调度转发没有实时库句柄");
        return false;
    }
    const int port = m_config.port.net.PARANETPORT;
    if (!m_server.listen(QHostAddress::Any, static_cast<quint16>(port))) {
        *error = QStringLiteral("调度转发监听端口 %1 失败：%2").arg(port).arg(m_server.errorString());
        return false;
    }
    m_sessionPort = m_config.port;
    m_sessionPort.net.PARANETPORT = m_server.serverPort();
    m_states.clear();
    for (int i = 0; i < m_config.points.size(); ++i) {
        PointState state;
        state.known = false;
        state.value = 0.0;
        state.invalid = false;
        m_states.append(state);
    }
    m_soeCursor = m_db->cursorAtEnd(rtdb::kQueueSoe);
    m_scanTimer.start();
    return true;
}

void Iec104ForwardChannel::stop()
{
    m_scanTimer.stop();
    for (int i = 0; i < m_links.size(); ++i) {
        delete m_links.at(i).session;
        delete m_links.at(i).socket;
    }
    m_links.clear();
    m_pending.clear();
    m_server.close();
}

quint16 Iec104ForwardChannel::listenPort() const
{
    return m_server.serverPort();
}

int Iec104ForwardChannel::connectionCount() const
{
    return m_links.size();
}

int Iec104ForwardChannel::indexOfSocket(QObject* socket) const
{
    for (int i = 0; i < m_links.size(); ++i) {
        if (m_links.at(i).socket == socket) {
            return i;
        }
    }
    return -1;
}

void Iec104ForwardChannel::onNewConnection()
{
    while (m_server.hasPendingConnections()) {
        QTcpSocket* socket = m_server.nextPendingConnection();
        socket->setParent(this);
        protocol::ProtocolName name;
        name.protocolId = kIec104ProtocolId;
        name.protocolName = QString::fromLatin1("IEC 60870-5-104");
        name.realProtocolId = QString::fromLatin1("IEC104");
        name.tagInfo = QString::fromLatin1("104");
        Link link;
        link.socket = socket;
        link.session = new protocol::Iec104SlaveSession(name, m_sessionPort,
                                                        static_cast<quint16>(m_config.commonAddress));
        m_links.append(link);
        connect(socket, SIGNAL(readyRead()), this, SLOT(onSocketReadyRead()));
        connect(socket, SIGNAL(disconnected()), this, SLOT(onSocketDisconnected()));
    }
}

void Iec104ForwardChannel::onSocketReadyRead()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    const int index = indexOfSocket(socket);
    if (index < 0) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    QVector<QByteArray> frames;
    const protocol::SessionError fed = session->feed(socket->readAll(), now, protocol::NetSideA, &frames);
    if (fed != protocol::SessionOk && fed != protocol::SessionNeedMore) {
        logError(QStringLiteral("调度转发会话错误 %1").arg(static_cast<int>(fed)));
    }
    writeFrames(socket, frames);
    protocol::Iec104SlaveEvent event;
    while (session->takeEvent(&event)) {
        if (event.kind == protocol::Iec104EventGi) {
            answerGeneralInterrogation(index, event.qoi);
        } else if (event.kind == protocol::Iec104EventCommand) {
            handleCommand(index, event.command);
        } else {
            // 本端不接受对时：否定确认，不改本机时钟。
            QVector<QByteArray> reject;
            session->confirmCommand(event.command, false, now, &reject);
            writeFrames(socket, reject);
        }
    }
}

void Iec104ForwardChannel::onSocketDisconnected()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    const int index = indexOfSocket(socket);
    if (index < 0) {
        return;
    }
    for (int i = m_pending.size() - 1; i >= 0; --i) {
        if (m_pending.at(i).socket == socket) {
            m_pending.remove(i);
        }
    }
    delete m_links.at(index).session;
    m_links.remove(index);
    socket->deleteLater();
}

bool Iec104ForwardChannel::readPoint(const PointBinding& binding, protocol::Iec104SlavePoint* point, double* value,
                                     bool* invalid) const
{
    point->pointId = static_cast<quint32>(binding.pointId);
    if (binding.role == protocol::RoleDigital) {
        rtdb::DigitalValue digital = rtdb::DigitalValue();
        if (!m_db->readYx(binding.signalId, &digital)) {
            return false;
        }
        point->kind = protocol::Iec104PointSingle;
        point->on = digital.REALVALUE != 0.0;
        point->invalid = digital.STATUS != 0;
        *value = digital.REALVALUE;
        *invalid = point->invalid;
        return true;
    }
    if (binding.role == protocol::RoleAnalog) {
        rtdb::AnalogValue analog = rtdb::AnalogValue();
        if (!m_db->readYc(binding.signalId, &analog)) {
            return false;
        }
        point->kind = protocol::Iec104PointShortFloat;
        point->shortFloat = static_cast<float>(analog.REALVALUE);
        point->invalid = analog.STATUS != 0;
        *value = analog.REALVALUE;
        *invalid = point->invalid;
        return true;
    }
    return false;
}

const ControlBinding* Iec104ForwardChannel::findControl(int pointId) const
{
    for (int i = 0; i < m_config.controls.size(); ++i) {
        if (m_config.controls.at(i).pointId == pointId) {
            return &m_config.controls.at(i);
        }
    }
    return 0;
}

void Iec104ForwardChannel::writeFrames(QTcpSocket* socket, const QVector<QByteArray>& frames)
{
    for (int i = 0; i < frames.size(); ++i) {
        socket->write(frames.at(i));
    }
}

void Iec104ForwardChannel::answerGeneralInterrogation(int index, quint8 qoi)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QVector<protocol::Iec104SlavePoint> points;
    for (int i = 0; i < m_config.points.size(); ++i) {
        protocol::Iec104SlavePoint point;
        double value = 0.0;
        bool invalid = false;
        if (!readPoint(m_config.points.at(i), &point, &value, &invalid)) {
            continue;
        }
        points.append(point);
        m_states[i].known = true;
        m_states[i].value = value;
        m_states[i].invalid = invalid;
    }
    QVector<QByteArray> frames;
    m_links.at(index).session->answerGeneralInterrogation(qoi, points, now, &frames);
    writeFrames(m_links.at(index).socket, frames);
}

void Iec104ForwardChannel::handleCommand(int index, const protocol::Iec104SlaveCommand& command)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool written = false;
    qint64 ctrlSignalId = 0;
    const ControlBinding* binding = findControl(static_cast<int>(command.pointId));
    if (binding != 0) {
        ctrlSignalId = binding->ctrlSignalId;
        // 选择、执行各写一条，控制阶段取 scada 的 control_phase；操作取 oper_type，类型取 control_type。
        rtdb::CommandValue value = rtdb::CommandValue();
        value.CTRLSIGNALID = binding->ctrlSignalId;
        value.CONTROLTYPE = command.typeId == protocol::C_DC_NA_1 ? scada::control_type::DoublePoint
                                                                  : scada::control_type::SinglePoint;
        value.OPERTYPE = command.on ? scada::oper_type::Close : scada::oper_type::Trip;
        value.SETTINGVALUE = 0.0;
        value.controlStep = command.select ? scada::control_phase::Selected : scada::control_phase::Executing;
        written = m_db->writeCommand(value) == rtdb::kOk;
    }
    QVector<QByteArray> frames;
    if (!written) {
        m_links.at(index).session->confirmCommand(command, false, now, &frames);
    } else {
        if (!command.select) {
            // 执行：写入即确认（ACTCON 正），设备结果到达后激活终止（ACTTERM）。
            m_links.at(index).session->confirmCommand(command, true, now, &frames);
        }
        // 选择要等设备的结果才确认，所以这里只记下等待。
        PendingControl pending;
        pending.socket = m_links.at(index).socket;
        pending.command = command;
        pending.ctrlSignalId = ctrlSignalId;
        pending.controlStep = command.select ? scada::control_phase::Selected : scada::control_phase::Executing;
        pending.deadlineMs = now + m_config.controlTimeoutMs;
        m_pending.append(pending);
    }
    writeFrames(m_links.at(index).socket, frames);
}

void Iec104ForwardChannel::onScanTimer()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    forwardSoe(now);
    expireControls(now);
    for (int i = 0; i < m_config.points.size(); ++i) {
        protocol::Iec104SlavePoint point;
        double value = 0.0;
        bool invalid = false;
        if (!readPoint(m_config.points.at(i), &point, &value, &invalid)) {
            continue;
        }
        // 转发 SOE 的遥信由 SOE 队列上送（带时标），这里不再按变化上送，避免同一次变位发两条。
        if (m_config.points.at(i).soeTransfer && m_config.points.at(i).role == protocol::RoleDigital) {
            continue;
        }
        PointState& state = m_states[i];
        if (state.known && state.value == value && state.invalid == invalid) {
            continue;
        }
        state.known = true;
        state.value = value;
        state.invalid = invalid;
        for (int l = 0; l < m_links.size(); ++l) {
            if (!m_links.at(l).session->started()) {
                continue;
            }
            QVector<QByteArray> frames;
            m_links.at(l).session->sendChange(point, now, &frames);
            writeFrames(m_links.at(l).socket, frames);
        }
    }
}

void Iec104ForwardChannel::forwardSoe(qint64 now)
{
    std::vector<rtdb::SoeValue> records;
    std::uint64_t lost = 0;
    m_db->readSoeSince(&m_soeCursor, &records, kSoeBatch, &lost);
    if (lost > 0) {
        // 游标落后到已被覆盖：这段 SOE 找不回来，对 SOE 转发点补发一次断面，保证主站的状态正确。
        logError(QStringLiteral("调度转发 SOE 游标落后，跳过 %1 条，对 SOE 转发点补发断面")
                     .arg(static_cast<qulonglong>(lost)));
        resendSoePoints(now);
    }
    for (std::size_t i = 0; i < records.size(); ++i) {
        const PointBinding* point = findSoePoint(records[i].YXSIGNALID);
        if (point == 0) {
            continue;
        }
        const bool on = records[i].REALVALUE != 0.0;
        const QDateTime time = QDateTime::fromMSecsSinceEpoch(records[i].CURRENTTIMETAG);
        for (int l = 0; l < m_links.size(); ++l) {
            if (!m_links.at(l).session->started()) {
                continue;
            }
            QVector<QByteArray> frames;
            m_links.at(l).session->sendSinglePointTime(static_cast<quint32>(point->pointId), on, time, now, &frames);
            writeFrames(m_links.at(l).socket, frames);
        }
    }
}

void Iec104ForwardChannel::resendSoePoints(qint64 now)
{
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& binding = m_config.points.at(i);
        if (!binding.soeTransfer || binding.role != protocol::RoleDigital) {
            continue;
        }
        protocol::Iec104SlavePoint point;
        double value = 0.0;
        bool invalid = false;
        if (!readPoint(binding, &point, &value, &invalid)) {
            continue;
        }
        m_states[i].known = true;
        m_states[i].value = value;
        m_states[i].invalid = invalid;
        sendChangeToStarted(point, now);
    }
}

void Iec104ForwardChannel::sendChangeToStarted(const protocol::Iec104SlavePoint& point, qint64 now)
{
    for (int l = 0; l < m_links.size(); ++l) {
        if (!m_links.at(l).session->started()) {
            continue;
        }
        QVector<QByteArray> frames;
        m_links.at(l).session->sendChange(point, now, &frames);
        writeFrames(m_links.at(l).socket, frames);
    }
}

const PointBinding* Iec104ForwardChannel::findSoePoint(qint64 signalId) const
{
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& binding = m_config.points.at(i);
        if (binding.soeTransfer && binding.role == protocol::RoleDigital && binding.signalId == signalId) {
            return &binding;
        }
    }
    return 0;
}

void Iec104ForwardChannel::onControlFinished(qint64 ctrlSignalId, int controlStep, int result)
{
    for (int i = 0; i < m_pending.size(); ++i) {
        const PendingControl pending = m_pending.at(i);
        if (pending.ctrlSignalId != ctrlSignalId || pending.controlStep != controlStep) {
            continue;
        }
        m_pending.remove(i);
        finishControl(pending, result == scada::control_result::Success, QDateTime::currentMSecsSinceEpoch());
        return;
    }
}

void Iec104ForwardChannel::expireControls(qint64 now)
{
    for (int i = m_pending.size() - 1; i >= 0; --i) {
        if (m_pending.at(i).deadlineMs > now) {
            continue;
        }
        const PendingControl pending = m_pending.at(i);
        m_pending.remove(i);
        logError(QStringLiteral("调度遥控等设备结果超时，回否定（信号 %1）")
                     .arg(static_cast<qlonglong>(pending.ctrlSignalId)));
        finishControl(pending, false, now);
    }
}

void Iec104ForwardChannel::finishControl(const PendingControl& pending, bool success, qint64 now)
{
    const int index = indexOfSocket(pending.socket);
    if (index < 0) {
        // 主站已经断开，不再回复。
        return;
    }
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    QVector<QByteArray> frames;
    if (pending.command.select) {
        session->confirmCommand(pending.command, success, now, &frames);
    } else {
        session->terminateCommand(pending.command, success, now, &frames);
    }
    writeFrames(pending.socket, frames);
}

}  // namespace front
}  // namespace arp
