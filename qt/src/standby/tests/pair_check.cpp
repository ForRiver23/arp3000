// arp_standby_pair_check：主备节点经 netbus 真实传输选主、故障切换、恢复与断面同步的自检。
// 返回 0 表示全部通过。总超时 60 秒。
//
// 本进程（控制端）起两个子进程节点（同一个程序，--node 模式），两个节点各有一个实时库段，
// 双网两个平面都在回环上。端口段在临时端口范围以外随机选取，节点绑不上时换一段重起；
// 实例名、netbus 进程名带进程号和随机后缀，库与状态文件在临时目录里
// （tests/loopback_ports.h）。场景：
//   1. 正常选主：主机偏好的节点为主，另一个为备。
//   2. 杀主机：备机在心跳超时后升主。
//   3. 恢复：原主机重新启动，回到备，且任何时刻两边都不同时为主。
//   4. 双网单断：在主机上切断 A 平面，角色不变；恢复 A 平面后角色仍不变。
//   5. 断面同步：主机写入的遥测、遥信、遥脉在备机上的滞后不超过上限。
//   6. 收尾：经命令队列让两个节点正常退出，两个实时库段都已释放。
// 改库同步穿插在 1–3 里：主机提交几批在线改库（其中一批大于一次增量的上限，要分段、分块），
// 备机追平并用版本通道核对一致；杀主后新主机再提交一批；原主机重启（给了库时从库里装回日志）
// 后从版本更高的备机追平。给了库时还核对两个库的版本通道（dbsync::versionChannelsEqual）
// 与明细条数；并在 3 之后扮演组态工具，经统一提交入口（arp_operate_modify）先往主机的库、再往备机的库
// 各提交一次在线修改，核对写进库的节点运行中装入、对端追平并写进自己的库。
// 节点状态从各自的只读状态文件读取。

#include "arp/rtdb/rtdb_mng.h"

#include "loopback_ports.h"
#include "modify_sync.h"
#include "standby_pair_node.h"

#include "arp/db/database.h"
#include "arp/dbmodify/modify_server.h"
#include "arp/dbsync/sync_engine.h"
#include "arp/operate/online_modify.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <functional>

