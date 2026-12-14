// arp_fep_bridge_check：分离前置全链路端到端自检（双网 A/B + 采集上送 + 遥控/自动遥调下行 +
// 调度转发溯源 + 显式人工热下发/一键回滚 + 改库绝不自动推送 + 单网故障无缝切换）。
// 用法：arp_fep_bridge_check <arp_db_sqlite> <01_schema.sql> <arp_mod_rtdbmng> <arp_mod_front>
//                            <arp_mod_fep_hub> <arp_mod_fep_link>

#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/fep/hub_control.h"
#include "arp/fep/link_status.h"
#include "arp/front/control_audit_log.h"
#include "arp/front/fep_bundle.h"
#include "arp/proto_debug/monitor_types.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTextStream>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {

const char kProgramName[] = "arp_fep_bridge_check";

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char* name)
{
    ++g_checks;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        ++g_failed;
    }
}

void expectEq(long long actual, long long expected, const char* name)
{
    ++g_checks;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        ++g_failed;
    }
}

template <typename Pred>
bool pumpUntil(Pred pred, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (true) {
        if (pred()) {
            return true;
        }
        if (timer.elapsed() >= timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 15);
    }
}

quint16 allocateFreePort()
{
    QTcpServer srv;
    srv.setProxy(QNetworkProxy::NoProxy);
    if (!srv.listen(QHostAddress::LocalHost, 0)) {
        return 0;
    }
    const quint16 p = srv.serverPort();
    srv.close();
    return p;
}

bool writeDbIni(const QString& path, const QString& driverPath, const QString& dbFile)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QString text =
        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
            .arg(driverPath, dbFile);
    return f.write(text.toUtf8()) > 0;
}

bool execSql(arp::db::Database& db, const QString& sql)
{
    QString err;
    if (!db.exec(sql, &err)) {
        std::fprintf(stderr, "%s: SQL FAIL: %s -> %s\n", kProgramName, sql.toUtf8().constData(),
                     err.toUtf8().constData());
        return false;
    }
    return true;
}

// 简单本地 TCP 透明中继：用于模拟 A 网物理断链（切断 A 网后验证 B 网无损继续承载）。
class CuttableTcpProxy : public QObject {
public:
    CuttableTcpProxy(quint16 targetPort, QObject* parent = nullptr)
        : QObject(parent)
        , m_server(this)
        , m_targetPort(targetPort)
        , m_cut(false)
        , m_clients()
        , m_upstreams()
    {
        m_server.setProxy(QNetworkProxy::NoProxy);
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (m_server.hasPendingConnections()) {
                QTcpSocket* client = m_server.nextPendingConnection();
                if (m_cut) {
                    client->abort();
                    client->deleteLater();
                    continue;
                }
                QTcpSocket* upstream = new QTcpSocket(this);
                upstream->setProxy(QNetworkProxy::NoProxy);
                m_clients.append(client);
                m_upstreams.append(upstream);
                connect(client, &QTcpSocket::readyRead, this, [this, client, upstream]() {
                    if (!m_cut && upstream->state() == QAbstractSocket::ConnectedState) {
                        upstream->write(client->readAll());
                    }
                });
                connect(upstream, &QTcpSocket::readyRead, this, [this, client, upstream]() {
                    if (!m_cut && client->state() == QAbstractSocket::ConnectedState) {
                        client->write(upstream->readAll());
                    }
                });
                connect(upstream, &QTcpSocket::connected, this, [this, client, upstream]() {
                    if (!m_cut && client->bytesAvailable() > 0) {
                        upstream->write(client->readAll());
                    }
                });
                connect(client, &QTcpSocket::disconnected, this, [this, client, upstream]() {
                    m_clients.removeAll(client);
                    m_upstreams.removeAll(upstream);
                    upstream->disconnectFromHost();
                    upstream->deleteLater();
                    client->deleteLater();
                });
                connect(upstream, &QTcpSocket::disconnected, this, [this, client, upstream]() {
                    m_clients.removeAll(client);
                    m_upstreams.removeAll(upstream);
                    client->disconnectFromHost();
                    client->deleteLater();
                    upstream->deleteLater();
                });
                upstream->connectToHost(QHostAddress::LocalHost, m_targetPort);
            }
        });
    }

    bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 listenPort() const { return m_server.serverPort(); }

    void cutPlane()
    {
        m_cut = true;
        m_server.close();
        const QList<QTcpSocket*> cs = m_clients;
        const QList<QTcpSocket*> us = m_upstreams;
        m_clients.clear();
        m_upstreams.clear();
        for (int i = 0; i < cs.size(); ++i) {
            cs.at(i)->abort();
            cs.at(i)->deleteLater();
        }
        for (int i = 0; i < us.size(); ++i) {
            us.at(i)->abort();
            us.at(i)->deleteLater();
        }
    }

private:
    QTcpServer m_server;
    quint16 m_targetPort;
    bool m_cut;
    QList<QTcpSocket*> m_clients;
    QList<QTcpSocket*> m_upstreams;
};

