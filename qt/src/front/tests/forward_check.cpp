// arp_front_forward_check：调度转发（IEC 104 子站）自检。
// 进程内建实时库，起转发通道监听本机随机端口；本进程用 104 主站连上去，核对：总召唤、变化上送、
// 遥控选择和执行各写一条进实时库命令队列、不存在的点号否定确认。全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/front_monitor.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/port_config.h"
#include "arp/proto_debug/monitor_types.h"
#include "arp/protocol/iec104_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpSocket>

#include <cmath>
#include <functional>

namespace {

const char kForwardCheckName[] = "arp_front_forward_check";
const qint64 kAnalogSignal = 5301;
const qint64 kDigitalSignal = 4301;
const qint64 kControlSignal = 7301;
const qint64 kSetpointSignal = 7302;
// 转发表的序号（DDSEQID）：遥测 1、遥信 2、遥控 3、设点 4；9 没有配置，用于否定确认。
const int kAnalogIoa = 1;
const int kDigitalIoa = 2;
const int kControlIoa = 3;
const int kSetpointIoa = 4;
const int kUnknownIoa = 9;
const quint8 kCommonAddress = 1;
const quint8 kCotActivation = 6;
const quint8 kCotActCon = 7;
const quint8 kCotSpontaneous = 3;
const quint8 kCotInterrogated = 20;
const quint8 kCotActTerm = 10;
const quint8 kCotUnknownCommonAddress = 46;
const quint8 kCotUnknownObject = 47;
const quint8 kQualifierStation = 20;
const quint8 kScoSelectOn = 0x81;
const quint8 kScoExecuteOn = 0x01;
const int kWaitMs = 5000;
// 测试主站驱动 t1/t2/t3 的间隔（毫秒）。
const int kTickMs = 20;

// 代替 scada 写这条命令的结论（结果队列里 source 为 scada、带请求编号的记录），调度转发按请求编号对上。
bool writeConclusion(const arp::rtdb::CommandValue& command, int result)
{
    arp::rtdb::ControlResult conclusion = arp::rtdb::ControlResult();
    conclusion.CTRLSIGNALID = command.CTRLSIGNALID;
    conclusion.controlStep = command.controlStep;
    conclusion.resultCode = result;
    conclusion.source = arp::rtdb::ControlResultSourceScada;
    conclusion.requestId = command.requestId;
    return arp::rtdb::RtdbMng::instance().writeControlResult(conclusion) == arp::rtdb::kOk;
}

bool pumpUntil(const std::function<bool()> &done, int timeoutMs)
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

bool fail(const char *step)
{
    arp::front::writeErrorLine(kForwardCheckName, QString::fromUtf8(step));
    return false;
}

// 主站侧：收到的 APDU 全部记下，供检查。像真实主站一样回 S 帧（收满 w 个立即回、t2 到期回），
// 否则子站的 k 窗口满了只能排队，后面的应答都发不出来。
class Master {
public:
    Master(const arp::protocol::ProtocolName &name, const arp::protocol::CommPortLink &port)
        : m_session(name)
        , m_socket()
        , m_tick()
        , m_apdus()
    {
        m_session.setCommPort(port);
        m_session.setCommonAddress(kCommonAddress);
        m_session.setTimeSpec(Qt::LocalTime);
        QObject::connect(&m_socket, &QTcpSocket::readyRead, [this]() {
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            m_session.feed(m_socket.readAll(), now, arp::protocol::NetSideA);
            arp::protocol::Iec104Apdu apdu;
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
    }

    QTcpSocket &socket()
    {
        return m_socket;
    }

    const QVector<arp::protocol::Iec104Apdu> &apdus() const
    {
        return m_apdus;
    }

    void send(const QByteArray &frame)
    {
        m_socket.write(frame);
    }

    arp::protocol::Iec104Session &session()
    {
        return m_session;
    }

private:
    void writeAll(const QVector<QByteArray> &frames)
    {
        for (int i = 0; i < frames.size(); ++i) {
            m_socket.write(frames.at(i));
        }
    }

    arp::protocol::Iec104Session m_session;
    QTcpSocket m_socket;
    QTimer m_tick;
    QVector<arp::protocol::Iec104Apdu> m_apdus;
};

// 数同类型、同点号、同传送原因（且否定与否相同）的 I 帧数。
int countI(const QVector<arp::protocol::Iec104Apdu> &apdus, int typeId, quint32 pointId, quint8 cot, bool negative)
{
    int count = 0;
    for (int i = 0; i < apdus.size(); ++i) {
        const arp::protocol::Iec104Apdu &apdu = apdus.at(i);
        if (apdu.format == arp::protocol::Iec104FormatI && apdu.typeId == typeId && apdu.pointId == pointId
            && apdu.cot == cot && apdu.negativeConfirm == negative) {
            ++count;
        }
    }
    return count;
}

int countStartDtCon(const QVector<arp::protocol::Iec104Apdu> &apdus)
{
    int count = 0;
    for (int i = 0; i < apdus.size(); ++i) {
        if (apdus.at(i).format == arp::protocol::Iec104FormatU
            && apdus.at(i).uControl == arp::protocol::Iec104StartDtCon) {
            ++count;
        }
    }
    return count;
}

arp::protocol::ProtocolName masterName()
{
    arp::protocol::ProtocolName name;
    name.protocolId = 104;
    name.protocolName = QString::fromLatin1("IEC 60870-5-104");
    name.realProtocolId = QString::fromLatin1("IEC104");
    name.tagInfo = QString::fromLatin1("104");
    return name;
}

arp::front::PortConfig forwardConfig()
{
    arp::front::PortConfig config;
    // 网址取回环地址，监听端口 0 由系统选；与主站侧的 checkPortFor 一致，编码器才认为链路可用。
    config.port = arp::front::checkPortFor(0, 104);
    config.commonAddress = kCommonAddress;
    config.kind = arp::front::PortKind::Iec104;
    // 等设备结果的超时：测试用短值，超时场景很快出结果。
    config.controlTimeoutMs = 600;

    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = kAnalogIoa;
    analog.signalId = kAnalogSignal;
    config.points.append(analog);
    arp::front::PointBinding digital;
    digital.role = arp::protocol::RoleDigital;
    digital.pointId = kDigitalIoa;
    digital.signalId = kDigitalSignal;
    digital.soeTransfer = true;
    config.points.append(digital);

    arp::front::ControlBinding control;
    control.ctrlSignalId = kControlSignal;
    control.pointId = kControlIoa;
    config.controls.append(control);
    arp::front::ControlBinding setpoint;
    setpoint.ctrlSignalId = kSetpointSignal;
    setpoint.pointId = kSetpointIoa;
    config.controls.append(setpoint);
    return config;
}

bool runCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.ycQueue = 64;
    capacity.yxQueue = 64;
    capacity.soeQueue = 64;
    capacity.commandQueue = 64;
    capacity.controlResultQueue = 64;
    if (db.open(capacity) != arp::rtdb::kOk) {
        return fail("无法在进程内建实时库");
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
    analog.YCSIGNALID = kAnalogSignal;
    analog.REALVALUE = 12.5;
    analog.CURRENTTIMETAG = now;
    if (db.writeYc(analog) != arp::rtdb::kOk) {
        return fail("写入遥测断面失败");
    }
    arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
    digital.YXSIGNALID = kDigitalSignal;
    digital.REALVALUE = 1.0;
    digital.CURRENTTIMETAG = now;
    if (db.writeYx(digital) != arp::rtdb::kOk) {
        return fail("写入遥信断面失败");
    }

    const arp::front::PortConfig config = forwardConfig();
    arp::front::Iec104ForwardChannel channel(config, &db);
    arp::front::FrontMonitor monitor;
    monitor.watch(&channel);
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kForwardCheckName, error);
        return false;
    }
    const quint16 port = channel.listenPort();
    arp::proto_debug::PortStatus monStatus;
    if (!monitor.portStatus(config.port.PORTID, &monStatus)
        || monStatus.link != arp::proto_debug::kPortLinkDown) {
        return fail("调度转发通道无主站时报文监视状态应为断开");
    }