namespace {

using arp::rtdb::RtdbMng;
using arp::standby::PairCommandCommitTestModify;
using arp::standby::PairCommandConnectA;
using arp::standby::PairCommandCutA;
using arp::standby::PairCommandStop;
using arp::standby::StandbyPairNode;
using arp::standby::kNodeExitNetworkUnavailable;

const char kProgramName[] = "arp_standby_pair_check";
const char kProgramVersion[] = "2.01beta";
const int kBudgetMs = 60000;
const int kWaitMs = 12000;
// 断面同步滞后上限：同步周期 200 毫秒加上回环传输与轮询，给一个宽余的上限。
const int kMaxLagMs = 1500;
const int kPointCount = 50;

int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

// 等条件成立，最长 timeoutMs 毫秒。每次轮询间隔 50 毫秒，事件循环继续运转。
bool waitUntil(const std::function<bool()> &predicate, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (!predicate()) {
        if (clock.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents();
        QThread::msleep(50);
    }
    return true;
}

// 节点的只读状态。文件不存在或解析失败时 role 为 -1。
struct NodeStatus {
    int role = -1;
    int peerRole = -1;
    int localCard1 = -1;
    int localCard2 = -1;
    // 改库同步（状态文件的 modify 对象）。
    qint64 modifyVersion = -1;
    qint64 checkedVersion = -1;
    int channelEqual = -1;
    qint64 persistedVersion = -1;
    qint64 loadedVersion = -1;
    qint64 snapshotsApplied = 0;
    qint64 resetsSent = 0;
    qint64 resetsApplied = 0;
    qint64 chunksSent = 0;
    qint64 applyErrors = 0;
    qint64 storeLastFlushUs = 0;
    // 运行中从库里装入组态工具写的新版本的次数。
    qint64 storeRuntimeLoads = -1;
    // 写 RTNODEINFO、改库日志落库失败的次数，正常运行时为 0。
    qint64 nodeInfoFailures = -1;
    qint64 storeFailures = -1;
    QString modifyError;
};

NodeStatus readStatus(const QString &path)
{
    NodeStatus status;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return status;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        return status;
    }
    const QJsonObject object = document.object();
    status.role = object.value(QStringLiteral("role")).toInt(-1);
    status.peerRole = object.value(QStringLiteral("peerRole")).toInt(-1);
    status.localCard1 = object.value(QStringLiteral("localCard1")).toInt(-1);
    status.localCard2 = object.value(QStringLiteral("localCard2")).toInt(-1);
    const QJsonObject modify = object.value(QStringLiteral("modify")).toObject();
    const auto number = [&modify](const char *name) {
        return modify.value(QString::fromLatin1(name)).toString(QStringLiteral("-1")).toLongLong();
    };
    status.modifyVersion = number("version");
    status.checkedVersion = number("checkedVersion");
    status.channelEqual = modify.value(QStringLiteral("channelEqual")).toInt(-1);
    status.persistedVersion = number("persistedVersion");
    status.loadedVersion = number("loadedVersion");
    status.snapshotsApplied = number("snapshotsApplied");
    status.resetsSent = number("resetsSent");
    status.resetsApplied = number("resetsApplied");
    status.chunksSent = number("chunksSent");
    status.applyErrors = number("applyErrors");
    status.storeLastFlushUs = number("storeLastFlushUs");
    status.nodeInfoFailures = object.value(QStringLiteral("nodeInfoFailures")).toInt(-1);
    status.storeFailures = modify.value(QStringLiteral("storeFailures")).toInt(-1);
    status.storeRuntimeLoads = modify.value(QStringLiteral("storeRuntimeLoads")).toInt(-1);
    status.modifyError = modify.value(QStringLiteral("lastError")).toString()
        + modify.value(QStringLiteral("lastCommitError")).toString()
        + modify.value(QStringLiteral("storeError")).toString();
    return status;
}

// 一次运行里两个节点共用的参数。
struct PairRun {
    QString program;
    QString instanceA;
    QString instanceB;
    QString statusA;
    QString statusB;
    QString iniA;
    QString iniB;
    QString busName;
};

// 启动一个节点子进程。端口对称：本端 A 的对端是对端 A，依此类推。
void startNode(QProcess *node, const PairRun &run, int base, bool isFirst)
{
    const QString &instance = isFirst ? run.instanceA : run.instanceB;
    const QString name = isFirst ? QStringLiteral("node_a") : QStringLiteral("node_b");
    const int hostProp = isFirst ? 1 : 2;
    const int peerProp = isFirst ? 2 : 1;
    // 节点 X 的本地端口是 base+0 (A) 与 base+1 (B)，对端是 base+2 与 base+3；节点 Y 反过来。
    const int localA = isFirst ? base : base + 2;
    const int peerA = isFirst ? base + 2 : base;
    const int localB = isFirst ? base + 1 : base + 3;
    const int peerB = isFirst ? base + 3 : base + 1;
    node->setProcessChannelMode(QProcess::MergedChannels);
    node->start(run.program, QStringList()
                             << QStringLiteral("--node")
                             << QStringLiteral("--instance") << instance
                             << QStringLiteral("--name") << name
                             << QStringLiteral("--master-name") << QStringLiteral("node_a")
                             << QStringLiteral("--host-prop") << QString::number(hostProp)
                             << QStringLiteral("--peer-prop") << QString::number(peerProp)
                             << QStringLiteral("--port-local-a") << QString::number(localA)
                             << QStringLiteral("--port-peer-a") << QString::number(peerA)
                             << QStringLiteral("--port-local-b") << QString::number(localB)
                             << QStringLiteral("--port-peer-b") << QString::number(peerB)
                             << QStringLiteral("--points") << QString::number(kPointCount)
                             << QStringLiteral("--status-file")
                             << (isFirst ? run.statusA : run.statusB)
                             << QStringLiteral("--peer-name")
                             << (isFirst ? QStringLiteral("node_b") : QStringLiteral("node_a"))
                             << QStringLiteral("--db-config") << (isFirst ? run.iniA : run.iniB)
                             << QStringLiteral("--bus-name") << run.busName);
}

// 写一条命令到节点的实时库命令队列，节点会据此切断或恢复平面。
bool sendNodeCommand(const std::string &instance, qint64 code, double settingValue = 0.0,
                     qint64 operType = 0)
{
    RtdbMng &realtime = RtdbMng::instance();
    if (realtime.attachShared(instance) != arp::rtdb::kOk) {
        return false;
    }
    arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
    command.CTRLSIGNALID = code;
    command.CONTROLTYPE = 0;
    command.OPERTYPE = operType;
    command.SETTINGVALUE = settingValue;
    command.controlStep = arp::standby::kNodeCommandStep;
    const bool ok = realtime.writeCommand(command) == arp::rtdb::kOk;
    realtime.close();
    return ok;
}

// 第 5 项：主机写入的断面在备机上的滞后。写入后轮询备机，直到值一致，记下耗时。
void scenarioSync(const std::string &masterInstance, const std::string &standbyInstance)
{
    RtdbMng &realtime = RtdbMng::instance();
    expectTrue(realtime.attachShared(masterInstance) == arp::rtdb::kOk,
               "sync: master segment attachable");
    const double value = 123.5 + static_cast<double>(QRandomGenerator::global()->bounded(100));
    arp::rtdb::AnalogValue analog;
    analog.YCSIGNALID = 7;
    analog.REALVALUE = value;
    analog.STATUS = 0;
    analog.CURRENTTIMETAG = 1700000000000LL;
    analog.BREAKLIMIT = 0;
    expectTrue(realtime.updateYcImage(analog) == arp::rtdb::kOk, "sync: master analog written");
    arp::rtdb::DigitalValue digital;
    digital.YXSIGNALID = 7;
    digital.REALVALUE = 1.0;
    digital.STATUS = 0;
    digital.CURRENTTIMETAG = 1700000000000LL;
    digital.unacked = 1;
    expectTrue(realtime.updateYxImage(digital) == arp::rtdb::kOk, "sync: master digital written");
    arp::rtdb::PowerValue power;
    power.YMSIGNALID = 7;
    power.REALVALUE = value * 2.0;
    power.STATUS = 0;
    power.CURRENTTIMETAG = 1700000000000LL;
    expectTrue(realtime.writePower(power) == arp::rtdb::kOk, "sync: master power written");
    realtime.close();

    QElapsedTimer clock;
    clock.start();
    expectTrue(realtime.attachShared(standbyInstance) == arp::rtdb::kOk,
               "sync: standby segment attachable");
    bool converged = false;
    while (clock.elapsed() <= kMaxLagMs * 4) {
        arp::rtdb::AnalogValue got;
        arp::rtdb::DigitalValue gotDigital;
        arp::rtdb::PowerValue gotPower;
        const bool analogOk = realtime.readYc(7, &got) && got.REALVALUE == value;
        const bool digitalOk = realtime.readYx(7, &gotDigital) && gotDigital.unacked == 1;
        const bool powerOk = realtime.readPower(7, &gotPower) && gotPower.REALVALUE == value * 2.0;
        if (analogOk && digitalOk && powerOk) {
            converged = true;
            break;
        }
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    const qint64 lagMs = clock.elapsed();
    realtime.close();
    expectTrue(converged, "sync: standby converges to master's analog, digital and power");
    expectTrue(lagMs <= kMaxLagMs, "sync: lag within the bound");
    std::printf("%s: sync lag %lld ms (bound %d ms)\n", kProgramName,
                static_cast<long long>(lagMs), kMaxLagMs);
}

// 收尾：经命令队列让节点正常退出，节点释放自己的实时库段。等不到才强制结束。
// 强制结束在 Linux 上会留下 System V 段，所以只作后备。
void stopNode(QProcess *node, const QString &instance)
{
    if (node->state() == QProcess::NotRunning) {
        return;
    }
    if (!sendNodeCommand(instance.toStdString(), PairCommandStop)
        || !node->waitForFinished(5000)) {
        node->kill();
        node->waitForFinished(5000);
    }
}

// 起两个节点，等到选主完成（偏好为主的 node_a 为主、node_b 为备）。节点绑不上端口
// （别的自检同时选中了同一段）时两个都停掉，换一段端口重起。返回所用的端口段首，失败返回 -1。
int startPair(QProcess *nodeA, QProcess *nodeB, const PairRun &run)
{
    for (int attempt = 1; attempt <= arp::standby::kPortAttempts; ++attempt) {
        const int base = arp::standby::allocateLoopbackPortBlock(4);
        if (base < 0) {
            std::fprintf(stderr, "%s: no free loopback port block\n", kProgramName);
            return -1;
        }
        QFile::remove(run.statusA);
        QFile::remove(run.statusB);
        startNode(nodeA, run, base, true);
        startNode(nodeB, run, base, false);
        const bool ready = waitUntil([&]() {
            if (nodeA->state() == QProcess::NotRunning || nodeB->state() == QProcess::NotRunning) {
                return true;
            }
            return readStatus(run.statusA).role == 1 && readStatus(run.statusB).role == 2;
        }, kWaitMs);
        const bool exitedA = nodeA->state() == QProcess::NotRunning;
        const bool exitedB = nodeB->state() == QProcess::NotRunning;
        if (ready && !exitedA && !exitedB) {
            return base;
        }
        const bool portsBusy = (exitedA && nodeA->exitCode() == kNodeExitNetworkUnavailable)
            || (exitedB && nodeB->exitCode() == kNodeExitNetworkUnavailable);
        stopNode(nodeA, run.instanceA);
        stopNode(nodeB, run.instanceB);
        if (!portsBusy) {
            return -1;
        }
        std::printf("%s: ports %d..%d taken while the nodes started, retrying (%d)\n",
                    kProgramName, base, base + 3, attempt);
    }
    return -1;
}

// 主机上提交一批合成的在线改库：items 条明细，每条 CONTENTAFTER chars 个字符。
bool commitModify(const QString &instance, int items, int chars)
{
    return sendNodeCommand(instance.toStdString(), PairCommandCommitTestModify, items, chars);
}

// 两个节点的改库日志都到了 version，备机（standbyStatus）核对过这个版本且一致；
// 给了库时两边都已写库。
bool modifyAligned(const QString &masterStatus, const QString &standbyStatus, qint64 version,
                   bool withDb)
{
    const NodeStatus master = readStatus(masterStatus);
    const NodeStatus standby = readStatus(standbyStatus);
    return master.modifyVersion == version && standby.modifyVersion == version
        && standby.checkedVersion == version && standby.channelEqual == 1
        && (!withDb || (master.persistedVersion == version && standby.persistedVersion == version));
}

void printModify(const char *label, const QString &statusPath)
{
    const NodeStatus status = readStatus(statusPath);
    std::fprintf(stderr,
                 "%s: %s modify version=%lld checked=%lld equal=%d persisted=%lld loaded=%lld "
                 "applied=%lld errors=%lld %s\n",
                 kProgramName, label, static_cast<long long>(status.modifyVersion),
                 static_cast<long long>(status.checkedVersion), status.channelEqual,
                 static_cast<long long>(status.persistedVersion),
                 static_cast<long long>(status.loadedVersion),
                 static_cast<long long>(status.snapshotsApplied),
                 static_cast<long long>(status.applyErrors),
                 status.modifyError.toUtf8().constData());
}

// 从一个库读版本通道（DBMODIFYVERSION、CFGMODIFYINDEXLOG），转成 dbsync 的快照。
bool readChannel(const QString &iniPath, arp::dbsync::VersionChannelSnapshot *channel)
{
    arp::db::Database db;
    QString error;
    QList<arp::DbRow> rows;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)
        || !db.queryRows(QStringLiteral("SELECT ID, MODIFYFLAG, DBVERSION, MODIFYRESULT "
                                        "FROM DBMODIFYVERSION"),
                         QList<arp::DbParam>(), &rows, &error)) {
        return false;
    }
    const QString format = QStringLiteral("yyyy-MM-dd HH:mm:ss");
    for (int i = 0; i < rows.size(); ++i) {
        arp::dbsync::DbModifyVersionRow row;
        row.id = rows.at(i).at(0).text().toLongLong();
        row.modifyFlag = arp::dbsync::OptInt::of(rows.at(i).at(1).text().toInt());
        row.dbVersion = QDateTime::fromString(rows.at(i).at(2).text(), format);
        row.modifyResult = arp::dbsync::OptInt::of(rows.at(i).at(3).text().toInt());
        channel->versions.push_back(row);
    }
    rows.clear();
    if (!db.queryRows(QStringLiteral("SELECT ID, INDEXID, MODIFYTIME, MODIFYCONTENT, SAVEHISTORY, "
                                     "MODIFYUSER, SAVEUSER, INDEXTYPE FROM CFGMODIFYINDEXLOG"),
                      QList<arp::DbParam>(), &rows, &error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const arp::DbRow &cells = rows.at(i);
        arp::dbsync::CfgModifyIndexRow row;
        row.id = cells.at(0).text().toLongLong();
        row.indexId = cells.at(1).text().toLongLong();
        row.modifyTime = QDateTime::fromString(cells.at(2).text(), format);
        row.modifyContent = cells.at(3).text();
        row.saveHistory = cells.at(4).text().toInt();
        row.modifyUser = cells.at(5).text();
        row.saveUser = cells.at(6).text();
        row.indexType = cells.at(7).text().toInt();
        channel->indexes.push_back(row);
    }
    return true;
}

// 一个库里某张表的行数，读不到返回 -1。
qint64 rowCount(const QString &iniPath, const char *table)
{
    arp::db::Database db;
    QString error;
    QList<arp::DbRow> rows;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)
        || !db.queryRows(QStringLiteral("SELECT COUNT(*) FROM %1").arg(QLatin1String(table)),
                         QList<arp::DbParam>(), &rows, &error)
        || rows.isEmpty()) {
        return -1;
    }
    return rows.at(0).at(0).text().toLongLong();
}