// 最小 Modbus TCP 仿真装置：支持 FC03 读保持寄存器（地址 0 为有功 YC*10，地址 10 为遥信 YX）
// 以及 FC06 写单寄存器（记录最近写入的地址和数值并原样回显）。
class SimModbusSlave : public QObject {
public:
    explicit SimModbusSlave(QObject* parent = nullptr)
        : QObject(parent)
        , m_server(this)
        , m_ycReg(425)  // 42.5 MW（scale=0.1）
        , m_yxReg(1)
        , m_lastWriteAddr(-1)
        , m_lastWriteVal(-1)
        , m_writeCount(0)
    {
        m_server.setProxy(QNetworkProxy::NoProxy);
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (m_server.hasPendingConnections()) {
                QTcpSocket* sock = m_server.nextPendingConnection();
                connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
                    const QByteArray rx = sock->readAll();
                    int pos = 0;
                    while (pos + 6 <= rx.size()) {
                        const int mbapLen =
                            (static_cast<unsigned char>(rx.at(pos + 4)) << 8) |
                            static_cast<unsigned char>(rx.at(pos + 5));
                        const int total = 6 + mbapLen;
                        if (pos + total > rx.size()) {
                            break;
                        }
                        const QByteArray req = rx.mid(pos, total);
                        pos += total;
                        handlePdu(sock, req);
                    }
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QTcpSocket::deleteLater);
            }
        });
    }

    bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }
    void setYcReg(quint16 v) { m_ycReg = v; }
    int lastWriteAddr() const { return m_lastWriteAddr; }
    int lastWriteVal() const { return m_lastWriteVal; }
    int writeCount() const { return m_writeCount; }

private:
    void handlePdu(QTcpSocket* sock, const QByteArray& req)
    {
        if (req.size() < 12) {
            return;
        }
        const unsigned char fc = static_cast<unsigned char>(req.at(7));
        const quint16 addr = static_cast<quint16>(
            (static_cast<unsigned char>(req.at(8)) << 8) |
            static_cast<unsigned char>(req.at(9)));
        const quint16 valOrCnt = static_cast<quint16>(
            (static_cast<unsigned char>(req.at(10)) << 8) |
            static_cast<unsigned char>(req.at(11)));

        if (fc == 0x03) {
            const int byteCount = static_cast<int>(valOrCnt) * 2;
            QByteArray resp;
            resp.append(req.mid(0, 4));
            const int len = 3 + byteCount;
            resp.append(static_cast<char>((len >> 8) & 0xFF));
            resp.append(static_cast<char>(len & 0xFF));
            resp.append(req.at(6));  // unit id
            resp.append(static_cast<char>(0x03));
            resp.append(static_cast<char>(byteCount));
            for (int i = 0; i < static_cast<int>(valOrCnt); ++i) {
                const quint16 r = static_cast<quint16>(addr + i);
                quint16 rv = 0;
                if (r == 0x0000) {
                    rv = m_ycReg;
                } else if (r == 0x0010) {
                    rv = m_yxReg;
                }
                resp.append(static_cast<char>((rv >> 8) & 0xFF));
                resp.append(static_cast<char>(rv & 0xFF));
            }
            sock->write(resp);
            sock->flush();
        } else if (fc == 0x06) {
            m_lastWriteAddr = static_cast<int>(addr);
            m_lastWriteVal = static_cast<int>(valOrCnt);
            ++m_writeCount;
            sock->write(req);
            sock->flush();
        }
    }

    QTcpServer m_server;
    quint16 m_ycReg;
    quint16 m_yxReg;
    int m_lastWriteAddr;
    int m_lastWriteVal;
    int m_writeCount;
};

struct ManagedService {
    QProcess proc;
    QString name;

    bool start(const QString& modulePath, const QStringList& args, const QString& label)
    {
        name = label;
        QString program;
        QStringList launchArgs;
        arp::core::resolveServiceLaunch(modulePath, args, &program, &launchArgs);
        proc.start(program, launchArgs);
        if (!proc.waitForStarted(5000)) {
            std::fprintf(stderr, "%s: failed to start %s\n", kProgramName,
                         label.toUtf8().constData());
            return false;
        }
        QByteArray outBuf;
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 10000 && proc.state() == QProcess::Running) {
            if (proc.waitForReadyRead(100)) {
                outBuf.append(proc.readAllStandardOutput());
                if (outBuf.contains("ARP_READY")) {
                    return true;
                }
            }
        }
        const QByteArray errOut = proc.readAllStandardError();
        std::fprintf(stderr, "%s: %s did not print ARP_READY (stderr=%s)\n", kProgramName,
                     label.toUtf8().constData(), errOut.constData());
        return false;
    }

    void stop()
    {
        if (proc.state() == QProcess::NotRunning) {
            return;
        }
        proc.terminate();
        if (!proc.waitForFinished(3000)) {
            proc.kill();
            proc.waitForFinished(2000);
        }
    }

    ~ManagedService() { stop(); }
};

QByteArray buildStartDtAct()
{
    const unsigned char raw[6] = {0x68, 0x04, 0x07, 0x00, 0x00, 0x00};
    return QByteArray(reinterpret_cast<const char*>(raw), 6);
}

