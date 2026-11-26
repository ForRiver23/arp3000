#include "front_process_check.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QRandomGenerator>
#include <QtCore/QFile>
#include <QtCore/QStringList>
#include <QtCore/QTextStream>
#include <QtNetwork/QHostAddress>

#include "arp/core/service_launch.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/db/database.h"
#include "arp/front/testing/check_config.h"
#include "arp/front/testing/peer_server.h"
#include "arp/proto_debug/monitor_channel.h"

namespace arp {
namespace front {

namespace {

const int kProcessCheckTimeoutMs = 60000;
const int kPollMs = 100;
const char kProcessCheckName[] = "arp_front_process_check";

// 配置里的端口和信号号。与下面写入 front.ini 的内容一致。
const int kIecPointSoe = 1002;
const qint64 kSignalDigital = 2001;
const qint64 kSignalSoe = 2002;
const qint64 kSignalAnalog = 3001;
const qint64 kSignalModbusDigital = 4001;
const qint64 kSignalModbusAnalog = 5001;
const double kExpectedAnalog = 1000.0;
const double kExpectedModbusAnalog = 100.0;

// 实时库宿主的容量：断面各 16 点，队列 256 条，足够一轮检查。
const char kRtdbCapacity[] = "16";
const char kRtdbQueue[] = "256";

// 子进程的运行时长，略长于检查本身，检查结束时会先杀掉。
const char kChildRunMs[] = "65000";

}  // namespace

FrontProcessCheck::FrontProcessCheck(QObject* parent)
    : QObject(parent),
      m_dir(),
      m_instance(),
      m_iniPath(),
      m_rtdbmng(),
      m_front(),
      m_iecA(nullptr),
      m_iecB(nullptr),
      m_modbus(nullptr),
      m_active(nullptr),
      m_standby(nullptr),
      m_poll(),
      m_deadline(),
      m_stage(Stage::WaitRtdb),
      m_soeTime(),
      m_ycTimeBeforeDrop(0),
      m_monitor(),
      m_monitorSeen(0),
      m_monitorRecords(0),
      m_modbusDropTime(),
      m_modbusSentRecords(0),
      m_modbusReceivedRecords(0),
      m_lastPortStatus()
{
    m_poll.setInterval(kPollMs);
    connect(&m_poll, SIGNAL(timeout()), this, SLOT(onPoll()));
    m_deadline.setSingleShot(true);
    m_deadline.setInterval(kProcessCheckTimeoutMs);
    connect(&m_deadline, SIGNAL(timeout()), this, SLOT(onDeadline()));
    connect(&m_monitor, &proto_debug::MonitorSubscriber::recordsReceived, this,
            [this](const QVector<proto_debug::DebugRecord>& records) {
                noteMonitorRecords(records);
            });
    connect(&m_monitor, &proto_debug::MonitorSubscriber::portStatusReceived, this,
            [this](const QVector<proto_debug::PortStatus>& statuses) {
                notePortStatuses(statuses);
            });
}

FrontProcessCheck::~FrontProcessCheck()
{
    stopChildren();
}

bool FrontProcessCheck::start()
{
    if (!m_dir.isValid()) {
        writeErrorLine(kProcessCheckName, QStringLiteral("无法创建临时目录"));
        return false;
    }
    // 实例名带进程号和随机后缀：多个工作树同时跑自检时共享内存段不能撞名。
    m_instance = QStringLiteral("arpchk%1x%2")
                     .arg(static_cast<qlonglong>(QCoreApplication::applicationPid()))
                     .arg(QRandomGenerator::global()->bounded(1000000));
    m_iniPath = m_dir.path() + QStringLiteral("/front.ini");

    QStringList args;
    args << QStringLiteral("--instance") << m_instance << QStringLiteral("--analog")
         << QString::fromLatin1(kRtdbCapacity) << QStringLiteral("--digital")
         << QString::fromLatin1(kRtdbCapacity) << QStringLiteral("--yc-queue")
         << QString::fromLatin1(kRtdbQueue) << QStringLiteral("--yx-queue")
         << QString::fromLatin1(kRtdbQueue) << QStringLiteral("--soe-queue")
         << QString::fromLatin1(kRtdbQueue) << QStringLiteral("--command-queue")
         << QStringLiteral("16") << QStringLiteral("--run-for-ms")
         << QString::fromLatin1(kChildRunMs);
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(QString::fromLatin1(ARP_FRONT_RTDBMNG_PATH), args, &hostProg,
                                    &hostArgs);
    m_rtdbmng.start(hostProg, hostArgs);

    m_deadline.start();
    m_poll.start();
    writeStdout(QStringLiteral("启动实时库宿主，实例 %1\n").arg(m_instance));
    return true;
}

void FrontProcessCheck::onPoll()
{
    if (m_stage == Stage::WaitRtdb) {
        if (!attachRtdb()) {
            return;
        }
        if (!startPeers() || !writeConfig()) {
            finish(false, QStringLiteral("无法起对端或写临时配置"));
            return;
        }
        startFront();
        m_stage = Stage::WaitData;
        return;
    }
    if (m_stage == Stage::Done || m_stage == Stage::Failed) {
        return;
    }
    m_frontOutput.append(m_front.readAllStandardOutput());
    drainQueues();
    // 报文监视已经收到记录再让对端发 SOE，这一帧才不会落在订阅连上之前。
    if (m_stage == Stage::WaitData && dataReady() && m_monitorRecords > 0) {
        if (!m_frontOutput.contains("ARP_READY\n")) {
            finish(false, QStringLiteral("前置进程没有打印 ARP_READY"));
            return;
        }
        writeStdout(QStringLiteral("前置进程就绪：ARP_READY\n"));
        chooseActiveSide();
        writeStdout(QStringLiteral(
            "数据：遥测 3001 = 1000，遥信 2001 = 合，Modbus 遥信 4001 = 合，遥测 5001 = 100\n"));
        // 发送和核对用同一个时刻，不能各读一次时钟。
        const QDateTime soeTime = QDateTime::currentDateTimeUtc();
        const bool sent =
            m_active->sendSinglePointTime(kIecPointSoe, true, soeTime);
        if (!sent) {
            finish(false, QStringLiteral("对端无法发出带时标变位"));
            return;
        }
        m_soeTime = soeTime;
        m_stage = Stage::WaitSoe;
    } else if (m_stage == Stage::WaitSoe) {
        if (checkSoe()) {
            rtdb::AnalogValue analog;
            if (!rtdb::RtdbMng::instance().readYc(kSignalAnalog, &analog)) {
                finish(false, QStringLiteral("遥测断面读不出"));
                return;
            }
            m_ycTimeBeforeDrop = analog.CURRENTTIMETAG;
            // 断开工作侧，数据应该经另一侧继续到达。
            m_active->closeServer();
            writeStdout(QStringLiteral("断开工作侧，等待另一侧继续送数据\n"));
            m_stage = Stage::WaitFailover;
        }
    } else if (m_stage == Stage::WaitFailover) {
        if (checkFailover()) {
            m_stage = Stage::WaitMonitor;
        }
    } else if (m_stage == Stage::WaitMonitor) {
        if ((m_monitorSeen & kSeenAll) == kSeenAll) {
            writeStdout(QStringLiteral("报文监视：收到 %1 条，104 端口两侧收发、SOE 帧、"
                                       "Modbus 请求和应答都在\n")
                            .arg(m_monitorRecords));
            m_stage = Stage::WaitPortsUp;
        }
    } else if (m_stage == Stage::WaitPortsUp) {
        if (portsUp()) {
            m_modbusDropTime = QDateTime::currentDateTimeUtc();
            m_modbus->closeServer();
            writeStdout(QStringLiteral("关掉 Modbus 对端，等端口 2 变为断\n"));
            m_stage = Stage::WaitPortDown;
        }
    } else if (m_stage == Stage::WaitPortDown) {
        if (modbusPortDown()) {
            finish(true, QString());
        }
    }
}

// 端口 1（IEC 104）和端口 2（Modbus TCP）的状态都已推来，都是通。
bool FrontProcessCheck::portsUp()
{
    proto_debug::PortStatus iec;
    proto_debug::PortStatus modbus;
    if (!m_monitor.portStatus(1, &iec) || !m_monitor.portStatus(2, &modbus)
        || iec.link != proto_debug::kPortLinkUp || modbus.link != proto_debug::kPortLinkUp
        || iec.receivedTotal <= 0 || iec.sentTotal <= 0 || modbus.receivedTotal <= 0
        || modbus.sentTotal <= 0) {
        return false;
    }
    if (iec.downSince.isValid() || modbus.downSince.isValid()) {
        finish(false, QStringLiteral("端口状态为通，却带着断开起始时刻"));
        return false;
    }
    writeStdout(QStringLiteral("端口状态：端口 1、2 都通；累计收发帧数 端口 1 收 %1 发 %2，"
                               "端口 2 收 %3 发 %4\n")
                    .arg(static_cast<qlonglong>(iec.receivedTotal))
                    .arg(static_cast<qlonglong>(iec.sentTotal))
                    .arg(static_cast<qlonglong>(modbus.receivedTotal))
                    .arg(static_cast<qlonglong>(modbus.sentTotal)));
    return true;
}

// 端口 2 变为断，断开起始不早于关对端的时刻（同一台机器的时钟，留 1 秒余量）；端口 1 仍通。
bool FrontProcessCheck::modbusPortDown()
{
    proto_debug::PortStatus modbus;
    if (!m_monitor.portStatus(2, &modbus) || modbus.link != proto_debug::kPortLinkDown) {
        return false;
    }
    // 计数每秒推一次，可能还没赶上已收到的报文：等它赶上。
    if (modbus.receivedTotal < m_modbusReceivedRecords || modbus.sentTotal < m_modbusSentRecords) {
        return false;
    }
    proto_debug::PortStatus iec;
    if (!m_monitor.portStatus(1, &iec) || iec.link != proto_debug::kPortLinkUp) {
        finish(false, QStringLiteral("关掉 Modbus 对端后端口 1 也不通了"));
        return false;
    }
    if (!modbus.downSince.isValid() || modbus.downSince < m_modbusDropTime.addSecs(-1)
        || modbus.downSince > QDateTime::currentDateTimeUtc().addSecs(1)) {
        finish(false, QStringLiteral("端口 2 的断开起始时刻不对：%1，关对端在 %2")
                          .arg(modbus.downSince.toString(Qt::ISODateWithMs))
                          .arg(m_modbusDropTime.toString(Qt::ISODateWithMs)));
        return false;
    }
    writeStdout(QStringLiteral("端口状态：端口 2 断开，断开起始在关对端后 %1 毫秒；端口 1 仍通\n")
                    .arg(m_modbusDropTime.msecsTo(modbus.downSince)));
    writeStdout(QStringLiteral("累计收发帧数：端口 2 收 %1 发 %2，监视收到它的报文收 %3 发 %4\n")
                    .arg(static_cast<qlonglong>(modbus.receivedTotal))
                    .arg(static_cast<qlonglong>(modbus.sentTotal))
                    .arg(static_cast<qlonglong>(m_modbusReceivedRecords))
                    .arg(static_cast<qlonglong>(m_modbusSentRecords)));
    return true;
}

void FrontProcessCheck::onDeadline()
{
    finish(false, QStringLiteral("总超时，停在阶段 %1；报文监视%2；端口状态%3")
                      .arg(static_cast<int>(m_stage))
                      .arg(monitorMissing())
                      .arg(portSummary()));
}

bool FrontProcessCheck::attachRtdb()
{
    if (rtdb::RtdbMng::instance().attachShared(m_instance.toStdString()) != rtdb::kOk) {
        return false;
    }
    writeStdout(QStringLiteral("附着实时库 %1\n").arg(m_instance));
    return true;
}

bool FrontProcessCheck::startPeers()
{
    m_iecA = new PeerServer(PeerServer::Kind::Iec104, this);
    m_iecB = new PeerServer(PeerServer::Kind::Iec104, this);
    m_modbus = new PeerServer(PeerServer::Kind::ModbusTcp, this);
    return m_iecA->listen() && m_iecB->listen() && m_modbus->listen();
}

bool FrontProcessCheck::writeConfig()
{
    // 端口配置走数据库：临时 SQLite 库按 schema 建库，装入前置合成夹具，再把两侧网口和装置双网列
    // 改成本进程起的仿真对端地址和端口。这些地址只在运行时出现，不写进仓库。
    const QString loopback = QHostAddress(QHostAddress::LocalHost).toString();
    const QString dbPath = m_dir.path() + QStringLiteral("/front_process.db");
    m_iniPath = m_dir.path() + QStringLiteral("/arp_db.ini");
    QFile file(m_iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    QTextStream ini(&file);
    ini.setCodec("UTF-8");
    ini << "driver=sqlite\n"
        << "library=" << QString::fromLatin1(ARP_FRONT_DB_DRIVER) << "\n"
        << "host=\nport=0\n"
        << "database=" << dbPath << "\n"
        << "user=\n";
    file.close();

    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(m_iniPath, &error) || !db.open(&error)) {
        writeErrorLine(kProcessCheckName, error);
        return false;
    }
    int statements = 0;
    if (!db.execScript(QString::fromLatin1(ARP_FRONT_DB_SCHEMA), &statements, &error)
        || !db.execScript(QString::fromLatin1(ARP_FRONT_DB_FIXTURE), &statements, &error)) {
        writeErrorLine(kProcessCheckName, error);
        return false;
    }
    const QStringList updates = {
        QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"PARANETPORT\" = %1, \"PARANETADDR\" = '%2', "
                       "\"PARANETADDRB\" = '%2', \"RESINFO\" = 'CP56TIMEBASE=UTC' WHERE \"PORTID\" = 1")
            .arg(m_iecA->port())
            .arg(loopback),
        QStringLiteral("UPDATE \"RTUNITINFO\" SET \"PORTA\" = %1, \"PORTB\" = %2 WHERE \"UNITID\" = 1")
            .arg(m_iecA->port())
            .arg(m_iecB->port()),
        QStringLiteral("UPDATE \"CFGCOMMPORT\" SET \"PARANETPORT\" = %1, \"PARANETADDR\" = '%2' "
                       "WHERE \"PORTID\" = 2")
            .arg(m_modbus->port())
            .arg(loopback),
    };
    for (int i = 0; i < updates.size(); ++i) {
        if (!db.exec(updates.at(i), &error)) {
            writeErrorLine(kProcessCheckName, error);
            return false;
        }
    }
    return true;
}

void FrontProcessCheck::startFront()
{
    QStringList args;
    args << QStringLiteral("--instance") << m_instance << QStringLiteral("--db") << m_iniPath
         << QStringLiteral("--run-for-ms") << QString::fromLatin1(kChildRunMs);
    QString frontProg;
    QStringList frontArgs;
    arp::core::resolveServiceLaunch(QString::fromLatin1(ARP_FRONT_PATH), args, &frontProg,
                                    &frontArgs);
    m_front.start(frontProg, frontArgs);
    // 前置进程还没开始监听时订阅方自己重连。
    m_monitor.start(proto_debug::monitorChannelName(m_instance));
}

bool FrontProcessCheck::dataReady() const
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::AnalogValue analog;
    rtdb::DigitalValue digital;
    rtdb::AnalogValue modbusAnalog;
    rtdb::DigitalValue modbusDigital;
    // 前置每秒写现场数据心跳：数据到了时心跳也应是最近的。
    const qint64 sinceBeat = QDateTime::currentMSecsSinceEpoch() - db.dataBeatMs();
    return db.dataBeatMs() > 0 && sinceBeat >= 0 && sinceBeat < 5000 &&
           db.readYc(kSignalAnalog, &analog) && analog.REALVALUE == kExpectedAnalog &&
           db.readYx(kSignalDigital, &digital) && digital.REALVALUE == 1.0 &&
           db.readYx(kSignalModbusDigital, &modbusDigital) && modbusDigital.REALVALUE == 1.0 &&
           db.readYc(kSignalModbusAnalog, &modbusAnalog) &&
           modbusAnalog.REALVALUE == kExpectedModbusAnalog;
}

