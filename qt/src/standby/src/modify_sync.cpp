#include "modify_sync.h"

#include "arp/dbmodify/modify_server.h"
#include "arp/dbsync/sync_engine.h"
#include "arp/netbus/net_bus.h"

#include <QDataStream>
#include <QHash>
#include <QIODevice>

#include <algorithm>

namespace arp {
namespace standby {
namespace {

const char kTagVersion = 'V';
const char kTagSnapshot = 'S';
const char kTagResetSnapshot = 'R';
const char kTagResetRequest = 'F';
const char kTagCheck = 'C';
const char kTagChannel = 'K';
// 两个节点每秒报告一次版本；版本变了或发现落后时立即报告，但两次之间至少隔这么久。
const qint64 kReportPeriodMs = 1000;
const qint64 kReportMinGapMs = 50;
// 同一个起点的增量在这段时间内不重发。
const qint64 kResendQuietMs = 500;
const qint64 kCheckRetryMs = 1000;
// 一次增量的估算上限与每块正文的字节数（netbus 正文上限 60000，留出块头与进程名的余量）。
const int kSnapshotBudget = 200000;
const int kChunkBytes = 48000;
// 块报文头：前缀、种类、两个键各 8 字节、总长与偏移各 4 字节。
const int kChunkHeader = 2 + 8 + 8 + 4 + 4;
// 拼装上限：再大的一段（异常报文）直接丢弃。
const int kMaxAssembly = 64 * 1024 * 1024;
const quint32 kStreamMagic = 0x4d534e31u;

void putU64(QByteArray *out, quint64 value)
{
    char bytes[8];
    for (int i = 0; i < 8; ++i) {
        bytes[i] = static_cast<char>((value >> (8 * i)) & 0xffu);
    }
    out->append(bytes, 8);
}

void putU32(QByteArray *out, quint32 value)
{
    char bytes[4];
    for (int i = 0; i < 4; ++i) {
        bytes[i] = static_cast<char>((value >> (8 * i)) & 0xffu);
    }
    out->append(bytes, 4);
}

quint64 getU64(const QByteArray &data, int pos)
{
    quint64 value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<quint64>(static_cast<quint8>(data.at(pos + i))) << (8 * i);
    }
    return value;
}

quint32 getU32(const QByteArray &data, int pos)
{
    quint32 value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<quint32>(static_cast<quint8>(data.at(pos + i))) << (8 * i);
    }
    return value;
}

QByteArray control(char tag, qint64 value)
{
    QByteArray out;
    out.append(ModifySync::kPrefix);
    out.append(tag);
    putU64(&out, static_cast<quint64>(value));
    return out;
}

template <typename T>
void putNullable(QDataStream &out, const dbmodify::Nullable<T> &value)
{
    out << value.isNull;
    if (!value.isNull) {
        out << value.value;
    }
}

template <typename T>
void getNullable(QDataStream &in, dbmodify::Nullable<T> *value)
{
    bool isNull = true;
    in >> isNull;
    value->isNull = isNull;
    value->value = T();
    if (!isNull) {
        in >> value->value;
    }
}

void putVersionRow(QDataStream &out, const dbmodify::DbModifyVersionRow &row)
{
    out << row.id;
    putNullable(out, row.modifyFlag);
    putNullable(out, row.dbVersion);
    putNullable(out, row.modifyResult);
}

void getVersionRow(QDataStream &in, dbmodify::DbModifyVersionRow *row)
{
    in >> row->id;
    getNullable(in, &row->modifyFlag);
    getNullable(in, &row->dbVersion);
    getNullable(in, &row->modifyResult);
}

void putIndexRow(QDataStream &out, const dbmodify::CfgModifyIndexLogRow &row)
{
    out << row.id << row.indexId << row.modifyTime;
    putNullable(out, row.modifyContent);
    out << row.saveHistory << row.modifyUser << row.saveUser << row.indexType;
}

void getIndexRow(QDataStream &in, dbmodify::CfgModifyIndexLogRow *row)
{
    in >> row->id >> row->indexId >> row->modifyTime;
    getNullable(in, &row->modifyContent);
    in >> row->saveHistory >> row->modifyUser >> row->saveUser >> row->indexType;
}

void putLogRow(QDataStream &out, const dbmodify::CfgModifyLogRow &row)
{
    out << row.id << row.indexId << row.tableType << row.recordId;
    putNullable(out, row.contentBefore);
    putNullable(out, row.contentAfter);
    putNullable(out, row.res);
}

void getLogRow(QDataStream &in, dbmodify::CfgModifyLogRow *row)
{
    in >> row->id >> row->indexId >> row->tableType >> row->recordId;
    getNullable(in, &row->contentBefore);
    getNullable(in, &row->contentAfter);
    getNullable(in, &row->res);
}

void putOnlineRow(QDataStream &out, const dbmodify::RtModifyOnlineRow &row)
{
    out << row.id << row.tableType;
    putNullable(out, row.tableName);
    out << row.recordId;
    putNullable(out, row.modifyTime);
    out << row.updateDbVersion << row.modifyType << row.dbType;
}

void getOnlineRow(QDataStream &in, dbmodify::RtModifyOnlineRow *row)
{
    in >> row->id >> row->tableType;
    getNullable(in, &row->tableName);
    in >> row->recordId;
    getNullable(in, &row->modifyTime);
    in >> row->updateDbVersion >> row->modifyType >> row->dbType;
}

void putTableRow(QDataStream &out, const dbmodify::TableModifyTimeRow &row)
{
    out << row.tableId;
    putNullable(out, row.tableName);
    putNullable(out, row.modifyTime);
}

void getTableRow(QDataStream &in, dbmodify::TableModifyTimeRow *row)
{
    in >> row->tableId;
    getNullable(in, &row->tableName);
    getNullable(in, &row->modifyTime);
}

// 行数先写，读时按行数读；行数不合理（超过剩余字节）就判失败，不按它分配内存。
template <typename Row, typename Put>
void putRows(QDataStream &out, const QVector<Row> &rows, Put put)
{
    out << static_cast<quint32>(rows.size());
    for (int i = 0; i < rows.size(); ++i) {
        put(out, rows.at(i));
    }
}

template <typename Row, typename Get>
bool getRows(QDataStream &in, QVector<Row> *rows, Get get)
{
    quint32 count = 0;
    in >> count;
    if (in.status() != QDataStream::Ok
        || count > static_cast<quint32>(in.device()->bytesAvailable())) {
        return false;
    }
    rows->clear();
    rows->reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count && in.status() == QDataStream::Ok; ++i) {
        Row row;
        get(in, &row);
        rows->push_back(row);
    }
    return in.status() == QDataStream::Ok;
}

