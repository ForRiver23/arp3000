// arp_front_dispatch_check：调度转发的装配与端到端自检。
// 1. 装配：临时 SQLite 库执行建库脚本和调度合成夹具（tests/front_dispatch_fixture.sql），
//    本机 ini 给两个调度通道的监听端口 0（系统选）、调度二不带置数标识、遥测地址基数与公共地址。
//    经 LocalKeyOverlaySource(ConfigPortSource) 装载，核对：调度端口不再当采集端口，
//    停用的调度通道不装配，公共地址，每个转发点的类型、上送形式、满度值、系数，
//    无效行、类型不明行、同类序号重复行不转发，遥控对到 RTCONTROL。
// 2. 端到端：起 arp_rtdbmng（实例名带进程号和随机后缀），本进程按同一库启动 FrontRuntime，
//    写源断面，两个测试主站分别连上两个调度转发通道：
//    - 站召唤：短浮点、归一化（满度来自遥测调度范围、来自 YCSCOPE）、标度化的类型和码值；
//      人工置数的遥信调度一带 SB、调度二不带；
//    - 组召唤（QOI 21）否定确认，不回数据；
//    - 遥测越过满度以 COT 3 上送，码值截到满码值并置 OV；遥信品质变化（封锁）以 COT 3 上送；
//    - 电能召唤回遥脉；
//    - 遥控经五防（一体化、闭锁投入，规则要求遥信 2102 在分位才能合 7101）：
//      允许时选择写进命令队列，信号号是 RTCONTROL 的，五防结果为通过、操作人为「调度：合成调度口1」，
//      来源是调度（挂接端口、调度通道号、通道名），
//      设备没有结果时超时否定；不允许时立即否定确认，命令队列里没有新命令；
//    - 起 arp_scada，经人工操作队列（writeManual）真实置数一个遥测、一个遥信，封锁一个遥信：调度一收到 SB 或 BL，
//      调度二（不带置数标识）收到的同一遥信没有 SB，值都对，都不置 IV；
//    - scada 拒绝调度遥控时（另一个请求已选择了遥控 7102，scada 回「已在选择或执行」），
//      前置按请求编号对上 scada 的结论，立即回否定确认，不等设备超时；同一遥控上人机与调度两路请求，
//      各自拿到自己的结论（人机的拒绝不会被调度当成自己的）。
// 全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/front/bundle_port_source.h"
#include "arp/front/config_port_source.h"
#include "arp/front/fep_bundle.h"
#include "arp/front/front_runtime.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/ini_port_source.h"
#include "arp/front/port_config.h"
#include "arp/protocol/iec104_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/wf_convention.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTimer>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpSocket>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>

namespace {

using arp::front::PortConfig;
using arp::protocol::Iec104Apdu;
using arp::protocol::Iec104Object;

const char kCheckName[] = "arp_front_dispatch_check";
const int kWaitMs = 10000;
const int kTickMs = 20;
const quint8 kCotSpontaneous = 3;
const quint8 kCotActivation = 6;
const quint8 kCotActCon = 7;
const quint8 kCotActTerm = 10;
const quint8 kCotInterrogated = 20;
const quint8 kCotCounter = 37;
const quint8 kQoiStation = 20;
const quint8 kQoiGroup1 = 21;
const quint8 kQccGeneral = 5;
const quint8 kScoSelectOn = 0x81;
const quint8 kScoSelectOff = 0x80;
const quint8 kScoExecuteOn = 0x01;
const quint8 kQualitySubstituted = 0x20;
const quint8 kQualityBlocked = 0x10;
const quint8 kQualityOverflow = 0x01;
// 夹具里的公共地址：调度一取 SLAVESTATIONID 5，调度二由 ini 改成 9。
const quint16 kCommonAddress1 = 5;
const quint16 kCommonAddress2 = 9;
// 调度二的遥测地址基数（ini 的 YCADDRBASE）。
const int kYcBase2 = 16384;

bool pumpUntil(const std::function<bool()>& done, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

bool fail(const QString& step)
{
    arp::front::writeErrorLine(kCheckName, step);
    return false;
}

// ---------- 第一部分：装配 ----------

bool writeText(const QString& path, const QString& text)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(text.toUtf8());
    return true;
}

// 建库并装入夹具。数据库配置不写口令（SQLite 不用）。
bool buildDatabase(const QString& dir, QString* dbIni)
{
    *dbIni = QDir(dir).filePath(QStringLiteral("dispatch_db.ini"));
    const QString body =
        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
            .arg(QStringLiteral(ARP_FRONT_DB_DRIVER))
            .arg(QDir(dir).filePath(QStringLiteral("dispatch.db")));
    if (!writeText(*dbIni, body)) {
        return fail(QStringLiteral("无法写入临时数据库配置"));
    }
    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(*dbIni, &error) || !db.open(&error)
        || !db.execScript(QStringLiteral(ARP_FRONT_DB_SCHEMA), &statements, &error)
        || !db.execScript(QStringLiteral(ARP_FRONT_DB_FIXTURE), &statements, &error)) {
        return fail(error);
    }
    return true;
}

bool deleteAcquisitionPort(const QString& dbIni)
{
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(dbIni, &error) || !db.open(&error)
        || !db.exec(QStringLiteral("DELETE FROM \"CFGCOMMPORT\" WHERE \"PORTID\" = 13"), &error)) {
        return fail(error);
    }
    return true;
}

// 本机 ini：监听端口 0（系统选，自检不占固定端口）；
// 通道 2 的 SBFLAG=0 与 YCADDRBASE=16384 来自库中 CFGHOST.RESINFO，这里只覆盖 COMMONADDRESS=9 和监听端口，
// 同时验证本机 ini 不覆写库中未在 ini 出现的 SBFLAG=0。
bool writeFrontIni(const QString& path)
{
    const QString body =
        QStringLiteral(
            "[CFGHOST.1]\nPARANETPORT=0\n\n"
            "[CFGHOST.2]\nPARANETPORT=0\nCOMMONADDRESS=%1\n\n"
            "[CFGHOST.4]\nPARANETPORT=0\n")
            .arg(kCommonAddress2);
    return writeText(path, body);
}

const arp::front::PointBinding* pointOf(const PortConfig& config, arp::protocol::PointRole role,
                                        int pointId)
{
    for (int i = 0; i < config.points.size(); ++i) {
        if (config.points.at(i).role == role && config.points.at(i).pointId == pointId) {
            return &config.points.at(i);
        }
    }
    return nullptr;
}

bool expectAnalog(const PortConfig& config, int pointId, qint64 signalId,
                  arp::front::AnalogForm form, double fullScale, double factor)
{
    const arp::front::PointBinding* point = pointOf(config, arp::protocol::RoleAnalog, pointId);
    if (point == nullptr || point->signalId != signalId || point->analogForm != form
        || std::fabs(point->fullScale - fullScale) > 1e-9
        || std::fabs(point->scaleFactor - factor) > 1e-9) {
        return fail(
            QStringLiteral("调度通道 %1 的遥测 %2 装配不对").arg(config.hostId).arg(pointId));
    }
    return true;
}

