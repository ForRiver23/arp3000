#include "arp/dbsync/memory_channel.h"
#include "arp/dbsync/sync_engine.h"
#include "arp/core/cli.h"

#include <iostream>

#include <QDateTime>
#include <QStringList>

namespace {

using arp::dbsync::CfgModifyIndexRow;
using arp::dbsync::ChannelEndpoint;
using arp::dbsync::DbModifyVersionRow;
using arp::dbsync::IDbModifyVersionChannel;
using arp::dbsync::MemoryVersionChannel;
using arp::dbsync::NodeRoleRecord;
using arp::dbsync::OptInt;
using arp::dbsync::SyncEngine;
using arp::dbsync::SyncReport;
using arp::dbsync::VersionChannelSnapshot;
using arp::dbsync::kHostSlavePropHost;
using arp::dbsync::kHostSlavePropSlave;
using arp::dbsync::kMainSlaveStatusMain;
using arp::dbsync::kMainSlaveStatusSlave;
using arp::dbsync::kModifyContentMax;
using arp::dbsync::kModifyFlagIdle;
using arp::dbsync::kModifyFlagPending;
using arp::dbsync::kModifyResultSuccess;
using arp::dbsync::kSyncAlreadyAligned;
using arp::dbsync::kSyncCaughtUp;
using arp::dbsync::kSyncDeferred;
using arp::dbsync::kSyncRefused;
using arp::dbsync::versionChannelsEqual;

QString zh(const char* text)
{
    return QString::fromUtf8(text);
}

class Check {
public:
    void expect(bool ok, const QString& message)
    {
        if (!ok) {
            m_errors.append(message);
        }
    }