    Master master(masterName(), arp::front::checkPortFor(port, 104));
    master.socket().connectToHost(QHostAddress::LocalHost, port);
    if (!master.socket().waitForConnected(kWaitMs)) {
        return fail("主站连不上调度转发端口");
    }

    // 1. STARTDT：子站确认。
    QByteArray frame;
    master.session().encodeStartDt(now, &frame);
    master.send(frame);
    if (!pumpUntil([&master]() { return countStartDtCon(master.apdus()) >= 1; }, kWaitMs)) {
        arp::front::writeErrorLine(kForwardCheckName,
                                   QStringLiteral("STARTDT 没有得到确认（主站收到 %1 个 APDU，子站连接数 %2，发出帧 %3 字节）")
                                       .arg(master.apdus().size())
                                       .arg(channel.connectionCount())
                                       .arg(frame.size()));
        return false;
    }

    // 2. 总召唤：确认，遥测（短浮点，COT 20）、遥信（单点，COT 20），结束。
    master.session().encodeGeneralInterrogation(kQualifierStation, kCotActivation, now, &frame);
    master.send(frame);
    if (!pumpUntil([&master]() {
            return countI(master.apdus(), arp::protocol::C_IC_NA_1, 0, kCotActTerm, false) >= 1;
        }, kWaitMs)) {
        return fail("总召唤没有得到结束帧");
    }
    const QVector<arp::protocol::Iec104Apdu> &got = master.apdus();
    if (countI(got, arp::protocol::C_IC_NA_1, 0, kCotActCon, false) < 1) {
        return fail("总召唤没有得到激活确认");
    }
    bool analogOk = false;
    bool digitalOk = false;
    for (int i = 0; i < got.size(); ++i) {
        const arp::protocol::Iec104Apdu &apdu = got.at(i);
        if (apdu.format != arp::protocol::Iec104FormatI || apdu.cot != kCotInterrogated) {
            continue;
        }
        if (apdu.pointId == kAnalogIoa && apdu.hasReal && std::fabs(apdu.realValue - 12.5) < 1e-3) {
            analogOk = true;
        }
        if (apdu.pointId == kDigitalIoa && apdu.hasInfoByte && (apdu.infoByte & 0x01) == 1) {
            digitalOk = true;
        }
    }
    if (!analogOk || !digitalOk) {
        return fail("总召唤回的遥测、遥信与断面不符");
    }
    arp::front::writeStdout(QStringLiteral("forward: STARTDT confirmed, GI answered with analog 12.5 and digital on\n"));