bool checkFirstDispatch(const PortConfig& one)
{
    using arp::front::AnalogForm;
    if (one.port.PORTID != 11 || one.commonAddress != kCommonAddress1 || !one.forwardSubstituted
        || one.kind != arp::front::PortKind::Iec104 || one.port.net.PARANETPORT != 0) {
        return fail(QStringLiteral("调度一的端口、公共地址、规约或置数标识不对"));
    }
    // 5 个遥测、2 个遥信、1 个遥脉；无效行、类型不明行、同类序号重复行都不在。
    if (one.points.size() != 8 || one.controls.size() != 2) {
        return fail(QStringLiteral("调度一的转发点 %1 个、遥控 %2 个，应为 8 和 2")
                        .arg(one.points.size())
                        .arg(one.controls.size()));
    }
    if (!expectAnalog(one, 1, 3103, AnalogForm::ShortFloat, 0.0, 1.0)
        || !expectAnalog(one, 2, 3101, AnalogForm::Normalized, 1200.0, 1.0)
        || !expectAnalog(one, 3, 3102, AnalogForm::Normalized, 500.0, 1.0)
        || !expectAnalog(one, 4, 3104, AnalogForm::Scaled, 0.0, 10.0)
        || !expectAnalog(one, 5, 3105, AnalogForm::ShortFloat, 0.0, 1.0)) {
        return false;
    }
    const arp::front::PointBinding* yx = pointOf(one, arp::protocol::RoleDigital, 11);
    const arp::front::PointBinding* ym = pointOf(one, arp::protocol::RolePower, 21);
    if (yx == nullptr || yx->signalId != 2101
        || pointOf(one, arp::protocol::RoleDigital, 13) != nullptr || ym == nullptr
        || ym->signalId != 6101 || one.controls.at(0).ctrlSignalId != 7101
        || one.controls.at(0).pointId != 31 || one.controls.at(1).ctrlSignalId != 7102
        || one.controls.at(1).pointId != 32) {
        return fail(QStringLiteral("调度一的遥信、遥脉或遥控装配不对"));
    }
    const arp::front::PointBinding* deadbandPt = pointOf(one, arp::protocol::RoleAnalog, 1);
    if (deadbandPt == nullptr || std::fabs(deadbandPt->ycDeadband - 5.0) > 1e-9) {
        return fail(QStringLiteral("调度一遥测 1 的死区 YCRANGE 应为 5.0"));
    }
    if (one.channelName != QStringLiteral("合成调度口1")) {
        return fail(QStringLiteral("调度一的通道名应取 HOSTPORTDESCRIPTION/端口名，实际「%1」")
                        .arg(one.channelName));
    }
    return true;
}

bool checkLoaded(const QVector<PortConfig>& ports, const QVector<PortConfig>& forwards)
{
    if (ports.size() != 1 || ports.at(0).port.PORTID != 13) {
        return fail(
            QStringLiteral("采集端口应只剩 13（监控口 11、12、14 不按采集端口启动），实际 %1 个")
                .arg(ports.size()));
    }
    if (forwards.size() != 3 || forwards.at(0).hostId != 1 || forwards.at(1).hostId != 2
        || forwards.at(2).hostId != 4) {
        return fail(
            QStringLiteral("对上转发通道应为 CFGHOST 1、2、4（3 停用），实际 %1 个")
                .arg(forwards.size()));
    }
    if (!checkFirstDispatch(forwards.at(0))) {
        return false;
    }
    const PortConfig& two = forwards.at(1);
    if (two.port.PORTID != 12 || two.commonAddress != kCommonAddress2 || two.forwardSubstituted
        || two.points.size() != 2 || pointOf(two, arp::protocol::RoleDigital, 1) == nullptr
        || !expectAnalog(two, kYcBase2 + 2, 3101, arp::front::AnalogForm::Normalized, 1200.0,
                         1.0)) {
        return fail(QStringLiteral("调度二的端口、公共地址、RESINFO SBFLAG 或地址基数不对"));
    }
    // 通道 4 与通道 1 共享转发表 DDNO=1，并带 FULLSCALE=2047 和 NETPORTPARAM 白名单。
    const PortConfig& four = forwards.at(2);
    if (four.port.PORTID != 14 || four.forwardTableNo != 1 || four.fullScaleCode != 2047
        || four.points.size() != 8 || four.controls.size() != 2
        || four.allowedMasterIps.size() != 1
        || four.allowedMasterIps.at(0) != QStringLiteral("192.0.2.10")) {
        return fail(QStringLiteral("共享转发表通道 4 的 DDNO、FULLSCALE 或 NETPORTPARAM 装配不对"));
    }
    arp::front::writeStdout(
        QStringLiteral("dispatch: loaded 3 CFGHOST channels (1 & 4 share DDNO=1, 3 disabled), "
                       "8+2+8 points, YCRANGE deadband, FULLSCALE, NETPORTPARAM whitelist ok\n"));
    return true;
}

// ---------- 第二部分：端到端 ----------

// 测试主站：收到的 APDU 全部记下；像真实主站一样回 S 帧，子站的 k 窗口才不会卡住。
class Master {
public:
    Master(quint16 port, quint16 commonAddress)
        : m_session(arp::front::iec104CheckName()), m_socket(), m_tick(), m_apdus()
    {
        m_session.setCommPort(arp::front::checkPortFor(port, 104));
        m_session.setCommonAddress(commonAddress);
        QObject::connect(&m_socket, &QTcpSocket::readyRead, [this]() {
            m_session.feed(m_socket.readAll(), QDateTime::currentMSecsSinceEpoch(),
                           arp::protocol::NetSideA);
            Iec104Apdu apdu;
            while (m_session.takeApdu(&apdu)) {
                m_apdus.append(apdu);
            }
            writeAll(m_session.pullOutgoing());
        });
        m_tick.setInterval(kTickMs);
        QObject::connect(&m_tick, &QTimer::timeout, [this]() {
            writeAll(m_session.onTick(QDateTime::currentMSecsSinceEpoch()).sendFrames);
        });
        m_tick.start();
        m_socket.connectToHost(QHostAddress::LocalHost, port);
    }

    bool start()
    {
        if (!m_socket.waitForConnected(kWaitMs)) {
            return false;
        }
        QByteArray frame;
        m_session.encodeStartDt(QDateTime::currentMSecsSinceEpoch(), &frame);
        m_socket.write(frame);
        return pumpUntil([this]() { return startConfirmed(); }, kWaitMs);
    }

    void interrogate(quint8 qoi)
    {
        QByteArray frame;
        m_session.encodeGeneralInterrogation(qoi, kCotActivation,
                                             QDateTime::currentMSecsSinceEpoch(), &frame);
        m_socket.write(frame);
    }

    void counterInterrogate()
    {
        QByteArray frame;
        m_session.encodeCounterInterrogation(kQccGeneral, kCotActivation,
                                             QDateTime::currentMSecsSinceEpoch(), &frame);
        m_socket.write(frame);
    }

    void selectSingle(quint32 pointId)
    {
        QByteArray frame;
        m_session.encodeSingleCommand(pointId, kScoSelectOn, kCotActivation,
                                      QDateTime::currentMSecsSinceEpoch(), &frame);
        m_socket.write(frame);
    }

    void selectSingleOff(quint32 pointId)
    {
        QByteArray frame;
        m_session.encodeSingleCommand(pointId, kScoSelectOff, kCotActivation,
                                      QDateTime::currentMSecsSinceEpoch(), &frame);
        m_socket.write(frame);
    }

    void directExecuteSingleOn(quint32 pointId)
    {
        QByteArray frame;
        m_session.encodeSingleCommand(pointId, kScoExecuteOn, kCotActivation,
                                      QDateTime::currentMSecsSinceEpoch(), &frame);
        m_socket.write(frame);
    }

    // 某类型、某传送原因（否定与否）的 I 帧数；typeId 为 0 时不看类型。
    int count(int typeId, quint8 cot, bool negative) const
    {
        int found = 0;
        for (int i = 0; i < m_apdus.size(); ++i) {
            const Iec104Apdu& apdu = m_apdus.at(i);
            if (apdu.format == arp::protocol::Iec104FormatI
                && (typeId == 0 || apdu.typeId == typeId) && apdu.cot == cot
                && apdu.negativeConfirm == negative) {
                ++found;
            }
        }
        return found;
    }

    // 最后一个满足条件的信息体：类型、传送原因、信息体地址。
    bool lastObject(int typeId, quint8 cot, quint32 pointId, Iec104Object* out) const
    {
        for (int i = m_apdus.size() - 1; i >= 0; --i) {
            const Iec104Apdu& apdu = m_apdus.at(i);
            if (apdu.format != arp::protocol::Iec104FormatI || apdu.typeId != typeId
                || apdu.cot != cot) {
                continue;
            }
            for (int o = 0; o < apdu.objects.size(); ++o) {
                if (apdu.objects.at(o).pointId == pointId) {
                    *out = apdu.objects.at(o);
                    return true;
                }
            }
        }
        return false;
    }

    bool hasObject(quint8 cot, quint32 pointId) const
    {
        for (int i = 0; i < m_apdus.size(); ++i) {
            const Iec104Apdu& apdu = m_apdus.at(i);
            for (int o = 0; apdu.cot == cot && o < apdu.objects.size(); ++o) {
                if (apdu.objects.at(o).pointId == pointId) {
                    return true;
                }
            }
        }
        return false;
    }

private:
    bool startConfirmed() const
    {
        for (int i = 0; i < m_apdus.size(); ++i) {
            if (m_apdus.at(i).format == arp::protocol::Iec104FormatU
                && m_apdus.at(i).uControl == arp::protocol::Iec104StartDtCon) {
                return true;
            }
        }
        return false;
    }