// 两个库的版本通道相等、版本通道里有 versions 个版本，明细与在线记录都是 details 条。
void expectDatabasesAligned(const QString &iniA, const QString &iniB, qint64 versions,
                            qint64 details, const char *name)
{
    arp::dbsync::VersionChannelSnapshot a;
    arp::dbsync::VersionChannelSnapshot b;
    const bool read = readChannel(iniA, &a) && readChannel(iniB, &b);
    const bool same = read && arp::dbsync::versionChannelsEqual(a, b)
        && a.indexes.size() == versions && a.versions.size() == 1;
    const bool counts = rowCount(iniA, "CFGMODIFYLOG") == details
        && rowCount(iniB, "CFGMODIFYLOG") == details && rowCount(iniA, "RTMODIFYONLINE") == details
        && rowCount(iniB, "RTMODIFYONLINE") == details;
    expectTrue(same && counts, name);
}

// 组态工具经统一提交入口（arp_operate_modify）往一个节点的库里提交一次在线修改（节点运行中）。
// 只写版本记录，改的是一个遥测点（数据本身不动，节点只同步日志）。
bool toolCommit(const QString &iniPath, const QString &summary, qint64 *version)
{
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)) {
        std::fprintf(stderr, "%s: tool cannot open %s: %s\n", kProgramName,
                     iniPath.toUtf8().constData(), error.toUtf8().constData());
        return false;
    }
    arp::operate::OnlineModifyRequest request;
    request.summary = summary;
    request.modifyUser = QStringLiteral("selftest");
    request.saveUser = QStringLiteral("selftest");
    request.source = arp::operate::OnlineModifySourceDbConfig;
    request.changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("RTANALOG"), 1));
    arp::operate::OnlineModifyLog log(&db);
    // 节点同时在读写这个库，偶尔会碰上 SQLite 的忙锁，隔一会儿再提交。
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (log.commit(request, version, &error)) {
            return true;
        }
        QThread::msleep(50);
    }
    std::fprintf(stderr, "%s: tool commit failed: %s\n", kProgramName, error.toUtf8().constData());
    return false;
}

