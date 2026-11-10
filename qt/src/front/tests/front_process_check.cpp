#include "front_process_check.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QStringList>
#include <QtCore/QTextStream>
#include <QtNetwork/QHostAddress>

#include "arp/rtdb/rtdb_mng.h"
#include "arp_db.h"
#include "check_config.h"
#include "peer_server.h"

namespace arp {
namespace front {

namespace {

const int kProcessCheckTimeoutMs = 60000;
const int kPollMs = 100;
const char kProcessCheckName[] = "arp_front_process_check";

// 配置里的端口和信号号。与下面写入 front.ini 的内容一致。
const int kIecPointDigital = 1001;
const int kIecPointSoe = 1002;
const int kIecPointAnalog = 1003;
const qint64 kSignalDigital = 2001;
const qint64 kSignalSoe = 2002;
const qint64 kSignalAnalog = 3001;
const int kModbusPointDigital = 19;
const int kModbusPointAnalog = 0;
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
      m_ycTimeBeforeDrop(0)
{
    m_poll.setInterval(kPollMs);
    connect(&m_poll, SIGNAL(timeout()), this, SLOT(onPoll()));
    m_deadline.setSingleShot(true);
    m_deadline.setInterval(kProcessCheckTimeoutMs);
    connect(&m_deadline, SIGNAL(timeout()), this, SLOT(onDeadline()));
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
    m_instance =
        QStringLiteral("arpchk%1").arg(static_cast<qlonglong>(QCoreApplication::applicationPid()));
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
    m_rtdbmng.start(QString::fromLatin1(ARP_FRONT_RTDBMNG_PATH), args);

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
    if (m_stage == Stage::WaitData && dataReady()) {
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
            finish(true, QString());
        }
    }
}

void FrontProcessCheck::onDeadline()
{
    finish(false, QStringLiteral("总超时，停在阶段 %1").arg(static_cast<int>(m_stage)));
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

    arp::ArpDb db;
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
                       "\"PARANETADDRB\" = '%2' WHERE \"PORTID\" = 1")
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
    m_front.start(QString::fromLatin1(ARP_FRONT_PATH), args);
}

bool FrontProcessCheck::dataReady() const
{
    rtdb::RtdbMng& db = rtdb::RtdbMng::instance();
    rtdb::AnalogValue analog;
    rtdb::DigitalValue digital;
    rtdb::AnalogValue modbusAnalog;
    rtdb::DigitalValue modbusDigital;
    return db.readYc(kSignalAnalog, &analog) && analog.REALVALUE == kExpectedAnalog &&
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

void FrontProcessCheck::finish(bool ok, const QString& reason)
{
    if (m_stage == Stage::Done || m_stage == Stage::Failed) {
        return;
    }
    m_poll.stop();
    m_deadline.stop();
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
