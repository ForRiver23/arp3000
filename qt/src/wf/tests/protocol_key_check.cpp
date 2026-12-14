/*
 * arp_wf_protocol_key_check：独立五防主机标准规约（CRC-16、WFSIGMAP 全遥信/COS 对位、
 * A/B 双网口自动切换）与电脑钥匙传票/清票/回传归档自检（ctest wf_protocol_key）。
 *
 * 用法：arp_wf_protocol_key_check <arp_db_sqlite 驱动> <01_schema.sql> <wf_fixture.sql>
 *       arp_wf_protocol_key_check --help | --version
 */

#include "check_support.h"

#include "arp/wf/device_checker.h"
#include "arp/wf/device_link.h"
#include "arp/wf/gate.h"
#include "arp/wf/key_transfer.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/state_view.h"
#include "arp/wf/ticket_builder.h"
#include "arp/wf/ticket_store.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"
#include "arp/wf/wf_host_protocol.h"

#include "arp/db/database.h"
#include "arp/front/tcp_client_transport.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QEventLoop>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>

#include <cstdio>

namespace arp {
namespace wf {
namespace {

const char kProgram[] = "arp_wf_protocol_key_check";
const char kSummary[] = "独立五防主机标准规约、双网口切换与电脑钥匙传票回传自检";

// 模拟独立五防主机 TCP 服务端（走 StandardWfCodec CRC-16 帧）。
class MockStandardWfServer : public QObject {
public:
    explicit MockStandardWfServer(QObject *parent = nullptr) : QObject(parent), m_socket(nullptr) {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            if (m_socket != nullptr) {
                m_socket->deleteLater();
            }
            m_socket = m_server.nextPendingConnection();
            connect(m_socket, &QTcpSocket::readyRead, this, &MockStandardWfServer::onReadyRead);
        });
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }

    QList<WfMappedDigital> lastAllDigitals;
    QList<WfMappedDigital> receivedCos;
    int heartbeatCount = 0;
    bool denyEquip102 = true;

private:
    void onReadyRead() {
        if (m_socket == nullptr) {
            return;
        }
        const QList<WfRawFrame> frames = m_stream.feed(m_socket->readAll());
        for (int i = 0; i < frames.size(); ++i) {
            const WfRawFrame &f = frames.at(i);
            if (f.type == WfFrameType::AllDigitalSync) {
                StandardWfCodec::decodeAllDigitalSync(f.payload, &lastAllDigitals);
            } else if (f.type == WfFrameType::CosSync) {
                WfMappedDigital pt;
                if (StandardWfCodec::decodeCosSync(f.payload, &pt)) {
                    receivedCos.append(pt);
                }
            } else if (f.type == WfFrameType::Heartbeat) {
                quint32 seq = 0;
                if (StandardWfCodec::decodeHeartbeat(f.payload, &seq)) {
                    ++heartbeatCount;
                    QByteArray ackPayload;
                    QDataStream out(&ackPayload, QIODevice::WriteOnly);
                    out.setVersion(QDataStream::Qt_5_6);
                    out << seq;
                    m_socket->write(StandardWfCodec::wrapFrame(WfFrameType::HeartbeatAck, ackPayload));
                }
            } else if (f.type == WfFrameType::InterlockQuery) {
                DeviceRequest req;
                if (StandardWfCodec::decodeInterlockQuery(f.payload, &req)) {
                    DeviceAnswer ans;
                    ans.sequence = req.sequence;
                    if (denyEquip102 && req.EQUIPID == 102) {
                        ans.allowed = false;
                        ans.code = 21;
                        ans.text = QStringLiteral("独立五防禁止带负荷操作刀闸");
                    } else {
                        ans.allowed = true;
                    }
                    m_socket->write(StandardWfCodec::encodeInterlockReply(ans));
                }
            }
        }
    }