int textBytes(const dbmodify::Nullable<QString> &text)
{
    return text.isNull ? 1 : 5 + 2 * text.value.size();
}

}  // namespace

ModifySync::ModifySync(dbmodify::ModifyServer *server)
    : m_server(server)
    , m_stats()
    , m_rolesResolved(false)
    , m_localPrimary(false)
    , m_localMaster(false)
    , m_lastReportMs(-kReportPeriodMs)
    , m_reportedVersion(-1)
    , m_lastSentSince(-1)
    , m_lastSentTarget(-1)
    , m_lastSentMs(-kResendQuietMs)
    , m_lastResetSentVersion(-1)
    , m_lastResetSentMs(-kResendQuietMs)
    , m_lastResetRequestMs(-kCheckRetryMs)
    , m_lastCheckRequestMs(-kCheckRetryMs)
    , m_lastCheckRequestVersion(-1)
    , m_divergencePending(false)
    , m_resetGeneration(0)
    , m_dbStoreEnabled(false)
    , m_completedDbPollGen(0)
    , m_urgentDbPollRequested(false)
    , m_pendingResetAfterPoll(false)
    , m_pendingResetForce(false)
    , m_pendingResetBaselineGen(0)
{
}

bool ModifySync::isModifyMessage(const QByteArray &payload)
{
    return payload.size() >= 2 && payload.at(0) == kPrefix;
}

const ModifySyncStats &ModifySync::stats() const
{
    return m_stats;
}

quint64 ModifySync::resetGeneration() const
{
    return m_resetGeneration;
}

void ModifySync::setDbPollState(bool storeEnabled, quint64 completedPollGen)
{
    m_dbStoreEnabled = storeEnabled;
    m_completedDbPollGen = completedPollGen;
}

bool ModifySync::takeUrgentDbPollRequest()
{
    const bool req = m_urgentDbPollRequested;
    m_urgentDbPollRequested = false;
    return req;
}