    int finish() const
    {
        for (int i = 0; i < m_errors.size(); ++i) {
            std::cerr << m_errors.at(i).toUtf8().constData() << std::endl;
        }
        if (m_errors.isEmpty()) {
            std::cout << "memory sync ok" << std::endl;
            return 0;
        }
        return 1;
    }

private:
    QStringList m_errors;
};

QDateTime utc(int year, int month, int day, int hour, int minute, int second)
{
    return QDateTime(QDate(year, month, day), QTime(hour, minute, second), Qt::UTC);
}

CfgModifyIndexRow makeIndex(qint64 id, qint64 indexId, const QDateTime& when, const char* content)
{
    CfgModifyIndexRow row;
    row.id = id;
    row.indexId = indexId;
    row.modifyTime = when;
    row.modifyContent = QString::fromLatin1(content);
    row.saveHistory = 1;
    row.modifyUser = QString::fromLatin1("cfg");
    row.saveUser = QString::fromLatin1("cfg");
    row.indexType = 1;
    return row;
}

DbModifyVersionRow makeVersion(qint64 id, int flag, const QDateTime& version, bool hasResult, int result)
{
    DbModifyVersionRow row;
    row.id = id;
    row.modifyFlag = OptInt::of(flag);
    row.dbVersion = version;
    if (hasResult) {
        row.modifyResult = OptInt::of(result);
    }
    return row;
}

NodeRoleRecord makeRole(qint64 id, int prop, bool hasStatus, int status)
{
    NodeRoleRecord row;
    row.nodeId = id;
    row.hostSlaveProp = prop;
    if (hasStatus) {
        row.mainSlaveStatus = OptInt::of(status);
    }
    return row;
}

ChannelEndpoint endpoint(qint64 id, IDbModifyVersionChannel* channel)
{
    ChannelEndpoint out;
    out.nodeId = id;
    out.channel = channel;
    return out;
}

bool load(MemoryVersionChannel* channel, const VersionChannelSnapshot& snapshot, Check* check)
{
    QString error;
    if (!channel->setSnapshot(snapshot, &error)) {
        check->expect(false, error);
        return false;
    }
    return true;
}

void expectReason(Check* check, const QString& actual, const char* expected)
{
    const QString want = zh(expected);
    check->expect(actual == want, zh("实际原因: ") + actual + zh(" ；期望: ") + want);
}

void catchUp(Check* check)
{
    const QDateTime t1 = utc(2026, 1, 1, 0, 0, 0);
    const QDateTime t2 = utc(2026, 1, 2, 0, 0, 0);
    MemoryVersionChannel primary(11);
    MemoryVersionChannel standby(12);

    VersionChannelSnapshot primarySnap;
    primarySnap.versions.append(makeVersion(1, kModifyFlagPending, t2, true, kModifyResultSuccess));
    primarySnap.indexes.append(makeIndex(1, 10, t1, "cfg-a"));
    primarySnap.indexes.append(makeIndex(2, 11, t2, "cfg-b"));

    VersionChannelSnapshot standbySnap;
    standbySnap.versions.append(makeVersion(1, kModifyFlagIdle, t1, true, kModifyResultSuccess));
    standbySnap.indexes.append(makeIndex(1, 10, t1, "cfg-a"));

    if (!load(&primary, primarySnap, check) || !load(&standby, standbySnap, check)) {
        return;
    }
    const int primaryRev = primary.revision();
    const int standbyRev = standby.revision();
    const VersionChannelSnapshot primaryBefore = primary.read();

    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(11, kHostSlavePropHost, true, kMainSlaveStatusMain));
    nodes.append(makeRole(12, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(11, &primary));
    ends.append(endpoint(12, &standby));

    SyncEngine engine;
    const SyncReport report = engine.run(nodes, ends);
    std::cout << "追平: " << report.reason.toUtf8().constData() << std::endl;
    check->expect(report.decision == kSyncCaughtUp, zh("追平决策不对"));
    check->expect(report.primaryNodeId == 11, zh("主库节点不对"));
    expectReason(check, report.reason, "备库落后，按主库版本通道追平");
    check->expect(report.standbys.size() == 1, zh("备库结果数量不对"));
    if (!report.standbys.isEmpty()) {
        check->expect(report.standbys.at(0).nodeId == 12, zh("备库节点不对"));
        check->expect(report.standbys.at(0).copiedIndexCount == 2, zh("追平索引条数不对"));
        check->expect(report.standbys.at(0).discardedIndexIds.isEmpty(), zh("落后追平不应丢弃索引"));
    }
    check->expect(primary.revision() == primaryRev, zh("追平时主库被写入"));
    check->expect(standby.revision() == standbyRev + 1, zh("追平时备库未写入"));
    check->expect(versionChannelsEqual(primary.read(), primaryBefore), zh("追平时主库内容变化"));
    check->expect(versionChannelsEqual(primary.read(), standby.read()), zh("备库未追平到主库版本通道"));
    check->expect(engine.lastReason() == report.reason, zh("追平原因没有留下"));

    const int standbyAfter = standby.revision();
    const SyncReport again = engine.run(nodes, ends);
    std::cout << "一致: " << again.reason.toUtf8().constData() << std::endl;
    check->expect(again.decision == kSyncAlreadyAligned, zh("第二次应为已一致"));
    expectReason(check, again.reason, "已一致");
    check->expect(standby.revision() == standbyAfter, zh("已一致时不应再写备库"));
    check->expect(primary.revision() == primaryRev, zh("已一致时不应写主库"));
}

void runtimeStatusWins(Check* check)
{
    const QDateTime t1 = utc(2026, 2, 1, 0, 0, 0);
    const QDateTime t2 = utc(2026, 2, 2, 0, 0, 0);
    MemoryVersionChannel runningMain(61);
    MemoryVersionChannel runningSlave(62);

    VersionChannelSnapshot mainSnap;
    mainSnap.versions.append(makeVersion(1, kModifyFlagPending, t2, true, kModifyResultSuccess));
    mainSnap.indexes.append(makeIndex(1, 20, t2, "cfg-run"));
    VersionChannelSnapshot slaveSnap;
    slaveSnap.versions.append(makeVersion(1, kModifyFlagIdle, t1, true, kModifyResultSuccess));
    slaveSnap.indexes.append(makeIndex(1, 19, t1, "cfg-old"));
    if (!load(&runningMain, mainSnap, check) || !load(&runningSlave, slaveSnap, check)) {
        return;
    }
    const int mainRev = runningMain.revision();

    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(61, kHostSlavePropSlave, true, kMainSlaveStatusMain));
    nodes.append(makeRole(62, kHostSlavePropHost, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(61, &runningMain));
    ends.append(endpoint(62, &runningSlave));

    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncCaughtUp, zh("运行状态优先时未追平"));
    check->expect(report.primaryNodeId == 61, zh("运行主没有压过配置属性"));
    check->expect(runningMain.revision() == mainRev, zh("运行主被回写"));
    check->expect(versionChannelsEqual(runningMain.read(), runningSlave.read()), zh("运行备未按运行主追平"));
}