// 改库同步的编码与分段（进程内）：序列化往返不丢列；截断的报文解码失败；
// 按上限分段后逐段应用，与整段应用的结果相同。
void checkModifyCodec()
{
    using arp::dbmodify::ModifyServer;
    using arp::standby::ModifySync;
    ModifyServer master;
    for (int batchNo = 0; batchNo < 6; ++batchNo) {
        arp::dbmodify::OnlineModifyBatch batch;
        batch.modifyUser = QStringLiteral("selftest");
        batch.saveUser = QStringLiteral("selftest");
        batch.modifyContent
            = arp::dbmodify::Nullable<QString>::from(QStringLiteral("改库 %1").arg(batchNo));
        for (int i = 0; i < 40; ++i) {
            arp::dbmodify::OnlineModifyItem item;
            item.tableType = 1;
            item.tableId = 1 + i % 3;
            item.recordId = i + 1;
            item.modifyType = 2;
            item.dbType = 1;
            item.contentAfter
                = arp::dbmodify::Nullable<QString>::from(QString(1000, QLatin1Char('x')));
            batch.items.push_back(item);
        }
        master.commit(batch);
    }
    const arp::dbmodify::VersionSyncSnapshot all = master.syncAfter(0).snapshot;
    const QByteArray bytes = ModifySync::encodeSnapshot(all);
    arp::dbmodify::VersionSyncSnapshot decoded;
    expectTrue(ModifySync::decodeSnapshot(bytes, &decoded)
                   && ModifySync::encodeSnapshot(decoded) == bytes,
               "codec: snapshot survives encode and decode");
    expectTrue(!ModifySync::decodeSnapshot(bytes.left(bytes.size() - 3), &decoded),
               "codec: truncated snapshot is rejected");
    // 每个版本约 80 KB，上限 200 KB：每段两个版本，三段追平。
    ModifyServer standby;
    int parts = 0;
    while (standby.currentVersion() < master.currentVersion() && parts < 10) {
        const arp::dbmodify::VersionSyncSnapshot part = ModifySync::limitSnapshot(
            master.syncAfter(standby.currentVersion()).snapshot, 200000);
        if (!standby.applySync(part).ok) {
            break;
        }
        parts += 1;
    }
    expectTrue(standby.currentVersion() == 6 && parts == 3,
               "codec: limited snapshots catch up in three parts");
    const arp::dbsync::VersionChannelSnapshot stepped
        = ModifySync::channelOf(standby.syncAfter(0).snapshot);
    expectTrue(arp::dbsync::versionChannelsEqual(ModifySync::channelOf(all), stepped),
               "codec: stepped catch-up gives the same version channel");

    // 重叠分块防御（ModifySync::collect）：重叠片被拒，不破坏进行中的拼装；随后补齐正确片正常应用。
    {
        const QByteArray encoded = ModifySync::encodeSnapshot(all);
        arp::dbmodify::ModifyServer targetServer;
        ModifySync targetSync(&targetServer);
        QVector<arp::dbsync::NodeRoleRecord> roleRows(2);
        roleRows[0].nodeId = 1;
        roleRows[0].hostSlaveProp = 1;
        roleRows[0].mainSlaveStatus = arp::dbsync::OptInt::of(1);
        roleRows[1].nodeId = 2;
        roleRows[1].hostSlaveProp = 2;
        roleRows[1].mainSlaveStatus = arp::dbsync::OptInt::of(2);
        targetSync.setRoles(roleRows, 2);

        const auto makeChunk = [](quint64 fromVer, quint64 toVer, quint32 total, quint32 offset,
                                  const QByteArray &slice) {
            QByteArray frame;
            frame.append(ModifySync::kPrefix);
            frame.append('S');
            const auto put64 = [&frame](quint64 v) {
                for (int i = 0; i < 8; ++i) {
                    frame.append(static_cast<char>((v >> (8 * i)) & 0xffu));
                }
            };
            const auto put32 = [&frame](quint32 v) {
                for (int i = 0; i < 4; ++i) {
                    frame.append(static_cast<char>((v >> (8 * i)) & 0xffu));
                }
            };
            put64(fromVer);
            put64(toVer);
            put32(total);
            put32(offset);
            frame.append(slice);
            return frame;
        };
        const int split = std::min(16, encoded.size() / 2);
        arp::netbus::NetBus dummyBus;
        const QString dummyProc = QStringLiteral("unit_modify");
        targetSync.handleMessage(
            makeChunk(0, 6, static_cast<quint32>(encoded.size()), 0, encoded.left(split)), 100,
            &dummyBus, dummyProc);
        targetSync.handleMessage(
            makeChunk(0, 6, static_cast<quint32>(encoded.size()),
                      static_cast<quint32>(split / 2), encoded.mid(split / 2)),
            100, &dummyBus, dummyProc);
        expectTrue(targetSync.stats().snapshotsApplied == 0 && targetServer.currentVersion() == 0,
                   "hardening: ModifySync rejects overlapping snapshot chunk");
        targetSync.handleMessage(
            makeChunk(0, 6, static_cast<quint32>(encoded.size()), static_cast<quint32>(split),
                      encoded.mid(split)),
            100, &dummyBus, dummyProc);
        expectTrue(targetSync.stats().snapshotsApplied == 1 && targetServer.currentVersion() == 6,
                   "hardening: ModifySync applies valid non-overlapping chunks after rejecting overlap");

        // STDBY-01：主机绝不接受来自对端的快照覆盖，即使对端发来更高版本的增量或重建快照。
        arp::dbmodify::ModifyServer primaryServer;
        ModifySync primarySync(&primaryServer);
        primarySync.setRoles(roleRows, 1);
        primarySync.handleMessage(
            makeChunk(0, 6, static_cast<quint32>(encoded.size()), 0, encoded), 200, &dummyBus,
            dummyProc);
        QByteArray resetFrame = makeChunk(0, 6, static_cast<quint32>(encoded.size()), 0, encoded);
        resetFrame[1] = 'R';
        primarySync.handleMessage(resetFrame, 210, &dummyBus, dummyProc);
        expectTrue(primaryServer.currentVersion() == 0 && primarySync.stats().snapshotsApplied == 0
                       && primarySync.stats().resetsApplied == 0,
                   "stdby01: primary strictly refuses incoming snapshots and reset snapshots");
    }

    // StateRelay 逐字段序列化、大人工状态表分片（> 48 KB）与 ImageSync 稳态保活（kTagKeepalive）。
    {
        QTcpServer probeA;
        QTcpServer probeB;
        const bool gotPorts = probeA.listen(QHostAddress::LocalHost, 0)
                              && probeB.listen(QHostAddress::LocalHost, 0);
        const int portM = gotPorts ? static_cast<int>(probeA.serverPort()) : 0;
        const int portS = gotPorts ? static_cast<int>(probeB.serverPort()) : 0;
        probeA.close();
        probeB.close();
        expectTrue(gotPorts && portM > 0 && portS > 0, "hardening: loopback ports allocated");

        const QString proc = QStringLiteral("unit_relay");
        const QString lo = QHostAddress(QHostAddress::LocalHost).toString();
        arp::netbus::NetBus busM;
        arp::netbus::NetBus busS;
        busM.registerProcess(proc, arp::netbus::kBusTcp);
        busS.registerProcess(proc, arp::netbus::kBusTcp);
        busM.setLayout(arp::netbus::kNetLayoutSingleA);
        busS.setLayout(arp::netbus::kNetLayoutSingleA);
        arp::netbus::TransportParams pm;
        pm.planes[0].configured = true;
        pm.planes[0].localAddress = lo;
        pm.planes[0].localPort = portM;
        pm.planes[0].peerAddress = lo;
        pm.planes[0].peerPort = portS;
        pm.heartbeatMs = 100;
        arp::netbus::TransportParams ps;
        ps.planes[0].configured = true;
        ps.planes[0].localAddress = lo;
        ps.planes[0].localPort = portS;
        ps.planes[0].peerAddress = lo;
        ps.planes[0].peerPort = portM;
        ps.heartbeatMs = 100;
        expectTrue(busM.startTransport(pm) && busS.startTransport(ps),
                   "hardening: loopback NetBus pair started");
        expectTrue(waitUntil([&]() {
            return busM.transportConnected(arp::netbus::kBusTcp, arp::netbus::kNetA)
                   && busS.transportConnected(arp::netbus::kBusTcp, arp::netbus::kNetA)
                   && busM.planeUp(arp::netbus::kBusTcp, arp::netbus::kNetA)
                   && busS.planeUp(arp::netbus::kBusTcp, arp::netbus::kNetA);
        }, 4000), "hardening: loopback NetBus pair connected");

        arp::rtdb::Capacity cap;
        cap.analogPoints = 3600;
        cap.ackQueue = 8;
        cap.commandQueue = 8;
        cap.manualQueue = 8;
        cap.controlResultQueue = 8;
        RtdbMng &rtdb = RtdbMng::instance();
        expectTrue(rtdb.open(cap) == arp::rtdb::kOk, "hardening: in-process RTDB opened");

        // 1. 3500 个置数点 > 48 KB，必须分片发送并在备机完整拼装。
        for (int i = 1; i <= 3500; ++i) {
            arp::rtdb::AnalogValue v = arp::rtdb::AnalogValue();
            v.YCSIGNALID = i;
            v.REALVALUE = static_cast<double>(i);
            v.STATUS = 0x20;
            v.CURRENTTIMETAG = 1000;
            rtdb.setManualYc(v, arp::rtdb::ManualStateSet);
        }
        arp::standby::StateRelay masterRelay;
        masterRelay.tick(1000, true, true, &busM, proc);
        QList<QByteArray> holdFrames;
        expectTrue(waitUntil([&]() {
            arp::netbus::Message msg;
            while (busS.receive(proc, arp::netbus::kBusTcp, &msg)) {
                if (msg.payload.size() >= 2 && msg.payload.at(0) == 'F' && msg.payload.at(1) == 'H') {
                    holdFrames.append(msg.payload);
                }
            }
            return holdFrames.size() >= 2;
        }, 4000), "hardening: StateRelay chunks >48KB hold table into multiple frames");

        // 2. 备机转发含中文 UTF-8 字段的遥控命令和确认，主机解码写库后各字段一致。
        arp::standby::StateRelay standbyRelay;
        standbyRelay.tick(1000, true, false, &busS, proc);
        arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue();
        cmd.CTRLSIGNALID = 88;
        cmd.CONTROLTYPE = 1;
        cmd.OPERTYPE = 1;
        cmd.SETTINGVALUE = 12.5;
        cmd.controlStep = 1;
        cmd.wfResult = arp::rtdb::WfResultPassed;
        cmd.requestId = 999001;
        cmd.source = arp::rtdb::CommandSourceDispatch;
        cmd.sourcePort = 7;
        cmd.sourceChannel = 3;
        arp::rtdb::copyUtf8Field("操作甲", cmd.operatorName, sizeof(cmd.operatorName));
        arp::rtdb::copyUtf8Field("监护乙", cmd.supervisorName, sizeof(cmd.supervisorName));
        arp::rtdb::copyUtf8Field("调度一通道", cmd.sourceName, sizeof(cmd.sourceName));
        expectTrue(rtdb.writeCommand(cmd) == arp::rtdb::kOk, "hardening: command queued");
        standbyRelay.tick(1100, true, false, &busS, proc);
        QByteArray cmdPayload;
        expectTrue(waitUntil([&]() {
            arp::netbus::Message msg;
            while (busM.receive(proc, arp::netbus::kBusTcp, &msg)) {
                if (msg.payload.size() >= 2 && msg.payload.at(0) == 'F' && msg.payload.at(1) == 'C') {
                    cmdPayload = msg.payload;
                    return true;
                }
            }
            return false;
        }, 4000), "hardening: StateRelay forwarded field-encoded command");

        // 3. 切到全新 RTDB 扮演接收端，核对解码后的字段与 3500 个分片人工状态。
        rtdb.close();
        expectTrue(rtdb.open(cap) == arp::rtdb::kOk, "hardening: standby RTDB opened");
        for (int i = 1; i <= 3500; ++i) {
            arp::rtdb::AnalogValue v = arp::rtdb::AnalogValue();
            v.YCSIGNALID = i;
            v.REALVALUE = static_cast<double>(i);
            rtdb.updateYcImage(v);
        }
        masterRelay.handleMessage(cmdPayload);
        arp::rtdb::CommandValue decoded = arp::rtdb::CommandValue();
        expectTrue(rtdb.popCommand(&decoded) && decoded.CTRLSIGNALID == 88
                       && decoded.requestId == 999001 && decoded.sourcePort == 7
                       && decoded.sourceChannel == 3
                       && arp::rtdb::utf8Field(decoded.operatorName, sizeof(decoded.operatorName))
                              == "操作甲"
                       && arp::rtdb::utf8Field(decoded.supervisorName,
                                               sizeof(decoded.supervisorName))
                              == "监护乙"
                       && arp::rtdb::utf8Field(decoded.sourceName, sizeof(decoded.sourceName))
                              == "调度一通道",
                   "hardening: StateRelay field serialization round-trips UTF-8 fields");

        for (int i = 0; i < holdFrames.size(); ++i) {
            standbyRelay.handleMessage(holdFrames.at(i));
        }
        standbyRelay.tick(2000, true, false, &busS, proc);
        expectTrue(rtdb.manualState(arp::rtdb::ManualPointAnalog, 1) == arp::rtdb::ManualStateSet
                       && rtdb.manualState(arp::rtdb::ManualPointAnalog, 3500)
                              == arp::rtdb::ManualStateSet,
                   "hardening: StateRelay reassembles chunked 3500-point hold table");

        // 4. ImageSync 稳态保活：空点表但主机前置存活时续备机心跳；主机前置超时时不续命。
        arp::standby::ImageSync masterSync;
        arp::standby::ImageSync standbySync;
        masterSync.becomeMaster(42);
        standbySync.becomeStandby();
        const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
        rtdb.beatData(nowWall);
        masterSync.masterTick(1000, &busM, proc);
        QByteArray aliveFrame;
        expectTrue(waitUntil([&]() {
            arp::netbus::Message msg;
            while (busS.receive(proc, arp::netbus::kBusTcp, &msg)) {
                if (msg.payload.size() >= 2 && msg.payload.at(0) == 'I'
                    && msg.payload.at(1) == arp::standby::ImageSync::kTagKeepalive) {
                    aliveFrame = msg.payload;
                    return true;
                }
            }
            return false;
        }, 4000), "hardening: ImageSync master sends idle keepalive");

        rtdb.close();
        expectTrue(rtdb.open(cap) == arp::rtdb::kOk && rtdb.dataBeatMs() == 0,
                   "hardening: fresh standby RTDB starts with zero dataBeatMs");
        standbySync.handleMessage(aliveFrame, false, 1000, &busS, proc);
        expectTrue(rtdb.dataBeatMs() > 0,
                   "hardening: ImageSync alive keepalive updates standby dataBeatMs");

        rtdb.beatData(nowWall - arp::rtdb::kDataSilentMs - 5000);
        masterSync.masterTick(3000, &busM, proc);
        QByteArray staleFrame;
        expectTrue(waitUntil([&]() {
            arp::netbus::Message msg;
            while (busS.receive(proc, arp::netbus::kBusTcp, &msg)) {
                if (msg.payload.size() >= 2 && msg.payload.at(0) == 'I'
                    && msg.payload.at(1) == arp::standby::ImageSync::kTagKeepalive) {
                    staleFrame = msg.payload;
                    return true;
                }
            }
            return false;
        }, 4000), "hardening: ImageSync master sends stale keepalive when front is silent");

        rtdb.close();
        expectTrue(rtdb.open(cap) == arp::rtdb::kOk && rtdb.dataBeatMs() == 0,
                   "hardening: fresh standby RTDB reset before stale keepalive");
        standbySync.handleMessage(staleFrame, false, 3000, &busS, proc);
        expectTrue(rtdb.dataBeatMs() == 0,
                   "hardening: ImageSync stale keepalive does not falsely refresh standby dataBeatMs");

        rtdb.close();
        busM.stopTransport();
        busS.stopTransport();
    }
}

