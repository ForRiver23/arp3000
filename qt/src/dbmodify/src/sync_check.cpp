#if (defined(_MSC_VER) && _MSVC_LANG > 201402L) || (!defined(_MSC_VER) && (__cplusplus < 201103L || __cplusplus >= 201402L))
#error "arp_dbmodify must be compiled as C++11"
#endif

#include "arp/dbmodify/dbmodifyserver.h"
#include "arp/core/cli.h"

#include <QDate>
#include <QDateTime>
#include <QTime>

#include <cstdio>

namespace {

int g_failures = 0;

void expect(bool cond, const char* text) {
    if (!cond) {
        std::fprintf(stderr, "FAIL %s\n", text);
        ++g_failures;
    }
}

using arp::dbmodify::ApplyResult;
using arp::dbmodify::CfgModifyIndexLogRow;
using arp::dbmodify::CfgModifyLogRow;
using arp::dbmodify::CommitResult;
using arp::dbmodify::DbModifyServer;
using arp::dbmodify::Nullable;
using arp::dbmodify::OnlineModifyBatch;
using arp::dbmodify::OnlineModifyItem;
using arp::dbmodify::RtModifyOnlineRow;
using arp::dbmodify::SyncResult;
using arp::dbmodify::TableModifyTimeRow;
using arp::dbmodify::VersionSyncSnapshot;
using arp::dbmodify::kDbModifyFlagPublished;
using arp::dbmodify::kDbModifyResultSuccess;

QDateTime at(int hour, int minute, int second, int msec) {
    return QDateTime(QDate(2024, 6, 1), QTime(hour, minute, second, msec), Qt::LocalTime);
}

QString clockText(const QDateTime& value) {
    return value.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

OnlineModifyItem item(qint64 tableType, qint64 tableId, const char* tableName, qint64 recordId) {
    OnlineModifyItem row;
    row.tableType = tableType;
    row.tableId = tableId;
    if (tableName != 0 && tableName[0] != '\0') {
        row.tableName = Nullable<QString>::from(QString::fromLatin1(tableName));
    }
    row.recordId = recordId;
    row.modifyType = 2;
    row.dbType = 1;
    row.contentBefore = Nullable<QString>::from(QStringLiteral("0"));
    row.contentAfter = Nullable<QString>::from(QStringLiteral("1"));
    return row;
}

OnlineModifyBatch batchWith(const QDateTime& when, bool withTime) {
    OnlineModifyBatch batch;
    batch.saveHistory = 1;
    batch.modifyUser = QStringLiteral("operator");
    batch.saveUser = QStringLiteral("saver");
    batch.indexType = 4;
    batch.modifyContent = Nullable<QString>::from(QStringLiteral("online modify"));
    if (withTime) {
        batch.modifyTime = Nullable<QDateTime>::from(when);
    }
    return batch;
}

bool sameClock(const QDateTime& left, const QDateTime& right) {
    return clockText(left) == clockText(right);
}

const TableModifyTimeRow* findTable(const SyncResult& synced, qint64 tableId) {
    const QVector<TableModifyTimeRow>& rows = synced.snapshot.tableModifyTimes;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).tableId == tableId) {
            return &rows.at(i);
        }
    }
    return 0;
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::Cli cli("arp_dbmodify_sync_check", "用法：arp_dbmodify_sync_check [选项]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    DbModifyServer server;
    expect(server.currentVersion() == 0, "empty version is 0");

    OnlineModifyBatch emptyBatch = batchWith(at(12, 0, 0, 0), true);
    CommitResult emptyCommit = server.commit(emptyBatch);
    expect(!emptyCommit.ok, "empty batch is rejected");
    expect(server.currentVersion() == 0, "rejected batch does not advance version");

    OnlineModifyBatch nameless = batchWith(at(12, 0, 0, 0), true);
    nameless.modifyUser.clear();
    nameless.items.push_back(item(7, 100, "", 10));
    expect(!server.commit(nameless).ok, "empty MODIFYUSER is rejected");

    OnlineModifyBatch tooLong = batchWith(at(12, 0, 0, 0), true);
    tooLong.modifyContent = Nullable<QString>::from(QString(81, QChar('a')));
    tooLong.items.push_back(item(7, 100, "RTDIGITAL", 10));
    expect(!server.commit(tooLong).ok, "MODIFYCONTENT longer than 80 is rejected");
    expect(server.currentVersion() == 0, "invalid text does not advance version");

    OnlineModifyBatch partial = batchWith(at(12, 0, 0, 0), true);
    partial.items.push_back(item(7, 100, "RTDIGITAL", 10));
    OnlineModifyItem badName = item(8, 200, "RTANALOG", 11);
    badName.tableName = Nullable<QString>::from(QString(81, QChar('b')));
    partial.items.push_back(badName);
    expect(!server.commit(partial).ok, "second item keeps the batch atomic");
    SyncResult stillEmpty = server.syncAfter(0);
    expect(stillEmpty.ok, "sync empty server");
    expect(stillEmpty.snapshot.indexLogs.isEmpty(), "atomic failure writes no index");
    expect(stillEmpty.snapshot.onlineRows.isEmpty(), "atomic failure writes no online row");
    expect(stillEmpty.snapshot.dbModifyVersion.isNull, "atomic failure writes no version row");

    OnlineModifyBatch first = batchWith(at(12, 30, 45, 123), true);
    first.modifyContent = Nullable<QString>::null();
    OnlineModifyItem firstItem = item(7, 100, "", 10);
    firstItem.contentBefore = Nullable<QString>::null();
    firstItem.contentAfter = Nullable<QString>::from(QString());
    firstItem.res = Nullable<QString>::null();
    first.items.push_back(firstItem);
    CommitResult firstCommit = server.commit(first);
    expect(firstCommit.ok && firstCommit.version == 1, "first version is 1");
    expect(server.currentVersion() == 1, "current version is 1");

    SyncResult all = server.syncAfter(0);
    expect(all.ok && all.snapshot.currentVersion == 1, "full sync current version");
    expect(all.snapshot.indexLogs.size() == 1, "one index log");
    expect(all.snapshot.modifyLogs.size() == 1, "one detail log");
    expect(all.snapshot.onlineRows.size() == 1, "one online row");
    const CfgModifyIndexLogRow& index = all.snapshot.indexLogs.at(0);
    expect(index.id == 1 && index.indexId == 1, "index id follows the version");
    expect(index.modifyContent.isNull, "null MODIFYCONTENT stays null");
    expect(index.modifyUser == QStringLiteral("operator"), "MODIFYUSER stored");
    expect(index.saveUser == QStringLiteral("saver"), "SAVEUSER stored");
    expect(index.saveHistory == 1 && index.indexType == 4, "index numbers stored");
    expect(sameClock(index.modifyTime, at(12, 30, 45, 0)), "MODIFYTIME truncated to seconds");
    const CfgModifyLogRow& detail = all.snapshot.modifyLogs.at(0);
    expect(detail.indexId == 1 && detail.tableType == 7 && detail.recordId == 10, "detail keys");
    expect(detail.contentBefore.isNull && detail.contentAfter.isNull && detail.res.isNull,
           "empty optional strings become null");
    const RtModifyOnlineRow& online = all.snapshot.onlineRows.at(0);
    expect(online.id == 1 && online.updateDbVersion == 1, "online version column");
    expect(online.tableType == 7 && online.recordId == 10, "online record");
    expect(online.tableName.isNull, "null TABLENAME stays null");
    expect(online.modifyType == 2 && online.dbType == 1, "online numbers stored");
    expect(!online.modifyTime.isNull && sameClock(online.modifyTime.value, at(12, 30, 45, 0)),
           "online MODIFYTIME");
    expect(!all.snapshot.dbModifyVersion.isNull, "version row exists");
    expect(all.snapshot.dbModifyVersion.value.id == 1, "single DBMODIFYVERSION id");
    expect(!all.snapshot.dbModifyVersion.value.modifyFlag.isNull &&
               all.snapshot.dbModifyVersion.value.modifyFlag.value == kDbModifyFlagPublished,
           "MODIFYFLAG published");
    expect(!all.snapshot.dbModifyVersion.value.modifyResult.isNull &&
               all.snapshot.dbModifyVersion.value.modifyResult.value == kDbModifyResultSuccess,
           "MODIFYRESULT success");
    expect(!all.snapshot.dbModifyVersion.value.dbVersion.isNull &&
               sameClock(all.snapshot.dbModifyVersion.value.dbVersion.value, at(12, 30, 45, 0)),
           "DBVERSION time");
    const TableModifyTimeRow* table100 = findTable(all, 100);
    expect(table100 != 0 && table100->tableName.isNull, "table time keeps null name");
    expect(table100 != 0 && !table100->modifyTime.isNull &&
               sameClock(table100->modifyTime.value, at(12, 30, 45, 0)),
           "table time stored");

    OnlineModifyBatch second = batchWith(at(12, 31, 0, 0), true);
    second.modifyContent = Nullable<QString>::from(QString(80, QChar(0x6D4B)));
    second.items.push_back(item(7, 100, "RTDIGITAL", 10));
    second.items.push_back(item(8, 200, "RTANALOG", 11));
    CommitResult secondCommit = server.commit(second);
    expect(secondCommit.ok && secondCommit.version == 2, "second version is 2");

    OnlineModifyBatch overflow = batchWith(at(12, 32, 0, 0), true);
    overflow.modifyContent = Nullable<QString>::from(QString(81, QChar(0x6D4B)));
    overflow.items.push_back(item(7, 100, "RTDIGITAL", 12));
    expect(!server.commit(overflow).ok, "81 characters are rejected");
    expect(server.currentVersion() == 2, "failed follow-up keeps version 2");

    SyncResult delta = server.syncAfter(1);
    expect(delta.ok && delta.snapshot.currentVersion == 2, "delta current version");
    expect(delta.snapshot.indexLogs.size() == 1 && delta.snapshot.indexLogs.at(0).indexId == 2,
           "delta index is version 2");
    expect(delta.snapshot.indexLogs.at(0).modifyContent.value.length() == 80,
           "80 characters fit MODIFYCONTENT");
    expect(delta.snapshot.modifyLogs.size() == 2, "delta has two details");
    expect(delta.snapshot.onlineRows.size() == 2, "delta has two online rows");
    expect(delta.snapshot.onlineRows.at(0).updateDbVersion == 2 &&
               delta.snapshot.onlineRows.at(1).updateDbVersion == 2,
           "both online rows share the version");
    expect(delta.snapshot.onlineRows.at(0).id == 2 && delta.snapshot.onlineRows.at(1).id == 3,
           "online ids keep growing");
    expect(findTable(delta, 100) != 0 && findTable(delta, 200) != 0, "full table time set");
    expect(findTable(delta, 100)->tableName.value == QStringLiteral("RTDIGITAL"),
           "later name fills TABLEMODIFYTIME");
    expect(sameClock(findTable(delta, 100)->modifyTime.value, at(12, 31, 0, 0)),
           "table time moves forward");
    expect(sameClock(delta.snapshot.dbModifyVersion.value.dbVersion.value, at(12, 31, 0, 0)),
           "DBVERSION moves to the latest batch");

    SyncResult caughtUp = server.syncAfter(2);
    expect(caughtUp.ok && caughtUp.snapshot.onlineRows.isEmpty(), "caught up has no logs");
    expect(caughtUp.snapshot.indexLogs.isEmpty() && caughtUp.snapshot.modifyLogs.isEmpty(),
           "caught up has no config logs");
    expect(caughtUp.snapshot.currentVersion == 2, "caught up reports current version");
    expect(!server.syncAfter(-1).ok, "negative version is rejected");
    expect(!server.syncAfter(3).ok, "future version is rejected");

    DbModifyServer replica;
    ApplyResult applied = replica.applySync(all.snapshot);
    expect(applied.ok && applied.version == 1, "replica applies the first snapshot");
    expect(replica.currentVersion() == 1, "replica version is 1");
    ApplyResult appliedDelta = replica.applySync(delta.snapshot);
    expect(appliedDelta.ok && replica.currentVersion() == 2, "replica catches version 2");
    SyncResult replicaFull = replica.syncAfter(0);
    expect(replicaFull.snapshot.indexLogs.size() == 2, "replica keeps both index logs");
    expect(replicaFull.snapshot.modifyLogs.size() == 3, "replica keeps three details");
    expect(replicaFull.snapshot.onlineRows.size() == 3, "replica keeps three online rows");
    expect(replicaFull.snapshot.onlineRows.at(2).tableName.value == QStringLiteral("RTANALOG"),
           "replica stores the second table name");
    expect(replicaFull.snapshot.modifyLogs.at(2).recordId == 11, "replica stores the record id");

    ApplyResult refresh = replica.applySync(caughtUp.snapshot);
    expect(refresh.ok && replica.currentVersion() == 2, "caught-up snapshot refreshes in place");

    DbModifyServer untouched;
    VersionSyncSnapshot gap = server.syncAfter(0).snapshot;
    QVector<RtModifyOnlineRow> keptOnline;
    for (int i = 0; i < gap.onlineRows.size(); ++i) {
        if (gap.onlineRows.at(i).updateDbVersion != 1) {
            keptOnline.push_back(gap.onlineRows.at(i));
        }
    }
    gap.onlineRows = keptOnline;
    expect(!untouched.applySync(gap).ok, "a version gap is rejected");
    expect(untouched.currentVersion() == 0, "rejected apply does not change version");
    expect(untouched.syncAfter(0).snapshot.onlineRows.isEmpty(), "rejected apply writes nothing");

    expect(!untouched.applySync(delta.snapshot).ok, "apply cannot skip to a later sinceVersion");
    expect(untouched.currentVersion() == 0, "skipped apply stays at version 0");

    // 全量重建 resetToSnapshot：分叉的副本可用主库全量快照原子重置，非零起点快照被拒绝且不动原状态。
    DbModifyServer diverged;
    OnlineModifyBatch localOnly = batchWith(at(12, 35, 0, 0), true);
    localOnly.items.push_back(item(9, 300, "RTPOWER", 99));
    expect(diverged.commit(localOnly).ok && diverged.currentVersion() == 1,
           "diverged replica has local commit");
    expect(!diverged.resetToSnapshot(delta.snapshot).ok,
           "resetToSnapshot rejects non-zero sinceVersion");
    expect(diverged.currentVersion() == 1, "rejected resetToSnapshot preserves version");

    SyncResult fullFromMaster = server.syncAfter(0);
    ApplyResult resetResult = diverged.resetToSnapshot(fullFromMaster.snapshot);
    expect(resetResult.ok && resetResult.version == 2 && diverged.currentVersion() == 2,
           "resetToSnapshot atomically replaces diverged replica state");
    SyncResult afterReset = diverged.syncAfter(0);
    expect(afterReset.ok && afterReset.snapshot.indexLogs.size() == 2
               && afterReset.snapshot.modifyLogs.size() == 3
               && afterReset.snapshot.onlineRows.size() == 3,
           "resetToSnapshot restores exact log counts");
    OnlineModifyBatch postReset = batchWith(at(12, 40, 0, 0), true);
    postReset.items.push_back(item(8, 200, "RTANALOG", 12));
    CommitResult postResetCommit = diverged.commit(postReset);
    expect(postResetCommit.ok && postResetCommit.version == 3,
           "commit after resetToSnapshot allocates next version cleanly");

    // 较大批量（O(1) ID 索引去重与重复 ID 拒绝）：提交 200 个版本并整批同步到新副本。
    DbModifyServer bulkMaster;
    for (int i = 0; i < 200; ++i) {
        OnlineModifyBatch b = batchWith(at(13, i / 60, i % 60, 0), true);
        b.items.push_back(item(8, 200, "RTANALOG", 1000 + i));
        expect(bulkMaster.commit(b).ok, "bulk commit succeeds");
    }
    DbModifyServer bulkReplica;
    SyncResult bulkSnap = bulkMaster.syncAfter(0);
    expect(bulkSnap.ok && bulkReplica.applySync(bulkSnap.snapshot).ok
               && bulkReplica.currentVersion() == 200,
           "bulk applySync 200 versions succeeds");
    // 再提交 1 版并伪造已有 ID，验证 QSet O(1) 去重拒绝。
    OnlineModifyBatch dupBatch = batchWith(at(14, 0, 0, 0), true);
    dupBatch.items.push_back(item(8, 200, "RTANALOG", 9999));
    expect(bulkMaster.commit(dupBatch).ok, "bulk 201st commit succeeds");
    VersionSyncSnapshot dupSnap = bulkMaster.syncAfter(200).snapshot;
    dupSnap.onlineRows[0].id = 1;
    expect(!bulkReplica.applySync(dupSnap).ok, "duplicate RTMODIFYONLINE.ID rejected via O(1) index");
    expect(bulkReplica.currentVersion() == 200, "rejected duplicate keeps version 200");

    if (g_failures != 0) {
        std::fprintf(stderr, "%d checks failed\n", g_failures);
        return 1;
    }
    std::printf("dbmodify sync checks passed\n");
    return 0;
}