    QTcpServer m_server;
    QTcpSocket *m_socket;
    WfFrameStream m_stream;
};

// 模拟电脑钥匙服务端（验证清票、传票与回传）。
class MockComputerKeyServer : public QObject {
public:
    explicit MockComputerKeyServer(QObject *parent = nullptr) : QObject(parent), m_socket(nullptr) {
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            if (m_socket != nullptr) {
                m_socket->deleteLater();
            }
            m_socket = m_server.nextPendingConnection();
            connect(m_socket, &QTcpSocket::readyRead, this, &MockComputerKeyServer::onReadyRead);
        });
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }

    int clearCalls = 0;
    KeyTicketPayload lastTicket;

private:
    void onReadyRead() {
        if (m_socket == nullptr) {
            return;
        }
        const QList<WfRawFrame> frames = m_stream.feed(m_socket->readAll());
        for (int i = 0; i < frames.size(); ++i) {
            const WfRawFrame &f = frames.at(i);
            const KeyFrameType type = static_cast<KeyFrameType>(static_cast<quint8>(f.type));
            if (type == KeyFrameType::ClearTickets) {
                ++clearCalls;
                m_socket->write(KeyTransferCodec::encodeCommandAck(KeyFrameType::ClearTickets, true,
                                                                   QStringLiteral("已清票")));
            } else if (type == KeyFrameType::SendTicket) {
                if (KeyTransferCodec::decodeSendTicket(f.payload, &lastTicket)) {
                    m_socket->write(KeyTransferCodec::encodeCommandAck(KeyFrameType::SendTicket, true,
                                                                       QStringLiteral("传票成功")));
                }
            } else if (type == KeyFrameType::RequestReturn) {
                qint64 ticketId = 0;
                if (KeyTransferCodec::decodeRequestReturn(f.payload, &ticketId) &&
                    ticketId == lastTicket.ticketId) {
                    KeyReturnReport rep;
                    rep.ticketId = lastTicket.ticketId;
                    rep.ticketNo = lastTicket.ticketNo;
                    rep.completed = true;
                    rep.endTime = QDateTime::fromString(QStringLiteral("2026-11-29 14:30:00"),
                                                        QStringLiteral("yyyy-MM-dd HH:mm:ss"));
                    for (int k = 0; k < lastTicket.steps.size(); ++k) {
                        KeyReturnStep st;
                        st.itemIndex = lastTicket.steps.at(k).itemIndex;
                        st.succeeded = true;
                        st.operTime = rep.endTime;
                        st.note = QStringLiteral("现场开锁完成");
                        rep.steps.append(st);
                    }
                    m_socket->write(KeyTransferCodec::encodeReturnReport(rep));
                }
            }
        }
    }

    QTcpServer m_server;
    QTcpSocket *m_socket;
    WfFrameStream m_stream;
};

void seedHardwareTables(test::Checks &checks, db::Database *db) {
    checks.section(QStringLiteral("装载 WFSIGMAP / CFGWFEQUIPLOCK / STDWFLOCKTYPE / CFGWFKEYCOMMPARAM"));
    QString error;
    checks.expect(
        db->exec(QStringLiteral(
                     "INSERT INTO WFSIGMAP (WFKEY, SEQNUM, UNITID, CHANNELID, POINTTYPE, "
                     "UNITLOGICID) VALUES (1001, 1, 1, 1, 0, -1)"),
                 &error) &&
            db->exec(QStringLiteral(
                         "INSERT INTO WFSIGMAP (WFKEY, SEQNUM, UNITID, CHANNELID, POINTTYPE, "
                         "UNITLOGICID) VALUES (1002, 2, 1, 2, 0, -1)"),
                     &error) &&
            db->exec(QStringLiteral(
                         "INSERT INTO STDWFLOCKTYPE (ID, WFLOCKTYPEID, WFLOCKTYPENAME, "
                         "SHORTOFLOCKTYPE, WFLOCKTYPEVALUE) VALUES (1, 10, '微机机械编码锁', 'JX', 1)"),
                     &error) &&
            db->exec(QStringLiteral(
                         "INSERT INTO CFGWFEQUIPLOCK (ID, EQUIPLOCKID, EQUIPID, OPERTYPE, "
                         "WFLOCKTYPEID, LOCKCODE, LOCKYKID, RFIDCODE, REPEATOPERCONTROLTIMES) "
                         "VALUES (1, 1, 106, 1, 10, 8801, 0, 'RFID-QS106-CLOSE', 2)"),
                     &error) &&
            db->exec(QStringLiteral(
                         "INSERT INTO CFGWFKEYCOMMPARAM (ID, KEYID, HOSTNAME, KEYTYPEID, "
                         "SERIALPORTNAME, BAUDRATE, STOPBIT, DATABIT, CHECKBIT) "
                         "VALUES (1, 1, 'op-station-1', 2, 'COM5', 115200, 1, 8, 0)"),
                     &error),
        QStringLiteral("写入五防映射表、编码锁表与电脑钥匙参数表"));
}