// 节点正常退出后，它的段应当已经释放，再附着得到「段不存在」。
// 停止命令没送到而走了强制结束时，Linux 上的残留段也由这次附着回收（见 rtdb 的 attachShared）。
bool segmentReleased(const QString &instance)
{
    RtdbMng &realtime = RtdbMng::instance();
    const arp::rtdb::WriteStatus status = realtime.attachShared(instance.toStdString());
    if (status == arp::rtdb::kOk) {
        realtime.close();
    }
    return status == arp::rtdb::kNoSegment;
}

int runNodeMode()
{
    StandbyPairNode node(StandbyPairNode::optionsFromArguments(QCoreApplication::arguments()));
    return node.run();
}

// 节点的库：本机临时 SQLite 文件，结构脚本加两行 RTNODEINFO（合成数据）。两个节点各用各的库。
bool makeNodeDatabase(const QString &dir, const QString &tag, const QString &driver,
                      const QString &schema, QString *iniPath)
{
    *iniPath = QDir(dir).filePath(tag + QStringLiteral(".ini"));
    QFile file(*iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    QByteArray text;
    text += "driver=sqlite\n";
    text += "library=" + driver.toUtf8() + "\n";
    text += "host=\nport=0\n";
    text += "database=" + QDir(dir).filePath(tag + QStringLiteral(".db")).toUtf8() + "\n";
    text += "user=\n";
    file.write(text);
    file.close();
    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(*iniPath, &error) || !db.open(&error)
        || !db.execScript(schema, &statements, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgramName, error.toUtf8().constData());
        return false;
    }
    const QString insert = QStringLiteral(
        "INSERT INTO RTNODEINFO (NODEID, NODENAME, NODEALIAID, NODEALIANAME, SITEID, NODETYPE, "
        "HOSTSLAVEPROP, SERVERLINKYD) VALUES (?, ?, 1, ?, 1, 1, ?, 1)");
    QList<arp::DbParam> rowA;
    rowA << arp::DbParam::integerParam(1) << arp::DbParam::text(QStringLiteral("node_a"))
         << arp::DbParam::text(QStringLiteral("node_a")) << arp::DbParam::integerParam(1);
    QList<arp::DbParam> rowB;
    rowB << arp::DbParam::integerParam(2) << arp::DbParam::text(QStringLiteral("node_b"))
         << arp::DbParam::text(QStringLiteral("node_b")) << arp::DbParam::integerParam(2);
    return db.execParams(insert, rowA, &error) && db.execParams(insert, rowB, &error);
}