    void writeAll(const QVector<QByteArray>& frames)
    {
        for (int i = 0; i < frames.size(); ++i) {
            m_socket.write(frames.at(i));
        }
    }

    arp::protocol::Iec104Session m_session;
    QTcpSocket m_socket;
    QTimer m_tick;
    QVector<Iec104Apdu> m_apdus;
};

// 实时库宿主进程：实例名带进程号和随机后缀，多个工作树同时跑也不撞。
class RtdbHost {
public:
    RtdbHost()
        : m_process(),
          m_instance(QStringLiteral("arpdd%1x%2")
                         .arg(QCoreApplication::applicationPid())
                         .arg(QRandomGenerator::global()->bounded(1000000)))
    {
    }

    // 先请宿主正常退出：它最后分离时 Qt 删掉共享段和键文件。直接杀掉会在 Linux 上留下
    // 无人挂接的残留段，每跑一次多一个。Windows 上最后一个句柄关闭时系统自己回收，直接结束。
    ~RtdbHost()
    {
        if (m_process.state() == QProcess::NotRunning) {
            return;
        }
#ifndef Q_OS_WIN
        m_process.terminate();
        if (m_process.waitForFinished(3000)) {
            return;
        }
#endif
        m_process.kill();
        m_process.waitForFinished(2000);
    }

    bool start()
    {
        QStringList args;
        args << QStringLiteral("--instance") << m_instance << QStringLiteral("--analog")
             << QStringLiteral("32") << QStringLiteral("--digital") << QStringLiteral("32")
             << QStringLiteral("--power") << QStringLiteral("32") << QStringLiteral("--run-for-ms")
             << QStringLiteral("120000");
        QString hostProg;
        QStringList hostArgs;
        arp::core::resolveServiceLaunch(QStringLiteral(ARP_FRONT_RTDBMNG_PATH), args, &hostProg,
                                        &hostArgs);
        m_process.start(hostProg, hostArgs);
        if (!m_process.waitForStarted(kWaitMs)) {
            return false;
        }
        // 段建好以后才能附着：先试着附着一次再放开，FrontRuntime 自己附着。
        arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
        const std::string name = m_instance.toStdString();
        const bool ready =
            pumpUntil([&db, &name]() { return db.attachShared(name) == arp::rtdb::kOk; }, kWaitMs);
        db.close();
        return ready;
    }

    const QString& instance() const
    {
        return m_instance;
    }

private:
    QProcess m_process;
    QString m_instance;
};

bool writeAnalog(qint64 signalId, double value, qint64 status)
{
    arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
    analog.YCSIGNALID = signalId;
    analog.REALVALUE = value;
    analog.STATUS = status;
    analog.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    return arp::rtdb::RtdbMng::instance().writeYc(analog) == arp::rtdb::kOk;
}

bool writeDigital(qint64 signalId, double value, qint64 status)
{
    arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
    digital.YXSIGNALID = signalId;
    digital.REALVALUE = value;
    digital.STATUS = status;
    digital.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    return arp::rtdb::RtdbMng::instance().writeYx(digital) == arp::rtdb::kOk;
}

// 源断面：归一化 300/1200 和 125/500 都是 0.25 满度（码值 8192）；
// 按调度范围 250 算会是 16384，能区分满度值的来源。标度化 23.44 × 10 = 234；
// 人工置数的遥信 2101 品质带 SB。
bool writeSources()
{
    arp::rtdb::PowerValue power = arp::rtdb::PowerValue();
    power.YMSIGNALID = 6101;
    power.REALVALUE = 4321;
    power.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    if (!writeAnalog(3101, 300.0, 0) || !writeAnalog(3102, 125.0, 0) || !writeAnalog(3103, 12.5, 0)
        || !writeAnalog(3104, 23.44, 0) || !writeAnalog(3105, 7.25, 0)
        || !writeDigital(2101, 1.0, kQualitySubstituted) || !writeDigital(2102, 0.0, 0)
        || arp::rtdb::RtdbMng::instance().writePower(power) != arp::rtdb::kOk) {
        return fail(QStringLiteral("写源断面失败"));
    }
    return true;
}

quint16 listenPortOf(const arp::front::FrontRuntime& runtime, qint64 hostId)
{
    for (int i = 0; i < runtime.forwardChannels().size(); ++i) {
        if (runtime.forwardChannels().at(i)->config().hostId == hostId) {
            return runtime.forwardChannels().at(i)->listenPort();
        }
    }
    return 0;
}

const arp::front::Iec104ForwardChannel* forwardChannelOf(const arp::front::FrontRuntime& runtime,
                                                         qint64 hostId)
{
    for (int i = 0; i < runtime.forwardChannels().size(); ++i) {
        if (runtime.forwardChannels().at(i)->config().hostId == hostId) {
            return runtime.forwardChannels().at(i);
        }
    }
    return nullptr;
}

bool interrogated(Master& master, quint8 qoi)
{
    master.interrogate(qoi);
    return pumpUntil(
        [&master]() { return master.count(arp::protocol::C_IC_NA_1, kCotActTerm, false) >= 1; },
        kWaitMs);
}

bool expectInteger(const Master& master, int typeId, quint8 cot, quint32 pointId, qint16 value,
                   quint8 qualityMask, quint8 quality, const char* what)
{
    Iec104Object object;
    if (!master.lastObject(typeId, cot, pointId, &object) || !object.hasInteger
        || object.integerValue != value || (object.infoByte & qualityMask) != quality) {
        return fail(QStringLiteral("%1：信息体地址 %2 的类型、码值或品质不对")
                        .arg(QString::fromUtf8(what))
                        .arg(pointId));
    }
    return true;
}

bool expectFloat(const Master& master, quint32 pointId, float value)
{
    Iec104Object object;
    if (!master.lastObject(arp::protocol::M_ME_NC_1, kCotInterrogated, pointId, &object)
        || !object.hasReal || std::fabs(object.realValue - value) > 1e-4 || object.infoByte != 0) {
        return fail(QStringLiteral("站召唤：信息体地址 %1 应为短浮点 %2").arg(pointId).arg(value));
    }
    return true;
}

bool expectSingle(const Master& master, quint8 cot, quint32 pointId, quint8 infoByte,
                  const char* what)
{
    Iec104Object object;
    if (!master.lastObject(arp::protocol::M_SP_NA_1, cot, pointId, &object)
        || object.infoByte != infoByte) {
        return fail(QStringLiteral("%1：遥信 %2 的 SIQ 应为 0x%3")
                        .arg(QString::fromUtf8(what))
                        .arg(pointId)
                        .arg(infoByte, 2, 16, QLatin1Char('0')));
    }
    return true;
}

// 调度一的站召唤：各类型的码值，置数遥信带 SB，遥脉不在站召唤里，被跳过的行没有数据。
bool checkStation(Master& one)
{
    if (!one.start() || !interrogated(one, kQoiStation)) {
        return fail(QStringLiteral("调度一的 STARTDT 或站召唤没有完成"));
    }
    if (!expectFloat(one, 1, 12.5f) || !expectFloat(one, 5, 7.25f)
        || !expectInteger(one, arp::protocol::M_ME_NA_1, kCotInterrogated, 2, 8192, 0xFF, 0,
                          "归一化（调度范围）")
        || !expectInteger(one, arp::protocol::M_ME_NA_1, kCotInterrogated, 3, 8192, 0xFF, 0,
                          "归一化（YCSCOPE）")
        || !expectInteger(one, arp::protocol::M_ME_NB_1, kCotInterrogated, 4, 234, 0xFF, 0,
                          "标度化")
        || !expectSingle(one, kCotInterrogated, 11, 0x01 | kQualitySubstituted, "调度一带置数标识")
        || !expectSingle(one, kCotInterrogated, 12, 0x00, "调度一")) {
        return false;
    }
    if (one.hasObject(kCotInterrogated, 13) || one.hasObject(kCotInterrogated, 21)
        || one.hasObject(kCotInterrogated, 41)) {
        return fail(QStringLiteral("站召唤里出现了不该转发的点或遥脉"));
    }
    arp::front::writeStdout(
        QStringLiteral("dispatch: station GI float/normalized/scaled codes and SB flag ok\n"));
    return true;
}