void FrontProcessCheck::drainQueues()
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::AnalogValue analog;
    while (db.popYc(&analog)) {
    }
    rtdb::DigitalValue digital;
    while (db.popYx(&digital)) {
    }
}

bool FrontProcessCheck::checkSoe()
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::SoeValue soe;
    while (db.popSoe(&soe)) {
        if (soe.YXSIGNALID != kSignalSoe) {
            continue;
        }
        if (soe.REALVALUE != 1.0 || soe.CURRENTTIMETAG != m_soeTime.toMSecsSinceEpoch()) {
            finish(false, QStringLiteral("SOE 内容不符：值 %1，时标 %2，应为 %3")
                              .arg(soe.REALVALUE)
                              .arg(static_cast<qlonglong>(soe.CURRENTTIMETAG))
                              .arg(static_cast<qlonglong>(m_soeTime.toMSecsSinceEpoch())));
            return false;
        }
        writeStdout(QStringLiteral("SOE：遥信 2002 变位进入 SOE 队列，时标与发出的一致\n"));
        return true;
    }
    return false;
}

void FrontProcessCheck::chooseActiveSide()
{
    // 只有工作侧收到 STARTDT 和总召唤，所以字节数为正的一侧就是工作侧。
    m_active = m_iecA->bytesReceived() > 0 ? m_iecA : m_iecB;
    m_standby = m_active == m_iecA ? m_iecB : m_iecA;
    writeStdout(QStringLiteral("工作侧：%1\n")
                    .arg(m_active == m_iecA ? QStringLiteral("A") : QStringLiteral("B")));
}

