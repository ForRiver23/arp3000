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
    void dropClient() {
        if (m_socket != nullptr) {
            m_socket->abort();
        }
    }

    QList<WfMappedDigital> lastAllDigitals;
    QList<WfMappedDigital> accumulatedDigitals;
    int allDigitalFrameCount = 0;
    QList<WfMappedDigital> receivedCos;
    int heartbeatCount = 0;
    bool denyEquip102 = true;
    bool suppressHeartbeatAck = false;
    bool suppressInterlockReply = false;

private:
    void onReadyRead() {
        if (m_socket == nullptr) {
            return;
        }
        const QList<WfRawFrame> frames = m_stream.feed(m_socket->readAll());
        for (int i = 0; i < frames.size(); ++i) {
            const WfRawFrame &f = frames.at(i);
            if (f.type == WfFrameType::AllDigitalSync) {
                if (StandardWfCodec::decodeAllDigitalSync(f.payload, &lastAllDigitals)) {
                    ++allDigitalFrameCount;
                    accumulatedDigitals.append(lastAllDigitals);
                }
            } else if (f.type == WfFrameType::CosSync) {
                WfMappedDigital pt;
                if (StandardWfCodec::decodeCosSync(f.payload, &pt)) {
                    receivedCos.append(pt);
                }
            } else if (f.type == WfFrameType::Heartbeat) {
                quint32 seq = 0;
                if (StandardWfCodec::decodeHeartbeat(f.payload, &seq)) {
                    ++heartbeatCount;
                    if (!suppressHeartbeatAck) {
                        QByteArray ackPayload;
                        QDataStream out(&ackPayload, QIODevice::WriteOnly);
                        out.setVersion(QDataStream::Qt_5_6);
                        out << seq;
                        m_socket->write(
                            StandardWfCodec::wrapFrame(WfFrameType::HeartbeatAck, ackPayload));
                    }
                }
            } else if (f.type == WfFrameType::InterlockQuery) {
                DeviceRequest req;
                if (StandardWfCodec::decodeInterlockQuery(f.payload, &req)) {
                    if (suppressInterlockReply) {
                        continue;
                    }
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

void checkWf06AndWf07Regressions(test::Checks &checks, db::Database *db, const WfConfig &baseConfig) {
    checks.section(QStringLiteral("WF-06 双网断链补发/心跳超时切网/全遥信分片/WFSIGMAP精确匹配 与 WF-07 钥匙回传原子对账"));

    // 1. WF-06：wrapFrame 超长拒收 + >3854 点 AllDigitalSync 安全分片（防 60KB 拒收与 16 位回绕）
    {
        const QByteArray overPayload(StandardWfCodec::kMaxPayloadBytes + 1, 'X');
        checks.expect(StandardWfCodec::wrapFrame(WfFrameType::AllDigitalSync, overPayload).isEmpty(),
                      QStringLiteral("WF-06: wrapFrame 超过 60000 字节拒绝打包防止 16 位长度回绕"));

        QList<WfMappedDigital> largePoints;
        largePoints.reserve(4100);
        for (int i = 0; i < 4100; ++i) {
            WfMappedDigital pt;
            pt.WFKEY = 10000 + i;
            pt.SEQNUM = i + 1;
            pt.closed = (i % 2) == 0;
            pt.usable = true;
            largePoints.append(pt);
        }
        const QList<QByteArray> chunks = StandardWfCodec::encodeAllDigitalSyncFrames(largePoints);
        checks.expect(chunks.size() == 2 && !chunks.at(0).isEmpty() && !chunks.at(1).isEmpty(),
                      QStringLiteral("WF-06: 4100 点全遥信自动安全拆分为 2 帧标准报文"));

        WfFrameStream rxStream;
        const QList<WfRawFrame> decodedFrames =
            rxStream.feed(StandardWfCodec::encodeAllDigitalSync(largePoints));
        QList<WfMappedDigital> restored;
        for (int i = 0; i < decodedFrames.size(); ++i) {
            QList<WfMappedDigital> part;
            if (StandardWfCodec::decodeAllDigitalSync(decodedFrames.at(i).payload, &part)) {
                restored.append(part);
            }
        }
        checks.expect(decodedFrames.size() == 2 && restored.size() == 4100 &&
                          restored.last().WFKEY == 14099 && !restored.last().closed,
                      QStringLiteral("WF-06: 分片全遥信流式拆帧完整还原 4100 点无截断无回绕"));
    }

    // 2. WF-06：已连上 A 网后 A 网异常断开（补发 disconnected 立即释放挂起问询，且不双发 errorOccurred）
    //    + 心跳接收静默超时自动切网 + WFSIGMAP 优先 (UNITID, CHANNELID) 匹配
    {
        MockStandardWfServer serverA;
        MockStandardWfServer serverB;
        checks.expect(serverA.listen() && serverB.listen(),
                      QStringLiteral("WF-06: 启动 A/B 双五防模拟主机"));
        serverA.suppressInterlockReply = true;

        DualDeviceTransport *dual = new DualDeviceTransport(
            QStringLiteral("127.0.0.1"), serverA.port(),
            QStringLiteral("127.0.0.1"), serverB.port());
        dual->setConnectTimeoutMs(300);

        int transportErrorSignals = 0;
        int driverDisconnectedSignals = 0;
        QObject::connect(dual, &front::ByteTransport::errorOccurred,
                         [&transportErrorSignals](const QString &) { ++transportErrorSignals; });

        StandardWfDeviceDriver driver(dual);
        driver.setHeartbeatIntervalMs(60);
        driver.setHeartbeatTimeoutMs(180);
        QObject::connect(&driver, &DeviceDriver::disconnected,
                         [&driverDisconnectedSignals]() { ++driverDisconnectedSignals; });

        driver.start();
        checks.expect(test::waitUntil([&driver, dual]() {
                          return driver.isConnected() && dual->activeChannel() == 0;
                      }, 2000),
                      QStringLiteral("WF-06: 初始成功连上主通道 A"));

        // 发起一条问询（serverA 不回），随后主动踢断 A 网客户端连接：
        // DeviceChecker 必须立即因 disconnected 回调 Disconnected（不等 5 秒问询超时），且 errorOccurred 不双发！
        DeviceChecker checker(&baseConfig, &driver);
        checker.setAnswerTimeoutMs(5000);
        SimulatedStateView view;
        view.setDigital(1001, 0);
        view.setDigital(1003, 1);  // (UNITID=1, POINTID=3) 为合位，1001 为分位

        bool queryDone = false;
        CheckResult dropRes;
        OperationRequest req101;
        req101.EQUIPID = 101;
        req101.CTRLSIGNALID = 2001;
        req101.OPERTYPE = kOperTypeClose;
        checker.check(req101, view, [&](const CheckResult &r) {
            dropRes = r;
            queryDone = true;
        });
        test::waitUntil([]() { return false; }, 30);
        serverA.dropClient();

        checks.expect(test::waitUntil([&queryDone]() { return queryDone; }, 1000) &&
                          !dropRes.allowed && dropRes.source == CheckSource::Disconnected &&
                          driverDisconnectedSignals >= 1 && transportErrorSignals <= 1,
                      QStringLiteral("WF-06: A 网断开立即补发 disconnected 释放挂起问询且不双发 errorOccurred"));

        checks.expect(test::waitUntil([&driver, dual]() {
                          return driver.isConnected() && dual->activeChannel() == 1;
                      }, 2000),
                      QStringLiteral("WF-06: A 网断开后自动故障切换至 B 网建链"));

        // 验证 WFSIGMAP 优先 (UNITID, CHANNELID) 匹配：构造 WFKEY=1001（撞号 YX 1001=0）但 (UNITID=1, CHANNELID=3) 指向 YX 1003=1
        WfTables mapTables = baseConfig.tables();
        mapTables.sigMaps.clear();
        arp::WFSIGMAP collideMap;
        collideMap.WFKEY = 1001;
        collideMap.SEQNUM = 1;
        collideMap.UNITID = 1;
        collideMap.CHANNELID = 3;  // RTDIGITAL 中 (UNITID=1, POINTID=3) 是 YXSIGNALID=1003 (值=1)
        mapTables.sigMaps.append(collideMap);
        WfConfig mapCfg(mapTables);
        serverB.lastAllDigitals.clear();
        checks.expect(driver.sendAllDigitals(mapCfg, view) &&
                          test::waitUntil([&serverB]() { return serverB.lastAllDigitals.size() == 1; },
                                          1500) &&
                          serverB.lastAllDigitals.first().WFKEY == 1001 &&
                          serverB.lastAllDigitals.first().closed,
                      QStringLiteral("WF-06: WFSIGMAP 优先按 (UNITID, CHANNELID) 精确匹配 YX 1003 而非误取撞号 WFKEY=1001"));

        // 验证心跳静默超时自动切网：令 B 网停止应答心跳（TCP 保持半开不断），恢复 A 网正常应答 -> 必须在 ~200ms 自动切回 A 网！
        serverA.suppressInterlockReply = false;
        serverB.suppressHeartbeatAck = true;
        const int discBeforeHbTimeout = driverDisconnectedSignals;
        checks.expect(test::waitUntil([&driver, dual, discBeforeHbTimeout, &driverDisconnectedSignals]() {
                          return driverDisconnectedSignals > discBeforeHbTimeout &&
                                 driver.isConnected() && dual->activeChannel() == 0;
                      }, 2500),
                      QStringLiteral("WF-06: B 网心跳接收超时后自动断链并切回健康 A 网"));
        driver.stop();
    }

    // 3. WF-07：KeyTransferClient 核对 m_expectedTicketId 过滤旧票迟到回传帧 + reconcileReturn 原子回滚/去重/跳过已完成项
    {
        QTcpServer mockKeySrv;
        checks.expect(mockKeySrv.listen(QHostAddress::LocalHost, 0),
                      QStringLiteral("WF-07: 启动自定义回传顺序钥匙桩"));
        QTcpSocket *srvSide = nullptr;
        QObject::connect(&mockKeySrv, &QTcpServer::newConnection, [&]() {
            srvSide = mockKeySrv.nextPendingConnection();
        });

        front::TcpClientTransport cliTrans;
        cliTrans.setEndpoint(QStringLiteral("127.0.0.1"), mockKeySrv.serverPort());
        cliTrans.open();
        checks.expect(test::waitUntil([&]() { return cliTrans.isOpen() && srvSide != nullptr; }, 2000),
                      QStringLiteral("WF-07: 电脑钥匙客户端建链"));

        KeyTransferClient keyCli(&cliTrans);
        QString error;
        bool gotReturn = false;
        KeyReturnReport gotRep;
        QObject::connect(&keyCli, &KeyTransferClient::returnReceived,
                         [&](bool ok, const KeyReturnReport &r, const QString &) {
                             gotReturn = ok;
                             gotRep = r;
                         });
        checks.expect(keyCli.requestReturn(777, &error),
                      QStringLiteral("WF-07: 请求回传 ticketId=777"));

        // 先注入一张迟到的旧票 ticketId=666 回传帧，再发真实 ticketId=777 回传帧
        KeyReturnReport staleRep;
        staleRep.ticketId = 666;
        staleRep.ticketNo = 66;
        staleRep.completed = true;
        KeyReturnReport expectedRep;
        expectedRep.ticketId = 777;
        expectedRep.ticketNo = 77;
        expectedRep.completed = true;
        srvSide->write(KeyTransferCodec::encodeReturnReport(staleRep));
        srvSide->write(KeyTransferCodec::encodeReturnReport(expectedRep));

        checks.expect(test::waitUntil([&gotReturn]() { return gotReturn; }, 2000) &&
                          gotRep.ticketId == 777 && gotRep.ticketNo == 77,
                      QStringLiteral("WF-07: 客户端自动忽略不匹配的旧票回传帧(666)并接收匹配帧(777)"));
        cliTrans.close();

        // 验证 reconcileReturn 预检/原子落库：第 1 步挂牌有效、第 2 步含非法项号 999 -> 绝不能提前把第 1 步牌写进 HISSIGNDATA！
        SignStore signStore(db);
        WfTables freshTables;
        checks.expect(test::loadTables(db, &freshTables, &error), QStringLiteral("重载配置"));
        WfConfig fullCfg(freshTables);
        TicketStore ticketStore(db);
        TicketBuilder builder(&fullCfg);

        Ticket atomicTicket;
        atomicTicket.head.TICKETTYPE = kTicketTypeOperation;
        atomicTicket.head.NAME = QStringLiteral("WF07原子对账与去重测试票");
        checks.expect(builder.appendPlaceSign(106, 1, &atomicTicket.items, &error) &&
                          builder.appendPlaceSign(102, 1, &atomicTicket.items, &error) &&
                          ticketStore.create(&atomicTicket, &error),
                      QStringLiteral("WF-07: 创建双挂牌项操作票：") + error);
        // 模拟第 1 项此前已在系统内执行完成（OPERRESULT=Done 且已挂 1 块牌）
        PlaceSignRequest preSign;
        preSign.MODELID = 1;
        preSign.EQUIPID = 106;
        preSign.CREATEPERSON = QStringLiteral("现场操作人甲");
        PlaceSignResult prePlaced;
        checks.expect(signStore.placeSign(preSign, &prePlaced, &error),
                      QStringLiteral("WF-07: 预置第 1 项已完成挂牌"));

        arp::WFEXECUTETICKET execRow;
        execRow.ID = atomicTicket.head.ID;
        execRow.WFEXECUTETICKETNAME = atomicTicket.head.NAME;
        execRow.OPERATOR = QStringLiteral("现场操作人甲");
        execRow.SUPERVISOR = QStringLiteral("监护人乙");
        execRow.STARTTIME = QDateTime::currentDateTime();
        execRow.TICKETNO = 508;
        execRow.CURRENTEXEITEMNO = 2;
        execRow.EXECUTERESULT = kExecuteResultRunning;
        checks.expect(ticketStore.beginExecution(execRow, &error),
                      QStringLiteral("WF-07: 进入执行态"));
        arp::WFTICKETITEM doneStep1 = atomicTicket.items.at(0);
        doneStep1.OPERRESULT = kItemResultDone;
        doneStep1.OPERTIME = QDateTime::currentDateTime();
        checks.expect(ticketStore.recordItem(atomicTicket.head.ID, doneStep1, 2, &error),
                      QStringLiteral("WF-07: 标记第 1 项为已完成"));

        // 构造末尾带非法项号 999 的坏回传包：第 2 项（设备 102 挂牌）绝不能提前落库污染 HISSIGNDATA！
        KeyReturnReport badRep;
        badRep.ticketId = atomicTicket.head.ID;
        badRep.ticketNo = 508;
        badRep.completed = true;
        KeyReturnStep s2;
        s2.itemIndex = 2;
        s2.succeeded = true;
        s2.operTime = QDateTime::currentDateTime();
        KeyReturnStep sBad;
        sBad.itemIndex = 999;
        sBad.succeeded = true;
        badRep.steps << s2 << sBad;
        checks.expect(!KeyTransferClient::reconcileReturn(&ticketStore, badRep, &error, &signStore,
                                                          &fullCfg),
                      QStringLiteral("WF-07: 含非法项号 999 的回传被预检拦截：") + error);
        QList<arp::HISSIGNDATA> signs102;
        checks.expect(signStore.listActiveSignsForEquip(102, &signs102, &error) && signs102.isEmpty(),
                      QStringLiteral("WF-07: 对账失败时前序挂牌步骤零落库污染"));

        // 构造含已完成第 1 项 + 重复两条第 2 项的合法回传包：第 1 项跳过不重挂（保持 1 块），第 2 项去重只挂 1 块！
        KeyReturnReport goodRep;
        goodRep.ticketId = atomicTicket.head.ID;
        goodRep.ticketNo = 508;
        goodRep.completed = true;
        KeyReturnStep s1Done;
        s1Done.itemIndex = 1;
        s1Done.succeeded = true;
        s1Done.operTime = QDateTime::currentDateTime();
        goodRep.steps << s1Done << s2 << s2;  // 重复第 2 项
        checks.expect(KeyTransferClient::reconcileReturn(&ticketStore, goodRep, &error, &signStore,
                                                         &fullCfg),
                      QStringLiteral("WF-07: 去重+跳过已完成项后原子对账归档成功：") + error);
        QList<arp::HISSIGNDATA> signs106;
        checks.expect(signStore.listActiveSignsForEquip(106, &signs106, &error) &&
                          signs106.size() == 1 &&
                          signStore.listActiveSignsForEquip(102, &signs102, &error) &&
                          signs102.size() == 1,
                      QStringLiteral("WF-07: 已完成项不重复挂牌(1块)，重复回传项去重仅挂1块"));
        int rem = 0;
        signStore.removeSignsForEquip(106, 0, QStringLiteral("现场操作人甲"), QString(), &rem,
                                      nullptr, &error);
        signStore.removeSignsForEquip(102, 0, QStringLiteral("现场操作人甲"), QString(), &rem,
                                      nullptr, &error);
    }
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
    checkWf06AndWf07Regressions(checks, &db, config);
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