// 组召唤否定确认；遥测越限与遥信品质变化以 COT 3 上送；电能召唤。
bool checkGroupAndChanges(Master& one)
{
    one.interrogate(kQoiGroup1);
    if (!pumpUntil([&one]() { return one.count(arp::protocol::C_IC_NA_1, kCotActCon, true) >= 1; },
                   kWaitMs)
        || one.count(0, kQoiGroup1, false) != 0) {
        return fail(QStringLiteral("组召唤应否定确认、不回数据"));
    }
    if (!writeAnalog(3101, 1500.0, 0) || !writeDigital(2102, 0.0, kQualityBlocked)) {
        return fail(QStringLiteral("写变化失败"));
    }
    // 连上之前的首轮断面也可能以 COT 3 到达，所以等到最后一条就是期望的码值和品质为止。
    Iec104Object object;
    const bool changed = pumpUntil(
        [&one, &object]() {
            Iec104Object single;
            return one.lastObject(arp::protocol::M_ME_NA_1, kCotSpontaneous, 2, &object)
                   && object.integerValue == 32767 && (object.infoByte & kQualityOverflow) != 0
                   && one.lastObject(arp::protocol::M_SP_NA_1, kCotSpontaneous, 12, &single)
                   && single.infoByte == kQualityBlocked;
        },
        kWaitMs);
    if (!changed) {
        return fail(QStringLiteral("越过满度（应截到 32767 并置 OV）或封锁品质没有按 COT 3 上送"));
    }
    one.counterInterrogate();
    if (!pumpUntil(
            [&one, &object]() {
                return one.lastObject(arp::protocol::M_IT_NA_1, kCotCounter, 21, &object);
            },
            kWaitMs)
        || object.counterValue != 4321) {
        return fail(QStringLiteral("电能召唤没有回遥脉 4321"));
    }
    // 遥测死区（YCRANGE=5.0）：3103 当前 12.5，改 15.0（差 2.5 < 5.0）不发 COT 3；改 18.5（差 6.0 >= 5.0）发 COT 3。
    if (!writeAnalog(3103, 15.0, 0)) {
        return fail(QStringLiteral("写死区内遥测失败"));
    }
    pumpUntil([]() { return false; }, 300);
    Iec104Object deadbandObj;
    if (one.lastObject(arp::protocol::M_ME_NC_1, kCotSpontaneous, 1, &deadbandObj)
        && std::fabs(deadbandObj.realValue - 15.0f) < 1e-4) {
        return fail(QStringLiteral("遥测变化未越死区 YCRANGE=5.0 却上送了 COT 3"));
    }
    if (!writeAnalog(3103, 18.5, 0)) {
        return fail(QStringLiteral("写越死区遥测失败"));
    }
    const bool deadbandPassed = pumpUntil(
        [&one, &deadbandObj]() {
            return one.lastObject(arp::protocol::M_ME_NC_1, kCotSpontaneous, 1, &deadbandObj)
                   && deadbandObj.hasReal && std::fabs(deadbandObj.realValue - 18.5f) < 1e-4;
        },
        kWaitMs);
    if (!deadbandPassed) {
        return fail(QStringLiteral("遥测越过死区 YCRANGE=5.0 后没有按 COT 3 上送 18.5"));
    }
    arp::front::writeStdout(QStringLiteral(
        "dispatch: group GI rejected, overflow, YCRANGE deadband, quality changes, counter ok\n"));
    return true;
}

// NETPORTPARAM 白名单拒绝：通道 4 仅允许 192.0.2.10，本机回环 127.0.0.1 连入后应立即被断开。
bool checkWhitelistRejection(const arp::front::FrontRuntime& runtime, quint16 port4)
{
    const arp::front::Iec104ForwardChannel* ch4 = forwardChannelOf(runtime, 4);
    if (ch4 == nullptr || port4 == 0) {
        return fail(QStringLiteral("找不到通道 4"));
    }
    QTcpSocket intruder;
    intruder.connectToHost(QHostAddress::LocalHost, port4);
    const bool closed = pumpUntil(
        [&intruder]() { return intruder.state() == QAbstractSocket::UnconnectedState; }, 3000);
    if (!closed || ch4->connectionCount() != 0) {
        return fail(QStringLiteral("不在 NETPORTPARAM 白名单内的主站连接未被拒绝"));
    }
    arp::front::writeStdout(
        QStringLiteral("dispatch: NETPORTPARAM whitelist rejected unauthorized loopback client\n"));
    return true;
}

// 遥控选择经五防。允许（遥信 2102 在分位）：写进命令队列，信号号为 RTCONTROL 的 7101，
// 带五防结果和调度操作人，没人给设备结果，超时后否定确认。
// 禁止（2102 在合位）：立即否定确认，命令队列里没有新命令。
bool checkControl(Master& one)
{
    if (!writeDigital(2102, 0.0, 0)) {
        return fail(QStringLiteral("写遥信 2102 失败"));
    }
    one.selectSingle(31);
    arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
    if (!pumpUntil([&command]() { return arp::rtdb::RtdbMng::instance().popCommand(&command); },
                   kWaitMs)
        || command.CTRLSIGNALID != 7101
        || command.controlStep != arp::scada::control_phase::Selected) {
        return fail(QStringLiteral("五防允许的遥控选择没有按 RTCONTROL 7101 写进命令队列"));
    }
    const QString operatorName = QString::fromUtf8(
        arp::rtdb::utf8Field(command.operatorName, sizeof(command.operatorName)).c_str());
    if (command.wfResult != arp::rtdb::WfResultPassed || command.wfRuleId != 0
        || operatorName != QStringLiteral("调度：合成调度口1") || command.supervisorName[0] != 0
        || command.ticketId != 0 || command.ticketItem != 0) {
        return fail(QStringLiteral("调度遥控命令的五防结果 %1、规则 %2 或操作人「%3」不对")
                        .arg(static_cast<qlonglong>(command.wfResult))
                        .arg(static_cast<qlonglong>(command.wfRuleId))
                        .arg(operatorName));
    }
    // 来源（实时库布局 13）：调度，挂接端口 11，调度通道 1，名称是通道名。
    const QString sourceName = QString::fromUtf8(
        arp::rtdb::utf8Field(command.sourceName, sizeof(command.sourceName)).c_str());
    if (command.source != arp::rtdb::CommandSourceDispatch || command.sourcePort != 11
        || command.sourceChannel != 1 || sourceName != QStringLiteral("合成调度口1")) {
        return fail(QStringLiteral("调度遥控命令的来源 %1、端口 %2、通道 %3 或名称「%4」不对")
                        .arg(static_cast<qlonglong>(command.source))
                        .arg(static_cast<qlonglong>(command.sourcePort))
                        .arg(static_cast<qlonglong>(command.sourceChannel))
                        .arg(sourceName));
    }
    if (!pumpUntil([&one]() { return one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) >= 1; },
                   kWaitMs)) {
        return fail(QStringLiteral("没有设备结果的遥控选择应超时否定"));
    }
    // 规则不满足：五防不通过，不写命令，立即否定确认（远早于 2 秒的设备超时）。
    if (!writeDigital(2102, 1.0, 0)) {
        return fail(QStringLiteral("写遥信 2102 失败"));
    }
    const int negatives = one.count(arp::protocol::C_SC_NA_1, kCotActCon, true);
    QElapsedTimer timer;
    timer.start();
    one.selectSingle(31);
    if (!pumpUntil(
            [&one, negatives]() {
                return one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) > negatives;
            },
            kWaitMs)
        || timer.elapsed() >= 1500) {
        return fail(QStringLiteral("五防不通过的遥控选择应立即否定确认（用了 %1 毫秒）")
                        .arg(timer.elapsed()));
    }
    pumpUntil([]() { return false; }, 300);
    if (arp::rtdb::RtdbMng::instance().popCommand(&command)) {
        return fail(QStringLiteral("五防不通过的遥控不应写进命令队列"));
    }
    arp::front::writeStdout(QStringLiteral(
        "dispatch: control select passes five-prevention into the queue for 7101 with wf result "
        "and dispatch operator, timed out negative; rule violation answered negative at once, "
        "nothing queued\n"));
    return true;
}