void checkCodecFraming(test::Checks &checks) {
    checks.section(QStringLiteral("StandardWfCodec CRC-16 校验、粘包/半包拆帧与坏帧丢弃"));
    DeviceRequest req;
    req.sequence = 42;
    req.EQUIPID = 101;
    req.WFEQUIPSN = QStringLiteral("QF101");
    req.YXID = 1001;
    req.CTRLSIGNALID = 2001;
    req.OPERTYPE = kOperTypeClose;
    req.rehearsal = false;
    const QByteArray f1 = StandardWfCodec::encodeInterlockQuery(req);

    DeviceAnswer ans;
    ans.sequence = 42;
    ans.allowed = false;
    ans.code = 21;
    ans.text = QStringLiteral("测试禁止");
    const QByteArray f2 = StandardWfCodec::encodeInterlockReply(ans);

    // 破坏一字节构造坏 CRC 帧
    QByteArray badFrame = f1;
    badFrame[badFrame.size() - 3] = static_cast<char>(badFrame.at(badFrame.size() - 3) ^ 0xFF);

    QByteArray streamBytes;
    streamBytes.append(QByteArray::fromHex("001122"));  // 前导噪声
    streamBytes.append(badFrame);
    streamBytes.append(f1);
    streamBytes.append(f2);

    WfFrameStream parser;
    QList<WfRawFrame> collected;
    for (int i = 0; i < streamBytes.size(); ++i) {
        collected.append(parser.feed(streamBytes.mid(i, 1)));
    }
    checks.expect(parser.badCrcCount() >= 1 && collected.size() == 2,
                  QStringLiteral("逐字节半包+粘包+噪声+坏CRC 拆出恰好 2 帧有效报文"));
    DeviceRequest decReq;
    DeviceAnswer decAns;
    checks.expect(collected.size() == 2 &&
                      StandardWfCodec::decodeInterlockQuery(collected.at(0).payload, &decReq) &&
                      decReq.sequence == 42 && decReq.WFEQUIPSN == QStringLiteral("QF101") &&
                      StandardWfCodec::decodeInterlockReply(collected.at(1).payload, &decAns) &&
                      !decAns.allowed && decAns.code == 21 &&
                      decAns.text == QStringLiteral("测试禁止"),
                  QStringLiteral("解码后的请求与应答字段与编码完全一致"));
}