void ModifySync::setRoles(const QVector<dbsync::NodeRoleRecord> &nodes, qint64 localNodeId)
{
    const dbsync::RoleDecision decision = dbsync::resolveNodeRoles(nodes);
    const bool resolved = decision.ok && !decision.standbyNodeIds.isEmpty();
    const bool localPrimary = decision.ok && decision.primaryNodeId == localNodeId;
    if (resolved != m_rolesResolved || localPrimary != m_localPrimary) {
        if (resolved) {
            // 角色刚判清或主备刚切换：下一轮立即报告版本，不等周期。
            m_lastReportMs = -kReportPeriodMs;
        }
        m_stats.checkedVersion = -1;
        m_stats.channelEqual = -1;
        m_divergencePending = false;
        m_pendingResetAfterPoll = false;
        m_pendingResetForce = false;
        m_lastSentSince = -1;
        m_lastSentTarget = -1;
        m_lastSentMs = -kResendQuietMs;
        m_lastResetSentVersion = -1;
        m_lastResetSentMs = -kResendQuietMs;
        m_lastResetRequestMs = -kCheckRetryMs;
        m_lastCheckRequestMs = -kCheckRetryMs;
        m_lastCheckRequestVersion = -1;
        m_snapshotIn = Assembly();
        m_resetIn = Assembly();
        m_channelIn = Assembly();
    }
    m_rolesResolved = resolved;
    m_localPrimary = localPrimary;
    m_stats.rolesReason = decision.ok ? QString() : decision.reason;
    // 提交只看本机是不是主：对端不在时本机单独运行，照样可以改库。
    bool localMaster = false;
    for (int i = 0; i < nodes.size(); ++i) {
        const dbsync::NodeRoleRecord &node = nodes.at(i);
        if (node.nodeId == localNodeId) {
            localMaster = node.mainSlaveStatus.present
                && node.mainSlaveStatus.value == dbsync::kMainSlaveStatusMain;
        }
    }
    m_localMaster = localMaster;
}

void ModifySync::tick(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    m_stats.version = m_server->currentVersion();
    if (m_rolesResolved && m_localPrimary && m_pendingResetAfterPoll
        && (!m_dbStoreEnabled || m_completedDbPollGen > m_pendingResetBaselineGen)) {
        const bool forceReset = m_pendingResetForce;
        m_pendingResetAfterPoll = false;
        m_pendingResetForce = false;
        const qint64 local = m_server->currentVersion();
        m_stats.version = local;
        if (forceReset || (m_stats.peerVersion >= 0 && m_stats.peerVersion > local)) {
            sendResetSnapshot(nowMs, bus, process);
        } else if (m_stats.peerVersion >= 0 && m_stats.peerVersion < local) {
            sendSnapshot(m_stats.peerVersion, nowMs, bus, process);
        } else if (m_stats.peerVersion == local && local != m_reportedVersion) {
            report(nowMs, bus, process);
        }
    }
    if (nowMs - m_lastReportMs >= kReportPeriodMs
        || (m_stats.version != m_reportedVersion && nowMs - m_lastReportMs >= kReportMinGapMs)) {
        report(nowMs, bus, process);
    }
    if (m_rolesResolved && !m_localPrimary) {
        if (m_divergencePending) {
            requestReset(nowMs, bus, process);
        } else {
            maybeRequestCheck(nowMs, bus, process);
        }
    }
}

void ModifySync::report(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    m_lastReportMs = nowMs;
    m_reportedVersion = m_server->currentVersion();
    send(control(kTagVersion, m_reportedVersion), bus, process);
}

bool ModifySync::send(const QByteArray &payload, netbus::NetBus *bus, const QString &process)
{
    m_stats.bytesSent += static_cast<quint64>(payload.size());
    return bus->send(process, process, netbus::kBusTcp,
                     netbus::NodeEndpoint::fieldNamePlaceholder(), payload);
}