// 调度二：不带置数标识，遥测地址加基数，公共地址 9。此时 3101 已是越过满度的 1500。
bool checkSecond(Master& two)
{
    if (!two.start() || !interrogated(two, kQoiStation)) {
        return fail(QStringLiteral("调度二的 STARTDT 或站召唤没有完成"));
    }
    if (!expectSingle(two, kCotInterrogated, 1, 0x01, "调度二不带置数标识")
        || !expectInteger(two, arp::protocol::M_ME_NA_1, kCotInterrogated, kYcBase2 + 2, 32767,
                          0xFF, kQualityOverflow, "调度二归一化")) {
        return false;
    }
    arp::front::writeStdout(
        QStringLiteral("dispatch: second channel strips SB and applies address base\n"));
    return true;
}

// scada 进程：执行人工置数、封锁（只有它消费人工操作队列）。本机记录写在临时目录里。
class ScadaHost {
public:
    ScadaHost() : m_process() {}

    ~ScadaHost()
    {
        if (m_process.state() != QProcess::NotRunning) {
            m_process.kill();
            m_process.waitForFinished(2000);
        }
    }

    bool start(const QString& instance, const QString& dbIni, const QString& dir)
    {
        const QString localIni = QDir(dir).filePath(QStringLiteral("scada_local.ini"));
        const QString body = QStringLiteral("[manual]\nkeep=true\nfile=%1\n")
                                 .arg(QDir(dir).filePath(QStringLiteral("scada_manual.json")));
        if (!writeText(localIni, body)) {
            return false;
        }
        QString scadaProg;
        QStringList scadaArgs;
        arp::core::resolveServiceLaunch(
            QStringLiteral(ARP_FRONT_SCADA_PATH),
            QStringList() << QStringLiteral("--instance") << instance << QStringLiteral("--db-config")
                          << dbIni << QStringLiteral("--local-config") << localIni,
            &scadaProg, &scadaArgs);
        m_process.start(scadaProg, scadaArgs);
        return m_process.waitForStarted(kWaitMs);
    }

private:
    QProcess m_process;
};

bool sendManual(int action, int pointType, qint64 pointId, double value)
{
    arp::rtdb::ManualCommand command;
    std::memset(&command, 0, sizeof(command));
    command.action = action;
    command.pointType = pointType;
    command.pointId = pointId;
    command.value = value;
    std::strncpy(command.operatorName, "dispatch-check", sizeof(command.operatorName) - 1);
    return arp::rtdb::RtdbMng::instance().writeManual(command) == arp::rtdb::kOk;
}

// 经 scada 真实置数、封锁后，调度一、调度二收到的变化（COT 3）。值和品质逐字节核对，都不应置 IV。
bool checkManual(Master& one, Master& two, const QString& instance, const QString& dbIni, const QString& dir)
{
    // 前面几步直接写过 2101、2102 的品质，先恢复成现场的好值，再交给 scada 做人工操作。
    if (!writeDigital(2101, 1.0, 0) || !writeDigital(2102, 0.0, 0)) {
        return fail(QStringLiteral("恢复遥信现场值失败"));
    }
    ScadaHost scada;
    if (!scada.start(instance, dbIni, dir)) {
        return fail(QStringLiteral("scada 没有起来"));
    }
    if (!sendManual(arp::rtdb::ManualActionSet, arp::rtdb::ManualPointAnalog, 3103, 55.5)
        || !sendManual(arp::rtdb::ManualActionSet, arp::rtdb::ManualPointDigital, 2101, 0.0)
        || !sendManual(arp::rtdb::ManualActionBlock, arp::rtdb::ManualPointDigital, 2102, 0.0)) {
        return fail(QStringLiteral("写人工操作队列失败"));
    }
    Iec104Object analog;
    Iec104Object setOne;
    Iec104Object blocked;
    Iec104Object setTwo;
    const bool arrived = pumpUntil(
        [&]() {
            return one.lastObject(arp::protocol::M_ME_NC_1, kCotSpontaneous, 1, &analog) && analog.hasReal
                   && std::fabs(analog.realValue - 55.5f) < 1e-4 && analog.infoByte == kQualitySubstituted
                   && one.lastObject(arp::protocol::M_SP_NA_1, kCotSpontaneous, 11, &setOne)
                   && setOne.infoByte == kQualitySubstituted
                   && one.lastObject(arp::protocol::M_SP_NA_1, kCotSpontaneous, 12, &blocked)
                   && blocked.infoByte == kQualityBlocked
                   && two.lastObject(arp::protocol::M_SP_NA_1, kCotSpontaneous, 1, &setTwo)
                   && setTwo.infoByte == 0;
        },
        kWaitMs * 2);
    if (!arrived) {
        return fail(QStringLiteral("人工置数、封锁后调度收到的值或品质不对（遥测 QDS %1、置数遥信 %2、"
                                   "封锁遥信 %3、调度二遥信 %4）")
                        .arg(analog.infoByte, 2, 16, QLatin1Char('0'))
                        .arg(setOne.infoByte, 2, 16, QLatin1Char('0'))
                        .arg(blocked.infoByte, 2, 16, QLatin1Char('0'))
                        .arg(setTwo.infoByte, 2, 16, QLatin1Char('0')));
    }
    arp::front::writeStdout(QStringLiteral(
        "dispatch: manual set via scada sends SB (stripped on SBFLAG=0), block sends BL, no IV\n"));
    return true;
}

// 人机直接写一条遥控 7102 的命令（不经五防），带自己的请求编号。
bool writeHumanControl(int step, qint64 requestId)
{
    arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
    command.CTRLSIGNALID = 7102;
    command.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    command.OPERTYPE = arp::scada::oper_type::Close;
    command.controlStep = step;
    command.requestId = requestId;
    arp::rtdb::copyUtf8Field("dispatch-check", command.operatorName, sizeof(command.operatorName));
    arp::rtdb::copyUtf8Field("dispatch-sup", command.supervisorName, sizeof(command.supervisorName));
    return arp::rtdb::RtdbMng::instance().writeCommand(command) == arp::rtdb::kOk;
}

// scada 写给遥控 7102 的结论（source 为 scada），游标往后读，按到达顺序攒在 seen 里。
void collectConclusions(arp::rtdb::QueueCursor* cursor, QVector<arp::rtdb::ControlResult>* seen)
{
    std::vector<arp::rtdb::ControlResult> rows;
    std::uint64_t lost = 0;
    arp::rtdb::RtdbMng::instance().readControlResultSince(cursor, &rows, 32, &lost);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        if (rows.at(i).source == arp::rtdb::ControlResultSourceScada
            && rows.at(i).CTRLSIGNALID == 7102) {
            seen->append(rows.at(i));
        }
    }
}

// seen 里请求编号为 requestId 的结论条数；code 非负时只数结果码相同的。
int conclusionsOf(const QVector<arp::rtdb::ControlResult>& seen, qint64 requestId, int code)
{
    int found = 0;
    for (int i = 0; i < seen.size(); ++i) {
        if (seen.at(i).requestId == requestId && (code < 0 || seen.at(i).resultCode == code)) {
            ++found;
        }
    }
    return found;
}