    // 3. 变化上送：遥测变为 13.0，主站收到 COT 3 的变化帧。
    analog.REALVALUE = 13.0;
    analog.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    db.writeYc(analog);
    const auto changed = [&master]() {
        const QVector<arp::protocol::Iec104Apdu> &list = master.apdus();
        for (int i = 0; i < list.size(); ++i) {
            const arp::protocol::Iec104Apdu &apdu = list.at(i);
            if (apdu.format == arp::protocol::Iec104FormatI && apdu.cot == kCotSpontaneous
                && apdu.pointId == kAnalogIoa && apdu.hasReal && std::fabs(apdu.realValue - 13.0) < 1e-3) {
                return true;
            }
        }
        return false;
    };
    if (!pumpUntil(changed, kWaitMs)) {
        return fail("遥测变化没有以 COT 3 上送");
    }
    arp::front::writeStdout(QStringLiteral("forward: change reported with COT 3, analog 13.0\n"));

    // 3b. SOE：转发 SOE 的遥信变位，经 SOE 队列以带时标的单点（M_SP_TB_1，COT 3）上送，时标与 SOE 记录一致。
    const qint64 soeTag = QDateTime::currentMSecsSinceEpoch();
    arp::rtdb::SoeValue soe = arp::rtdb::SoeValue();
    soe.YXSIGNALID = kDigitalSignal;
    soe.REALVALUE = 1.0;
    soe.CURRENTTIMETAG = soeTag;
    if (db.writeSoe(soe) != arp::rtdb::kOk) {
        return fail("写入 SOE 记录失败");
    }
    const auto soeSent = [&master, soeTag]() {
        const QVector<arp::protocol::Iec104Apdu> &list = master.apdus();
        for (int i = 0; i < list.size(); ++i) {
            const arp::protocol::Iec104Apdu &apdu = list.at(i);
            if (apdu.format == arp::protocol::Iec104FormatI && apdu.typeId == arp::protocol::M_SP_TB_1
                && apdu.cot == kCotSpontaneous && apdu.pointId == kDigitalIoa && apdu.hasTime
                && apdu.absoluteTime.toMSecsSinceEpoch() == soeTag) {
                return true;
            }
        }
        return false;
    };
    if (!pumpUntil(soeSent, kWaitMs)) {
        return fail("SOE 没有以带时标的单点（M_SP_TB_1）上送");
    }
    arp::front::writeStdout(QStringLiteral("forward: SOE sent as M_SP_TB_1 with the record's time tag\n"));