bool FrontProcessCheck::checkFailover()
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::AnalogValue analog;
    if (!db.readYc(kSignalAnalog, &analog)) {
        return false;
    }
    const bool newer = analog.CURRENTTIMETAG > m_ycTimeBeforeDrop;
    const bool standbyUsed = m_standby->bytesReceived() > 0 && m_standby->framesSent() > 0;
    if (!newer || !standbyUsed) {
        return false;
    }
    writeStdout(QStringLiteral("切换：另一侧继续送数，遥测 3001 的时标已更新\n"));
    return true;
}

// 端口 1 是 IEC 104（A、B 两侧），端口 2 是 Modbus TCP，与 writeConfig 改的两行一致。
void FrontProcessCheck::noteMonitorRecords(const QVector<proto_debug::DebugRecord>& records)
{
    for (int i = 0; i < records.size(); ++i) {
        const proto_debug::DebugRecord& record = records.at(i);
        ++m_monitorRecords;
        const bool sent = record.direction == proto_debug::kDirSend;
        if (record.endpoint.portId == 1 && record.endpoint.protocolId == kCheckIec104ProtocolId) {
            m_monitorSeen |= sent ? kSeenIec104Sent : kSeenIec104Received;
            m_monitorSeen |= record.dualNet.boundNet == 2 ? kSeenIec104SideB : kSeenIec104SideA;
            if (!sent && record.category == proto_debug::kCatSoe
                && record.briefParse.contains(QStringLiteral("M_SP_TB_1"))) {
                m_monitorSeen |= kSeenSoe;
            }
        } else if (record.endpoint.portId == 2
                   && record.endpoint.protocolId == kCheckModbusProtocolId
                   && record.briefParse.startsWith(QStringLiteral("Modbus TCP"))) {
            m_monitorSeen |= sent ? kSeenModbusRequest : kSeenModbusReply;
        }
        if (record.endpoint.portId == 2) {
            ++(sent ? m_modbusSentRecords : m_modbusReceivedRecords);
        }
    }
}