// 同一遥控 7102 上人机与调度两路请求，scada 的结论带各自的请求编号，各自拿到自己的：
// 1. 人机先选择（开了会话，没有采集口，等到超时），人机再选择一次被拒；调度选择也被拒，
//    前置按自己的请求编号立即回否定确认，人机的第一次选择没有结论（还在等），被拒的两条各归各的。
// 2. 人机撤销后，调度先选择（scada 接受，等设备）；人机再选择被拒。调度不能把人机的拒绝当成自己的：
//    人机的拒绝到了以后调度这边不立即回否定，等到设备超时才回。
bool checkScadaRefusal(Master& one, const QString& instance, const QString& dbIni,
                       const QString& dir)
{
    ScadaHost scada;
    if (!scada.start(instance, dbIni, dir)) {
        return fail(QStringLiteral("scada 没有起来"));
    }
    arp::rtdb::QueueCursor cursor =
        arp::rtdb::RtdbMng::instance().cursorAtEnd(arp::rtdb::kQueueControlResult);
    QVector<arp::rtdb::ControlResult> seen;
    const qint64 human1 = arp::rtdb::newRequestId();
    const qint64 human2 = arp::rtdb::newRequestId();
    if (!writeHumanControl(arp::scada::control_phase::Selected, human1)
        || !writeHumanControl(arp::scada::control_phase::Selected, human2)) {
        return fail(QStringLiteral("写命令队列失败"));
    }
    if (!pumpUntil(
            [&cursor, &seen, human2]() {
                collectConclusions(&cursor, &seen);
                return conclusionsOf(seen, human2, arp::scada::control_result::Rejected) == 1;
            },
            kWaitMs * 2)) {
        return fail(QStringLiteral("scada 没有拒绝人机的第二次选择 7102"));
    }
    int negatives = one.count(arp::protocol::C_SC_NA_1, kCotActCon, true);
    QElapsedTimer timer;
    timer.start();
    one.selectSingle(32);
    if (!pumpUntil(
            [&one, negatives]() {
                return one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) > negatives;
            },
            kWaitMs)
        || timer.elapsed() >= 1500) {
        return fail(QStringLiteral("scada 拒绝的调度遥控应立即否定确认（用了 %1 毫秒）")
                        .arg(timer.elapsed()));
    }
    pumpUntil([&cursor, &seen]() { collectConclusions(&cursor, &seen); return false; }, 200);
    int dispatchRefusals = 0;
    for (int i = 0; i < seen.size(); ++i) {
        const qint64 id = seen.at(i).requestId;
        dispatchRefusals += id != human1 && id != human2 && id != 0
                                    && seen.at(i).resultCode == arp::scada::control_result::Rejected
                                ? 1
                                : 0;
    }
    if (conclusionsOf(seen, human1, -1) != 0 || conclusionsOf(seen, human2, -1) != 1
        || dispatchRefusals != 1) {
        return fail(QStringLiteral("两路请求的结论没有各归各的（人机第一次 %1 条、第二次 %2 条，调度 %3 条）")
                        .arg(conclusionsOf(seen, human1, -1))
                        .arg(conclusionsOf(seen, human2, -1))
                        .arg(dispatchRefusals));
    }

    // 2. 人机撤销，调度先选择、人机后选择。
    const qint64 human3 = arp::rtdb::newRequestId();
    if (!writeHumanControl(arp::scada::control_phase::Cancel, human3)
        || !pumpUntil(
            [&cursor, &seen, human3]() {
                collectConclusions(&cursor, &seen);
                return conclusionsOf(seen, human3, arp::scada::control_result::Success) == 1;
            },
            kWaitMs)) {
        return fail(QStringLiteral("人机撤销 7102 没有结论"));
    }
    negatives = one.count(arp::protocol::C_SC_NA_1, kCotActCon, true);
    arp::rtdb::QueueCursor commands =
        arp::rtdb::RtdbMng::instance().cursorAtEnd(arp::rtdb::kQueueCommand);
    one.selectSingle(32);
    // 调度的选择进了命令队列（scada 会接受它）后，人机再选择。
    if (!pumpUntil(
            [&commands]() {
                std::vector<arp::rtdb::CommandValue> rows;
                std::uint64_t lost = 0;
                arp::rtdb::RtdbMng::instance().readCommandSince(&commands, &rows, 8, &lost);
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    if (rows.at(i).CTRLSIGNALID == 7102 && rows.at(i).requestId != 0) {
                        return true;
                    }
                }
                return false;
            },
            kWaitMs)) {
        return fail(QStringLiteral("调度的选择 7102 没有写进命令队列"));
    }
    const qint64 human4 = arp::rtdb::newRequestId();
    timer.restart();
    if (!writeHumanControl(arp::scada::control_phase::Selected, human4)
        || !pumpUntil(
            [&cursor, &seen, human4]() {
                collectConclusions(&cursor, &seen);
                return conclusionsOf(seen, human4, arp::scada::control_result::Rejected) == 1;
            },
            kWaitMs)) {
        return fail(QStringLiteral("调度占着 7102 时人机的选择没有被拒"));
    }
    // 人机的拒绝已经在结果队列里，前置扫描（100 毫秒一次）读得到；调度这边不能因此回否定。
    pumpUntil([]() { return false; }, 600);
    if (one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) != negatives) {
        return fail(QStringLiteral("调度把人机选择的拒绝当成了自己的结论"));
    }
    if (!pumpUntil(
            [&one, negatives]() {
                return one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) > negatives;
            },
            kWaitMs)) {
        return fail(QStringLiteral("调度的选择等不到设备结果时应超时否定"));
    }
    arp::front::writeStdout(
        QStringLiteral("dispatch: two requests on control 7102 each got their own conclusion by "
                       "request id (scada refusal answered negative at once, a human refusal not "
                       "taken for the dispatch select, which timed out after %1 ms)\n")
            .arg(timer.elapsed()));
    return true;
}