QByteArray buildIFrame(quint16 sendSeq, quint16 recvSeq, const QByteArray& asdu)
{
    QByteArray frame;
    frame.append(static_cast<char>(0x68));
    frame.append(static_cast<char>(4 + asdu.size()));
    const quint16 ns = static_cast<quint16>(sendSeq << 1);
    const quint16 nr = static_cast<quint16>(recvSeq << 1);
    frame.append(static_cast<char>(ns & 0xFF));
    frame.append(static_cast<char>((ns >> 8) & 0xFF));
    frame.append(static_cast<char>(nr & 0xFF));
    frame.append(static_cast<char>((nr >> 8) & 0xFF));
    frame.append(asdu);
    return frame;
}

QByteArray buildShortFloatSetpointAsdu(quint8 oa, quint16 ca, quint32 ioa, float value)
{
    QByteArray asdu;
    asdu.append(static_cast<char>(50));  // C_SE_NC_1
    asdu.append(static_cast<char>(1));   // VSQ
    asdu.append(static_cast<char>(6));   // COT=ACT
    asdu.append(static_cast<char>(oa));
    asdu.append(static_cast<char>(ca & 0xFF));
    asdu.append(static_cast<char>((ca >> 8) & 0xFF));
    asdu.append(static_cast<char>(ioa & 0xFF));
    asdu.append(static_cast<char>((ioa >> 8) & 0xFF));
    asdu.append(static_cast<char>((ioa >> 16) & 0xFF));
    char fb[4];
    std::memcpy(fb, &value, 4);
    asdu.append(fb, 4);
    asdu.append(static_cast<char>(0x00));
    return asdu;
}

