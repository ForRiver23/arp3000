// arp_standby_events_check：双机事件与状态同步的端到端自检。返回 0 表示全部通过。
//
// 两台「机器」都在本机：每台起 arp_rtdbmng（实时库宿主）、主备节点（本程序 --node --attach，附着宿主的段）、
// arp_scada（附着同一个段），各用一个临时 SQLite 库（01_schema.sql 与合成夹具）。双网 A、B 在回环上，
// 端口段在临时端口范围以外随机选取，实例名、netbus 进程名带进程号和随机后缀（tests/loopback_ports.h）。
// 本进程扮演前置与人机：
//   1. 复制：前置往主机写遥信变位与 SOE，主机 scada 写库，节点把事件行复制到备机库；两库的行一致。
//      量单条变位从写入到出现在备机库的滞后。
//   2. 备机确认：在备机实时库写确认，备机节点转给主机，主机 scada 写库，对账回到备机库，两边都已确认。
//   3. 备机置数：在备机实时库写人工命令，转给主机执行，主机断面置数；人工状态同步回备机断面。
//      备机遥控：在备机实时库写选择、执行（带请求编号），转给主机执行（本进程在主机上扮演前置回执），
//      主机 scada 的结论转回备机的结果队列，在备机上按请求编号读到；没选择就执行的拒绝同样读到。量滞后。
//   4. 杀主机（节点与 scada 被强制结束）：备机升主，未确认的告警还在且未确认；新的变位序号接着编、不重复；
//      备机上能取消主机当时的置数（恢复升主后收到的现场值）。
//   5. 原主机重启：重新为主，升主期间备机库里新增的行复制回原主机库。
// 收尾经命令让两个节点正常退出，scada、宿主正常结束。总时限 120 秒。

#include "arp/rtdb/rtdb_mng.h"

#include "loopback_ports.h"
#include "standby_pair_node.h"

#include "arp/core/cli.h"
#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace {

using arp::rtdb::RtdbMng;
using arp::standby::PairCommandStop;
using arp::standby::kNodeCommandStep;

const char kProgramName[] = "arp_standby_events_check";
const int kBudgetMs = 120000;
const int kWaitMs = 15000;

int g_failed = 0;
QElapsedTimer g_clock;

void expect(bool condition, const std::string &what)
{
    if (!condition) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, what.c_str());
        g_failed += 1;
    }
}

bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    return true;
}

bool waitForToken(QProcess *child, const QByteArray &token, int timeoutMs)
{
    QByteArray output;
    return waitUntil([&]() {
        child->waitForReadyRead(10);
        output += child->readAll();
        return output.contains(token) || child->state() == QProcess::NotRunning;
    }, timeoutMs) && output.contains(token);
}

struct Tools {
    QString host;
    QString scada;
    QString driver;
    QString schema;
    QString fixture;
};

// 一台「机器」：宿主、节点、scada 与它的库。
struct Machine {
    QString name;
    QString peer;
    QString instance;
    QString ini;
    QString status;
    int hostProp = 0;
    QProcess host;
    QProcess node;
    QProcess scada;
};

qint64 scalar(const QString &ini, const QString &sql)
{
    arp::db::Database db;
    QString error;
    QList<arp::DbRow> rows;
    if (!db.loadFromIni(ini, &error) || !db.open(&error)
        || !db.queryRows(sql, QList<arp::DbParam>(), &rows, &error) || rows.isEmpty()
        || rows.at(0).at(0).isNull()) {
        return -1;
    }
    return rows.at(0).at(0).text().toLongLong();
}

// 一张事件表在一个库里的行数、最大 LOCALID、LOCALID 之和，拼成可比较的串。
QString tableDigest(const QString &ini, const char *table)
{
    const QString base = QStringLiteral("FROM %1 WHERE REMOTEID = 0").arg(QLatin1String(table));
    return QStringLiteral("%1/%2/%3")
        .arg(scalar(ini, QStringLiteral("SELECT COUNT(*) ") + base))
        .arg(scalar(ini, QStringLiteral("SELECT MAX(LOCALID) ") + base))
        .arg(scalar(ini, QStringLiteral("SELECT SUM(LOCALID) ") + base));
}

QString eventsDigest(const QString &ini)
{
    return tableDigest(ini, "HTCOSLOG") + QLatin1Char(' ') + tableDigest(ini, "HTSOELOG")
        + QLatin1Char(' ') + tableDigest(ini, "HTOPERATIONLOG") + QLatin1Char(' ')
        + tableDigest(ini, "HTVQCLOG");
}