// 挂牌后对远方调度 IEC 104 遥控强制硬闭锁（用户 2026-11-29 确认）：
// 1. 通过 SignStore 给设备 1 挂两块「禁止合闸」牌（不重启前置、不等待定时轮询）；
// 2. 调度主站对 NEEDWFCHECK=1 的 7101（IOA 31）与 NEEDWFCHECK=0 的 7102（IOA 32）发合闸选择及合闸直控，
//    前置层立即回否定 ACTCON-，绝不写入命令队列；
// 3. 摘除第一块禁合牌，第二块仍在，调度合闸仍强制回 ACTCON-；
// 4. 此时发分闸选择（IOA 32，BANTYPE=1 仅禁合），分闸允许入队；
// 5. 起 arp_scada 核对第二道防线：直接向命令队列注入带 Dispatch 来源的合闸命令，scada 同样立即以「挂牌硬闭锁」
//    拒收，绝不下发 kQueueControlDown 且写入 HTOPERATIONLOG；
// 6. 摘除第二块禁合牌后，调度合闸立即恢复允许。
bool checkSafetySignInterlock(Master& one, const QString& instance, const QString& dbIni,
                              const QString& dir)
{
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(dbIni, &error) || !db.open(&error)) {
        return fail(QStringLiteral("挂牌自检打开临时库失败：%1").arg(error));
    }
    arp::wf::SignStore signStore(&db);
    arp::CFGSIGNMODEL m1;
    m1.SIGNID = 101;
    m1.SIGNNAME = QStringLiteral("禁止合闸，有人工作");
    m1.BANOBJECT = arp::wf::kSignBanObjectEquip;
    m1.BANTYPE = arp::wf::kSignBanClose;
    m1.ORGSIZEX = 64;
    m1.ORGSIZEY = 32;
    m1.SHOWTYPE = 1;
    arp::CFGSIGNMODEL m2 = m1;
    m2.SIGNID = 102;
    m2.SIGNNAME = QStringLiteral("禁止合闸，线路有人工作");
    if (!signStore.saveModel(m1, &error) || !signStore.saveModel(m2, &error)) {
        return fail(QStringLiteral("写入标志牌模板失败：%1").arg(error));
    }
    // 恢复 2102=0 使 7101 常规五防规则满足，从而纯测挂牌硬闭锁。
    if (!writeDigital(2102, 0.0, 0)) {
        return fail(QStringLiteral("重置遥信 2102 失败"));
    }
    arp::wf::PlaceSignRequest req1;
    req1.MODELID = 101;
    req1.EQUIPID = 1;
    req1.CREATEPERSON = QStringLiteral("现场检修员甲");
    arp::wf::PlaceSignResult res1;
    arp::wf::PlaceSignRequest req2 = req1;
    req2.MODELID = 102;
    req2.CREATEPERSON = QStringLiteral("现场检修员乙");
    arp::wf::PlaceSignResult res2;
    if (!signStore.placeSign(req1, &res1, &error) || !signStore.placeSign(req2, &res2, &error)) {
        return fail(QStringLiteral("叠加挂牌失败：%1").arg(error));
    }

    // 清空残余命令队列。
    arp::rtdb::CommandValue drained = arp::rtdb::CommandValue();
    while (arp::rtdb::RtdbMng::instance().popCommand(&drained)) {
    }

    auto expectDispatchRefusedAtFront = [&one](quint32 ioa, bool directExec, const char* label) {
        const int beforeNeg = one.count(arp::protocol::C_SC_NA_1, kCotActCon, true);
        QElapsedTimer timer;
        timer.start();
        if (directExec) {
            one.directExecuteSingleOn(ioa);
        } else {
            one.selectSingle(ioa);
        }
        if (!pumpUntil(
                [&one, beforeNeg]() {
                    return one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) > beforeNeg;
                },
                kWaitMs)
            || timer.elapsed() >= 1500) {
            return fail(QStringLiteral("%1：调度遥控未立即收到否定 ACTCON-（耗时 %2 ms）")
                            .arg(QString::fromUtf8(label))
                            .arg(timer.elapsed()));
        }
        pumpUntil([]() { return false; }, 150);
        arp::rtdb::CommandValue queued = arp::rtdb::CommandValue();
        if (arp::rtdb::RtdbMng::instance().popCommand(&queued)) {
            return fail(QStringLiteral("%1：被挂牌硬闭锁的调度遥控不应写入命令队列")
                            .arg(QString::fromUtf8(label)));
        }
        return true;
    };

    // 7101（NEEDWFCHECK=1）和 7102（NEEDWFCHECK=0）的选择与直控都必须被前置层立即硬闭锁！
    if (!expectDispatchRefusedAtFront(31, false, "挂两块禁合牌后调度选择7101(NEEDWFCHECK=1)")
        || !expectDispatchRefusedAtFront(32, false, "挂两块禁合牌后调度选择7102(NEEDWFCHECK=0)")
        || !expectDispatchRefusedAtFront(32, true, "挂两块禁合牌后调度直控7102(NEEDWFCHECK=0)")) {
        return false;
    }

    // 摘除第一块禁合牌，第二块仍在：调度合闸仍必须硬闭锁！
    int remaining = 0;
    if (!signStore.removeSign(res1.historyRow.ID, QStringLiteral("现场检修员甲"), &remaining, &error)
        || remaining != 1) {
        return fail(QStringLiteral("摘除第一块禁合牌失败或剩余牌数不对：%1").arg(error));
    }
    if (!expectDispatchRefusedAtFront(32, false, "摘除第一块后仍有第二块牌，调度选择7102仍应硬闭锁")) {
        return false;
    }

    // 此时发分闸选择（IOA 32）：BANTYPE=1 仅禁合，分闸允许进入命令队列！
    one.selectSingleOff(32);
    arp::rtdb::CommandValue tripCmd = arp::rtdb::CommandValue();
    if (!pumpUntil([&tripCmd]() { return arp::rtdb::RtdbMng::instance().popCommand(&tripCmd); },
                   kWaitMs)
        || tripCmd.CTRLSIGNALID != 7102 || tripCmd.OPERTYPE != arp::scada::oper_type::Trip) {
        return fail(QStringLiteral("仅挂禁合牌时，调度分闸选择应允许进入命令队列"));
    }
    // 给刚才的分闸写一个拒绝结论以快速结束 pending，不影响下一步。
    {
        arp::rtdb::ControlResult done = arp::rtdb::ControlResult();
        done.CTRLSIGNALID = tripCmd.CTRLSIGNALID;
        done.controlStep = tripCmd.controlStep;
        done.resultCode = arp::scada::control_result::Rejected;
        done.source = arp::rtdb::ControlResultSourceScada;
        done.requestId = tripCmd.requestId;
        arp::rtdb::RtdbMng::instance().writeControlResult(done);
        pumpUntil([]() { return false; }, 200);
    }

    // 第二道防线（arp_scada）：直接向命令队列注入绕过前置的调度合闸命令，scada 必须以「挂牌硬闭锁」拒收且不下发。
    {
        // 先清空前面场景（checkScadaRefusal）遗留在遥控下行队列里的旧命令，避免干扰本次断言。
        arp::rtdb::CommandValue staleDown = arp::rtdb::CommandValue();
        while (arp::rtdb::RtdbMng::instance().popControlDown(&staleDown)) {
        }
        ScadaHost scada;
        if (!scada.start(instance, dbIni, dir)) {
            return fail(QStringLiteral("挂牌第二道防线校验：arp_scada 未能启动"));
        }
        arp::rtdb::QueueCursor cursor =
            arp::rtdb::RtdbMng::instance().cursorAtEnd(arp::rtdb::kQueueControlResult);
        arp::rtdb::CommandValue injected = arp::rtdb::CommandValue();
        injected.CTRLSIGNALID = 7102;
        injected.CONTROLTYPE = arp::scada::control_type::SinglePoint;
        injected.OPERTYPE = arp::scada::oper_type::Close;
        injected.controlStep = arp::scada::control_phase::Selected;
        injected.source = arp::rtdb::CommandSourceDispatch;
        injected.sourceChannel = 1;
        injected.requestId = arp::rtdb::newRequestId();
        injected.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        arp::rtdb::copyUtf8Field("调度：合成调度口1", injected.operatorName,
                                 sizeof(injected.operatorName));
        arp::rtdb::copyUtf8Field("合成调度口1", injected.sourceName, sizeof(injected.sourceName));
        if (arp::rtdb::RtdbMng::instance().writeCommand(injected) != arp::rtdb::kOk) {
            return fail(QStringLiteral("挂牌第二道防线校验：注入调度命令失败"));
        }
        arp::rtdb::ControlResult conclusion = arp::rtdb::ControlResult();
        const bool gotRefusal = pumpUntil(
            [&cursor, &injected, &conclusion]() {
                std::vector<arp::rtdb::ControlResult> rows;
                std::uint64_t lost = 0;
                arp::rtdb::RtdbMng::instance().readControlResultSince(&cursor, &rows, 16, &lost);
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    if (rows.at(i).source == arp::rtdb::ControlResultSourceScada
                        && rows.at(i).requestId == injected.requestId) {
                        conclusion = rows.at(i);
                        return true;
                    }
                }
                return false;
            },
            kWaitMs * 2);
        const QString reasonText = QString::fromUtf8(
            arp::rtdb::utf8Field(conclusion.reason, sizeof(conclusion.reason)).c_str());
        if (!gotRefusal || conclusion.resultCode != arp::scada::control_result::Rejected
            || reasonText != QStringLiteral("挂牌硬闭锁")) {
            return fail(QStringLiteral("arp_scada 未以挂牌硬闭锁拒绝调度遥控（got=%1 code=%2 reason=「%3」）")
                            .arg(gotRefusal ? 1 : 0)
                            .arg(static_cast<qlonglong>(conclusion.resultCode))
                            .arg(reasonText));
        }
        arp::rtdb::CommandValue down = arp::rtdb::CommandValue();
        if (arp::rtdb::RtdbMng::instance().popControlDown(&down)) {
            return fail(QStringLiteral("被挂牌硬闭锁的调度遥控绝不能进入遥控下行队列"));
        }
    }

    // 摘除第二块禁合牌后，设备全部闭锁牌清空：调度合闸选择恢复允许入队！
    if (!signStore.removeSign(res2.historyRow.ID, QStringLiteral("现场检修员乙"), &remaining, &error)
        || remaining != 0) {
        return fail(QStringLiteral("摘除第二块禁合牌失败：%1").arg(error));
    }
    one.selectSingle(32);
    arp::rtdb::CommandValue allowedCmd = arp::rtdb::CommandValue();
    if (!pumpUntil([&allowedCmd]() { return arp::rtdb::RtdbMng::instance().popCommand(&allowedCmd); },
                   kWaitMs)
        || allowedCmd.CTRLSIGNALID != 7102 || allowedCmd.OPERTYPE != arp::scada::oper_type::Close) {
        return fail(QStringLiteral("全部闭锁牌摘除后，调度合闸选择应恢复允许进入命令队列"));
    }
    arp::front::writeStdout(QStringLiteral(
        "dispatch: safety-sign hard interlock blocks IEC 104 remote control (both NEEDWFCHECK=1 "
        "and NEEDWFCHECK=0, stacked tags, front + scada defense-in-depth) and releases only after "
        "all blocking tags are removed\n"));
    return true;
}