void checkStandardHostAndDualIpFailover(test::Checks &checks, const WfConfig &config) {
    checks.section(QStringLiteral("独立五防主机对位推送、解锁问询与 A/B 双网口自动切换"));
    MockStandardWfServer serverB;
    checks.expect(serverB.listen(), QStringLiteral("启动模拟标准五防主机（B 通道）"));

    // 找一个未监听的回环端口作为故障 A 通道。
    quint16 deadPort = 0;
    {
        QTcpServer probe;
        checks.expect(probe.listen(QHostAddress::LocalHost, 0), QStringLiteral("分配故障 A 端口"));
        deadPort = probe.serverPort();
        probe.close();
    }

    DeviceLink link;
    link.kind = DeviceLink::Kind::Network;
    link.addressA = QStringLiteral("127.0.0.1");
    link.port = deadPort;
    link.addressB = QStringLiteral("127.0.0.1");
    link.portB = serverB.port();
    front::ByteTransport *rawTransport = createDeviceTransport(link, nullptr);
    DualDeviceTransport *redundant = qobject_cast<DualDeviceTransport *>(rawTransport);
    checks.expect(redundant != nullptr, QStringLiteral("双 IP 配置自动构建 DualDeviceTransport"));
    if (redundant != nullptr) {
        redundant->setConnectTimeoutMs(300);
    }

    bool switchedToB = false;
    if (redundant != nullptr) {
        QObject::connect(redundant, &DualDeviceTransport::channelSwitched,
                         [&switchedToB](int ch) {
                             if (ch == 1) {
                                 switchedToB = true;
                             }
                         });
    }

    StandardWfDeviceDriver driver(rawTransport);
    driver.setHeartbeatIntervalMs(150);
    bool hbAcked = false;
    QObject::connect(&driver, &StandardWfDeviceDriver::heartbeatAcked,
                     [&hbAcked](quint32) { hbAcked = true; });

    driver.start();
    checks.expect(test::waitUntil([&driver]() { return driver.isConnected(); }, 3000) && switchedToB &&
                      (redundant == nullptr || redundant->activeChannel() == 1),
                  QStringLiteral("A 通道失败后自动切换至 B 通道并成功建链"));

    // 1. 全遥信对位推送与 COS 变位推送
    SimulatedStateView view;
    view.setDigital(1001, 1);
    view.setDigital(1002, 0);
    checks.expect(driver.sendAllDigitals(config, view), QStringLiteral("发送全遥信对位帧"));
    WfMappedDigital cos;
    cos.WFKEY = 1002;
    cos.SEQNUM = 2;
    cos.closed = true;
    cos.usable = true;
    checks.expect(driver.sendCosChange(cos), QStringLiteral("发送单点 COS 变位帧"));
    checks.expect(test::waitUntil(
                      [&serverB, &hbAcked]() {
                          return serverB.lastAllDigitals.size() == 2 &&
                                 serverB.receivedCos.size() == 1 && hbAcked;
                      },
                      3000),
                  QStringLiteral("五防主机收到全遥信对位（2 点）、COS 变位与心跳保活应答"));
    if (serverB.lastAllDigitals.size() == 2) {
        checks.expect(serverB.lastAllDigitals.at(0).WFKEY == 1001 &&
                          serverB.lastAllDigitals.at(0).closed &&
                          serverB.lastAllDigitals.at(1).WFKEY == 1002 &&
                          !serverB.lastAllDigitals.at(1).closed,
                      QStringLiteral("全遥信对位顺序（按 SEQNUM）与分合值准确"));
    }

    // 2. 经 DeviceChecker 发起解锁问询（101 允许、102 禁止带编码 21）
    DeviceChecker checker(&config, &driver);
    bool gotAllow = false;
    CheckResult resAllow;
    OperationRequest req101;
    req101.EQUIPID = 101;
    req101.CTRLSIGNALID = 2001;
    req101.OPERTYPE = kOperTypeClose;
    checker.check(req101, view, [&](const CheckResult &r) {
        resAllow = r;
        gotAllow = true;
    });
    checks.expect(test::waitUntil([&gotAllow]() { return gotAllow; }, 3000) && resAllow.allowed &&
                      resAllow.wfResult == WfResultPassed,
                  QStringLiteral("标准五防主机允许 101 合闸"));

    bool gotDeny = false;
    CheckResult resDeny;
    OperationRequest req102;
    req102.EQUIPID = 102;
    req102.CTRLSIGNALID = 2002;
    req102.OPERTYPE = kOperTypeOpen;
    checker.check(req102, view, [&](const CheckResult &r) {
        resDeny = r;
        gotDeny = true;
    });
    checks.expect(test::waitUntil([&gotDeny]() { return gotDeny; }, 3000) && !resDeny.allowed &&
                      resDeny.WARNINGCODE == 21 &&
                      resDeny.message == QStringLiteral("该设备已被五防闭锁"),
                  QStringLiteral("标准五防主机禁止 102 并映射 WARNINGCODE 21 提示：") +
                      resDeny.message);
    driver.stop();
}