dbmodify::CommitResult ModifySync::commit(const dbmodify::OnlineModifyBatch &batch, qint64 nowMs,
                                          netbus::NetBus *bus, const QString &process)
{
    if (!m_localMaster) {
        return dbmodify::CommitResult::failure(QStringLiteral("本机不是主机"));
    }
    const dbmodify::CommitResult result = m_server->commit(batch);
    if (result.ok) {
        m_stats.commits += 1;
        m_stats.version = result.version;
        report(nowMs, bus, process);
        // 仅主机向备机主动推送：备机落后推增量，备机版本虚高则推全量重建快照覆盖。
        if (m_rolesResolved && m_localPrimary && m_stats.peerVersion >= 0) {
            if (m_stats.peerVersion < result.version) {
                sendSnapshot(m_stats.peerVersion, nowMs, bus, process);
            } else if (m_stats.peerVersion > result.version) {
                requestResetAfterDbPoll(false, nowMs, bus, process);
            }
        }
    }
    return result;
}

void ModifySync::handleMessage(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                               const QString &process)
{
    if (!isModifyMessage(payload)) {
        return;
    }
    const char tag = payload.at(1);
    if (tag == kTagVersion || tag == kTagCheck || tag == kTagResetRequest) {
        if (payload.size() < 10) {
            return;
        }
        const qint64 value = static_cast<qint64>(getU64(payload, 2));
        if (tag == kTagVersion) {
            onPeerVersion(value, nowMs, bus, process);
        } else if (tag == kTagCheck) {
            if (m_rolesResolved && m_localPrimary && value == m_server->currentVersion()) {
                sendChannel(value, bus, process);
            }
        } else if (tag == kTagResetRequest) {
            if (m_rolesResolved && m_localPrimary) {
                requestResetAfterDbPoll(true, nowMs, bus, process);
            }
        }
        return;
    }
    if ((tag != kTagSnapshot && tag != kTagResetSnapshot && tag != kTagChannel)
        || payload.size() < kChunkHeader) {
        return;
    }
    // 主机绝对权威：只允许角色判清后的备机接收并应用快照、重建块与版本通道；主机一律丢弃。
    if (!m_rolesResolved || m_localPrimary) {
        return;
    }
    const qint64 keyA = static_cast<qint64>(getU64(payload, 2));
    const qint64 keyB = static_cast<qint64>(getU64(payload, 10));
    const int total = static_cast<int>(getU32(payload, 18));
    const int offset = static_cast<int>(getU32(payload, 22));
    const QByteArray piece = payload.mid(kChunkHeader);
    QByteArray whole;
    if (tag == kTagSnapshot) {
        if (collect(&m_snapshotIn, keyA, keyB, total, offset, piece, &whole)) {
            applySnapshot(whole, nowMs, bus, process);
        }
    } else if (tag == kTagResetSnapshot) {
        if (collect(&m_resetIn, keyA, keyB, total, offset, piece, &whole)) {
            applyResetSnapshot(whole, nowMs, bus, process);
        }
    } else if (collect(&m_channelIn, keyA, keyB, total, offset, piece, &whole)) {
        if (keyA == m_server->currentVersion()) {
            checkChannel(whole, nowMs, bus, process);
        }
    }
}

void ModifySync::onPeerVersion(qint64 peerVersion, qint64 nowMs, netbus::NetBus *bus,
                               const QString &process)
{
    m_stats.peerVersion = peerVersion;
    if (!m_rolesResolved) {
        return;
    }
    const qint64 local = m_server->currentVersion();
    if (m_localPrimary) {
        // 仅主机向备机同步：备机落后发增量；备机版本超前时先核实主机自身数据库（防双机共用中心库时
        // 备机先读到新版本触发主机误发 R 删表），确认确实超前后再强制全量覆盖备机。
        if (peerVersion < local) {
            sendSnapshot(peerVersion, nowMs, bus, process);
        } else if (peerVersion > local) {
            requestResetAfterDbPoll(false, nowMs, bus, process);
        }
        return;
    }
    // 备机严禁向主机推送任何快照：只主动汇报本机版本，等待主机下发增量或全量重建快照。
    if (peerVersion != local && nowMs - m_lastReportMs >= kReportMinGapMs) {
        report(nowMs, bus, process);
    }
}