void standbyAhead(Check* check)
{
    const QDateTime t2 = utc(2026, 3, 2, 0, 0, 0);
    const QDateTime t3 = utc(2026, 3, 3, 0, 0, 0);
    MemoryVersionChannel primary(31);
    MemoryVersionChannel standby(32);

    VersionChannelSnapshot primarySnap;
    primarySnap.versions.append(makeVersion(1, kModifyFlagIdle, t2, true, kModifyResultSuccess));
    primarySnap.indexes.append(makeIndex(1, 10, t2, "cfg-a"));
    VersionChannelSnapshot standbySnap;
    standbySnap.versions.append(makeVersion(1, kModifyFlagIdle, t3, true, kModifyResultSuccess));
    standbySnap.indexes.append(makeIndex(1, 10, t2, "cfg-a"));
    standbySnap.indexes.append(makeIndex(3, 12, t3, "cfg-c"));
    if (!load(&primary, primarySnap, check) || !load(&standby, standbySnap, check)) {
        return;
    }
    const int primaryRev = primary.revision();
    const VersionChannelSnapshot primaryBefore = primary.read();

    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(31, kHostSlavePropHost, true, kMainSlaveStatusMain));
    nodes.append(makeRole(32, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(31, &primary));
    ends.append(endpoint(32, &standby));

    const SyncReport report = SyncEngine().run(nodes, ends);
    std::cout << "超前: " << report.reason.toUtf8().constData() << std::endl;
    check->expect(report.decision == kSyncCaughtUp, zh("超前时没有按主库回退备库"));
    expectReason(check, report.reason, "备库超前，主库优先，不回写主库，备库按主库版本通道回退");
    check->expect(primary.revision() == primaryRev, zh("超前时主库被写入"));
    check->expect(versionChannelsEqual(primary.read(), primaryBefore), zh("超前时主库内容变化"));
    check->expect(versionChannelsEqual(primary.read(), standby.read()), zh("超前后备库未回到主库"));
    check->expect(!report.standbys.isEmpty() && report.standbys.at(0).discardedIndexIds.contains(12),
                  zh("超前索引没有留下"));
}

void dualMain(Check* check)
{
    const QDateTime t1 = utc(2026, 4, 1, 0, 0, 0);
    const QDateTime t2 = utc(2026, 4, 2, 0, 0, 0);
    MemoryVersionChannel left(21);
    MemoryVersionChannel right(22);
    VersionChannelSnapshot leftSnap;
    leftSnap.versions.append(makeVersion(1, kModifyFlagIdle, t1, true, kModifyResultSuccess));
    leftSnap.indexes.append(makeIndex(1, 1, t1, "cfg-l"));
    VersionChannelSnapshot rightSnap;
    rightSnap.versions.append(makeVersion(1, kModifyFlagIdle, t2, true, kModifyResultSuccess));
    rightSnap.indexes.append(makeIndex(1, 2, t2, "cfg-r"));
    if (!load(&left, leftSnap, check) || !load(&right, rightSnap, check)) {
        return;
    }
    const int leftRev = left.revision();
    const int rightRev = right.revision();
    const VersionChannelSnapshot leftBefore = left.read();
    const VersionChannelSnapshot rightBefore = right.read();

    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(21, kHostSlavePropHost, true, kMainSlaveStatusMain));
    nodes.append(makeRole(22, kHostSlavePropSlave, true, kMainSlaveStatusMain));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(21, &left));
    ends.append(endpoint(22, &right));

    SyncEngine engine;
    const SyncReport report = engine.run(nodes, ends);
    std::cout << "双主: " << report.reason.toUtf8().constData() << std::endl;
    check->expect(report.decision == kSyncRefused, zh("双主没有拒绝"));
    expectReason(check, report.reason, "双主，拒绝同步。节点 21,22 同时为主");
    check->expect(report.standbys.isEmpty(), zh("双主不应产生备库写入结果"));
    check->expect(engine.lastReason() == report.reason, zh("双主原因没有留下"));
    check->expect(left.revision() == leftRev && right.revision() == rightRev, zh("双主时改写了版本通道"));
    check->expect(versionChannelsEqual(left.read(), leftBefore), zh("双主时左侧变化"));
    check->expect(versionChannelsEqual(right.read(), rightBefore), zh("双主时右侧变化"));
}