    // 3c. SOE 游标落后：写记录不读，把 SOE 队列写满并被覆盖，游标读到跳过条数；写日志，并对 SOE 转发点补发断面。
    const int snapshotBefore = countI(master.apdus(), arp::protocol::M_SP_NA_1, kDigitalIoa, kCotSpontaneous, false);
    for (int i = 0; i < 70; ++i) {
        soe.CURRENTTIMETAG = soeTag + i + 1;
        db.writeSoe(soe);
        arp::rtdb::SoeValue drained = arp::rtdb::SoeValue();
        db.popSoe(&drained);
    }
    if (!pumpUntil([&master, snapshotBefore]() {
            return countI(master.apdus(), arp::protocol::M_SP_NA_1, kDigitalIoa, kCotSpontaneous, false)
                > snapshotBefore;
        }, kWaitMs)) {
        return fail("SOE 游标落后后没有对 SOE 转发点补发断面");
    }
    arp::front::writeStdout(QStringLiteral("forward: SOE cursor lost, snapshot of SOE point resent\n"));

    // 3d. 双点中间态(2.0) 严禁误报为有效合位，且 SOE 转发点的品质变化（IV/BL）仍以 COT 3 上送。
    const int apduBeforeDbpos = master.apdus().size();
    digital.REALVALUE = 2.0;
    digital.STATUS = 0;
    digital.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    db.writeYx(digital);
    const auto dbposForwardedInvalid = [&master, apduBeforeDbpos]() {
        const QVector<arp::protocol::Iec104Apdu> &list = master.apdus();
        for (int i = apduBeforeDbpos; i < list.size(); ++i) {
            const arp::protocol::Iec104Apdu &apdu = list.at(i);
            if (apdu.format == arp::protocol::Iec104FormatI
                && apdu.typeId == arp::protocol::M_SP_NA_1 && apdu.cot == kCotSpontaneous
                && apdu.pointId == kDigitalIoa && apdu.hasInfoByte) {
                return (apdu.infoByte & 0x01) == 0 && (apdu.infoByte & 0x80) != 0;
            }
        }
        return false;
    };
    if (!pumpUntil(dbposForwardedInvalid, kWaitMs)) {
        return fail("双点中间态(2.0)未按分位+IV 品质以 COT 3 上送");
    }
    const int apduBeforeBl = master.apdus().size();
    digital.REALVALUE = 1.0;
    digital.STATUS = 0x10;  // BL 封锁
    digital.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    db.writeYx(digital);
    const auto blQualityForwarded = [&master, apduBeforeBl]() {
        const QVector<arp::protocol::Iec104Apdu> &list = master.apdus();
        for (int i = apduBeforeBl; i < list.size(); ++i) {
            const arp::protocol::Iec104Apdu &apdu = list.at(i);
            if (apdu.format == arp::protocol::Iec104FormatI
                && apdu.typeId == arp::protocol::M_SP_NA_1 && apdu.cot == kCotSpontaneous
                && apdu.pointId == kDigitalIoa && apdu.hasInfoByte) {
                return (apdu.infoByte & 0x01) == 1 && (apdu.infoByte & 0x10) != 0
                       && (apdu.infoByte & 0x80) == 0;
            }
        }
        return false;
    };
    if (!pumpUntil(blQualityForwarded, kWaitMs)) {
        return fail("SOE 转发点的品质变化(BL)未以 COT 3 上送");
    }
    arp::front::writeStdout(QStringLiteral("forward: Dbpos intermediate forwarded as off+IV, SOE point quality COS forwarded\n"));