dbmodify::VersionSyncSnapshot ModifySync::limitSnapshot(const dbmodify::VersionSyncSnapshot &full,
                                                        int budgetBytes)
{
    if (full.currentVersion <= full.sinceVersion) {
        return full;
    }
    // 按版本估算大小：每行固定 48 字节加文本（UTF-16）。
    QHash<qint64, qint64> bytesOf;
    for (int i = 0; i < full.indexLogs.size(); ++i) {
        const dbmodify::CfgModifyIndexLogRow &row = full.indexLogs.at(i);
        bytesOf[row.indexId] += 48 + textBytes(row.modifyContent) + 2 * row.modifyUser.size()
            + 2 * row.saveUser.size();
    }
    for (int i = 0; i < full.modifyLogs.size(); ++i) {
        const dbmodify::CfgModifyLogRow &row = full.modifyLogs.at(i);
        bytesOf[row.indexId] += 48 + textBytes(row.contentBefore) + textBytes(row.contentAfter)
            + textBytes(row.res);
    }
    for (int i = 0; i < full.onlineRows.size(); ++i) {
        const dbmodify::RtModifyOnlineRow &row = full.onlineRows.at(i);
        bytesOf[row.updateDbVersion] += 48 + textBytes(row.tableName);
    }
    qint64 cut = full.sinceVersion + 1;
    qint64 used = bytesOf.value(cut);
    while (cut < full.currentVersion && used + bytesOf.value(cut + 1) <= budgetBytes) {
        cut += 1;
        used += bytesOf.value(cut);
    }
    if (cut == full.currentVersion) {
        return full;
    }
    dbmodify::VersionSyncSnapshot part;
    part.sinceVersion = full.sinceVersion;
    part.currentVersion = cut;
    part.dbModifyVersion = full.dbModifyVersion;
    part.tableModifyTimes = full.tableModifyTimes;
    for (int i = 0; i < full.indexLogs.size(); ++i) {
        if (full.indexLogs.at(i).indexId <= cut) {
            part.indexLogs.push_back(full.indexLogs.at(i));
        }
    }
    for (int i = 0; i < full.modifyLogs.size(); ++i) {
        if (full.modifyLogs.at(i).indexId <= cut) {
            part.modifyLogs.push_back(full.modifyLogs.at(i));
        }
    }
    for (int i = 0; i < full.onlineRows.size(); ++i) {
        if (full.onlineRows.at(i).updateDbVersion <= cut) {
            part.onlineRows.push_back(full.onlineRows.at(i));
        }
    }
    return part;
}

void ModifySync::sendSnapshot(qint64 sinceVersion, qint64 nowMs, netbus::NetBus *bus,
                              const QString &process)
{
    if (!m_rolesResolved || !m_localPrimary) {
        return;
    }
    const qint64 local = m_server->currentVersion();
    if (sinceVersion == m_lastSentSince && local == m_lastSentTarget
        && nowMs - m_lastSentMs < kResendQuietMs) {
        return;
    }
    const dbmodify::SyncResult full = m_server->syncAfter(sinceVersion);
    if (!full.ok) {
        m_stats.lastError = full.message;
        return;
    }
    m_lastSentSince = sinceVersion;
    m_lastSentTarget = local;
    m_lastSentMs = nowMs;
    const dbmodify::VersionSyncSnapshot part = limitSnapshot(full.snapshot, kSnapshotBudget);
    m_stats.snapshotsSent += 1;
    sendChunks(kTagSnapshot, part.sinceVersion, part.currentVersion, encodeSnapshot(part), bus,
               process);
}

void ModifySync::sendResetSnapshot(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    if (!m_rolesResolved || !m_localPrimary) {
        return;
    }
    const qint64 local = m_server->currentVersion();
    if (local == m_lastResetSentVersion && nowMs - m_lastResetSentMs < kResendQuietMs) {
        return;
    }
    const dbmodify::SyncResult full = m_server->syncAfter(0);
    if (!full.ok) {
        m_stats.lastError = full.message;
        return;
    }
    m_lastResetSentVersion = local;
    m_lastResetSentMs = nowMs;
    // 全量重建快照也可能超过单批预算：先按 sinceVersion=0 切出首批重置备机，
    // 备机 resetToSnapshot() 后立即上报低版本，由主机继续按常规增量 S 追平余下版本。
    const dbmodify::VersionSyncSnapshot part = limitSnapshot(full.snapshot, kSnapshotBudget);
    m_stats.resetsSent += 1;
    m_stats.snapshotsSent += 1;
    sendChunks(kTagResetSnapshot, part.sinceVersion, part.currentVersion, encodeSnapshot(part), bus,
               process);
}