void deferWhileOpen(Check* check)
{
    const QDateTime t1 = utc(2026, 5, 1, 0, 0, 0);
    const QDateTime t2 = utc(2026, 5, 2, 0, 0, 0);
    MemoryVersionChannel primary(41);
    MemoryVersionChannel standby(42);
    VersionChannelSnapshot primarySnap;
    primarySnap.versions.append(makeVersion(1, kModifyFlagPending, t2, false, 0));
    primarySnap.indexes.append(makeIndex(1, 30, t2, "cfg-open"));
    VersionChannelSnapshot standbySnap;
    standbySnap.versions.append(makeVersion(1, kModifyFlagIdle, t1, true, kModifyResultSuccess));
    if (!load(&primary, primarySnap, check) || !load(&standby, standbySnap, check)) {
        return;
    }
    const int primaryRev = primary.revision();
    const int standbyRev = standby.revision();

    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(41, kHostSlavePropHost, true, kMainSlaveStatusMain));
    nodes.append(makeRole(42, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(41, &primary));
    ends.append(endpoint(42, &standby));

    const SyncReport report = SyncEngine().run(nodes, ends);
    std::cout << "未完成: " << report.reason.toUtf8().constData() << std::endl;
    check->expect(report.decision == kSyncDeferred, zh("未完成修改不应同步"));
    expectReason(check, report.reason, "主库 DBMODIFYVERSION.ID=1 修改未完成，暂不同步");
    check->expect(primary.revision() == primaryRev && standby.revision() == standbyRev, zh("未完成时改写了通道"));
}

void noPrimary(Check* check)
{
    MemoryVersionChannel a(71);
    MemoryVersionChannel b(72);
    VersionChannelSnapshot snap;
    snap.versions.append(makeVersion(1, kModifyFlagIdle, utc(2026, 6, 1, 0, 0, 0), true, kModifyResultSuccess));
    if (!load(&a, snap, check) || !load(&b, snap, check)) {
        return;
    }
    const int revA = a.revision();
    const int revB = b.revision();
    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(71, kHostSlavePropHost, true, kMainSlaveStatusSlave));
    nodes.append(makeRole(72, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(71, &a));
    ends.append(endpoint(72, &b));
    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncRefused, zh("无主库时应拒绝"));
    expectReason(check, report.reason, "无主库，拒绝同步");
    check->expect(a.revision() == revA && b.revision() == revB, zh("无主库时改写了通道"));
}

void noStandby(Check* check)
{
    MemoryVersionChannel only(81);
    VersionChannelSnapshot snap;
    snap.versions.append(makeVersion(1, kModifyFlagIdle, utc(2026, 6, 2, 0, 0, 0), true, kModifyResultSuccess));
    if (!load(&only, snap, check)) {
        return;
    }
    const int rev = only.revision();
    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(81, kHostSlavePropHost, true, kMainSlaveStatusMain));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(81, &only));
    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncRefused, zh("无备库时应拒绝"));
    expectReason(check, report.reason, "无备库，拒绝同步");
    check->expect(only.revision() == rev, zh("无备库时改写了通道"));
}

void propFallback(Check* check)
{
    const QDateTime t1 = utc(2026, 7, 1, 0, 0, 0);
    const QDateTime t2 = utc(2026, 7, 2, 0, 0, 0);
    MemoryVersionChannel primary(51);
    MemoryVersionChannel standby(52);
    VersionChannelSnapshot primarySnap;
    primarySnap.versions.append(makeVersion(1, kModifyFlagIdle, t2, true, kModifyResultSuccess));
    primarySnap.indexes.append(makeIndex(1, 40, t2, "cfg-p"));
    VersionChannelSnapshot standbySnap;
    standbySnap.versions.append(makeVersion(1, kModifyFlagIdle, t1, true, kModifyResultSuccess));
    if (!load(&primary, primarySnap, check) || !load(&standby, standbySnap, check)) {
        return;
    }
    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(51, kHostSlavePropHost, false, 0));
    nodes.append(makeRole(52, kHostSlavePropSlave, false, 0));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(51, &primary));
    ends.append(endpoint(52, &standby));
    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncCaughtUp, zh("配置属性回退时未追平"));
    check->expect(report.primaryNodeId == 51, zh("空运行状态时没有用 HOSTSLAVEPROP"));
    check->expect(versionChannelsEqual(primary.read(), standby.read()), zh("配置属性回退后备库不一致"));
}