void checkComputerKeyTransferAndReturn(test::Checks &checks, db::Database *db,
                                       const WfConfig &config) {
    checks.section(QStringLiteral("电脑钥匙传票（含编码锁/RFID）、清票与回传归档闭环"));
    QString error;

    // 验证 CFGWFKEYCOMMPARAM 链路解析
    const arp::CFGWFKEYCOMMPARAM *keyCfg = config.findKeyCommParam(QStringLiteral("op-station-1"));
    KeyLink keyLink;
    checks.expect(keyCfg != nullptr && keyLinkFromConfig(*keyCfg, &keyLink, &error) &&
                      keyLink.serialDevice == QStringLiteral("COM5") &&
                      keyLink.serial.PARAASYNBAUD == 115200,
                  QStringLiteral("CFGWFKEYCOMMPARAM 电脑钥匙串口参数解析正确"));

    // 创建一张含手动刀闸 106（配了编码锁 8801 + RFID）的操作票并开始执行
    TicketStore store(db);
    TicketBuilder builder(&config);
    Ticket ticket;
    ticket.head.TICKETTYPE = kTicketTypeOperation;
    ticket.head.NAME = QStringLiteral("电脑钥匙现场倒闸票");
    checks.expect(builder.appendOperation(106, kOperTypeClose, &ticket.items, &error) &&
                      store.create(&ticket, &error),
                  QStringLiteral("创建电脑钥匙操作票"));
    arp::WFEXECUTETICKET exec;
    exec.ID = ticket.head.ID;
    exec.WFEXECUTETICKETNAME = ticket.head.NAME;
    exec.OPERATOR = QStringLiteral("现场操作人甲");
    exec.SUPERVISOR = QStringLiteral("监护人乙");
    exec.STARTTIME = QDateTime::fromString(QStringLiteral("2026-11-29 14:00:00"),
                                           QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    exec.TICKETNO = 501;
    exec.CURRENTEXEITEMNO = 1;
    exec.EXECUTERESULT = kExecuteResultRunning;
    checks.expect(store.beginExecution(exec, &error), QStringLiteral("进入执行态写 WFEXECUTETICKET"));

    const KeyTicketPayload payload = buildKeyTicketPayload(ticket, exec, config);
    checks.expect(payload.steps.size() == 1 && payload.steps.first().lockCode == 8801 &&
                      payload.steps.first().lockTypeShort == QStringLiteral("JX") &&
                      payload.steps.first().rfidCode == QStringLiteral("RFID-QS106-CLOSE") &&
                      payload.steps.first().repeatControlTimes == 2,
                  QStringLiteral("电脑钥匙数据包正确附带 CFGWFEQUIPLOCK 锁号、RFID 与锁类型简称"));

    MockComputerKeyServer keyServer;
    checks.expect(keyServer.listen(), QStringLiteral("启动模拟电脑钥匙服务端"));
    front::TcpClientTransport keyTransport;
    keyTransport.setEndpoint(QStringLiteral("127.0.0.1"), keyServer.port());
    keyTransport.open();
    checks.expect(test::waitUntil([&keyTransport]() { return keyTransport.isOpen(); }, 3000),
                  QStringLiteral("连上模拟电脑钥匙通道"));

    KeyTransferClient client(&keyTransport);
    bool cleared = false;
    QObject::connect(&client, &KeyTransferClient::ticketsCleared,
                     [&cleared](bool ok, const QString &) { cleared = ok; });
    checks.expect(client.clearAllTickets(&error) &&
                      test::waitUntil([&cleared]() { return cleared; }, 3000) &&
                      keyServer.clearCalls == 1,
                  QStringLiteral("电脑钥匙清票成功"));

    bool sent = false;
    QObject::connect(&client, &KeyTransferClient::ticketSent,
                     [&sent](bool ok, const QString &) { sent = ok; });
    checks.expect(client.sendTicket(payload, &error) &&
                      test::waitUntil([&sent]() { return sent; }, 3000) &&
                      keyServer.lastTicket.ticketId == ticket.head.ID &&
                      keyServer.lastTicket.steps.size() == 1 &&
                      keyServer.lastTicket.steps.first().lockCode == 8801,
                  QStringLiteral("电脑钥匙传票成功并核对锁号 8801"));

    bool returned = false;
    KeyReturnReport rep;
    QObject::connect(&client, &KeyTransferClient::returnReceived,
                     [&returned, &rep](bool ok, const KeyReturnReport &r, const QString &) {
                         returned = ok;
                         rep = r;
                     });
    checks.expect(client.requestReturn(ticket.head.ID, &error) &&
                      test::waitUntil([&returned]() { return returned; }, 3000) && rep.completed &&
                      rep.steps.size() == 1 && rep.steps.first().succeeded,
                  QStringLiteral("电脑钥匙回传现场执行记录成功"));

    // 回填并归档到 WFHISTORYTICKET
    checks.expect(KeyTransferClient::reconcileReturn(&store, rep, &error),
                  QStringLiteral("回传记录写入操作票并事务归档成功"));
    Ticket after;
    arp::WFHISTORYTICKET history;
    bool foundHistory = false;
    arp::WFEXECUTETICKET staleExec;
    bool foundExec = true;
    checks.expect(store.load(ticket.head.ID, &after, &error) &&
                      after.state() == TicketState::Completed &&
                      after.items.first().OPERRESULT == kItemResultDone &&
                      store.loadHistory(ticket.head.ID, &history, &foundHistory, &error) &&
                      foundHistory && history.EXECUTERESULT == kExecuteResultCompleted &&
                      store.loadExecution(ticket.head.ID, &staleExec, &foundExec, &error) &&
                      !foundExec,
                  QStringLiteral("回传归档后：票项已完成、执行票已清、历史票已归档"));

    // P1-4 回归：校验回传票号匹配、部分步骤回传不可伪装为已完成、挂牌步骤回传自动落库
    SignStore signStore(db);
    arp::CFGSIGNMODEL keySignModel;
    keySignModel.SIGNID = 1;
    keySignModel.SIGNNAME = QStringLiteral("禁止合闸，有人工作！");
    keySignModel.BANTYPE = kSignBanClose;
    keySignModel.BANOBJECT = kSignBanObjectEquip;
    keySignModel.ORGSIZEX = 32;
    keySignModel.ORGSIZEY = 32;
    keySignModel.SHOWTYPE = 1;
    checks.expect(signStore.saveModel(keySignModel, &error),
                  QStringLiteral("补充电脑钥匙挂牌模板：") + error);
    WfTables reloadedTables;
    checks.expect(test::loadTables(db, &reloadedTables, &error),
                  QStringLiteral("重载含挂牌模板的配置：") + error);
    WfConfig fullConfig(reloadedTables);
    TicketBuilder fullBuilder(&fullConfig);

    // (a) 两步票只回传了第 1 步且谎报 completed=true -> 必须降级为 Aborted，且票号不符时直接拒绝
    Ticket partialTicket;
    partialTicket.head.TICKETTYPE = kTicketTypeOperation;
    partialTicket.head.NAME = QStringLiteral("电脑钥匙部分回传与票号校验票");
    checks.expect(fullBuilder.appendOperation(106, kOperTypeOpen, &partialTicket.items, &error) &&
                      fullBuilder.appendPlaceSign(106, 1, &partialTicket.items, &error) &&
                      store.create(&partialTicket, &error),
                  QStringLiteral("创建两步电脑钥匙票：") + error);
    arp::WFEXECUTETICKET partialExec = exec;
    partialExec.ID = partialTicket.head.ID;
    partialExec.WFEXECUTETICKETNAME = partialTicket.head.NAME;
    partialExec.TICKETNO = 502;
    checks.expect(store.beginExecution(partialExec, &error),
                  QStringLiteral("两步票进入执行态：") + error);

    KeyReturnReport wrongNoRep;
    wrongNoRep.ticketId = partialTicket.head.ID;
    wrongNoRep.ticketNo = 999;  // 与执行票 502 不一致
    wrongNoRep.completed = true;
    checks.expect(!KeyTransferClient::reconcileReturn(&store, wrongNoRep, &error, &signStore,
                                                      &fullConfig) &&
                      error.contains(QStringLiteral("票号")),
                  QStringLiteral("回传票号与执行票不一致时拒绝归档：") + error);

    KeyReturnReport partialRep;
    partialRep.ticketId = partialTicket.head.ID;
    partialRep.ticketNo = 502;
    partialRep.completed = true;  // 钥匙侧报完成，但只回了第 1 步，漏了第 2 步
    KeyReturnStep onlyStep1;
    onlyStep1.itemIndex = 1;
    onlyStep1.succeeded = true;
    onlyStep1.operTime = QDateTime::currentDateTime();
    partialRep.steps.append(onlyStep1);
    checks.expect(KeyTransferClient::reconcileReturn(&store, partialRep, &error, &signStore,
                                                     &fullConfig),
                  QStringLiteral("部分步骤回传按安全降级归档：") + error);
    Ticket partialAfter;
    arp::WFHISTORYTICKET partialHist;
    bool foundPartialHist = false;
    checks.expect(store.load(partialTicket.head.ID, &partialAfter, &error) &&
                      partialAfter.state() == TicketState::Aborted &&
                      store.loadHistory(partialTicket.head.ID, &partialHist, &foundPartialHist,
                                        &error) &&
                      foundPartialHist && partialHist.EXECUTERESULT == kExecuteResultAborted,
                  QStringLiteral("漏步回传不能归档为已完成，强制降级为已中止"));

    // (b) 含挂牌项的票完整回传成功 -> 自动写入 HISSIGNDATA 在线安全标示牌
    Ticket signKeyTicket;
    signKeyTicket.head.TICKETTYPE = kTicketTypeOperation;
    signKeyTicket.head.NAME = QStringLiteral("电脑钥匙含挂牌完整回传票");
    checks.expect(fullBuilder.appendPlaceSign(106, 1, &signKeyTicket.items, &error) &&
                      store.create(&signKeyTicket, &error),
                  QStringLiteral("创建含挂牌项的电脑钥匙票：") + error);
    arp::WFEXECUTETICKET signExec = exec;
    signExec.ID = signKeyTicket.head.ID;
    signExec.WFEXECUTETICKETNAME = signKeyTicket.head.NAME;
    signExec.TICKETNO = 503;
    checks.expect(store.beginExecution(signExec, &error),
                  QStringLiteral("含挂牌钥匙票进入执行态：") + error);
    KeyReturnReport signRep;
    signRep.ticketId = signKeyTicket.head.ID;
    signRep.ticketNo = 503;
    signRep.completed = true;
    KeyReturnStep signStep;
    signStep.itemIndex = 1;
    signStep.succeeded = true;
    signStep.operTime = QDateTime::currentDateTime();
    signRep.steps.append(signStep);
    checks.expect(KeyTransferClient::reconcileReturn(&store, signRep, &error, &signStore,
                                                     &fullConfig),
                  QStringLiteral("含挂牌钥匙票完整回传归档：") + error);
    QList<arp::HISSIGNDATA> keySigns;
    checks.expect(signStore.listActiveSignsForEquip(106, &keySigns, &error) &&
                      keySigns.size() == 1 && keySigns.first().MODELID == 1,
                  QStringLiteral("电脑钥匙回传挂牌步骤后自动落库在线安全标示牌"));
    signStore.removeSign(keySigns.first().ID, QStringLiteral("现场操作人甲"), nullptr, &error);

    keyTransport.close();
}

int run(const QStringList &args) {
    test::Checks checks(kProgram);
    QTemporaryDir dir;
    db::Database db;
    QString error;
    if (!test::openFixture(args, dir, &db, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    seedHardwareTables(checks, &db);
    WfTables tables;
    if (!test::loadTables(&db, &tables, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    WfConfig config(tables);
    checkCodecFraming(checks);
    checkStandardHostAndDualIpFailover(checks, config);
    checkComputerKeyTransferAndReturn(checks, &db, config);
    return checks.finish();
}

}  // namespace
}  // namespace wf
}  // namespace arp

int main(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    const int early = arp::wf::test::standardOptions(args, arp::wf::kProgram, arp::wf::kSummary);
    if (early >= 0) {
        return early;
    }
    return arp::wf::run(args);
}