// 读一个库里两行 RTNODEINFO 的 MAINSLAVESTATUS 与 NODESTATUS，拼成「a主备/a在线 b主备/b在线」。
QString nodeRows(const QString &iniPath)
{
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)) {
        return QString();
    }
    QList<arp::DbRow> rows;
    if (!db.queryRows(QStringLiteral("SELECT NODENAME, MAINSLAVESTATUS, NODESTATUS FROM RTNODEINFO "
                                     "ORDER BY NODENAME"),
                      QList<arp::DbParam>(), &rows, &error)) {
        return QString();
    }
    QStringList parts;
    for (int i = 0; i < rows.size(); ++i) {
        parts << QStringLiteral("%1/%2").arg(rows.at(i).at(1).text(), rows.at(i).at(2).text());
    }
    return parts.join(QLatin1Char(' '));
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "主备节点经 netbus 真实传输选主、故障切换、恢复与断面同步的自检。"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addOption(QCommandLineOption(QStringLiteral("driver"),
                                        QStringLiteral("arp_db_sqlite 驱动路径；与 --schema 一起给出时核对 RTNODEINFO 写回"),
                                        QStringLiteral("path")));
    parser.addOption(QCommandLineOption(QStringLiteral("schema"),
                                        QStringLiteral("SQLite 结构脚本 01_schema.sql"),
                                        QStringLiteral("path")));
    // 以下选项只供自检的节点子进程使用，不列入帮助。
    const QStringList hidden = {QStringLiteral("node"), QStringLiteral("instance"),
                                QStringLiteral("name"), QStringLiteral("master-name"),
                                QStringLiteral("host-prop"), QStringLiteral("peer-prop"),
                                QStringLiteral("port-local-a"), QStringLiteral("port-peer-a"),
                                QStringLiteral("port-local-b"), QStringLiteral("port-peer-b"),
                                QStringLiteral("points"), QStringLiteral("status-file"),
                                QStringLiteral("db-config"), QStringLiteral("peer-name"),
                                QStringLiteral("bus-name")};
    for (const QString &name : hidden) {
        QCommandLineOption option(name, QStringLiteral("内部使用"), QStringLiteral("value"));
        if (name == QLatin1String("node")) {
            option = QCommandLineOption(name, QStringLiteral("内部使用：以节点身份运行"));
        }
        option.setFlags(QCommandLineOption::HiddenFromHelp);
        parser.addOption(option);
    }
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        const QByteArray text = parser.helpText().toUtf8();
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }
    if (parser.isSet(QStringLiteral("node"))) {
        return runNodeMode();
    }

    checkModifyCodec();

    QElapsedTimer budget;
    budget.start();
    QTemporaryDir tempDir;
    const QString tag = arp::standby::uniqueRunTag();
    PairRun run;
    run.program = QCoreApplication::applicationFilePath();
    run.instanceA = QStringLiteral("pair_%1_a").arg(tag);
    run.instanceB = QStringLiteral("pair_%1_b").arg(tag);
    run.statusA = QDir(tempDir.path()).filePath(QStringLiteral("node_a.json"));
    run.statusB = QDir(tempDir.path()).filePath(QStringLiteral("node_b.json"));
    run.busName = QStringLiteral("pair_%1").arg(tag);
    const QString &instanceA = run.instanceA;
    const QString &instanceB = run.instanceB;
    const QString &statusA = run.statusA;
    const QString &statusB = run.statusB;
    const QString &iniA = run.iniA;
    const QString &iniB = run.iniB;

    // 给了驱动与结构脚本时，两个节点各用一个 SQLite 库，核对判定结果写回 RTNODEINFO。
    const QString driver = parser.value(QStringLiteral("driver"));
    const QString schema = parser.value(QStringLiteral("schema"));
    const bool withDb = !driver.isEmpty() && !schema.isEmpty();
    if (withDb) {
        expectTrue(makeNodeDatabase(tempDir.path(), QStringLiteral("node_a"), driver, schema,
                                    &run.iniA)
                       && makeNodeDatabase(tempDir.path(), QStringLiteral("node_b"), driver,
                                           schema, &run.iniB),
                   "node databases created");
    }

    QProcess nodeA;
    QProcess nodeB;

    // 1. 正常选主：偏好为主的节点是主机，另一个是备机。
    const int base = startPair(&nodeA, &nodeB, run);
    if (base < 0) {
        std::fprintf(stderr, "%s: FAIL normal: node_a becomes master and node_b standby\n",
                     kProgramName);
        return 1;
    }
    // RTNODEINFO 写回：MAINSLAVESTATUS 主 1、备 2，NODESTATUS 在线 1（arp/standby/column_values.h）。
    if (withDb) {
        expectTrue(waitUntil([&]() {
            return nodeRows(iniA) == QLatin1String("1/1 2/1") && nodeRows(iniB) == QLatin1String("1/1 2/1");
        }, kWaitMs), "normal: both databases record node_a master and node_b standby");
    }

    // 改库同步：主机提交 4 批。第 4 批 120 条、每条 1000 字，超过一次增量的上限（约 200 KB），
    // 要单独成段并分块发。备机追平到版本 4，并用版本通道核对与主机一致。
    QElapsedTimer modifyClock;
    modifyClock.start();
    for (int i = 0; i < 3; ++i) {
        expectTrue(commitModify(instanceA, 5, 200), "modify: small batch queued on the master");
    }
    expectTrue(commitModify(instanceA, 120, 1000), "modify: large batch queued on the master");
    const bool modifyCaughtUp
        = waitUntil([&]() { return modifyAligned(statusA, statusB, 4, withDb); }, kWaitMs);
    const qint64 modifyMs = modifyClock.elapsed();
    if (!modifyCaughtUp) {
        printModify("node_a", statusA);
        printModify("node_b", statusB);
    }
    expectTrue(modifyCaughtUp,
               "modify: standby caught up to version 4, version channel equals the master's");
    std::printf("%s: modify catch-up %lld ms (4 versions, 135 details; standby applied %lld "
                "snapshots, master sent %lld chunks; last database write %.1f ms on the master, "
                "%.1f ms on the standby)\n",
                kProgramName, static_cast<long long>(modifyMs),
                static_cast<long long>(readStatus(statusB).snapshotsApplied),
                static_cast<long long>(readStatus(statusA).chunksSent),
                static_cast<double>(readStatus(statusA).storeLastFlushUs) / 1000.0,
                static_cast<double>(readStatus(statusB).storeLastFlushUs) / 1000.0);
    if (withDb) {
        expectDatabasesAligned(iniA, iniB, 4, 135,
                               "modify: both databases hold the same version channel and details");
    }

    // 2. 杀主机，备机在心跳超时后升主。
    nodeA.kill();
    nodeA.waitForFinished(5000);
    expectTrue(waitUntil([&]() { return readStatus(statusB).role == 1; }, kWaitMs),
               "failover: standby becomes master after the master is killed");
    if (withDb) {
        expectTrue(waitUntil([&]() { return nodeRows(iniB) == QLatin1String("0/0 1/1"); }, kWaitMs),
                   "failover: node_b's database records node_b master and node_a offline");
        std::printf("%s: RTNODEINFO after failover %s\n", kProgramName,
                    nodeRows(iniB).toUtf8().constData());
    }
    // 对端不在时新主机单独提交一批改库，版本到 5。
    expectTrue(commitModify(instanceB, 5, 200), "failover: modify batch queued on the new master");
    expectTrue(waitUntil([&]() {
        const NodeStatus b = readStatus(statusB);
        return b.modifyVersion == 5 && (!withDb || b.persistedVersion == 5);
    }, kWaitMs), "failover: the new master commits version 5 on its own");

    // 3. 恢复原主机：按非抢占粘滞主备（Sticky Master），现任主机 node_b 保持主权，
    // 重启后的原优先主 node_a 以备机加入并追平断面/改库日志，全程零双主重叠。
    QElapsedTimer overlapClock;
    overlapClock.start();
    qint64 overlapStart = -1;
    qint64 worstOverlap = 0;
    // 清除被杀前遗留的旧状态文件，避免新进程尚未写出首帧状态前读到旧进程的 role=1。
    QFile::remove(statusA);
    // 原主机重启用同一段端口：它的端口在临时端口范围以外，停掉的这几秒里不会被出站连接占走。
    startNode(&nodeA, run, base, true);
    const bool recovered = waitUntil([&]() {
        const NodeStatus a = readStatus(statusA);
        const NodeStatus b = readStatus(statusB);
        if (a.role == 1 && b.role == 1) {
            if (overlapStart < 0) {
                overlapStart = overlapClock.elapsed();
            }
        } else if (overlapStart >= 0) {
            worstOverlap = std::max(worstOverlap, overlapClock.elapsed() - overlapStart);
            overlapStart = -1;
        }
        return a.role == 2 && b.role == 1;
    }, kWaitMs);
    if (nodeA.state() == QProcess::NotRunning) {
        std::fprintf(stderr, "%s: restarted node_a exited with code %d\n", kProgramName,
                     nodeA.exitCode());
    }
    expectTrue(recovered,
               "recovery: sticky master keeps node_b master and restarted node_a joins as standby");
    expectTrue(worstOverlap == 0,
               "recovery: zero both-master overlap under sticky master");
    std::printf("%s: recovery overlap %lld ms (bound 0 ms)\n", kProgramName,
                static_cast<long long>(worstOverlap));
    // 重启的原主机先从自己的库装回版本 4（没有库时从 0 起），再从现任主机 node_b 追平到 5。
    const bool modifyRecovered
        = waitUntil([&]() { return modifyAligned(statusB, statusA, 5, withDb); }, kWaitMs);
    const qint64 modifyRecoverMs = overlapClock.elapsed();
    if (!modifyRecovered) {
        printModify("node_a", statusA);
        printModify("node_b", statusB);
    }
    expectTrue(modifyRecovered,
               "recovery: restarted node_a catches up to version 5, channels equal");
    const qint64 loaded = readStatus(statusA).loadedVersion;
    std::printf("%s: recovery modify catch-up %lld ms after restart (loaded %lld versions from "
                "the database, pulled %lld from the master)\n",
                kProgramName, static_cast<long long>(modifyRecoverMs),
                static_cast<long long>(loaded), static_cast<long long>(5 - loaded));
    if (withDb) {
        expectTrue(loaded == 4, "recovery: restarted node_a loaded 4 versions from its database");
        expectDatabasesAligned(iniA, iniB, 5, 140,
                               "recovery: both databases hold the same channel and details");
    }
    if (withDb) {
        expectTrue(waitUntil([&]() {
            return nodeRows(iniA) == QLatin1String("2/1 1/1") && nodeRows(iniB) == QLatin1String("2/1 1/1");
        }, kWaitMs), "recovery: both databases record node_a standby and node_b master");
    }

    if (withDb) {
        const NodeStatus a = readStatus(statusA);
        const NodeStatus b = readStatus(statusB);
        expectTrue(a.nodeInfoFailures == 0 && b.nodeInfoFailures == 0 && a.storeFailures == 0
                       && b.storeFailures == 0,
                   "database: no failed RTNODEINFO or modify-log writes on either node");
    }

    // 当前主机与备机：粘滞主备下恢复之后主机仍为 node_b。
    const bool aIsMaster = readStatus(statusA).role == 1;
    const QString masterInstance = aIsMaster ? instanceA : instanceB;
    const QString masterStatus = aIsMaster ? statusA : statusB;
    const QString standbyStatus = aIsMaster ? statusB : statusA;

    // 组态工具在节点运行中经统一提交入口写库：
    // 1) 写主机的库（版本 6）：主机轮询装入并同步给备机，双机内存与数据库在版本 6 一致；
    // 2) STDBY-01：直接往备机库写入虚高版本 7（模拟隔离/越权写备库）：
    //    备机轮询装入 7 并上报后，主机绝不被备机反向覆盖（主机保持版本 6），而是向备机下发
    //    全量重建快照（resetToSnapshot），同时原子覆写备机数据库回版本 6，恢复双机一致。
    if (withDb) {
        const QString masterIni = aIsMaster ? iniA : iniB;
        const QString standbyIni = aIsMaster ? iniB : iniA;
        const qint64 loadsBefore = readStatus(masterStatus).storeRuntimeLoads
            + readStatus(standbyStatus).storeRuntimeLoads;
        const qint64 resetsBefore = readStatus(standbyStatus).resetsApplied;
        qint64 version = 0;
        QElapsedTimer toolClock;
        toolClock.start();
        expectTrue(toolCommit(masterIni, QStringLiteral("修改遥测点表"), &version) && version == 6,
                   "tool: version 6 committed into the master's database");
        const bool masterSide = waitUntil(
            [&]() { return modifyAligned(masterStatus, standbyStatus, 6, true); }, kWaitMs);
        const qint64 masterSideMs = toolClock.elapsed();
        toolClock.restart();
        expectTrue(toolCommit(standbyIni, QStringLiteral("修改遥测点表"), &version) && version == 7,
                   "tool: rogue version 7 committed into the standby's database");
        const bool standbyReconciled = waitUntil(
            [&]() {
                const NodeStatus m = readStatus(masterStatus);
                const NodeStatus s = readStatus(standbyStatus);
                return m.modifyVersion == 6 && s.modifyVersion == 6 && m.persistedVersion == 6
                    && s.persistedVersion == 6 && s.checkedVersion == 6 && s.channelEqual == 1
                    && s.resetsApplied > resetsBefore
                    && (m.storeRuntimeLoads + s.storeRuntimeLoads) >= loadsBefore + 2;
            },
            kWaitMs);
        const qint64 standbyResetMs = toolClock.elapsed();
        if (!masterSide || !standbyReconciled) {
            printModify("master", masterStatus);
            printModify("standby", standbyStatus);
        }
        expectTrue(masterSide, "tool: the master loads version 6 from its database and the "
                               "standby catches up and persists it");
        expectTrue(standbyReconciled,
                   "stdby01: rogue version 7 on standby never overwrites master; master resets "
                   "standby memory and database back to authoritative version 6");
        expectDatabasesAligned(iniA, iniB, 6, 141,
                               "stdby01: both databases converge to authoritative version 6");
        std::printf("%s: tool commit & standby-reset aligned: master v6 %lld ms, rogue-standby "
                    "reset to v6 %lld ms (database read every 1000 ms)\n",
                    kProgramName, static_cast<long long>(masterSideMs),
                    static_cast<long long>(standbyResetMs));
    }

    // 4. 双网单断：在当前主机上切断 A 平面，角色不变；恢复后角色仍不变。
    expectTrue(sendNodeCommand(masterInstance.toStdString(), PairCommandCutA),
               "single cut: command queued on the master");
    QThread::msleep(3000);
    const NodeStatus cutMaster = readStatus(masterStatus);
    const NodeStatus cutStandby = readStatus(standbyStatus);
    expectTrue(cutMaster.role == 1 && cutStandby.role == 2,
               "single cut: roles unchanged with plane B still up");
    expectTrue(cutMaster.localCard1 == 0 && cutMaster.localCard2 == 1,
               "single cut: master reports plane A down and plane B up");
    expectTrue(sendNodeCommand(masterInstance.toStdString(), PairCommandConnectA),
               "single cut: plane A reconnected");
    QThread::msleep(2000);
    expectTrue(readStatus(masterStatus).role == 1 && readStatus(standbyStatus).role == 2,
               "single cut: roles unchanged after plane A is back");

    // 5. 断面同步：当前主机写入，备机上的滞后在上限内。
    if (budget.elapsed() < kBudgetMs) {
        const QString standbyInstance = aIsMaster ? instanceB : instanceA;
        scenarioSync(masterInstance.toStdString(), standbyInstance.toStdString());
    }

    stopNode(&nodeA, instanceA);
    stopNode(&nodeB, instanceB);
    expectTrue(segmentReleased(instanceA) && segmentReleased(instanceB),
               "cleanup: both nodes released their realtime segments");

    // 6. 共用同一中心配置库场景（--db-config 指向同一 SQLite 库）：
    //    外部组态工具以交错亚秒间隔连续提交 v1..v4（覆盖备机比主机先轮询到 N+1 的竞态窗口），
    //    主机必须先无节流读库跟上新版本，严禁误发重建块 R 清空共享库新提交的改库记录。
    if (withDb && budget.elapsed() < kBudgetMs) {
        QString sharedIni;
        expectTrue(makeNodeDatabase(tempDir.path(), QStringLiteral("shared_center"), driver, schema,
                                    &sharedIni),
                   "shared-db: center database created");
        QFile::remove(statusA);
        QFile::remove(statusB);
        PairRun sharedRun = run;
        sharedRun.iniA = sharedIni;
        sharedRun.iniB = sharedIni;
        const int sharedBase = startPair(&nodeA, &nodeB, sharedRun);
        expectTrue(sharedBase >= 0, "shared-db: pair started against identical central database");
        if (sharedBase >= 0) {
            const int gapsMs[4] = { 130, 290, 470, 610 };
            for (int step = 1; step <= 4; ++step) {
                QThread::msleep(gapsMs[step - 1]);
                qint64 ver = 0;
                expectTrue(toolCommit(sharedIni,
                                      QStringLiteral("共享中心库改库 %1").arg(step), &ver)
                               && ver == step,
                           "shared-db: external tool committed monotonic version");
            }
            const bool sharedAligned = waitUntil(
                [&]() { return modifyAligned(statusA, statusB, 4, true); }, kWaitMs);
            if (!sharedAligned) {
                printModify("shared_a", statusA);
                printModify("shared_b", statusB);
            }
            const NodeStatus sa = readStatus(statusA);
            const NodeStatus sb = readStatus(statusB);
            expectTrue(sharedAligned && sa.resetsSent == 0 && sb.resetsSent == 0
                           && sa.resetsApplied == 0 && sb.resetsApplied == 0,
                       "shared-db: zero reset snapshots sent/applied and zero shared rows wiped");
            expectDatabasesAligned(sharedIni, sharedIni, 4, 4,
                                   "shared-db: all 4 committed versions preserved intact");
            stopNode(&nodeA, instanceA);
            stopNode(&nodeB, instanceB);
            expectTrue(segmentReleased(instanceA) && segmentReleased(instanceB),
                       "shared-db: segments released");
        }
    }

    if (budget.elapsed() >= kBudgetMs) {
        std::fprintf(stderr, "%s: exceeded the %d ms budget\n", kProgramName, kBudgetMs);
        return 1;
    }
    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}