void FrontProcessCheck::notePortStatuses(const QVector<proto_debug::PortStatus>& statuses)
{
    for (int i = 0; i < statuses.size(); ++i) {
        const proto_debug::PortStatus& status = statuses.at(i);
        const QHash<qint64, proto_debug::PortStatus>::const_iterator last =
            m_lastPortStatus.constFind(status.portId);
        if (last != m_lastPortStatus.constEnd()
            && (status.receivedTotal < last.value().receivedTotal
                || status.sentTotal < last.value().sentTotal)) {
            finish(false, QStringLiteral("端口 %1 的累计收发帧数倒退：收 %2 → %3，发 %4 → %5")
                              .arg(static_cast<qlonglong>(status.portId))
                              .arg(static_cast<qlonglong>(last.value().receivedTotal))
                              .arg(static_cast<qlonglong>(status.receivedTotal))
                              .arg(static_cast<qlonglong>(last.value().sentTotal))
                              .arg(static_cast<qlonglong>(status.sentTotal)));
            return;
        }
        m_lastPortStatus.insert(status.portId, status);
    }
}

QString FrontProcessCheck::monitorMissing() const
{
    struct Item {
        int bit;
        const char* text;
    };
    static const Item kItems[] = {
        {kSeenIec104Sent, "104 发送"},       {kSeenIec104Received, "104 接收"},
        {kSeenIec104SideA, "104 A 网"},     {kSeenIec104SideB, "104 B 网"},
        {kSeenSoe, "104 SOE 帧"},          {kSeenModbusRequest, "Modbus 请求"},
        {kSeenModbusReply, "Modbus 应答"},
    };
    QStringList missing;
    for (size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); ++i) {
        if ((m_monitorSeen & kItems[i].bit) == 0) {
            missing << QString::fromUtf8(kItems[i].text);
        }
    }
    return QStringLiteral("收到 %1 条，缺：%2")
        .arg(m_monitorRecords)
        .arg(missing.isEmpty() ? QStringLiteral("无") : missing.join(QStringLiteral("、")));
}