void ModifySync::requestResetAfterDbPoll(bool forceReset, qint64 nowMs, netbus::NetBus *bus,
                                         const QString &process)
{
    if (!m_rolesResolved || !m_localPrimary) {
        return;
    }
    if (!m_dbStoreEnabled) {
        sendResetSnapshot(nowMs, bus, process);
        return;
    }
    if (!m_pendingResetAfterPoll) {
        m_pendingResetAfterPoll = true;
        m_pendingResetForce = forceReset;
        m_pendingResetBaselineGen = m_completedDbPollGen;
        m_urgentDbPollRequested = true;
    } else {
        if (forceReset) {
            m_pendingResetForce = true;
        }
        if (m_completedDbPollGen <= m_pendingResetBaselineGen) {
            m_urgentDbPollRequested = true;
        }
    }
}

void ModifySync::requestReset(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    if (!m_rolesResolved || m_localPrimary) {
        return;
    }
    if (nowMs - m_lastResetRequestMs < kCheckRetryMs) {
        return;
    }
    m_lastResetRequestMs = nowMs;
    send(control(kTagResetRequest, m_server->currentVersion()), bus, process);
}

void ModifySync::sendChannel(qint64 version, netbus::NetBus *bus, const QString &process)
{
    const dbmodify::SyncResult all = m_server->syncAfter(0);
    if (!all.ok) {
        m_stats.lastError = all.message;
        return;
    }
    // 版本通道只有 DBMODIFYVERSION 与 CFGMODIFYINDEXLOG，别的日志不带。
    dbmodify::VersionSyncSnapshot channel;
    channel.currentVersion = all.snapshot.currentVersion;
    channel.dbModifyVersion = all.snapshot.dbModifyVersion;
    channel.indexLogs = all.snapshot.indexLogs;
    sendChunks(kTagChannel, version, 0, encodeSnapshot(channel), bus, process);
}

void ModifySync::sendChunks(char kind, qint64 keyA, qint64 keyB, const QByteArray &bytes,
                            netbus::NetBus *bus, const QString &process)
{
    int offset = 0;
    do {
        const int length = std::min(kChunkBytes, bytes.size() - offset);
        QByteArray chunk;
        chunk.reserve(kChunkHeader + length);
        chunk.append(kPrefix);
        chunk.append(kind);
        putU64(&chunk, static_cast<quint64>(keyA));
        putU64(&chunk, static_cast<quint64>(keyB));
        putU32(&chunk, static_cast<quint32>(bytes.size()));
        putU32(&chunk, static_cast<quint32>(offset));
        chunk.append(bytes.constData() + offset, length);
        m_stats.chunksSent += 1;
        send(chunk, bus, process);
        offset += length;
    } while (offset < bytes.size());
}

bool ModifySync::collect(Assembly *assembly, qint64 keyA, qint64 keyB, int total, int offset,
                         const QByteArray &piece, QByteArray *whole)
{
    if (total < 0 || total > kMaxAssembly || offset < 0 || offset > total
        || piece.size() > total - offset) {
        return false;
    }
    if (assembly->keyA != keyA || assembly->keyB != keyB || assembly->total != total) {
        // 新的一段：之前没拼完的作废（对端会按新的版本报告重发）。
        assembly->keyA = keyA;
        assembly->keyB = keyB;
        assembly->total = total;
        assembly->received = 0;
        assembly->data = QByteArray(total, '\0');
        assembly->spans.clear();
    }
    const int length = piece.size();
    const QMap<int, int>::const_iterator existing = assembly->spans.constFind(offset);
    if (existing != assembly->spans.constEnd()) {
        // 完全相同的重复分块忽略，不同长度的重叠块直接拒绝。
        return false;
    }
    const QMap<int, int>::const_iterator next = assembly->spans.upperBound(offset);
    if (next != assembly->spans.constEnd() && offset + length > next.key()) {
        return false;
    }
    if (next != assembly->spans.constBegin()) {
        QMap<int, int>::const_iterator prev = next;
        --prev;
        if (prev.key() + prev.value() > offset) {
            return false;
        }
    }
    assembly->spans.insert(offset, length);
    std::copy(piece.constBegin(), piece.constEnd(), assembly->data.begin() + offset);
    assembly->received += length;
    if (assembly->received < total) {
        return false;
    }
    *whole = assembly->data;
    assembly->keyA = -1;
    assembly->keyB = -1;
    assembly->total = -1;
    assembly->data.clear();
    assembly->spans.clear();
    return true;
}