    // 4. 遥控选择：写一条选择阶段的命令进命令队列，带请求编号；scada 按这个编号写的结论到达后才确认（ACTCON）。
    const int confirmBefore = countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false);
    master.session().encodeSingleCommand(kControlIoa, kScoSelectOn, kCotActivation, now, &frame);
    master.send(frame);
    arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
    if (!pumpUntil([&db, &command]() { return db.popCommand(&command); }, kWaitMs)) {
        return fail("遥控选择没有写进命令队列");
    }
    if (countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false) != confirmBefore) {
        return fail("遥控选择在设备结果到达前就确认了");
    }
    if (command.requestId == 0 || !writeConclusion(command, arp::scada::control_result::Success)) {
        return fail("遥控选择的命令没有请求编号，或写不进结论");
    }
    if (!pumpUntil([&master, confirmBefore]() {
            return countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false)
                > confirmBefore;
        }, kWaitMs)) {
        return fail("遥控选择的设备结果没有确认（ACTCON）");
    }
    if (command.CTRLSIGNALID != kControlSignal || command.controlStep != arp::scada::control_phase::Selected
        || command.OPERTYPE != arp::scada::oper_type::Close) {
        return fail("命令队列里的遥控选择阶段不对");
    }

    // 5. 遥控执行：等待 scada 结论到达后才回肯定 ACTCON+ 与 ACTTERM+，不在入队时抢回 ACTCON+。
    const int executeBefore = countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false);
    const int termBefore = countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActTerm, false);
    master.session().encodeSingleCommand(kControlIoa, kScoExecuteOn, kCotActivation, now, &frame);
    master.send(frame);
    if (!pumpUntil([&db, &command]() { return db.popCommand(&command); }, kWaitMs)) {
        return fail("遥控执行没有写进命令队列");
    }
    if (command.controlStep != arp::scada::control_phase::Executing) {
        return fail("命令队列里的遥控执行阶段不对");
    }
    if (countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false) != executeBefore) {
        return fail("遥控执行在 scada 结论到达前抢回了肯定 ACTCON+");
    }
    writeConclusion(command, arp::scada::control_result::Success);
    if (!pumpUntil([&master, executeBefore, termBefore]() {
            return countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false) > executeBefore
                && countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActTerm, false) > termBefore;
        }, kWaitMs)) {
        return fail("遥控执行的设备结果没有回肯定 ACTCON+ 与 ACTTERM+");
    }
    arp::front::writeStdout(QStringLiteral("forward: select and execute confirmed with deferred ACTCON+ and ACTTERM+ on SCADA conclusion\n"));

    // 5b. 遥控执行超时：等待选择确认后再发执行；设备无结果超时后回否定 ACTCON-，绝不抢回肯定 ACTCON+。
    const int selBefore5b = countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false);
    master.session().encodeSingleCommand(kControlIoa, kScoSelectOn, kCotActivation, now, &frame);
    master.send(frame);
    if (!pumpUntil([&db, &command]() { return db.popCommand(&command); }, kWaitMs)) {
        return fail("超时场景的选择没有写进命令队列");
    }
    writeConclusion(command, arp::scada::control_result::Success);
    if (!pumpUntil([&master, selBefore5b]() {
            return countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false) > selBefore5b;
        }, kWaitMs)) {
        return fail("超时场景的选择没有收到确认");
    }
    const int posActConBefore5b = countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false);
    const int negActConBefore5b = countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, true);
    master.session().encodeSingleCommand(kControlIoa, kScoExecuteOn, kCotActivation, now, &frame);
    master.send(frame);
    if (!pumpUntil([&db, &command]() { return db.popCommand(&command); }, kWaitMs)) {
        return fail("超时场景的执行没有写进命令队列");
    }
    if (!pumpUntil([&master, negActConBefore5b]() {
            return countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, true) > negActConBefore5b;
        }, kWaitMs)) {
        return fail("遥控执行超时没有回否定的激活确认（ACTCON-）");
    }
    if (countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa, kCotActCon, false) != posActConBefore5b) {
        return fail("遥控执行超时场景不应发出肯定 ACTCON+");
    }
    arp::front::writeStdout(QStringLiteral("forward: execute without device result rejected negatively (ACTCON-) on timeout\n"));

    // 5c. 直控短浮点设点（S/E=0，未经选择）：写进命令队列时阶段应为 Idle（直控），结论到达后回 ACTCON+ 与 ACTTERM+。
    const int spActBefore = countI(master.apdus(), arp::protocol::C_SE_NC_1, kSetpointIoa, kCotActCon, false);
    const int spTermBefore = countI(master.apdus(), arp::protocol::C_SE_NC_1, kSetpointIoa, kCotActTerm, false);
    master.session().encodeShortFloatSetpoint(kSetpointIoa, 25.5f, 0x00, kCotActivation, now, &frame);
    master.send(frame);
    if (!pumpUntil([&db, &command]() { return db.popCommand(&command); }, kWaitMs)) {
        return fail("直控设点没有写进命令队列");
    }
    if (command.CTRLSIGNALID != kSetpointSignal
        || command.controlStep != arp::scada::control_phase::Idle
        || command.CONTROLTYPE != arp::scada::control_type::SetpointFloat
        || std::fabs(command.SETTINGVALUE - 25.5) > 1e-3) {
        return fail("直控设点写进命令队列的阶段或值不对");
    }
    writeConclusion(command, arp::scada::control_result::Success);
    if (!pumpUntil([&master, spActBefore, spTermBefore]() {
            return countI(master.apdus(), arp::protocol::C_SE_NC_1, kSetpointIoa, kCotActCon, false) > spActBefore
                && countI(master.apdus(), arp::protocol::C_SE_NC_1, kSetpointIoa, kCotActTerm, false) > spTermBefore;
        }, kWaitMs)) {
        return fail("直控设点没有收到 ACTCON+ 与 ACTTERM+");
    }
    arp::front::writeStdout(QStringLiteral("forward: direct-execute setpoint queued with Idle phase and confirmed on conclusion\n"));

    // 5d. 广播公共地址（0xFFFF）遥控：子站按规约拒绝（COT 46 未知公共地址），绝不写入命令队列。
    arp::protocol::Iec104Object bcObj;
    bcObj.pointId = kControlIoa;
    bcObj.infoByte = kScoExecuteOn;
    frame.clear();
    if (master.session().encodeObjectAt(arp::protocol::kIec104BroadcastAddress,
                                        arp::protocol::C_SC_NA_1, kCotActivation, bcObj, now,
                                        &frame)
        != arp::protocol::SessionOk) {
        return fail("编码广播公共地址遥控帧失败");
    }
    master.send(frame);
    if (!pumpUntil([&master]() {
            return countI(master.apdus(), arp::protocol::C_SC_NA_1, kControlIoa,
                          kCotUnknownCommonAddress, true) >= 1;
        }, kWaitMs)) {
        return fail("广播公共地址遥控未以 COT 46 拒绝");
    }
    if (db.popCommand(&command)) {
        return fail("广播公共地址遥控不应写进命令队列");
    }
    arp::front::writeStdout(QStringLiteral("forward: broadcast CA=0xFFFF remote control rejected with COT 46\n"));
    arp::front::writeStdout(QStringLiteral("forward: control select and execute written to command queue\n"));

    // 6. 不存在的点号：否定确认（COT 47 信息体地址不认识），队列里不写命令。
    frame.clear();
    const arp::protocol::SessionError encoded =
        master.session().encodeSingleCommand(kUnknownIoa, kScoSelectOn, kCotActivation, now, &frame);
    if (encoded != arp::protocol::SessionOk) {
        arp::front::writeErrorLine(kForwardCheckName,
                                   QStringLiteral("主站编码未配置点号的遥控帧失败（错误 %1）").arg(static_cast<int>(encoded)));
        return false;
    }
    master.send(frame);
    if (!pumpUntil(
            [&master]() {
                return countI(master.apdus(), arp::protocol::C_SC_NA_1, kUnknownIoa,
                              kCotUnknownObject, true)
                       >= 1;
            },
            kWaitMs)) {
        const QVector<arp::protocol::Iec104Apdu> &list = master.apdus();
        QString last;
        for (int i = qMax(0, list.size() - 4); i < list.size(); ++i) {
            last += QStringLiteral(" [fmt %1 type %2 point %3 cot %4 neg %5]")
                        .arg(static_cast<int>(list.at(i).format))
                        .arg(list.at(i).typeId)
                        .arg(list.at(i).pointId)
                        .arg(list.at(i).cot)
                        .arg(list.at(i).negativeConfirm ? 1 : 0);
        }
        arp::front::writeErrorLine(kForwardCheckName,
                                   QStringLiteral("未配置的遥控点号没有得到否定确认（主站共收到 %1 个 APDU，最后几个：%2）")
                                       .arg(list.size())
                                       .arg(last));
        return false;
    }
    if (db.popCommand(&command)) {
        return fail("未配置的遥控点号不应写进命令队列");
    }
    arp::front::writeStdout(QStringLiteral("forward: unknown point negatively confirmed, no command queued\n"));

    // 7. 多主站并发连接与批量断面扫描：两路主站并发收到变化上送，其中一路断开后另一路持续正常收报。
    Master master2(masterName(), arp::front::checkPortFor(port, 104));
    master2.socket().connectToHost(QHostAddress::LocalHost, port);
    if (!master2.socket().waitForConnected(kWaitMs)) {
        return fail("第二路主站连不上调度转发端口");
    }
    frame.clear();
    master2.session().encodeStartDt(QDateTime::currentMSecsSinceEpoch(), &frame);
    master2.send(frame);
    if (!pumpUntil([&master2, &channel]() {
            return countStartDtCon(master2.apdus()) >= 1 && channel.connectionCount() == 2;
        }, kWaitMs)) {
        return fail("第二路主站 STARTDT 未确认或连接数不为 2");
    }
    analog.REALVALUE = 19.5;
    analog.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    db.writeYc(analog);
    const auto hasAnalogValue = [](const Master& m, double expected) {
        const QVector<arp::protocol::Iec104Apdu>& list = m.apdus();
        for (int i = 0; i < list.size(); ++i) {
            const arp::protocol::Iec104Apdu& apdu = list.at(i);
            if (apdu.format == arp::protocol::Iec104FormatI && apdu.cot == kCotSpontaneous
                && apdu.pointId == kAnalogIoa && apdu.hasReal
                && std::fabs(apdu.realValue - expected) < 1e-3) {
                return true;
            }
        }
        return false;
    };
    if (!pumpUntil([&]() { return hasAnalogValue(master, 19.5) && hasAnalogValue(master2, 19.5); },
                   kWaitMs)) {
        return fail("多主站并发场景下未同时收到 19.5 变化上送");
    }
    master.socket().disconnectFromHost();
    if (!pumpUntil([&channel]() { return channel.connectionCount() == 1; }, kWaitMs)) {
        return fail("第一路主站断开后连接数未降为 1");
    }
    analog.REALVALUE = 21.25;
    analog.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    db.writeYc(analog);
    if (!pumpUntil([&]() { return hasAnalogValue(master2, 21.25); }, kWaitMs)) {
        return fail("第一路主站断开后第二路主站未收到 21.25 变化上送");
    }
    arp::front::writeStdout(QStringLiteral("forward: dual concurrent masters received batch-snapshot updates and survived peer disconnect\n"));

    if (!monitor.portStatus(config.port.PORTID, &monStatus)
        || monStatus.link != arp::proto_debug::kPortLinkUp
        || monStatus.receivedTotal <= 0 || monStatus.sentTotal <= 0) {
        return fail("调度转发通道在主站在线期间报文监视未上报通状态与收发帧计数");
    }
    master2.socket().disconnectFromHost();
    if (!pumpUntil([&channel]() { return channel.connectionCount() == 0; }, kWaitMs)) {
        return fail("全部主站断开后连接数未归零");
    }
    if (!monitor.portStatus(config.port.PORTID, &monStatus)
        || monStatus.link != arp::proto_debug::kPortLinkDown) {
        return fail("全部主站断开后报文监视状态未回到断开");
    }
    arp::front::writeStdout(QStringLiteral("forward: FrontMonitor tracked forward port link state and rx/tx counts\n"));
    channel.stop();

    // 8. COMM-14 回归：(a) restrictMasterIps=true 且白名单为空时 fail-closed 拒连；
    // (b) 主站仅建 TCP 未发 STARTDT 时推进 SOE 游标，激活后不爆喷建链前的陈旧 SOE；
    // (c) SBFLAG=0（forwardSubstituted=false）剥离 SB 位后，soeTransfer 遥信人工置数/解置数变位仍以 COT=3 正常上送。
    {
        arp::front::PortConfig failClosedCfg = forwardConfig();
        failClosedCfg.restrictMasterIps = true;
        failClosedCfg.allowedMasterIps.clear();
        arp::front::Iec104ForwardChannel closedCh(failClosedCfg, &db);
        if (!closedCh.start(&error)) {
            return fail("COMM-14: 启动 fail-closed 测试通道失败");
        }
        QTcpSocket intruder;
        intruder.connectToHost(QHostAddress::LocalHost, closedCh.listenPort());
        intruder.waitForConnected(kWaitMs);
        const bool rejected = pumpUntil(
            [&]() {
                return closedCh.connectionCount() == 0
                       && intruder.state() == QAbstractSocket::UnconnectedState;
            },
            kWaitMs);
        closedCh.stop();
        if (!rejected) {
            return fail("COMM-14: restrictMasterIps=true 且白名单为空时未按 fail-closed 拒连");
        }
    }
    {
        arp::front::PortConfig sb0Cfg = forwardConfig();
        sb0Cfg.forwardSubstituted = false;  // SBFLAG=0
        arp::front::Iec104ForwardChannel sb0Ch(sb0Cfg, &db);
        if (!sb0Ch.start(&error)) {
            return fail("COMM-14: 启动 SBFLAG=0 测试通道失败");
        }
        Master idleMaster(masterName(), arp::front::checkPortFor(sb0Ch.listenPort(), 104));
        idleMaster.socket().connectToHost(QHostAddress::LocalHost, sb0Ch.listenPort());
        if (!idleMaster.socket().waitForConnected(kWaitMs)
            || !pumpUntil([&]() { return sb0Ch.connectionCount() == 1; }, kWaitMs)) {
            sb0Ch.stop();
            return fail("COMM-14: 测试主站未连上 SBFLAG=0 通道");
        }
        // 仅连 TCP、未发 STARTDT 期间写入一条陈旧 SOE，等待一次扫描周期（>120ms）让游标跟进到末尾。
        arp::rtdb::SoeValue staleSoe = arp::rtdb::SoeValue();
        staleSoe.YXSIGNALID = kDigitalSignal;
        staleSoe.REALVALUE = 0.0;
        staleSoe.STATUS = 0;
        staleSoe.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        db.writeSoe(staleSoe);
        pumpUntil([]() { return false; }, 160);

        // 现在主站发送 STARTDT ACT：不应收到未激活期间积压的陈旧 SOE（M_SP_TB_1 = 30）。
        QByteArray startFrame;
        idleMaster.session().encodeStartDt(QDateTime::currentMSecsSinceEpoch(), &startFrame);
        idleMaster.send(startFrame);
        if (!pumpUntil([&]() { return countStartDtCon(idleMaster.apdus()) >= 1; }, kWaitMs)) {
            sb0Ch.stop();
            return fail("COMM-14: SBFLAG=0 通道 STARTDT 未确认");
        }
        pumpUntil([]() { return false; }, 160);
        for (int i = 0; i < idleMaster.apdus().size(); ++i) {
            if (idleMaster.apdus().at(i).format == arp::protocol::Iec104FormatI
                && idleMaster.apdus().at(i).typeId == arp::protocol::M_SP_TB_1) {
                sb0Ch.stop();
                return fail("COMM-14: 未 STARTDT 期间的陈旧 SOE 在激活后被错误爆喷上送");
            }
        }

        // 在 SBFLAG=0 下将 kDigitalSignal(原值 1.0) 人工置数为 0.0（STATUS=0x20）：必须触发不带 SB 位的 M_SP_NA_1 COT=3！
        digital.REALVALUE = 0.0;
        digital.STATUS = 0x20;  // kForwardQualitySubstituted
        digital.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        db.writeYx(digital);
        const bool gotManualOff = pumpUntil(
            [&]() {
                const QVector<arp::protocol::Iec104Apdu>& list = idleMaster.apdus();
                for (int i = 0; i < list.size(); ++i) {
                    const arp::protocol::Iec104Apdu& a = list.at(i);
                    if (a.format == arp::protocol::Iec104FormatI
                        && a.typeId == arp::protocol::M_SP_NA_1 && a.cot == kCotSpontaneous
                        && a.pointId == kDigitalIoa && a.hasInfoByte && a.infoByte == 0x00) {
                        return true;
                    }
                }
                return false;
            },
            kWaitMs);
        sb0Ch.stop();
        if (!gotManualOff) {
            return fail("COMM-14: SBFLAG=0 剥离替代表志后吞掉了 soeTransfer 遥信的人工置数变位");
        }
    }
    return true;
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kForwardCheckName, "用法：arp_front_forward_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front forward check (IEC 104 slave: GI, change, control to command queue)\n"));
    return 0;
}