// 超时时说明收到的端口状态：端口号、通断（0 不知道，1 通，2 断）、累计收、累计发。
QString FrontProcessCheck::portSummary() const
{
    QStringList parts;
    const QList<proto_debug::PortStatus> ports = m_monitor.portStatuses();
    for (int i = 0; i < ports.size(); ++i) {
        parts << QStringLiteral("%1=%2/%3/%4")
                     .arg(static_cast<qlonglong>(ports.at(i).portId))
                     .arg(static_cast<int>(ports.at(i).link))
                     .arg(static_cast<qlonglong>(ports.at(i).receivedTotal))
                     .arg(static_cast<qlonglong>(ports.at(i).sentTotal));
    }
    return parts.isEmpty() ? QStringLiteral("没收到") : parts.join(QLatin1Char(' '));
}

void FrontProcessCheck::finish(bool ok, const QString& reason)
{
    if (m_stage == Stage::Done || m_stage == Stage::Failed) {
        return;
    }
    m_poll.stop();
    m_deadline.stop();
    m_monitor.stop();
    stopChildren();
    if (ok) {
        m_stage = Stage::Done;
        writeStdout(QStringLiteral(
            "PASS: front process check (IEC 60870-5-104 dual side and Modbus TCP)\n"));
        QCoreApplication::exit(0);
        return;
    }
    m_stage = Stage::Failed;
    writeErrorLine(kProcessCheckName, reason);
    QCoreApplication::exit(1);
}

void FrontProcessCheck::stopChildren()
{
    if (m_front.state() != QProcess::NotRunning) {
        m_front.kill();
        m_front.waitForFinished(2000);
    }
    if (m_rtdbmng.state() != QProcess::NotRunning) {
        m_rtdbmng.kill();
        m_rtdbmng.waitForFinished(2000);
    }
}

}  // namespace front
}  // namespace arp