bool makeDatabase(const QString &dir, const QString &name, const Tools &tools, QString *ini)
{
    *ini = QDir(dir).filePath(name + QStringLiteral(".ini"));
    QFile file(*ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QByteArray text;
    text += "driver=sqlite\nlibrary=" + tools.driver.toUtf8() + "\nhost=\nport=0\n";
    text += "database=" + QDir(dir).filePath(name + QStringLiteral(".db")).toUtf8() + "\nuser=\n";
    file.write(text);
    file.close();
    arp::db::Database db;
    QString error;
    int statements = 0;
    const bool ok = db.loadFromIni(*ini, &error) && db.open(&error)
        && db.execScript(tools.schema, &statements, &error)
        && db.execScript(tools.fixture, &statements, &error)
        && db.exec(QStringLiteral("INSERT INTO RTNODEINFO (NODEID, NODENAME, NODEALIAID, "
                                  "NODEALIANAME, SITEID, NODETYPE, HOSTSLAVEPROP, SERVERLINKYD) "
                                  "VALUES (101, 'node_a', 1, 'node_a', 1, 1, 1, 1)"),
                   &error)
        && db.exec(QStringLiteral("INSERT INTO RTNODEINFO (NODEID, NODENAME, NODEALIAID, "
                                  "NODEALIANAME, SITEID, NODETYPE, HOSTSLAVEPROP, SERVERLINKYD) "
                                  "VALUES (102, 'node_b', 1, 'node_b', 1, 1, 2, 1)"),
                   &error);
    if (!ok) {
        std::fprintf(stderr, "%s: %s\n", kProgramName, error.toUtf8().constData());
    }
    return ok;
}

bool startHost(Machine *m, const Tools &tools)
{
    m->host.setProcessChannelMode(QProcess::MergedChannels);
    QString hostProg;
    QStringList hostArgs;
    arp::core::resolveServiceLaunch(tools.host,
                                    QStringList() << QStringLiteral("--instance") << m->instance
                                                  << QStringLiteral("--analog")
                                                  << QStringLiteral("64")
                                                  << QStringLiteral("--digital")
                                                  << QStringLiteral("64")
                                                  << QStringLiteral("--power")
                                                  << QStringLiteral("16"),
                                    &hostProg, &hostArgs);
    m->host.start(hostProg, hostArgs);
    return m->host.waitForStarted(kWaitMs) && waitForToken(&m->host, "ARP_READY", kWaitMs);
}

bool startScada(Machine *m, const Tools &tools)
{
    m->scada.setProcessChannelMode(QProcess::MergedChannels);
    QString scadaProg;
    QStringList scadaArgs;
    arp::core::resolveServiceLaunch(tools.scada,
                                    QStringList() << QStringLiteral("--instance") << m->instance
                                                  << QStringLiteral("--db-config") << m->ini,
                                    &scadaProg, &scadaArgs);
    m->scada.start(scadaProg, scadaArgs);
    return m->scada.waitForStarted(kWaitMs) && waitForToken(&m->scada, "ARP_READY", kWaitMs);
}

void startNode(Machine *m, int localA, int peerA, int localB, int peerB, const QString &busName)
{
    m->node.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    m->node.start(QCoreApplication::applicationFilePath(),
                  QStringList() << QStringLiteral("--node") << QStringLiteral("--attach")
                                << QStringLiteral("--instance") << m->instance
                                << QStringLiteral("--name") << m->name
                                << QStringLiteral("--peer-name") << m->peer
                                << QStringLiteral("--master-name") << QStringLiteral("node_a")
                                << QStringLiteral("--host-prop") << QString::number(m->hostProp)
                                << QStringLiteral("--peer-prop")
                                << QString::number(m->hostProp == 1 ? 2 : 1)
                                << QStringLiteral("--port-local-a") << QString::number(localA)
                                << QStringLiteral("--port-peer-a") << QString::number(peerA)
                                << QStringLiteral("--port-local-b") << QString::number(localB)
                                << QStringLiteral("--port-peer-b") << QString::number(peerB)
                                << QStringLiteral("--points") << QStringLiteral("8")
                                << QStringLiteral("--status-file") << m->status
                                << QStringLiteral("--db-config") << m->ini
                                << QStringLiteral("--bus-name") << busName);
}

QJsonObject readStatus(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return QJsonObject();
    }
    return QJsonDocument::fromJson(file.readAll()).object();
}

int roleOf(const Machine &m)
{
    return readStatus(m.status).value(QStringLiteral("role")).toInt(-1);
}

bool resolved(const Machine &m)
{
    return readStatus(m.status).value(QStringLiteral("rolesResolved")).toBool();
}

// 本进程附着一台机器的实时库做一件事（前置写值、人机写确认或人工命令、读断面），做完就分离。
bool withRealtime(const Machine &m, const std::function<bool(RtdbMng &)> &action)
{
    RtdbMng &db = RtdbMng::instance();
    if (db.attachShared(m.instance.toStdString()) != arp::rtdb::kOk) {
        return false;
    }
    const bool ok = action(db);
    db.close();
    return ok;
}

void stopNode(Machine *m)
{
    if (m->node.state() == QProcess::NotRunning) {
        return;
    }
    withRealtime(*m, [](RtdbMng &db) {
        arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
        command.CTRLSIGNALID = PairCommandStop;
        command.CONTROLTYPE = 0;
        command.OPERTYPE = 0;
        command.SETTINGVALUE = 0;
        command.controlStep = kNodeCommandStep;
        return db.writeCommand(command) == arp::rtdb::kOk;
    });
    if (!m->node.waitForFinished(10000)) {
        m->node.kill();
        m->node.waitForFinished(5000);
    }
}