void ModifySync::applySnapshot(const QByteArray &bytes, qint64 nowMs, netbus::NetBus *bus,
                               const QString &process)
{
    if (!m_rolesResolved || m_localPrimary) {
        return;
    }
    dbmodify::VersionSyncSnapshot snapshot;
    if (!decodeSnapshot(bytes, &snapshot)) {
        m_stats.applyErrors += 1;
        m_stats.lastError = QStringLiteral("增量报文无法解码");
        return;
    }
    // 起点不是本机当前版本的是过时的重复段，丢掉；角色判不清或本机为主时不接收。
    if (snapshot.sinceVersion != m_server->currentVersion()) {
        return;
    }
    const dbmodify::ApplyResult result = m_server->applySync(snapshot);
    if (!result.ok) {
        m_stats.applyErrors += 1;
        m_stats.lastError = result.message;
        // 增量应用失败（例如早期分叉导致主键冲突）：立即向主机请求全量重建快照覆盖恢复。
        m_stats.checkedVersion = -1;
        m_stats.channelEqual = 0;
        m_divergencePending = true;
        requestReset(nowMs, bus, process);
        return;
    }
    m_stats.snapshotsApplied += 1;
    m_stats.versionsApplied
        += static_cast<quint64>(snapshot.currentVersion - snapshot.sinceVersion);
    m_stats.version = result.version;
    m_stats.checkedVersion = -1;
    report(nowMs, bus, process);
}

void ModifySync::applyResetSnapshot(const QByteArray &bytes, qint64 nowMs, netbus::NetBus *bus,
                                    const QString &process)
{
    if (!m_rolesResolved || m_localPrimary) {
        return;
    }
    dbmodify::VersionSyncSnapshot snapshot;
    if (!decodeSnapshot(bytes, &snapshot)) {
        m_stats.applyErrors += 1;
        m_stats.lastError = QStringLiteral("全量重建快照无法解码");
        return;
    }
    if (snapshot.sinceVersion != 0) {
        m_stats.applyErrors += 1;
        m_stats.lastError = QStringLiteral("全量重建快照的 sinceVersion 必须为 0");
        return;
    }
    const dbmodify::ApplyResult result = m_server->resetToSnapshot(snapshot);
    if (!result.ok) {
        m_stats.applyErrors += 1;
        m_stats.lastError = result.message;
        return;
    }
    m_stats.resetsApplied += 1;
    m_stats.snapshotsApplied += 1;
    m_stats.versionsApplied += static_cast<quint64>(snapshot.currentVersion);
    m_stats.version = result.version;
    m_stats.checkedVersion = -1;
    m_stats.channelEqual = -1;
    m_stats.lastError.clear();
    m_divergencePending = false;
    m_lastCheckRequestVersion = -1;
    m_lastCheckRequestMs = -kCheckRetryMs;
    m_resetGeneration += 1;
    m_snapshotIn = Assembly();
    m_channelIn = Assembly();
    report(nowMs, bus, process);
    maybeRequestCheck(nowMs, bus, process);
}

void ModifySync::maybeRequestCheck(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    const qint64 local = m_server->currentVersion();
    if (!m_rolesResolved || m_localPrimary || m_divergencePending || m_stats.peerVersion != local) {
        return;
    }
    // 只有最近一次核对在该版本明确一致时才跳过；不一致或重置后必须继续复核。
    if (m_stats.checkedVersion == local && m_stats.channelEqual == 1) {
        return;
    }
    // 新版本立即请求；同一个版本的请求没有回音时隔一秒再请求。
    if (local == m_lastCheckRequestVersion && nowMs - m_lastCheckRequestMs < kCheckRetryMs) {
        return;
    }
    m_lastCheckRequestVersion = local;
    m_lastCheckRequestMs = nowMs;
    send(control(kTagCheck, local), bus, process);
}