bool runEndToEnd(const QString& dbIni, const QString& frontIni)
{
    RtdbHost host;
    if (!host.start()) {
        return fail(QStringLiteral("实时库宿主没有起来"));
    }
    arp::front::ConfigPortSource dbSource(dbIni);
    arp::front::LocalKeyOverlaySource source(dbSource, frontIni);
    arp::front::FrontRuntime runtime;
    QString error;
    if (!runtime.start(host.instance(), source, &error)) {
        return fail(error);
    }
    const quint16 port1 = listenPortOf(runtime, 1);
    const quint16 port2 = listenPortOf(runtime, 2);
    const quint16 port4 = listenPortOf(runtime, 4);
    if (runtime.channelCount() != 0 || runtime.forwardChannels().size() != 3 || port1 == 0
        || port2 == 0 || port4 == 0) {
        return fail(QStringLiteral("前置应起 0 个采集通道、3 个对上转发通道"));
    }
    bool ok = writeSources();
    if (ok) {
        Master one(port1, kCommonAddress1);
        Master two(port2, kCommonAddress2);
        const QString dir = QFileInfo(dbIni).absolutePath();
        ok = checkStation(one) && checkGroupAndChanges(one) && checkWhitelistRejection(runtime, port4)
             && checkControl(one) && checkSecond(two)
             && checkManual(one, two, host.instance(), dbIni, dir)
             && checkScadaRefusal(one, host.instance(), dbIni, dir)
             && checkSafetySignInterlock(one, host.instance(), dbIni, dir);
    }
    runtime.stop();
    arp::rtdb::RtdbMng::instance().close();
    return ok;
}

// COMM-04 回归：
// 1. 导出含转发通道的 .arpfep 时五防表加载失败绝不吞错，必须报错中止导出；
// 2. 前置加载含转发通道但缺少五防表的 .arpfep 时 loadWfTables() 返回 false 触发 DispatchWf 故障安全闭锁，
//    调度遥控一律立即否定确认且不写入实时库命令队列；
// 3. 纯采集包（无转发通道、无五防表）不受影响。
bool checkBundleWfFailClosed(const QString& dbIni, const QString& dirPath)
{
    QString error;
    arp::front::FepBundle exported;
    if (!arp::front::FepBundle::exportFromDatabase(dbIni, 1, QStringLiteral("check"),
                                                   QStringLiteral("comm04"), &exported, &error)) {
        return fail(QStringLiteral("COMM-04: 正常库导出含转发 .arpfep 失败：%1").arg(error));
    }
    if (exported.forwards.isEmpty() || !exported.hasWfTables) {
        return fail(QStringLiteral("COMM-04: 正常库导出的调度包应含 forwards 且 hasWfTables=true"));
    }

    // 1. 纯采集包（forwards 为空、hasWfTables=false）：loadWfTables() 返回 true，不影响纯采集运行。
    {
        arp::front::FepBundle acqOnly = exported;
        acqOnly.forwards.clear();
        acqOnly.hasWfTables = false;
        acqOnly.wfTables = arp::wf::WfTables();
        const QString acqPath = QDir(dirPath).filePath(QStringLiteral("acq_only.arpfep"));
        if (!acqOnly.saveToFile(acqPath, &error)) {
            return fail(QStringLiteral("COMM-04: 保存纯采集 .arpfep 失败：%1").arg(error));
        }
        arp::front::BundlePortSource acqSource(acqPath);
        arp::wf::WfTables wfOut;
        if (!acqSource.loadWfTables(&wfOut, &error)) {
            return fail(QStringLiteral("COMM-04: 纯采集包 loadWfTables 应成功，实际失败：%1")
                            .arg(error));
        }
    }

    // 2. 含转发通道但 !hasWfTables：loadWfTables() 必须返回 false，且 FrontRuntime 进入故障安全闭锁。
    {
        arp::front::FepBundle noWfDispatch = exported;
        noWfDispatch.hasWfTables = false;
        noWfDispatch.wfTables = arp::wf::WfTables();
        for (int i = 0; i < noWfDispatch.forwards.size(); ++i) {
            noWfDispatch.forwards[i].port.net.PARANETPORT = 0;
        }
        const QString noWfPath = QDir(dirPath).filePath(QStringLiteral("no_wf_dispatch.arpfep"));
        if (!noWfDispatch.saveToFile(noWfPath, &error)) {
            return fail(QStringLiteral("COMM-04: 保存无五防调度 .arpfep 失败：%1").arg(error));
        }
        arp::front::BundlePortSource noWfSource(noWfPath);
        arp::wf::WfTables wfOut;
        QString wfErr;
        if (noWfSource.loadWfTables(&wfOut, &wfErr) || wfErr.isEmpty()) {
            return fail(QStringLiteral(
                "COMM-04: 含转发通道且缺五防表的 .arpfep 不得返回成功（禁止 fail-open）"));
        }

        RtdbHost host;
        if (!host.start()) {
            return fail(QStringLiteral("COMM-04: 实时库宿主启动失败"));
        }
        arp::front::FrontRuntime runtime;
        if (!runtime.start(host.instance(), noWfSource, &error)) {
            return fail(QStringLiteral("COMM-04: 启动无五防调度包 FrontRuntime 失败：%1").arg(error));
        }
        const quint16 port1 = listenPortOf(runtime, 1);
        if (port1 == 0) {
            runtime.stop();
            arp::rtdb::RtdbMng::instance().close();
            return fail(QStringLiteral("COMM-04: 无五防调度包未拉起转发通道 1"));
        }
        bool blockedOk = false;
        {
            Master one(port1, kCommonAddress1);
            if (one.start()) {
                // 点 32 对应 RTCONTROL 7102（NEEDWFCHECK=0）：故障安全闭锁下即便不经规则也必须一律拒绝。
                one.selectSingle(32);
                const bool gotNeg = pumpUntil(
                    [&one]() {
                        return one.count(arp::protocol::C_SC_NA_1, kCotActCon, true) >= 1;
                    },
                    kWaitMs);
                arp::rtdb::CommandValue unexpectedCmd = arp::rtdb::CommandValue::empty();
                blockedOk = gotNeg && !arp::rtdb::RtdbMng::instance().popCommand(&unexpectedCmd);
            }
        }
        runtime.stop();
        arp::rtdb::RtdbMng::instance().close();
        if (!blockedOk) {
            return fail(QStringLiteral(
                "COMM-04: 缺少五防表的调度配置包未触发故障安全闭锁拒绝遥控"));
        }
    }

    // 3. 数据库五防表损坏/缺失时导出含转发通道的 .arpfep 必须报错中止，绝不吞错生成无五防包。
    {
        arp::db::Database db;
        if (!db.loadFromIni(dbIni, &error) || !db.open(&error)
            || !db.exec(QStringLiteral("DROP TABLE \"CFGWFRULE\""), &error)) {
            return fail(QStringLiteral("COMM-04: 构造损坏五防表测试库失败：%1").arg(error));
        }
        db.close();
        arp::front::FepBundle brokenBundle;
        QString exportErr;
        if (arp::front::FepBundle::exportFromDatabase(dbIni, 1, QStringLiteral("check"),
                                                      QStringLiteral("broken"), &brokenBundle,
                                                      &exportErr)
            || exportErr.isEmpty()) {
            return fail(QStringLiteral(
                "COMM-04: 含转发通道导出遇到五防表加载失败时竟吞错返回成功"));
        }
    }

    arp::front::writeStdout(QStringLiteral(
        "dispatch: COMM-04 bundle WF export fail-fast & missing-WF fail-closed ok\n"));
    return true;
}

bool runCheck()
{
    QTemporaryDir dir;
    if (!dir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    QString dbIni;
    const QString frontIni = QDir(dir.path()).filePath(QStringLiteral("front.ini"));
    if (!buildDatabase(dir.path(), &dbIni) || !writeFrontIni(frontIni)) {
        return false;
    }
    arp::front::ConfigPortSource dbSource(dbIni);
    arp::front::LocalKeyOverlaySource source(dbSource, frontIni);
    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    QString error;
    if (!source.loadChannels(&ports, &forwards, &error)) {
        return fail(error);
    }
    // 端到端时不起采集口 13：它的地址是合成的，连不上只会刷日志。
    return checkLoaded(ports, forwards) && deleteAcquisitionPort(dbIni)
           && runEndToEnd(dbIni, frontIni) && checkBundleWfFailClosed(dbIni, dir.path());
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kCheckName, "用法：arp_front_dispatch_check [选项]",
                                         &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral(
        "PASS: front dispatch forwarding (assembly, encodings, SB flag, group GI, control)\n"));
    return 0;
}