bool seedBridgeDatabase(arp::db::Database& db, quint16 modbusPort, quint16 dispatchPort)
{
    const qint64 modbusProto = arp::proto_debug::kProtocolIdModbusTcp;
    const qint64 iec104Proto = arp::proto_debug::kProtocolIdIec104;
    const QStringList stmts =
        QStringList()
        << QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (1, '桥接测试站', 1)")
        << QStringLiteral("INSERT INTO CFGBAY (BAYID, BAYNAME, SITEID, ABNORMALFLASHFLAG) VALUES (1, '1号间隔', 1, 0)")
        << QStringLiteral("INSERT INTO CFGEQUIP (EQUIPID, EQUIPNAME, BAYID, EQUIPTYPE) VALUES (1, '1号逆变器设备', 1, 1)")
        << QStringLiteral("INSERT INTO PROTOCOLS (ID, PROTOCOLID, PROTOCOLNAME) VALUES (1, %1, 'Modbus TCP')")
               .arg(modbusProto)
        << QStringLiteral("INSERT INTO PROTOCOLS (ID, PROTOCOLID, PROTOCOLNAME) VALUES (2, %1, 'IEC 104')")
               .arg(iec104Proto)
        << QStringLiteral(
               "INSERT INTO RTNODEINFO (NODEID, NODEALIAID, NODENAME, NODEALIANAME, SITEID, "
               "NODETYPE, HOSTSLAVEPROP, NODEIP1, NODEIP2, BDOUBLENET, ABFLAG) VALUES "
               "(1, 1, 'srv-main', '中心主机', 1, 1, 1, '127.0.0.1', '127.0.0.1', 1, 0)")
        << QStringLiteral(
               "INSERT INTO RTNODEINFO (NODEID, NODEALIAID, NODENAME, NODEALIANAME, SITEID, "
               "NODETYPE, HOSTSLAVEPROP, NODEIP1, NODEIP2, BDOUBLENET, ABFLAG) VALUES "
               "(2, 101, 'fep-101', '前置机101', 1, 2, 0, '127.0.0.1', '127.0.0.1', 1, 0)")
        << QStringLiteral("INSERT INTO CFGSECTION (SECTID, SECTNAME, NODEALIAID, SEQINNODE, SECTTYPE) "
                          "VALUES (11, '前置网口板', 101, 0, 0)")
        // 采集口：Modbus TCP -> SimModbusSlave
        << QStringLiteral(
               "INSERT INTO CFGCOMMPORT (PORTID, PORTNAME, SITEID, NODEALIAID, SECTID, PORTINSECTID, "
               "PORTLOGICID, PORTTYPE, PORTUSAGE, PORTPROTOCOLID, IFOPENED, POLLINGINTV, "
               "PARANETADDR, PARANETPORT, RESINFO) VALUES (1011, 'FEP-MODBUS', 1, 101, 11, 1, 1011, "
               "6, 1, %1, 1, 40, '127.0.0.1', %2, 'CSPERIOD=0;FRAMEINTV=1')")
               .arg(modbusProto)
               .arg(modbusPort)
        // 调度转发口：IEC 104 被控站 -> 监听 dispatchPort（PORTUSAGE=0 监控口）
        << QStringLiteral(
               "INSERT INTO CFGCOMMPORT (PORTID, PORTNAME, SITEID, NODEALIAID, SECTID, PORTINSECTID, "
               "PORTLOGICID, PORTTYPE, PORTUSAGE, PORTPROTOCOLID, IFOPENED, PARANETADDR, PARANETPORT) "
               "VALUES (1012, 'FEP-DISPATCH-104', 1, 101, 11, 2, 1012, 6, 0, %1, 1, '127.0.0.1', %2)")
               .arg(iec104Proto)
               .arg(dispatchPort)
        << QStringLiteral(
               "INSERT INTO CFGHOST (ID, SITEID, NODEALIAID, SECTID, HOSTNO, ISUSED, PROTOCOLID, "
               "MASTERSTATIONID, SLAVESTATIONID, DDNO, MASTERPORTINSECTID, HOSTPORTDESCRIPTION) "
               "VALUES (51, 1, 101, 11, 1, 1, %1, 1, 1, 1, 2, '省调主站')")
               .arg(iec104Proto)
        << QStringLiteral(
               "INSERT INTO RTUNITINFO (UNITID, UNITNAME, SITEID, BAYID, UNITMODELID, UNITOPERPROP, "
               "RETURNTYPE, NODEALIAID, SECTID, MAINPORTINSECTID, PORTLOGICID, COMMADDR, POWERON, "
               "IPA, PORTA, RESINFO) VALUES (1010, '1号逆变器', 1, 1, 1, 1, 0, 101, 11, 1, 1011, 1, "
               "1, '127.0.0.1', %1, "
               "'YC=03,0000,1,1,0,0,0,0;YX=03,0010,1,1,4,0,0;YT=06,0020,1,1,0,0;YT=06,0021,1,2,0,0')")
               .arg(modbusPort)
        << QStringLiteral(
               "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, SIGNALGRADE, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, SEQINNODE, ALARMAVAILBLE, ALARMTOP, "
               "ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, "
               "ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, "
               "LINKYSID, SCALE, SCOPE, YCMAXVALUE) VALUES "
               "(10101, '1号有功功率', 1, 1, 0, 0, 0, 101, 1010, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
               "0, 0, 0, 0.1, 0, 0, 0, 0, 0, 10104, 10105, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, PROPERTY, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, SEQINNODE, ALARMFLAGOPEN, "
               "ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF) VALUES "
               "(10102, '1号并网状态', 1, 1, 1, 0, 0, 101, 1010, 1, 0, 1, 1, 0, 0, 0, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
               "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
               "CONTROLTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, NEEDCHECKSTATE, "
               "NEEDWFCHECK, YKALLOWSTOP) VALUES "
               "(10104, '1号人工设点', 1, 1, 1, 101, 1010, 1, 1, 0, 0, 6, 0, 1, 0, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO ARPSET (YSSIGNALID, YSSIGNALNAME, SITEID, BAYID, EQUIPID, CHANNELTYPE, "
               "NODEALIAID, UNITLOGICID, UNITID, UNITMODELID, CPUADR, SEQINNODE, POINTID, "
               "NEEDCHECKVALUE) VALUES (10105, '1号自动设点', 1, 1, 1, 0, 101, 1010, 1010, 1, "
               "0, 2, 2, 0)")
        << QStringLiteral(
               "INSERT INTO CFGDIAODUSIG (ID, SITEID, NODEALIAID, DDSEQID, SIGTYPE, DDNO, UNITID, "
               "CHANNELID, CHANNELNAME, VALIDFLAG, SCALE) VALUES "
               "(1, 1, 101, 5001, 4, 1, 1010, 1, '1号调度有功设点', 1, 1)")
        << QStringLiteral(
               "INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, MODIFYCONTENT, SAVEHISTORY, "
               "MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES "
               "(1, 10, '2026-12-02 10:00:00', 'init', 0, 'ops', 'ops', 0)");

    for (int i = 0; i < stmts.size(); ++i) {
        if (!execSql(db, stmts.at(i))) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral(
                "用法：arp_fep_bridge_check <arp_db_sqlite> <01_schema.sql> <arp_mod_rtdbmng> "
                "<arp_mod_front> <arp_mod_fep_hub> <arp_mod_fep_link>\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("arp_fep_bridge_check 1.0\n");
            return 0;
        }
    }

    if (args.size() < 7) {
        std::fprintf(stderr, "%s: 参数不足（需要 6 个路径参数）\n", kProgramName);
        return 2;
    }

    const QString sqliteDriver = args.at(1);
    const QString schemaSql = args.at(2);
    const QString rtdbModule = args.at(3);
    const QString frontModule = args.at(4);
    const QString hubModule = args.at(5);
    const QString linkModule = args.at(6);

    QTemporaryDir tmpDir;
    expectTrue(tmpDir.isValid(), "tmp_dir_valid");
    if (!tmpDir.isValid()) {
        return 1;
    }

    SimModbusSlave modbusSlave;
    expectTrue(modbusSlave.start(), "sim_modbus_start");
    const quint16 dispatchPort = allocateFreePort();
    const quint16 hubPortA = allocateFreePort();
    const quint16 hubPortB = allocateFreePort();
    expectTrue(dispatchPort > 0 && hubPortA > 0 && hubPortB > 0, "ports_allocated");

    CuttableTcpProxy planeAProxy(hubPortA);
    expectTrue(planeAProxy.start(), "plane_a_proxy_start");

    const QString dbFile = tmpDir.filePath(QStringLiteral("bridge.sqlite"));
    const QString dbIni = tmpDir.filePath(QStringLiteral("database.ini"));
    expectTrue(writeDbIni(dbIni, sqliteDriver, dbFile), "write_db_ini");

    {
        arp::db::Database db;
        QString err;
        expectTrue(db.loadFromIni(dbIni, &err) && db.open(&err) &&
                       db.execScript(schemaSql, nullptr, &err) &&
                       seedBridgeDatabase(db, modbusSlave.port(), dispatchPort),
                   "seed_bridge_db");
        db.close();
    }

    // 导出节点 101 初始配置包并放入前置存储目录（前置侧绝不接触 SQLite！）。
    const QString bundleDir = tmpDir.filePath(QStringLiteral("fep_bundle_dir"));
    arp::front::FepBundle bundleV10;
    QString err;
    expectTrue(arp::front::FepBundle::exportFromDatabase(
                   dbIni, 101, QStringLiteral("ops"), QStringLiteral("init-v10"), &bundleV10, &err),
               "export_v10");
    QString shaV10;
    const QByteArray rawV10 = bundleV10.encode(&shaV10);
    arp::front::FepBundleStore initStore(bundleDir);
    expectTrue(initStore.applyBytes(rawV10, nullptr, &err), "init_store_v10");

    const QString suffix = QStringLiteral("%1_%2")
                               .arg(QCoreApplication::applicationPid())
                               .arg(QRandomGenerator::global()->generate() & 0xFFFFu);
    const QString srvInst = QStringLiteral("fsrv_") + suffix;
    const QString fepInst = QStringLiteral("ffep_") + suffix;
    const QString hubCtl = QStringLiteral("arp3000.fctl_") + suffix;
    const QString auditDir = tmpDir.filePath(QStringLiteral("fep_audit"));

    ManagedService srvRtdb;
    ManagedService hubSvc;
    ManagedService fepRtdb;
    ManagedService fepFront;
    ManagedService fepLink;

    expectTrue(srvRtdb.start(rtdbModule,
                             QStringList() << QStringLiteral("--instance") << srvInst
                                           << QStringLiteral("--db-config") << dbIni,
                             QStringLiteral("srv_rtdb")),
               "start_srv_rtdb");
    expectTrue(hubSvc.start(hubModule,
                            QStringList() << QStringLiteral("--instance") << srvInst
                                          << QStringLiteral("--node-name") << QStringLiteral("srv-main")
                                          << QStringLiteral("--bind-a") << QStringLiteral("127.0.0.1")
                                          << QStringLiteral("--port-a") << QString::number(hubPortA)
                                          << QStringLiteral("--bind-b") << QStringLiteral("127.0.0.1")
                                          << QStringLiteral("--port-b") << QString::number(hubPortB)
                                          << QStringLiteral("--ctl-name") << hubCtl,
                            QStringLiteral("fep_hub")),
               "start_fep_hub");
    expectTrue(fepRtdb.start(rtdbModule,
                             QStringList() << QStringLiteral("--instance") << fepInst
                                           << QStringLiteral("--fep-bundle")
                                           << initStore.activePath(),
                             QStringLiteral("fep_rtdb")),
               "start_fep_rtdb_zero_db");
    expectTrue(fepFront.start(frontModule,
                              QStringList() << QStringLiteral("--instance") << fepInst
                                            << QStringLiteral("--fep-bundle")
                                            << initStore.activePath()
                                            << QStringLiteral("--audit-log-dir") << auditDir,
                              QStringLiteral("fep_front_zero_db")),
               "start_fep_front_zero_db");
    expectTrue(
        fepLink.start(linkModule,
                      QStringList()
                          << QStringLiteral("--instance") << fepInst
                          << QStringLiteral("--bundle-dir") << bundleDir
                          << QStringLiteral("--hub-a")
                          << QStringLiteral("127.0.0.1:%1").arg(planeAProxy.listenPort())
                          << QStringLiteral("--hub-b")
                          << QStringLiteral("127.0.0.1:%1").arg(hubPortB)
                          << QStringLiteral("--scan-ms") << QStringLiteral("25")
                          << QStringLiteral("--reconcile-ms") << QStringLiteral("500"),
                      QStringLiteral("fep_link_zero_db")),
        "start_fep_link_zero_db");

    // 测试驱动进程附着中心实时库。
    const arp::rtdb::WriteStatus attachSt =
        arp::rtdb::RtdbMng::instance().attachShared(srvInst.toStdString());
    expectEq(static_cast<long long>(attachSt), static_cast<long long>(arp::rtdb::kOk),
             "driver_attach_srv_rtdb");

    arp::fep::HubControlClient ctl(hubCtl);

    // 1. 等待 A/B 双网同时上线，并核对遥测/遥信跨网抵达中心实时库（含 rawFieldValue/rawFieldMonoMs）。
    arp::fep::HubStatusSnapshot status;
    const bool dualUp = pumpUntil(
        [&]() {
            QString e;
            if (!ctl.requestStatus(&status, &e, 1000)) {
                return false;
            }
            return status.peers.size() == 1 && status.peers.first().nodeAliaId == 101 &&
                   status.peers.first().planeAUp && status.peers.first().planeBUp;
        },
        6000);
    expectTrue(dualUp, "dual_plane_ab_online");

    arp::rtdb::AnalogValue yc = arp::rtdb::AnalogValue::empty();
    arp::rtdb::DigitalValue yx = arp::rtdb::DigitalValue::empty();
    const bool teleArrived = pumpUntil(
        [&]() {
            const bool okYc = arp::rtdb::RtdbMng::instance().readYc(10101, &yc);
            const bool okYx = arp::rtdb::RtdbMng::instance().readYx(10102, &yx);
            return okYc && okYx && std::fabs(yc.REALVALUE - 42.5) < 0.05 &&
                   std::fabs(yx.REALVALUE - 1.0) < 0.05;
        },
        6000);
    expectTrue(teleArrived, "telemetry_yc_yx_uplink");

    std::vector<std::int64_t> rawIds(1, 10101);
    std::vector<arp::rtdb::AnalogRawValue> rawVals;
    std::vector<bool> rawFound;
    arp::rtdb::RtdbMng::instance().readYcRawBatch(rawIds, &rawVals, &rawFound);
    expectTrue(!rawVals.empty() && rawFound.front() &&
                   std::fabs(rawVals.front().rawFieldValue - 42.5) < 0.05 &&
                   rawVals.front().rawFieldMonoMs > 0,
               "server_raw_field_value_preserved");

    // 验证 A/B 双网确实产生同序号去重。
    ctl.requestStatus(&status, &err, 2000);
    expectTrue(!status.peers.isEmpty() && status.peers.first().dedupDrops > 0,
               "dual_net_ab_dedup_active");

    // 2. Lane M 人工遥控下行 -> 经 Hub/Link 下达 FEP Modbus 装置 -> 装置回执带布局 19 回到中心实时库。
    arp::rtdb::QueueCursor resCursor =
        arp::rtdb::RtdbMng::instance().cursorAtEnd(arp::rtdb::kQueueControlResult);
    arp::rtdb::CommandValue manualCmd = arp::rtdb::CommandValue::empty();
    manualCmd.CTRLSIGNALID = 10104;
    manualCmd.targetKind = arp::rtdb::SetpointTargetControl;
    manualCmd.CONTROLTYPE = 6;
    manualCmd.OPERTYPE = 0;
    manualCmd.SETTINGVALUE = 18.5;
    manualCmd.controlStep = arp::scada::control_phase::Executing;
    manualCmd.requestId = arp::rtdb::newRequestId();
    manualCmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    expectEq(static_cast<long long>(arp::rtdb::RtdbMng::instance().writeControlDown(manualCmd)),
             static_cast<long long>(arp::rtdb::kOk), "write_lane_m_control_down");

    arp::rtdb::ControlResult frontReceipt = arp::rtdb::ControlResult::empty();
    bool gotFrontReceipt = false;
    pumpUntil(
        [&]() {
            std::vector<arp::rtdb::ControlResult> batch;
            std::uint64_t lost = 0;
            if (arp::rtdb::RtdbMng::instance().readControlResultSince(&resCursor, &batch, 32,
                                                                      &lost) > 0) {
                for (std::size_t i = 0; i < batch.size(); ++i) {
                    if (batch[i].source == arp::rtdb::ControlResultSourceFront &&
                        batch[i].CTRLSIGNALID == 10104) {
                        frontReceipt = batch[i];
                        gotFrontReceipt = true;
                        return true;
                    }
                }
            }
            return false;
        },
        6000);
    expectTrue(gotFrontReceipt, "lane_m_front_receipt_returned");
    expectEq(static_cast<long long>(frontReceipt.resultCode),
             static_cast<long long>(arp::scada::control_result::Success), "lane_m_result_success");
    expectEq(modbusSlave.lastWriteAddr(), 0x0020, "lane_m_modbus_addr_0x0020");
    expectEq(modbusSlave.lastWriteVal(), 185, "lane_m_modbus_val_185");
    expectTrue(!arp::rtdb::utf8Field(frontReceipt.peerEndpoint, sizeof(frontReceipt.peerEndpoint))
                    .empty(),
               "lane_m_layout19_peer_endpoint");
    expectTrue(frontReceipt.txFrameLen > 0 && frontReceipt.rxFrameLen > 0,
               "lane_m_layout19_tx_rx_frames");

    // 3. Lane A 自动遥调邮箱（ARPSET）跨网下发与回执。
    std::vector<arp::rtdb::AutoSetpointRequest> autoReqs(1, arp::rtdb::AutoSetpointRequest::empty());
    autoReqs[0].targetKind = arp::rtdb::SetpointTargetArpSet;
    autoReqs[0].targetId = 10105;
    autoReqs[0].value = 23.5;
    autoReqs[0].CONTROLTYPE = 6;
    autoReqs[0].issuerEpoch = 0;
    autoReqs[0].priority = arp::rtdb::AutoPriorityNormal;
    autoReqs[0].validUntilMonoMs = arp::rtdb::RtdbMng::monotonicNowMs() + 10000;
    expectEq(arp::rtdb::RtdbMng::instance().writeAutoSetpoints(&autoReqs), 1,
             "write_lane_a_auto_setpoint");
    const std::uint64_t expectedAutoSeq = autoReqs[0].reqSeq;

    arp::rtdb::AutoSetpointResponse autoResp = arp::rtdb::AutoSetpointResponse::empty();
    const bool autoDone = pumpUntil(
        [&]() {
            arp::rtdb::AutoSetpointRequest r;
            if (!arp::rtdb::RtdbMng::instance().readAutoSetpoint(arp::rtdb::SetpointTargetArpSet,
                                                                 10105, &r, &autoResp)) {
                return false;
            }
            return autoResp.ackReqSeq == expectedAutoSeq && autoResp.state == arp::rtdb::AutoDone;
        },
        6000);
    expectTrue(autoDone, "lane_a_auto_setpoint_done_across_fep");
    expectEq(modbusSlave.lastWriteAddr(), 0x0021, "lane_a_modbus_addr_0x0021");
    expectEq(modbusSlave.lastWriteVal(), 235, "lane_a_modbus_val_235");

    // 核对前置本地控制原始报文不可变审计落盘（即使零报文监视订阅方也已落盘）。
    const QVector<arp::front::ControlAuditRecord> audits =
        arp::front::ControlAuditLog::readRecent(auditDir, 50);
    expectTrue(audits.size() >= 4, "fep_control_audit_recorded");

    // 4. 调度 IEC 104 主站连到前置转发端口 -> CommandUp 带 IP/OA/rawFrame 抵中心 -> SCADA 结论回传主站。
    QTcpSocket dispatchMaster;
    dispatchMaster.setProxy(QNetworkProxy::NoProxy);
    dispatchMaster.connectToHost(QHostAddress::LocalHost, dispatchPort);
    expectTrue(dispatchMaster.waitForConnected(4000), "dispatch_master_connected");
    if (dispatchMaster.state() == QAbstractSocket::ConnectedState) {
        dispatchMaster.write(buildStartDtAct());
        dispatchMaster.flush();
        QByteArray masterRx;
        const bool startDtCon = pumpUntil(
            [&]() {
                masterRx.append(dispatchMaster.readAll());
                return masterRx.size() >= 6 && static_cast<unsigned char>(masterRx.at(2)) == 0x0B;
            },
            4000);
        expectTrue(startDtCon, "dispatch_startdt_con");
        masterRx.clear();

        const QByteArray setAsdu = buildShortFloatSetpointAsdu(7, 1, 5001, 25.0f);
        dispatchMaster.write(buildIFrame(0, 0, setAsdu));
        dispatchMaster.flush();

        arp::rtdb::CommandValue upCmd = arp::rtdb::CommandValue::empty();
        const bool gotUpCmd = pumpUntil(
            [&]() { return arp::rtdb::RtdbMng::instance().popCommand(&upCmd); }, 5000);
        expectTrue(gotUpCmd, "dispatch_command_uplink_received");
        expectEq(static_cast<long long>(upCmd.source),
                 static_cast<long long>(arp::rtdb::CommandSourceDispatch), "dispatch_source_flag");
        expectEq(static_cast<long long>(upCmd.CTRLSIGNALID), 10104, "dispatch_signal_id");
        const QString peerStr =
            QString::fromUtf8(arp::rtdb::utf8Field(upCmd.peerEndpoint, sizeof(upCmd.peerEndpoint))
                                  .c_str());
        expectTrue(peerStr.contains(QStringLiteral("127.0.0.1:")) &&
                       peerStr.contains(QStringLiteral("OA=7")),
                   "dispatch_layout19_peer_and_oa_preserved");
        expectTrue(upCmd.rawFrameLen == static_cast<std::uint16_t>(setAsdu.size()),
                   "dispatch_layout19_raw_asdu_preserved");

        // 模拟中心 SCADA 写出遥控结论 -> 经 Hub -> Link -> 前置转发口向主站回发 ACTCON+ / ACTTERM+。
        arp::rtdb::ControlResult scadaRes = arp::rtdb::ControlResult::empty();
        scadaRes.CTRLSIGNALID = upCmd.CTRLSIGNALID;
        scadaRes.targetKind = upCmd.targetKind;
        scadaRes.controlStep = upCmd.controlStep;
        scadaRes.resultCode = arp::scada::control_result::Success;
        scadaRes.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        scadaRes.source = arp::rtdb::ControlResultSourceScada;
        scadaRes.requestId = upCmd.requestId;
        arp::rtdb::RtdbMng::instance().writeControlResult(scadaRes);

        bool gotActCon = false;
        bool gotActTerm = false;
        pumpUntil(
            [&]() {
                masterRx.append(dispatchMaster.readAll());
                int pos = 0;
                while (pos + 2 <= masterRx.size()) {
                    if (static_cast<unsigned char>(masterRx.at(pos)) != 0x68) {
                        ++pos;
                        continue;
                    }
                    const int len = static_cast<unsigned char>(masterRx.at(pos + 1));
                    if (pos + 2 + len > masterRx.size()) {
                        break;
                    }
                    if (len >= 10) {
                        const unsigned char typeId = static_cast<unsigned char>(masterRx.at(pos + 6));
                        const unsigned char cot = static_cast<unsigned char>(masterRx.at(pos + 8));
                        if (typeId == 50 && cot == 7) {
                            gotActCon = true;
                        } else if (typeId == 50 && cot == 10) {
                            gotActTerm = true;
                        }
                    }
                    pos += 2 + len;
                }
                return gotActCon && gotActTerm;
            },
            5000);
        expectTrue(gotActCon && gotActTerm, "dispatch_actcon_and_actterm_returned");
        dispatchMaster.disconnectFromHost();
    }

    // 5. 策略核对（用户决策 A3）：改配置库写入 CFGMODIFYINDEXLOG=99，绝不自动下发前置！
    {
        arp::db::Database db;
        QString e;
        expectTrue(db.loadFromIni(dbIni, &e) && db.open(&e) &&
                       execSql(db, QStringLiteral(
                                       "INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, "
                                       "MODIFYCONTENT, SAVEHISTORY, MODIFYUSER, SAVEUSER, "
                                       "INDEXTYPE) VALUES (2, 99, '2026-12-02 10:30:00', 'mod', "
                                       "0, 'ops', 'ops', 0)")),
                   "db_bump_version_99");
        db.close();
    }
    QElapsedTimer waitNoAuto;
    waitNoAuto.start();
    while (waitNoAuto.elapsed() < 500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    expectTrue(ctl.requestStatus(&status, &err, 2000), "status_after_db_change");
    expectEq(status.peers.isEmpty() ? 0 : status.peers.first().dbConfigVersion, 10,
             "no_auto_push_on_db_modify");

    // 6. 显式人工下发 v99 配置包 + 热重载，再一键回滚到 v10。
    arp::front::FepBundle bundleV99;
    expectTrue(arp::front::FepBundle::exportFromDatabase(
                   dbIni, 101, QStringLiteral("ops"), QStringLiteral("manual-v99"), &bundleV99,
                   &err),
               "export_v99");
    QString shaV99;
    const QByteArray rawV99 = bundleV99.encode(&shaV99);
    arp::fep::HubDeployResult pushRes;
    expectTrue(ctl.pushBundle(101, rawV99, &pushRes, &err, 10000), "manual_push_v99");
    expectEq(pushRes.dbConfigVersion, 99, "push_res_version_99");
    expectTrue(pushRes.bundleSha256 == shaV99, "push_res_sha_v99");

    const bool hubUpdatedV99 = pumpUntil(
        [&]() {
            QString e;
            return ctl.requestStatus(&status, &e, 1000) && !status.peers.isEmpty() &&
                   status.peers.first().dbConfigVersion == 99;
        },
        4000);
    expectTrue(hubUpdatedV99, "hub_status_reflects_v99");

    arp::fep::HubDeployResult rollbackRes;
    expectTrue(ctl.rollbackBundle(101, &rollbackRes, &err, 10000), "manual_rollback_to_v10");
    expectEq(rollbackRes.dbConfigVersion, 10, "rollback_res_version_10");
    expectTrue(rollbackRes.bundleSha256 == shaV10, "rollback_res_sha_v10");

    // 6.5 核对前置侧本机只读状态通道（供 arp_fep_view 展示 A/B 双网、回滚备份与最近下发记录）。
    arp::fep::LinkStatusClient linkCtl(arp::fep::linkStatusName(fepInst));
    arp::fep::LinkStatusSnapshot linkSnap;
    expectTrue(linkCtl.requestStatus(&linkSnap, &err, 3000), "fep_link_local_status_ok");
    expectEq(linkSnap.nodeAliaId, 101, "fep_link_status_node_101");
    expectTrue(linkSnap.hasPreviousBundle, "fep_link_status_has_previous_bundle");
    expectTrue(!linkSnap.lastDeploySummary.isEmpty(), "fep_link_status_has_deploy_summary");
    expectTrue(linkSnap.hubs.size() == 1 && linkSnap.hubs.first().isActive &&
                   linkSnap.hubs.first().planeAUp && linkSnap.hubs.first().planeBUp &&
                   linkSnap.rxTotalFrames > 0 && linkSnap.txTotalFrames > 0,
               "fep_link_status_dual_plane_ab_up");

    // 7. 双网 A/B 故障切换：运行中直接切断 A 网代理，验证 B 网无缝继续承载新遥测 88.8 MW！
    planeAProxy.cutPlane();
    const bool planeADown = pumpUntil(
        [&]() {
            QString e;
            return ctl.requestStatus(&status, &e, 1000) && !status.peers.isEmpty() &&
                   !status.peers.first().planeAUp && status.peers.first().planeBUp;
        },
        4000);
    expectTrue(planeADown, "plane_a_cut_plane_b_still_up");

    // 同步核对前置侧本机状态通道准确反映 A 网断开、B 网在线。
    const bool linkReflectsCut = pumpUntil(
        [&]() {
            QString e;
            return linkCtl.requestStatus(&linkSnap, &e, 1000) && !linkSnap.hubs.isEmpty() &&
                   !linkSnap.hubs.first().planeAUp && linkSnap.hubs.first().planeBUp;
        },
        4000);
    expectTrue(linkReflectsCut, "fep_link_status_reflects_plane_a_cut");

    modbusSlave.setYcReg(888);  // 88.8 MW
    const bool failoverTele = pumpUntil(
        [&]() {
            return arp::rtdb::RtdbMng::instance().readYc(10101, &yc) &&
                   std::fabs(yc.REALVALUE - 88.8) < 0.05;
        },
        6000);
    expectTrue(failoverTele, "plane_b_seamless_failover_telemetry");

    arp::rtdb::RtdbMng::instance().close();
    fepLink.stop();
    fepFront.stop();
    fepRtdb.stop();
    hubSvc.stop();
    srvRtdb.stop();

    std::printf("%s: %d checks, %d failed\n", kProgramName, g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