void ModifySync::checkChannel(const QByteArray &bytes, qint64 nowMs, netbus::NetBus *bus,
                              const QString &process)
{
    if (!m_rolesResolved || m_localPrimary) {
        return;
    }
    dbmodify::VersionSyncSnapshot primary;
    if (!decodeSnapshot(bytes, &primary)) {
        m_stats.applyErrors += 1;
        m_stats.lastError = QStringLiteral("版本通道报文无法解码");
        return;
    }
    const dbmodify::SyncResult mine = m_server->syncAfter(0);
    if (!mine.ok) {
        m_stats.lastError = mine.message;
        return;
    }
    const bool equal = dbsync::versionChannelsEqual(channelOf(primary), channelOf(mine.snapshot));
    m_stats.checks += 1;
    if (equal) {
        m_stats.checkedVersion = mine.snapshot.currentVersion;
        m_stats.channelEqual = 1;
        m_divergencePending = false;
        m_stats.lastError.clear();
        return;
    }
    // 同版本号内容分叉：不得置 checkedVersion == local 永久停检，清除核对状态并请求主机全量重建覆盖。
    m_stats.checkedVersion = -1;
    m_stats.channelEqual = 0;
    m_stats.lastError = QStringLiteral("版本通道与主机不一致，请求主机全量重建");
    m_divergencePending = true;
    requestReset(nowMs, bus, process);
}

dbsync::VersionChannelSnapshot ModifySync::channelOf(const dbmodify::VersionSyncSnapshot &all)
{
    dbsync::VersionChannelSnapshot channel;
    if (!all.dbModifyVersion.isNull) {
        const dbmodify::DbModifyVersionRow &source = all.dbModifyVersion.value;
        dbsync::DbModifyVersionRow row;
        row.id = source.id;
        if (!source.modifyFlag.isNull) {
            row.modifyFlag = dbsync::OptInt::of(static_cast<int>(source.modifyFlag.value));
        }
        if (!source.dbVersion.isNull) {
            row.dbVersion = source.dbVersion.value;
        }
        if (!source.modifyResult.isNull) {
            row.modifyResult = dbsync::OptInt::of(static_cast<int>(source.modifyResult.value));
        }
        channel.versions.push_back(row);
    }
    for (int i = 0; i < all.indexLogs.size(); ++i) {
        const dbmodify::CfgModifyIndexLogRow &source = all.indexLogs.at(i);
        dbsync::CfgModifyIndexRow row;
        row.id = source.id;
        row.indexId = source.indexId;
        row.modifyTime = source.modifyTime;
        row.modifyContent = source.modifyContent.isNull ? QString() : source.modifyContent.value;
        row.saveHistory = static_cast<int>(source.saveHistory);
        row.modifyUser = source.modifyUser;
        row.saveUser = source.saveUser;
        row.indexType = static_cast<int>(source.indexType);
        channel.indexes.push_back(row);
    }
    return channel;
}

QByteArray ModifySync::encodeSnapshot(const dbmodify::VersionSyncSnapshot &snapshot)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_6);
    out << kStreamMagic << snapshot.sinceVersion << snapshot.currentVersion;
    out << snapshot.dbModifyVersion.isNull;
    if (!snapshot.dbModifyVersion.isNull) {
        putVersionRow(out, snapshot.dbModifyVersion.value);
    }
    putRows(out, snapshot.indexLogs, putIndexRow);
    putRows(out, snapshot.modifyLogs, putLogRow);
    putRows(out, snapshot.onlineRows, putOnlineRow);
    putRows(out, snapshot.tableModifyTimes, putTableRow);
    return bytes;
}

bool ModifySync::decodeSnapshot(const QByteArray &bytes, dbmodify::VersionSyncSnapshot *snapshot)
{
    QDataStream in(bytes);
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    in >> magic;
    if (magic != kStreamMagic) {
        return false;
    }
    dbmodify::VersionSyncSnapshot out;
    in >> out.sinceVersion >> out.currentVersion;
    bool versionNull = true;
    in >> versionNull;
    out.dbModifyVersion.isNull = versionNull;
    if (!versionNull) {
        getVersionRow(in, &out.dbModifyVersion.value);
    }
    if (!getRows(in, &out.indexLogs, getIndexRow) || !getRows(in, &out.modifyLogs, getLogRow)
        || !getRows(in, &out.onlineRows, getOnlineRow)
        || !getRows(in, &out.tableModifyTimes, getTableRow) || !in.atEnd()) {
        return false;
    }
    *snapshot = out;
    return true;
}

}  // namespace standby
}  // namespace arp