void stopProcess(QProcess *process)
{
    if (process->state() == QProcess::NotRunning) {
        return;
    }
#ifndef _WIN32
    process->terminate();
    if (process->waitForFinished(5000)) {
        return;
    }
#endif
    process->kill();
    process->waitForFinished(5000);
}

std::string percentiles(std::vector<qint64> samples)
{
    if (samples.empty()) {
        return "n=0";
    }
    std::sort(samples.begin(), samples.end());
    const std::size_t n = samples.size();
    return "n=" + std::to_string(n) + " p50=" + std::to_string(samples[n / 2])
        + "ms max=" + std::to_string(samples.back()) + "ms";
}

int runNodeMode()
{
    arp::standby::StandbyPairNode node(
        arp::standby::StandbyPairNode::optionsFromArguments(QCoreApplication::arguments()));
    return node.run();
}

bool writeYx(const Machine &m, qint64 id, double value, qint64 time)
{
    return withRealtime(m, [&](RtdbMng &db) {
        return db.writeYx(arp::rtdb::DigitalValue{id, value, 0, time, 0}) == arp::rtdb::kOk;
    });
}

int runCheck(const Tools &tools)
{
    QTemporaryDir dir;
    const QString tag = arp::standby::uniqueRunTag();
    Machine a;
    Machine b;
    a.name = QStringLiteral("node_a");
    a.peer = QStringLiteral("node_b");
    a.hostProp = 1;
    b.name = QStringLiteral("node_b");
    b.peer = QStringLiteral("node_a");
    b.hostProp = 2;
    a.instance = QStringLiteral("evt_%1_a").arg(tag);
    b.instance = QStringLiteral("evt_%1_b").arg(tag);
    a.status = QDir(dir.path()).filePath(QStringLiteral("node_a.json"));
    b.status = QDir(dir.path()).filePath(QStringLiteral("node_b.json"));
    const QString busName = QStringLiteral("evt_%1").arg(tag);
    if (!makeDatabase(dir.path(), QStringLiteral("a"), tools, &a.ini)
        || !makeDatabase(dir.path(), QStringLiteral("b"), tools, &b.ini)) {
        return 1;
    }
    const qint64 yxFirst = scalar(a.ini, QStringLiteral("SELECT MIN(YXSIGNALID) FROM RTDIGITAL"));
    const qint64 yxSecond = scalar(a.ini, QStringLiteral("SELECT MIN(YXSIGNALID) FROM RTDIGITAL "
                                                         "WHERE YXSIGNALID > %1").arg(yxFirst));
    const qint64 ycId = scalar(a.ini, QStringLiteral("SELECT MIN(YCSIGNALID) FROM RTANALOG"));
    expect(yxFirst > 0 && yxSecond > 0 && ycId > 0, "fixture has two digital and one analog point");

    expect(startHost(&a, tools) && startHost(&b, tools), "both realtime hosts ready");
    int base = -1;
    for (int attempt = 1; attempt <= arp::standby::kPortAttempts && base < 0; ++attempt) {
        base = arp::standby::allocateLoopbackPortBlock(4);
        startNode(&a, base, base + 2, base + 1, base + 3, busName);
        startNode(&b, base + 2, base, base + 3, base + 1, busName);
        const bool ready = waitUntil([&]() {
            return a.node.state() == QProcess::NotRunning || b.node.state() == QProcess::NotRunning
                || (roleOf(a) == 1 && roleOf(b) == 2 && resolved(a) && resolved(b));
        }, kWaitMs);
        if (!ready || a.node.state() == QProcess::NotRunning
            || b.node.state() == QProcess::NotRunning) {
            stopNode(&a);
            stopNode(&b);
            base = -1;
        }
    }
    expect(base > 0, "node_a master, node_b standby, roles resolved");
    expect(startScada(&a, tools) && startScada(&b, tools), "both scada processes ready");
    expect(withRealtime(b, [](RtdbMng &db) { return db.nodeRole() == arp::rtdb::NodeRoleStandby; }),
           "standby segment carries the standby role");

    // 1. 复制：主机上的变位与 SOE 进主机库，复制到备机库。
    qint64 when = 1700000400000LL;
    for (int i = 0; i < 20; ++i) {
        expect(writeYx(a, i % 2 == 0 ? yxFirst : yxSecond, (i / 2) % 2 == 0 ? 1.0 : 0.0, when),
               "front writes a change on the master");
        when += 1000;
    }
    expect(withRealtime(a, [&](RtdbMng &db) {
        return db.writeSoe(arp::rtdb::SoeValue{yxFirst, 1.0, 0, when}) == arp::rtdb::kOk;
    }), "front writes an soe on the master");
    {
        arp::db::Database masterDb;
        QString dbErr;
        const bool vqcInserted = masterDb.loadFromIni(a.ini, &dbErr) && masterDb.open(&dbErr)
            && masterDb.exec(QStringLiteral(
                                 "INSERT INTO \"HTVQCLOG\" (\"LOCALID\", \"REMOTEID\", \"ACTTIME\", "
                                 "\"SITEID\", \"SITENAME\", \"ACTDEVICEID\", \"ACTDEVICENAME\", "
                                 "\"TFUNITNAME\", \"ADJUSTSITE\", \"RECTYPE\", \"ACTTACTIC\", "
                                 "\"ACTRESULT\", \"ACTSET\", \"ORIGSTATION\", \"OPERATORNAME\", "
                                 "\"FLAGACK\") VALUES (1, 0, '2026-11-29 12:00:01', 1, '场站1', "
                                 "101, 'AGC对象1', 'AGC对象1', 1, 1, 1, '有功目标受理成功', "
                                 "'P=30.00MW', '调度通道', 'AGVC', 0)"),
                             &dbErr);
        expect(vqcInserted, "master wrote an HTVQCLOG row");
    }
    QElapsedTimer copyClock;
    copyClock.start();
    const bool copied = waitUntil([&]() {
        const qint64 cos = scalar(a.ini, QStringLiteral("SELECT COUNT(*) FROM HTCOSLOG"));
        return cos >= 18 && scalar(a.ini, QStringLiteral("SELECT COUNT(*) FROM HTSOELOG")) >= 1
            && scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM HTVQCLOG WHERE REMOTEID = 0")) >= 1
            && eventsDigest(a.ini) == eventsDigest(b.ini);
    }, kWaitMs);
    expect(copied, "standby database holds the same event rows as the master");
    std::printf("%s: replicated %lld change rows and %lld soe rows in %lld ms\n", kProgramName,
                scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM HTCOSLOG")),
                scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM HTSOELOG")),
                static_cast<long long>(copyClock.elapsed()));
    std::vector<qint64> lags;
    for (int i = 0; i < 10; ++i) {
        const qint64 before = scalar(b.ini, QStringLiteral("SELECT MAX(LOCALID) FROM HTCOSLOG"));
        QElapsedTimer probe;
        probe.start();
        writeYx(a, yxSecond, i % 2 == 0 ? 1.0 : 0.0, when);
        when += 1000;
        if (waitUntil([&]() {
                return scalar(b.ini, QStringLiteral("SELECT MAX(LOCALID) FROM HTCOSLOG")) > before;
            }, kWaitMs)) {
            lags.push_back(probe.elapsed());
        }
    }
    expect(lags.size() >= 8, "most single changes reached the standby database");
    std::printf("%s: change to standby database lag %s\n", kProgramName,
                percentiles(lags).c_str());

    // 2. 备机上确认：转给主机，主机写库，对账回到备机库。
    const QString unackedFirst
        = QStringLiteral("SELECT COUNT(*) FROM HTCOSLOG WHERE YXID = %1 AND FLAGACK = 0").arg(yxFirst);
    const QString ackedFirst = QStringLiteral(
        "SELECT COUNT(*) FROM HTCOSLOG WHERE YXID = %1 AND FLAGACK = 1 AND ACKPERSON = 'op_b'")
                                   .arg(yxFirst);
    expect(scalar(b.ini, unackedFirst) > 0, "standby has unacknowledged changes of the point");
    QElapsedTimer ackClock;
    ackClock.start();
    expect(withRealtime(b, [&](RtdbMng &db) {
        arp::rtdb::AckValue ack;
        std::memset(&ack, 0, sizeof(ack));
        ack.YXSIGNALID = yxFirst;
        ack.CURRENTTIMETAG = when;
        std::strncpy(ack.ackPerson, "op_b", sizeof(ack.ackPerson) - 1);
        return db.writeAck(ack) == arp::rtdb::kOk;
    }), "operator acknowledges on the standby");
    expect(waitUntil([&]() { return scalar(a.ini, unackedFirst) == 0 && scalar(a.ini, ackedFirst) > 0; },
                     kWaitMs),
           "acknowledgement reached the master database");
    const qint64 ackMasterMs = ackClock.elapsed();
    expect(waitUntil([&]() { return scalar(b.ini, unackedFirst) == 0 && scalar(b.ini, ackedFirst) > 0; },
                     kWaitMs),
           "acknowledgement reconciled back to the standby database");
    std::printf("%s: standby acknowledgement on the master after %lld ms, on both after %lld ms\n",
                kProgramName, static_cast<long long>(ackMasterMs),
                static_cast<long long>(ackClock.elapsed()));
    const QString unackedSecond
        = QStringLiteral("SELECT COUNT(*) FROM HTCOSLOG WHERE YXID = %1 AND FLAGACK = 0").arg(yxSecond);
    const qint64 pendingSecond = scalar(b.ini, unackedSecond);
    expect(pendingSecond > 0, "the other point stays unacknowledged");

    // 3. 备机上置数：转给主机执行，人工状态同步回备机断面。
    QElapsedTimer manualClock;
    manualClock.start();
    expect(withRealtime(b, [&](RtdbMng &db) {
        arp::rtdb::ManualCommand command;
        std::memset(&command, 0, sizeof(command));
        command.action = arp::rtdb::ManualActionSet;
        command.pointType = arp::rtdb::ManualPointAnalog;
        command.pointId = ycId;
        command.value = 77.5;
        std::strncpy(command.operatorName, "op_b", sizeof(command.operatorName) - 1);
        return db.writeManual(command) == arp::rtdb::kOk;
    }), "operator sets a value on the standby");
    const auto manualOn = [&](const Machine &m, double value, int state) {
        return withRealtime(m, [&](RtdbMng &db) {
            arp::rtdb::AnalogValue image;
            return db.readYc(ycId, &image) && image.REALVALUE == value
                && db.manualState(arp::rtdb::ManualPointAnalog, ycId) == state;
        });
    };
    expect(waitUntil([&]() { return manualOn(a, 77.5, arp::rtdb::ManualStateSet); }, kWaitMs),
           "the master executed the forwarded manual set");
    expect(waitUntil([&]() { return manualOn(b, 77.5, arp::rtdb::ManualStateSet); }, kWaitMs),
           "the manual state reached the standby image");
    std::printf("%s: standby manual set held on both images after %lld ms\n", kProgramName,
                static_cast<long long>(manualClock.elapsed()));

    // 3b. 备机上遥控：请求转给主机执行，主机 scada 的结论（带请求编号）转回备机的结果队列，人机在备机上读得到。
    //     本进程在主机上扮演前置：取遥控下行，写装置回执。
    arp::rtdb::QueueCursor resultCursor;
    expect(withRealtime(b, [&](RtdbMng &db) {
        resultCursor = db.cursorAtEnd(arp::rtdb::kQueueControlResult);
        return true;
    }), "standby result cursor placed");
    const auto sendControl = [&](int step, qint64 requestId) {
        return withRealtime(b, [&](RtdbMng &db) {
            arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
            command.CTRLSIGNALID = 1;
            command.OPERTYPE = 1;
            command.controlStep = step;
            command.requestId = requestId;
            std::strncpy(command.operatorName, "op_b", sizeof(command.operatorName) - 1);
            std::strncpy(command.supervisorName, "sup_b", sizeof(command.supervisorName) - 1);
            return db.writeCommand(command) == arp::rtdb::kOk;
        });
    };
    const auto answerOnMaster = [&](int step, qint64 requestId) {
        return waitUntil([&]() {
            return withRealtime(a, [&](RtdbMng &db) {
                arp::rtdb::CommandValue down = arp::rtdb::CommandValue();
                if (!db.popControlDown(&down)) {
                    return false;
                }
                arp::rtdb::ControlResult receipt = arp::rtdb::ControlResult();
                receipt.CTRLSIGNALID = down.CTRLSIGNALID;
                receipt.controlStep = down.controlStep;
                receipt.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
                return down.controlStep == step && down.requestId == requestId
                    && db.writeControlResult(receipt) == arp::rtdb::kOk;
            });
        }, kWaitMs);
    };
    const auto conclusionOnStandby = [&](qint64 requestId, qint64 code, const char *reason) {
        return waitUntil([&]() {
            return withRealtime(b, [&](RtdbMng &db) {
                std::vector<arp::rtdb::ControlResult> rows;
                std::uint64_t lost = 0;
                db.readControlResultSince(&resultCursor, &rows, 32, &lost);
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    if (rows[i].source == arp::rtdb::ControlResultSourceScada
                        && rows[i].requestId == requestId) {
                        return rows[i].resultCode == code
                            && arp::rtdb::utf8Field(rows[i].reason, sizeof(rows[i].reason))
                                   == reason;
                    }
                }
                return false;
            });
        }, kWaitMs);
    };
    QElapsedTimer controlClock;
    const qint64 selectId = arp::rtdb::newRequestId();
    controlClock.start();
    expect(sendControl(1, selectId), "operator selects control 1 on the standby");
    expect(answerOnMaster(1, selectId), "the master sends the forwarded select down");
    expect(conclusionOnStandby(selectId, 0, "选择成功"),
           "the select conclusion reached the standby result queue");
    const qint64 selectMs = controlClock.elapsed();
    const qint64 executeId = arp::rtdb::newRequestId();
    controlClock.restart();
    expect(sendControl(2, executeId), "operator executes control 1 on the standby");
    expect(answerOnMaster(2, executeId), "the master sends the forwarded execute down");
    expect(conclusionOnStandby(executeId, 0, "执行成功"),
           "the execute conclusion reached the standby result queue");
    const qint64 executeMs = controlClock.elapsed();
    const qint64 refusedId = arp::rtdb::newRequestId();
    controlClock.restart();
    expect(sendControl(2, refusedId), "operator executes control 1 again without a select");
    expect(conclusionOnStandby(refusedId, 1, "未选择"),
           "the refusal reached the standby result queue");
    std::printf("%s: standby control conclusions back on the standby: select %lld ms, execute %lld "
                "ms (both including the device receipt written on the master), refusal %lld ms\n",
                kProgramName, static_cast<long long>(selectMs),
                static_cast<long long>(executeMs),
                static_cast<long long>(controlClock.elapsed()));

    // 3b. 主备双机独立库挂牌实时同步：主机挂「禁止合闸」牌，备机独立库自动同步 CFGSIGNMODEL / HISSIGNDATA / SIGNDATA。
    const qint64 ctrlEquipId = scalar(a.ini, QStringLiteral("SELECT EQUIPID FROM RTCONTROL WHERE CTRLSIGNALID = 1"));
    expect(ctrlEquipId > 0, "safety sign sync: control 1 has valid EQUIPID");
    {
        arp::db::Database masterDb;
        QString dbErr;
        const bool seeded = masterDb.loadFromIni(a.ini, &dbErr) && masterDb.open(&dbErr)
            && masterDb.exec(QStringLiteral(
                                 "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                                 "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\") "
                                 "VALUES (801, '禁止合闸，有人工作', 0, 1, 64, 32, 1)"),
                             &dbErr)
            && masterDb.exec(QStringLiteral(
                                 "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", "
                                 "\"POINTY\", \"SIZEX\", \"SIZEY\", \"CREATEPERSON\", \"CREATETIME\", "
                                 "\"SIGNONLINE\") VALUES (801, 801, %1, 10, 20, 64, 32, '检修甲', "
                                 "'2026-11-29 12:00:00', 1)")
                                 .arg(ctrlEquipId),
                             &dbErr)
            && masterDb.exec(QStringLiteral(
                                 "INSERT INTO \"SIGNDATA\" (\"LOCALID\", \"REMOTEID\", \"SIGNINDEX\", "
                                 "\"PICNAME\", \"SIGNTYPE\", \"POINTX\", \"POINTY\", \"TEXTCOLOR\", "
                                 "\"BACKCOLOR\", \"TEXTNAME\", \"SHOWTEXT\", \"NOACTIVE\") "
                                 "VALUES (801, 0, 801, 'main.svg', 801, 10, 20, 0, 0, '禁止合闸，有人工作', 1, 0)"),
                             &dbErr);
        expect(seeded, "safety sign sync: master placed safety sign in node_a DB");
    }
    expect(waitUntil([&]() {
        return scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM CFGSIGNMODEL WHERE SIGNID = 801")) == 1
            && scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM HISSIGNDATA WHERE ID = 801 AND SIGNONLINE = 1")) == 1
            && scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM SIGNDATA WHERE LOCALID = 801 AND NOACTIVE = 0")) == 1;
    }, kWaitMs), "safety sign sync: standby DB received CFGSIGNMODEL, HISSIGNDATA and SIGNDATA");

    // 4. 杀主机：备机升主，未确认的告警还在，新的变位序号接着编，置数能在新主机上取消，挂牌硬闭锁在倒换后不失防。
    expect(waitUntil([&]() { return eventsDigest(a.ini) == eventsDigest(b.ini); }, kWaitMs),
           "databases equal before the failover");
    const qint64 maxBefore = scalar(b.ini, QStringLiteral("SELECT MAX(LOCALID) FROM HTCOSLOG"));
    QElapsedTimer failClock;
    failClock.start();
    a.node.kill();
    a.node.waitForFinished(5000);
    a.scada.kill();
    a.scada.waitForFinished(5000);
    expect(waitUntil([&]() {
        return withRealtime(b, [](RtdbMng &db) { return db.nodeRole() == arp::rtdb::NodeRoleMaster; });
    }, kWaitMs), "standby promoted to master");
    std::printf("%s: standby took the master role %lld ms after the master was killed\n",
                kProgramName, static_cast<long long>(failClock.elapsed()));
    expect(scalar(b.ini, unackedSecond) == pendingSecond,
           "unacknowledged alarms kept after the failover");
    QThread::msleep(300);
    expect(writeYx(b, yxSecond, 1.0, when) && writeYx(b, yxSecond, 0.0, when + 1000),
           "front writes changes on the new master");
    when += 2000;
    expect(waitUntil([&]() {
        return scalar(b.ini, QStringLiteral("SELECT MAX(LOCALID) FROM HTCOSLOG")) >= maxBefore + 1;
    }, kWaitMs), "new master records new changes");
    expect(scalar(b.ini, QStringLiteral("SELECT COUNT(*) FROM HTCOSLOG"))
               == scalar(b.ini, QStringLiteral("SELECT COUNT(DISTINCT LOCALID) FROM HTCOSLOG")),
           "no duplicate LOCALID after the failover");
    expect(scalar(b.ini, QStringLiteral("SELECT MIN(LOCALID) FROM HTCOSLOG WHERE LOCALID > %1")
                             .arg(maxBefore))
               == maxBefore + 1,
           "new changes continue the master's numbering");
    expect(withRealtime(b, [&](RtdbMng &db) {
        return db.writeYc(arp::rtdb::AnalogValue{ycId, 21.0, 0, when, 0}) == arp::rtdb::kOk;
    }), "field value for the set point on the new master");
    expect(waitUntil([&]() {
        return withRealtime(b, [](RtdbMng &db) { return db.ycCount() == 0; });
    }, kWaitMs), "new master consumed the field value");
    expect(withRealtime(b, [&](RtdbMng &db) {
        arp::rtdb::ManualCommand command;
        std::memset(&command, 0, sizeof(command));
        command.action = arp::rtdb::ManualActionCancel;
        command.pointType = arp::rtdb::ManualPointAnalog;
        command.pointId = ycId;
        std::strncpy(command.operatorName, "op_b", sizeof(command.operatorName) - 1);
        return db.writeManual(command) == arp::rtdb::kOk;
    }), "operator cancels the set value on the new master");
    expect(waitUntil([&]() { return manualOn(b, 21.0, arp::rtdb::ManualStateNone); }, kWaitMs),
           "the new master cancelled the inherited manual set");

    // 4b. 倒换后安全红线验证：新主机（node_b）上的 scada 对远方调度合闸命令必须立即执行「挂牌硬闭锁」，绝不下发。
    {
        arp::rtdb::QueueCursor postFailCursor = arp::rtdb::QueueCursor();
        expect(withRealtime(b, [&](RtdbMng &db) {
            arp::rtdb::CommandValue staleDown = arp::rtdb::CommandValue();
            while (db.popControlDown(&staleDown)) {
            }
            postFailCursor = db.cursorAtEnd(arp::rtdb::kQueueControlResult);
            return true;
        }), "safety sign failover: prepared cursor on promoted master");
        const qint64 dispatchReqId = arp::rtdb::newRequestId();
        expect(withRealtime(b, [&](RtdbMng &db) {
            arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
            command.CTRLSIGNALID = 1;
            command.CONTROLTYPE = 0;
            command.OPERTYPE = 1;
            command.controlStep = 1;
            command.source = arp::rtdb::CommandSourceDispatch;
            command.sourceChannel = 1;
            command.wfResult = arp::rtdb::WfResultPassed;
            command.requestId = dispatchReqId;
            command.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
            arp::rtdb::copyUtf8Field("调度：省调主站", command.operatorName, sizeof(command.operatorName));
            arp::rtdb::copyUtf8Field("省调主站", command.sourceName, sizeof(command.sourceName));
            return db.writeCommand(command) == arp::rtdb::kOk;
        }), "safety sign failover: dispatch close sent to promoted master");
        expect(waitUntil([&]() {
            return withRealtime(b, [&](RtdbMng &db) {
                std::vector<arp::rtdb::ControlResult> rows;
                std::uint64_t lost = 0;
                db.readControlResultSince(&postFailCursor, &rows, 32, &lost);
                for (std::size_t i = 0; i < rows.size(); ++i) {
                    if (rows[i].source == arp::rtdb::ControlResultSourceScada
                        && rows[i].requestId == dispatchReqId) {
                        return rows[i].resultCode == 1
                            && arp::rtdb::utf8Field(rows[i].reason, sizeof(rows[i].reason))
                                   == "挂牌硬闭锁";
                    }
                }
                return false;
            });
        }, kWaitMs), "safety sign failover: promoted master hard-blocked dispatch close after failover");
        expect(withRealtime(b, [](RtdbMng &db) {
            arp::rtdb::CommandValue down = arp::rtdb::CommandValue();
            return !db.popControlDown(&down);
        }), "safety sign failover: hard-blocked dispatch close never entered downlink queue");

        // 新主机上摘除 801 号牌并新挂 802 号牌，供下一步原主机恢复后验证反向同步与摘牌收敛。
        arp::db::Database newMasterDb;
        QString dbErr;
        const bool updatedOnB = newMasterDb.loadFromIni(b.ini, &dbErr) && newMasterDb.open(&dbErr)
            && newMasterDb.exec(QStringLiteral(
                                    "UPDATE \"HISSIGNDATA\" SET \"SIGNONLINE\" = 0, \"OVERPERSON\" = '检修甲', "
                                    "\"OVERTIME\" = '2026-11-29 12:10:00' WHERE \"ID\" = 801"),
                                &dbErr)
            && newMasterDb.exec(QStringLiteral("UPDATE \"SIGNDATA\" SET \"NOACTIVE\" = 1 WHERE \"LOCALID\" = 801"),
                                &dbErr)
            && newMasterDb.exec(QStringLiteral(
                                    "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", "
                                    "\"POINTY\", \"SIZEX\", \"SIZEY\", \"CREATEPERSON\", \"CREATETIME\", "
                                    "\"SIGNONLINE\") VALUES (802, 801, %1, 15, 25, 64, 32, '检修乙', "
                                    "'2026-11-29 12:12:00', 1)")
                                    .arg(ctrlEquipId),
                                &dbErr)
            && newMasterDb.exec(QStringLiteral(
                                    "INSERT INTO \"HTVQCLOG\" (\"LOCALID\", \"REMOTEID\", \"ACTTIME\", "
                                    "\"SITEID\", \"SITENAME\", \"ACTDEVICEID\", \"ACTDEVICENAME\", "
                                    "\"TFUNITNAME\", \"ADJUSTSITE\", \"RECTYPE\", \"ACTTACTIC\", "
                                    "\"ACTRESULT\", \"ACTSET\", \"ORIGSTATION\", \"OPERATORNAME\", "
                                    "\"FLAGACK\") VALUES (2, 0, '2026-11-29 12:12:05', 1, '场站1', "
                                    "101, 'AGC对象1', 'AGC对象1', 1, 4, 1, '闭锁解除', "
                                    "'正常', '主备切换', 'AGVC', 0)"),
                                &dbErr);
        expect(updatedOnB, "safety sign failover: promoted master closed sign 801 and placed sign 802");
    }

    // 5. 原主机重启：粘滞主备下 node_b 保持主，node_a 以备加入，故障期间新增的行与摘牌同步回 node_a 库。
    QElapsedTimer backClock;
    backClock.start();
    startNode(&a, base, base + 2, base + 1, base + 3, busName);
    expect(waitUntil([&]() {
        return roleOf(a) == 2 && roleOf(b) == 1 && resolved(a) && resolved(b);
    }, kWaitMs), "restarted node_a joins as standby while node_b keeps master (sticky master)");
    expect(startScada(&a, tools), "restarted scada on node_a");
    expect(waitUntil([&]() { return eventsDigest(a.ini) == eventsDigest(b.ini); }, kWaitMs),
           "rows added during the failover copied back to restarted node_a");
    expect(waitUntil([&]() {
        return scalar(a.ini, QStringLiteral("SELECT SIGNONLINE FROM HISSIGNDATA WHERE ID = 801")) == 0
            && scalar(a.ini, QStringLiteral("SELECT NOACTIVE FROM SIGNDATA WHERE LOCALID = 801")) == 1
            && scalar(a.ini, QStringLiteral("SELECT SIGNONLINE FROM HISSIGNDATA WHERE ID = 802")) == 1;
    }, kWaitMs), "safety sign sync: restarted node_a converged sign 801 removal and sign 802 placement");
    std::printf("%s: node_a rejoined as standby and databases equal %lld ms after its restart\n",
                kProgramName, static_cast<long long>(backClock.elapsed()));

    const QJsonObject statusA = readStatus(a.status);
    const QJsonObject statusB = readStatus(b.status);
    std::printf("%s: node_b events %s relay %s\n", kProgramName,
                QJsonDocument(statusB.value(QStringLiteral("events")).toObject())
                    .toJson(QJsonDocument::Compact).constData(),
                QJsonDocument(statusB.value(QStringLiteral("relay")).toObject())
                    .toJson(QJsonDocument::Compact).constData());
    if (g_failed != 0) {
        std::fprintf(stderr, "%s: node_a %s\n", kProgramName,
                     QJsonDocument(statusA).toJson(QJsonDocument::Compact).constData());
        std::fprintf(stderr, "%s: node_b %s\n", kProgramName,
                     QJsonDocument(statusB).toJson(QJsonDocument::Compact).constData());
    }

    stopNode(&a);
    stopNode(&b);
    stopProcess(&a.scada);
    stopProcess(&b.scada);
    stopProcess(&a.host);
    stopProcess(&b.host);
    if (g_clock.elapsed() > kBudgetMs) {
        std::fprintf(stderr, "%s: exceeded the %d ms budget\n", kProgramName, kBudgetMs);
        return 1;
    }
    if (g_failed == 0) {
        std::printf("%s: all checks passed\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s: %d check(s) failed\n", kProgramName, g_failed);
    return 1;
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    g_clock.start();
    arp::core::Cli cli(kProgramName,
                       "用法：arp_standby_events_check --host <arp_rtdbmng> --scada <arp_scada> "
                       "--driver <arp_db_sqlite> --schema <01_schema.sql> --fixture <夹具.sql>\n"
                       "双机事件与状态同步的端到端自检：事件复制、备机确认与置数转给主机、杀主机后备机升主、"
                       "原主机恢复后补回。");
    cli.addOption("host", true, "arp_rtdbmng 路径");
    cli.addOption("scada", true, "arp_scada 路径");
    cli.addOption("driver", true, "arp_db_sqlite 驱动路径");
    cli.addOption("schema", true, "SQLite 结构脚本");
    cli.addOption("fixture", true, "合成夹具 SQL");
    const char *internal[] = {"node",         "attach",       "instance",     "name",
                              "peer-name",    "master-name",  "host-prop",    "peer-prop",
                              "port-local-a", "port-peer-a",  "port-local-b", "port-peer-b",
                              "points",       "status-file",  "db-config",    "bus-name"};
    for (const char *name : internal) {
        const bool flag = std::strcmp(name, "node") == 0 || std::strcmp(name, "attach") == 0;
        cli.addOption(name, !flag, "内部使用");
    }
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.has("node")) {
        return runNodeMode();
    }
    Tools tools;
    tools.host = QString::fromStdString(cli.value("host"));
    tools.scada = QString::fromStdString(cli.value("scada"));
    tools.driver = QString::fromStdString(cli.value("driver"));
    tools.schema = QString::fromStdString(cli.value("schema"));
    tools.fixture = QString::fromStdString(cli.value("fixture"));
    if (tools.host.isEmpty() || tools.scada.isEmpty() || tools.driver.isEmpty()
        || tools.schema.isEmpty() || tools.fixture.isEmpty()) {
        std::fprintf(stderr, "%s: --host, --scada, --driver, --schema and --fixture are required\n",
                     kProgramName);
        return 2;
    }
    return runCheck(tools);
}