void unknownStatus(Check* check)
{
    MemoryVersionChannel a(73);
    MemoryVersionChannel b(74);
    VersionChannelSnapshot snap;
    snap.versions.append(makeVersion(1, kModifyFlagIdle, utc(2026, 8, 1, 0, 0, 0), true, kModifyResultSuccess));
    if (!load(&a, snap, check) || !load(&b, snap, check)) {
        return;
    }
    const int revA = a.revision();
    const int revB = b.revision();
    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(73, kHostSlavePropHost, true, 9));
    nodes.append(makeRole(74, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(73, &a));
    ends.append(endpoint(74, &b));
    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncRefused, zh("无法判定时应拒绝"));
    expectReason(check, report.reason, "节点 73 的 MAINSLAVESTATUS=9 无法对应主或备，拒绝同步");
    check->expect(a.revision() == revA && b.revision() == revB, zh("无法判定时改写了通道"));
}

void sharedChannel(Check* check)
{
    MemoryVersionChannel only(91);
    VersionChannelSnapshot snap;
    snap.versions.append(makeVersion(1, kModifyFlagIdle, utc(2026, 9, 1, 0, 0, 0), true, kModifyResultSuccess));
    if (!load(&only, snap, check)) {
        return;
    }
    const int rev = only.revision();
    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(91, kHostSlavePropHost, true, kMainSlaveStatusMain));
    nodes.append(makeRole(92, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(91, &only));
    ends.append(endpoint(92, &only));
    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncRefused, zh("共用通道时应拒绝"));
    expectReason(check, report.reason, "两个节点共用同一个版本通道对象，拒绝同步");
    check->expect(only.revision() == rev, zh("共用通道时发生写入"));
}

class ScriptedChannel : public IDbModifyVersionChannel {
public:
    VersionChannelSnapshot snapshot;
    int writes;

    ScriptedChannel()
        : writes(0)
    {
    }

    VersionChannelSnapshot read() const override
    {
        return snapshot;
    }

    bool replaceWith(const VersionChannelSnapshot&, QString*) override
    {
        ++writes;
        return true;
    }
};

void rejectOversize(Check* check)
{
    ScriptedChannel primary;
    ScriptedChannel standby;
    primary.snapshot.versions.append(
        makeVersion(1, kModifyFlagIdle, utc(2026, 10, 1, 0, 0, 0), true, kModifyResultSuccess));
    CfgModifyIndexRow row = makeIndex(1, 50, utc(2026, 10, 1, 0, 0, 0), "cfg");
    row.modifyContent = QString(kModifyContentMax + 1, QLatin1Char('a'));
    primary.snapshot.indexes.append(row);

    QVector<NodeRoleRecord> nodes;
    nodes.append(makeRole(101, kHostSlavePropHost, true, kMainSlaveStatusMain));
    nodes.append(makeRole(102, kHostSlavePropSlave, true, kMainSlaveStatusSlave));
    QVector<ChannelEndpoint> ends;
    ends.append(endpoint(101, &primary));
    ends.append(endpoint(102, &standby));
    const SyncReport report = SyncEngine().run(nodes, ends);
    check->expect(report.decision == kSyncRefused, zh("超长索引应拒绝"));
    expectReason(check, report.reason, "CFGMODIFYINDEXLOG.ID=1 的 MODIFYCONTENT 超过 80");
    check->expect(primary.writes == 0 && standby.writes == 0, zh("超长时不应写入通道"));
}

} // namespace

int main(int argc, char *argv[])
{
    arp::core::Cli cli("arp_dbsync_memory_check", "用法：arp_dbsync_memory_check [选项]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    Check check;
    catchUp(&check);
    runtimeStatusWins(&check);
    standbyAhead(&check);
    dualMain(&check);
    deferWhileOpen(&check);
    noPrimary(&check);
    noStandby(&check);
    propFallback(&check);
    unknownStatus(&check);
    sharedChannel(&check);
    rejectOversize(&check);
    return check.finish();
}
