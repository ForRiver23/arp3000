#include "event_sync.h"

#include "arp/db/transaction.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QHash>
#include <QIODevice>
#include <QList>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <cstdio>

namespace arp {
namespace standby {
namespace {

const char kTagReport = 'V';
const char kTagRows = 'R';
const char kTagQuery = 'Q';
const char kTagAnswer = 'A';
const qint64 kReportPeriodMs = 100;
const qint64 kQueryPeriodMs = 1000;
const qint64 kResendQuietMs = 500;
const qint64 kRetryMs = 1000;
// 一条行报文的正文预算（netbus 正文上限 60000，留出报文头与进程名的余量），一次最多发几条。
const int kRowBudget = 48000;
const int kMessagesPerReport = 4;
// 游标分页每批行数：使用 WHERE LOCALID > ? ORDER BY LOCALID 分页直接跳过历史清理留下的大跨度空洞。
const int kPageRows = 200;
const int kTailDigestWindow = 256;
const int kDedupTailRows = 1024;
const qint64 kDigestRefreshMs = 1000;
const int kMaxUnacked = 1000;
const quint32 kStreamMagic = 0x45565331u;

// 复制的表与列（列来自 oracle_structure.sql，全列复制）。HTCOSLOG 必须是第 0 张：确认对账只对它做。
struct EventTable {
    const char *name;
    const char *columns;
};

const EventTable kTables[kEventTableCount] = {
    {"HTCOSLOG",
     "LOCALID, REMOTEID, SITENAME, BAYNAME, EQUIPNAME, YXID, YXNAME, OLDVALUE, NEWVALUE, "
     "STARTTIME, BAYID, EQUIPID, MSEC, SITEID, FLAGACK, ACKPERSON"},
    {"HTSOELOG",
     "LOCALID, REMOTEID, SITENAME, BAYNAME, EQUIPNAME, YXID, YXNAME, VALUETYPE, EVENTNAME, "
     "STARTTIME, STARTMS, FLAGACK, SITEID, BAYID, EQUIPID, PICTUREPOP, TIMEIN, ACKPERSON"},
    {"HTBREAKLIMITLOG",
     "LOCALID, REMOTEID, SITENAME, BAYNAME, EQUIPNAME, SIGTYPE, SIGNALID, SIGNALNAME, "
     "BREAKLIMITTYPE, EVENTNAME, STARTTIME, ENDTIME, LIMITVALUE, BREAKVALUE, RECOVERD, FLAGACK, "
     "SITEID, BAYID, EQUIPID, PICTUREPOP, RECOVERVALUE, ACKPERSON"},
    {"HTOPERATIONLOG",
     "LOCALID, REMOTEID, SITENAME, BAYNAME, EQUIPNAME, CTRLSIGID, CTRLSIGNAME, ORIGSTATION, "
     "CTRLTYPE, OPERTYPE, OPERVALUE, STARTTIME, OPERATORNAME, SUPERVISORNAME, OPERATIONMSG, "
     "OPERATIONRESULT, FLAGACK, ACKPERSON"},
    {"HTVQCLOG",
     "LOCALID, REMOTEID, ACTTIME, SITEID, SITENAME, ACTDEVICEID, ACTDEVICENAME, TFUNITNAME, "
     "ADJUSTSITE, RECTYPE, ACTTACTIC, ACTRESULT, ACTSET, ACTINFOBEFORE, ACTINFOAFTER, "
     "ORIGSTATION, OPERATORNAME, SUPERVISORNAME, FLAGACK, ACKPERSON"}};

QString tableName(int table)
{
    return QString::fromLatin1(kTables[table].name);
}

QStringList tableColumns(int table)
{
    const QStringList raw = QString::fromLatin1(kTables[table].columns).split(QLatin1Char(','));
    QStringList out;
    out.reserve(raw.size());
    for (int i = 0; i < raw.size(); ++i) {
        out << raw.at(i).trimmed();
    }
    return out;
}

int columnCount(int table)
{
    return tableColumns(table).size();
}

// oracle_structure.sql 中五张事件表的 DATE 列下标（与 kTables 的列顺序一致）。
bool isDateColumn(int table, int column)
{
    switch (table) {
    case 0:
        return column == 9; // HTCOSLOG.STARTTIME
    case 1:
        return column == 9 || column == 16; // HTSOELOG.STARTTIME, TIMEIN
    case 2:
        return column == 10 || column == 11; // HTBREAKLIMITLOG.STARTTIME, ENDTIME
    case 3:
        return column == 11; // HTOPERATIONLOG.STARTTIME
    case 4:
        return column == 2; // HTVQCLOG.ACTTIME
    default:
        return false;
    }
}

// 参与事件自然业务指纹的不可变业务列：排除 LOCALID(0)、REMOTEID(1)、确认状态列（FLAGACK/ACKPERSON）
// 以及 HTSOELOG 的本机入库秒级时间 TIMEIN(16)，使重分配 LOCALID 或已确认后的同源事件指纹完全一致，
// 同时完整保留毫秒（MSEC/STARTMS）、新旧值、控制类型/结论、VQC 动作值等区分同秒不同事件。
bool isFingerprintColumn(int table, int column)
{
    if (column <= 1) {
        return false;
    }
    switch (table) {
    case 0: // HTCOSLOG: 14=FLAGACK, 15=ACKPERSON
        return column != 14 && column != 15;
    case 1: // HTSOELOG: 11=FLAGACK, 16=TIMEIN, 17=ACKPERSON
        return column != 11 && column != 16 && column != 17;
    case 2: // HTBREAKLIMITLOG: 15=FLAGACK, 21=ACKPERSON
        return column != 15 && column != 21;
    case 3: // HTOPERATIONLOG: 16=FLAGACK, 17=ACKPERSON
        return column != 16 && column != 17;
    case 4: // HTVQCLOG: 18=FLAGACK, 19=ACKPERSON
        return column != 18 && column != 19;
    default:
        return true;
    }
}

QString normalizeDateFingerprint(const DbValue &value)
{
    if (value.isNull()) {
        return QStringLiteral("\x01N");
    }
    const QDateTime dt = arp::db::SqlDialect::dateOf(value);
    if (dt.isValid()) {
        return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    return value.text().trimmed();
}

QString normalizeScalarFingerprint(const DbValue &value)
{
    if (value.isNull()) {
        return QStringLiteral("\x01N");
    }
    if (value.isBytes()) {
        return QString::fromLatin1(value.bytes().toHex());
    }
    QString t = value.text().trimmed();
    const int dot = t.indexOf(QLatin1Char('.'));
    if (dot > 0) {
        bool numeric = true;
        const int start = (t.at(0) == QLatin1Char('-') || t.at(0) == QLatin1Char('+')) ? 1 : 0;
        if (start >= dot) {
            numeric = false;
        }
        for (int i = start; i < t.size() && numeric; ++i) {
            if (i != dot && (t.at(i) < QLatin1Char('0') || t.at(i) > QLatin1Char('9'))) {
                numeric = false;
            }
        }
        if (numeric) {
            int end = t.size();
            while (end > dot + 1 && t.at(end - 1) == QLatin1Char('0')) {
                --end;
            }
            if (end == dot + 1) {
                --end;
            }
            t.truncate(end);
            if (t == QLatin1String("-0") || t == QLatin1String("+0")) {
                t = QStringLiteral("0");
            } else if (t.startsWith(QLatin1Char('+'))) {
                t.remove(0, 1);
            }
        }
    }
    return t;
}

QString buildRowFingerprint(int table, const DbRow &row)
{
    const int cols = columnCount(table);
    QStringList parts;
    parts.reserve(cols);
    for (int c = 0; c < cols; ++c) {
        if (!isFingerprintColumn(table, c)) {
            continue;
        }
        const DbValue cell = c < row.size() ? row.at(c) : DbValue();
        parts << (isDateColumn(table, c) ? normalizeDateFingerprint(cell)
                                         : normalizeScalarFingerprint(cell));
    }
    return parts.join(QChar(0x1f));
}

quint64 hashFingerprint64(const QString &fp)
{
    const QByteArray utf8 = fp.toUtf8();
    quint64 h = 14695981039346656037ULL;
    for (int i = 0; i < utf8.size(); ++i) {
        h ^= static_cast<quint64>(static_cast<quint8>(utf8.at(i)));
        h *= 1099511628211ULL;
    }
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebULL;
    h ^= h >> 31;
    return h == 0 ? 1ULL : h;
}

QString selectColumnList(int table, const arp::db::SqlDialect &dialect)
{
    const QStringList cols = tableColumns(table);
    QStringList parts;
    parts.reserve(cols.size());
    for (int c = 0; c < cols.size(); ++c) {
        const QString quoted = arp::db::SqlDialect::quote(cols.at(c));
        parts << ((isDateColumn(table, c) && dialect.oracleLike())
                      ? (dialect.dateText(quoted) + QStringLiteral(" AS ") + quoted)
                      : quoted);
    }
    return parts.join(QStringLiteral(", "));
}

QString insertColumnList(int table)
{
    const QStringList cols = tableColumns(table);
    QStringList parts;
    parts.reserve(cols.size());
    for (int c = 0; c < cols.size(); ++c) {
        parts << arp::db::SqlDialect::quote(cols.at(c));
    }
    return parts.join(QStringLiteral(", "));
}

QByteArray header(char tag)
{
    QByteArray out;
    out.append(EventSync::kPrefix);
    out.append(tag);
    return out;
}

void writeWireValue(QDataStream &out, const DbValue &value)
{
    if (value.isNull()) {
        out << static_cast<quint8>(DbValue::Null) << QByteArray();
    } else if (value.isBytes()) {
        out << static_cast<quint8>(DbValue::Bytes) << value.data;
    } else if (value.isText()) {
        out << static_cast<quint8>(DbValue::Text) << value.data;
    } else {
        out << static_cast<quint8>(DbValue::Text) << value.text().toUtf8();
    }
}

DbParam paramOf(const DbValue &value)
{
    if (value.isNull()) {
        return DbParam::nullParam();
    }
    if (value.isBytes()) {
        return DbParam::bytes(value.bytes());
    }
    if (value.isInteger()) {
        return DbParam::integerParam(value.integer);
    }
    if (value.isReal()) {
        return DbParam::realParam(value.real);
    }
    return DbParam::text(value.text());
}

DbParam dateParamOf(const DbValue &value)
{
    if (value.isNull()) {
        return DbParam::nullParam();
    }
    const QDateTime dt = arp::db::SqlDialect::dateOf(value);
    if (dt.isValid()) {
        return arp::db::SqlDialect::dateParam(dt);
    }
    return paramOf(value);
}

}  // namespace

EventSync::EventSync()
    : m_db(nullptr)
    , m_dialect()
    , m_enabled(false)
    , m_rolesResolved(false)
    , m_lastReportMs(-kReportPeriodMs)
    , m_lastQueryMs(-kQueryPeriodMs)
    , m_retryAfterMs(0)
    , m_reportNow(false)
    , m_lastDigestRefreshMs(-kDigestRefreshMs)
    , m_hasPeerTailDigest(false)
    , m_unackedCursorId(0)
{
    for (int t = 0; t < kEventTableCount; ++t) {
        m_lastSentAfter[t] = -1;
        m_lastSentMs[t] = -kResendQuietMs;
        m_localTailDigest[t] = 0;
        m_localTailAfterId[t] = 0;
        m_cachedDigestMax[t] = -1;
        m_peerTailDigest[t] = 0;
        m_lastTailSentMs[t] = -kResendQuietMs;
    }
}

void EventSync::configure(arp::db::Database *db, const QString &iniPath)
{
    m_db = db;
    m_iniPath = iniPath;
    m_enabled = db != nullptr && !iniPath.isEmpty();
}

bool EventSync::enabled() const
{
    return m_enabled;
}

bool EventSync::isEventMessage(const QByteArray &payload)
{
    return payload.size() >= 2 && payload.at(0) == kPrefix;
}

const EventSyncStats &EventSync::stats() const
{
    return m_stats;
}

bool EventSync::connect(QString *error)
{
    if (!m_db->isOpen()) {
        if (!m_db->loadFromIni(m_iniPath, error) || !m_db->open(error)) {
            return false;
        }
    }
    m_dialect = arp::db::SqlDialect(m_db->driver());
    return true;
}

void EventSync::fail(const QString &error, qint64 nowMs)
{
    if (m_stats.failures == 0 || error != m_stats.lastError) {
        std::fprintf(stderr, "%s: event sync: %s\n",
                     QCoreApplication::applicationName().toUtf8().constData(),
                     error.toUtf8().constData());
    }
    m_stats.failures += 1;
    m_stats.lastError = error;
    m_retryAfterMs = nowMs + kRetryMs;
    if (m_db != nullptr && m_db->isOpen()) {
        m_db->close();
    }
}

bool EventSync::send(const QByteArray &payload, netbus::NetBus *bus, const QString &process)
{
    m_stats.messagesSent += 1;
    m_stats.bytesSent += static_cast<quint64>(payload.size());
    return bus->send(process, process, netbus::kBusTcp,
                     netbus::NodeEndpoint::fieldNamePlaceholder(), payload);
}

bool EventSync::refreshTailDigest(int table, QString *error)
{
    const QString baseSql = QStringLiteral("SELECT %1 FROM %2 WHERE \"REMOTEID\" = 0 "
                                           "ORDER BY \"LOCALID\" DESC")
                                .arg(selectColumnList(table, m_dialect),
                                     arp::db::SqlDialect::quote(tableName(table)));
    QList<DbRow> rows;
    if (!m_db->queryRows(m_dialect.paged(baseSql, 0, kTailDigestWindow), QList<DbParam>(), &rows,
                         error)) {
        return false;
    }
    quint64 accSum = 0;
    quint64 accXor = 0;
    qint64 minId = 0;
    for (int r = 0; r < rows.size(); ++r) {
        const DbRow &row = rows.at(r);
        if (row.isEmpty()) {
            continue;
        }
        const qint64 id = row.at(0).toInteger();
        if (r == 0 || id < minId) {
            minId = id;
        }
        const quint64 h = hashFingerprint64(buildRowFingerprint(table, row));
        accSum += h;
        accXor ^= (h * 0x9e3779b97f4a7c15ULL);
    }
    quint64 digest = accSum ^ ((accXor << 1) | (accXor >> 63));
    if (digest == 0 && !rows.isEmpty()) {
        digest = 1ULL;
    }
    m_localTailDigest[table] = digest;
    // 不满一窗时从 0 起扫，跨大空洞亦只需 1 次分页查询；满窗时从窗口最老行前一号起扫。
    m_localTailAfterId[table]
        = (rows.size() < kTailDigestWindow || minId <= 1) ? 0 : (minId - 1);
    m_cachedDigestMax[table] = m_stats.localMax[table];
    return true;
}

bool EventSync::readMax(qint64 nowMs, QString *error)
{
    const bool periodicRefresh = (nowMs < m_lastDigestRefreshMs)
        || (nowMs - m_lastDigestRefreshMs >= kDigestRefreshMs);
    if (periodicRefresh) {
        m_lastDigestRefreshMs = nowMs;
    }
    for (int t = 0; t < kEventTableCount; ++t) {
        QList<DbRow> rows;
        if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"LOCALID\") FROM %1 WHERE \"REMOTEID\" = 0")
                                 .arg(arp::db::SqlDialect::quote(tableName(t))),
                             QList<DbParam>(), &rows, error)) {
            return false;
        }
        m_stats.localMax[t]
            = (rows.isEmpty() || rows.at(0).isEmpty()) ? 0 : rows.at(0).at(0).toInteger();
        if (periodicRefresh || m_cachedDigestMax[t] != m_stats.localMax[t]) {
            if (!refreshTailDigest(t, error)) {
                return false;
            }
        }
    }
    return true;
}

void EventSync::tick(qint64 nowMs, bool rolesResolved, netbus::NetBus *bus, const QString &process)
{
    m_rolesResolved = rolesResolved;
    if (!m_enabled || !rolesResolved || nowMs < m_retryAfterMs) {
        return;
    }
    if (m_reportNow || nowMs - m_lastReportMs >= kReportPeriodMs) {
        report(nowMs, bus, process);
    }
    if (nowMs >= m_retryAfterMs && nowMs - m_lastQueryMs >= kQueryPeriodMs) {
        m_lastQueryMs = nowMs;
        sendUnacked(nowMs, bus, process);
    }
}

void EventSync::report(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    m_reportNow = false;
    m_lastReportMs = nowMs;
    QString error;
    if (!connect(&error) || !readMax(nowMs, &error)) {
        fail(error, nowMs);
        return;
    }
    QByteArray payload = header(kTagReport);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    for (int t = 0; t < kEventTableCount; ++t) {
        out << m_stats.localMax[t];
    }
    for (int t = 0; t < kEventTableCount; ++t) {
        out << m_localTailDigest[t];
    }
    send(payload, bus, process);
    // 已知对端落后时直接把新行推过去；若最大号相同（或对端因重分配行已存在而停在旧号）但尾部无序指纹摘要不等，
    // 按尾部窗口双向补推缺失的撞号事件，由接收侧按全字段业务指纹去重收敛。
    for (int t = 0; t < kEventTableCount; ++t) {
        if (m_stats.peerMax[t] < 0) {
            continue;
        }
        if (m_stats.localMax[t] > m_stats.peerMax[t]) {
            const bool peerStalledOnReallocated = m_hasPeerTailDigest
                && (m_stats.peerMax[t] == m_lastSentAfter[t])
                && (nowMs >= m_lastSentMs[t] && (nowMs - m_lastSentMs[t]) >= kResendQuietMs)
                && (m_localTailDigest[t] != m_peerTailDigest[t]);
            if (peerStalledOnReallocated) {
                sendRows(t, m_localTailAfterId[t], true, nowMs, bus, process);
            } else {
                sendRows(t, m_stats.peerMax[t], false, nowMs, bus, process);
            }
        } else if (m_hasPeerTailDigest && m_stats.localMax[t] == m_stats.peerMax[t]
                   && m_stats.localMax[t] > 0
                   && m_localTailDigest[t] != m_peerTailDigest[t]) {
            sendRows(t, m_localTailAfterId[t], true, nowMs, bus, process);
        }
    }
}

void EventSync::handleMessage(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                              const QString &process)
{
    if (!m_enabled || !isEventMessage(payload) || !m_rolesResolved) {
        return;
    }
    const char tag = payload.at(1);
    if (tag == kTagReport) {
        QDataStream in(payload.mid(2));
        in.setVersion(QDataStream::Qt_5_6);
        qint64 peer[kEventTableCount] = {0, 0, 0, 0, 0};
        for (int t = 0; t < kEventTableCount; ++t) {
            in >> peer[t];
        }
        if (in.status() != QDataStream::Ok) {
            return;
        }
        quint64 peerDigests[kEventTableCount] = {0, 0, 0, 0, 0};
        bool hasDigests = false;
        if (!in.atEnd()) {
            for (int t = 0; t < kEventTableCount; ++t) {
                in >> peerDigests[t];
            }
            if (in.status() == QDataStream::Ok) {
                hasDigests = true;
            }
        }
        if (hasDigests) {
            m_hasPeerTailDigest = true;
            for (int t = 0; t < kEventTableCount; ++t) {
                m_peerTailDigest[t] = peerDigests[t];
            }
        }
        for (int t = 0; t < kEventTableCount; ++t) {
            const bool peerStalledOnReallocated = hasDigests && (m_stats.localMax[t] > peer[t])
                && (peer[t] == m_lastSentAfter[t])
                && (nowMs >= m_lastSentMs[t] && (nowMs - m_lastSentMs[t]) >= kResendQuietMs)
                && (m_localTailDigest[t] != peerDigests[t]);
            m_stats.peerMax[t] = peer[t];
            if (m_stats.localMax[t] > peer[t]) {
                if (peerStalledOnReallocated) {
                    sendRows(t, m_localTailAfterId[t], true, nowMs, bus, process);
                } else {
                    sendRows(t, peer[t], false, nowMs, bus, process);
                }
            } else if (m_stats.localMax[t] < peer[t]) {
                // 本机落后：下一轮立即报告，对端据此把行发过来。
                m_reportNow = true;
            } else if (hasDigests && m_stats.localMax[t] > 0
                       && m_localTailDigest[t] != peerDigests[t]) {
                sendRows(t, m_localTailAfterId[t], true, nowMs, bus, process);
            }
        }
    } else if (tag == kTagRows) {
        applyRows(payload, nowMs, bus, process);
    } else if (tag == kTagQuery) {
        answerUnacked(payload, nowMs, bus, process);
    } else if (tag == kTagAnswer) {
        applyAcks(payload, nowMs);
    }
}

void EventSync::sendRows(int table, qint64 afterId, bool forceTail, qint64 nowMs,
                         netbus::NetBus *bus, const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (forceTail) {
        if (nowMs >= m_lastTailSentMs[table]
            && (nowMs - m_lastTailSentMs[table]) < kResendQuietMs) {
            return;
        }
        m_lastTailSentMs[table] = nowMs;
    } else {
        if (afterId == m_lastSentAfter[table] && nowMs >= m_lastSentMs[table]
            && (nowMs - m_lastSentMs[table]) < kResendQuietMs) {
            return;
        }
        m_lastSentAfter[table] = afterId;
        m_lastSentMs[table] = nowMs;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString baseSql = QStringLiteral(
                                "SELECT %1 FROM %2 WHERE \"REMOTEID\" = 0 AND \"LOCALID\" > ? "
                                "ORDER BY \"LOCALID\"")
                                .arg(selectColumnList(table, m_dialect),
                                     arp::db::SqlDialect::quote(tableName(table)));
    const QString sql = m_dialect.paged(baseSql, 0, kPageRows);
    const int columns = columnCount(table);
    qint64 from = afterId;
    int messages = 0;
    bool exhausted = false;
    while (!exhausted && from < m_stats.localMax[table] && messages < kMessagesPerReport) {
        QByteArray body;
        QDataStream out(&body, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_5_6);
        quint32 rowCount = 0;
        QByteArray rowsBytes;
        // 一条报文装到预算为止；用 WHERE LOCALID > ? ORDER BY LOCALID LIMIT 分页，一步跨过大跨度空洞。
        while (!exhausted && from < m_stats.localMax[table] && rowsBytes.size() < kRowBudget) {
            QList<DbRow> rows;
            QList<DbParam> params;
            params << DbParam::integerParam(from);
            if (!m_db->queryRows(sql, params, &rows, &error)) {
                fail(error, nowMs);
                return;
            }
            if (rows.isEmpty()) {
                exhausted = true;
                break;
            }
            bool budgetReached = false;
            for (int r = 0; r < rows.size(); ++r) {
                const DbRow &row = rows.at(r);
                QByteArray oneRow;
                QDataStream oneOut(&oneRow, QIODevice::WriteOnly);
                oneOut.setVersion(QDataStream::Qt_5_6);
                for (int c = 0; c < columns && c < row.size(); ++c) {
                    writeWireValue(oneOut, row.at(c));
                }
                if (rowCount > 0 && rowsBytes.size() + oneRow.size() > kRowBudget) {
                    budgetReached = true;
                    break;
                }
                rowsBytes.append(oneRow);
                rowCount += 1;
                const qint64 rowId = row.isEmpty() ? (from + 1) : row.at(0).toInteger();
                from = rowId > from ? rowId : (from + 1);
            }
            if (budgetReached) {
                break;
            }
            if (rows.size() < kPageRows) {
                exhausted = true;
            }
        }
        if (rowCount == 0) {
            break;
        }
        out << kStreamMagic << static_cast<quint8>(table) << static_cast<quint32>(columns)
            << rowCount;
        body.append(rowsBytes);
        QByteArray payload = header(kTagRows);
        payload.append(body);
        send(payload, bus, process);
        m_stats.rowsSent += rowCount;
        messages += 1;
    }
}

void EventSync::applyRows(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                          const QString &process)
{
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint8 table = 0;
    quint32 columns = 0;
    quint32 rowCount = 0;
    in >> magic >> table >> columns >> rowCount;
    if (nowMs < m_retryAfterMs || in.status() != QDataStream::Ok || magic != kStreamMagic
        || table >= kEventTableCount || static_cast<int>(columns) != columnCount(table)
        || rowCount > 100000u) {
        return;
    }
    QVector<QList<DbParam> > rows;
    QVector<qint64> ids;
    QVector<QString> fingerprints;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        DbRow rawCells;
        rawCells.reserve(static_cast<int>(columns));
        for (quint32 c = 0; c < columns; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                ids.push_back(value.toInteger());
            }
            rawCells.append(value);
            params << (isDateColumn(table, static_cast<int>(c)) ? dateParamOf(value)
                                                                : paramOf(value));
        }
        rows.push_back(params);
        fingerprints.push_back(buildRowFingerprint(table, rawCells));
    }
    if (in.status() != QDataStream::Ok || rows.isEmpty()) {
        return;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(&error)) {
        fail(error, nowMs);
        return;
    }
    // 同时读取来包 [low, high] 区间及本库最近 kDedupTailRows 条记录的 LOCALID 与完整自然业务指纹：
    // - 指纹已存在于本库（无论同号重发还是曾因撞号重分配到另一 LOCALID 后回弹）一律跳过，彻底消除双向循环回弹；
    // - 指纹不存在且 LOCALID 被不同事件占用时，重分配新 LOCALID 落库，保证双边真实新事件零丢失。
    const qint64 low = *std::min_element(ids.begin(), ids.end());
    const qint64 high = *std::max_element(ids.begin(), ids.end());
    const QString quotedTable = arp::db::SqlDialect::quote(tableName(table));
    const QString selectCols = selectColumnList(table, m_dialect);
    QList<DbRow> existingRange;
    QList<DbParam> range;
    range << DbParam::integerParam(low) << DbParam::integerParam(high);
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM %2 WHERE \"REMOTEID\" = 0 "
                                        "AND \"LOCALID\" >= ? AND \"LOCALID\" <= ?")
                             .arg(selectCols, quotedTable),
                         range, &existingRange, &error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> existingTail;
    const QString tailSql = QStringLiteral("SELECT %1 FROM %2 WHERE \"REMOTEID\" = 0 "
                                           "ORDER BY \"LOCALID\" DESC")
                                .arg(selectCols, quotedTable);
    if (!m_db->queryRows(m_dialect.paged(tailSql, 0, kDedupTailRows), QList<DbParam>(),
                         &existingTail, &error)) {
        fail(error, nowMs);
        return;
    }
    QSet<qint64> presentIds;
    QSet<QString> existingFingerprints;
    for (int i = 0; i < existingRange.size(); ++i) {
        const DbRow &row = existingRange.at(i);
        if (!row.isEmpty()) {
            presentIds.insert(row.at(0).toInteger());
            existingFingerprints.insert(buildRowFingerprint(table, row));
        }
    }
    for (int i = 0; i < existingTail.size(); ++i) {
        const DbRow &row = existingTail.at(i);
        if (!row.isEmpty()) {
            presentIds.insert(row.at(0).toInteger());
            existingFingerprints.insert(buildRowFingerprint(table, row));
        }
    }
    QStringList marks;
    for (quint32 c = 0; c < columns; ++c) {
        marks << (isDateColumn(table, static_cast<int>(c)) ? m_dialect.dateSlot()
                                                           : QStringLiteral("?"));
    }
    const QString insert = QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                               .arg(quotedTable, insertColumnList(table),
                                    marks.join(QStringLiteral(", ")));
    bool maxLoaded = false;
    qint64 nextFreeId = m_stats.localMax[table];
    qint64 maxWritten = m_stats.localMax[table];
    quint64 inserted = 0;
    quint64 skipped = 0;
    for (int r = 0; r < rows.size(); ++r) {
        const QString &fp = fingerprints.at(r);
        if (existingFingerprints.contains(fp)) {
            skipped += 1;
            continue;
        }
        QList<DbParam> rowParams = rows.at(r);
        const qint64 rowId = ids.at(r);
        qint64 targetId = rowId;
        if (presentIds.contains(rowId)) {
            if (!maxLoaded) {
                QList<DbRow> maxRows;
                if (!m_db->queryRows(
                        QStringLiteral("SELECT MAX(\"LOCALID\") FROM %1 WHERE \"REMOTEID\" = 0")
                            .arg(quotedTable),
                        QList<DbParam>(), &maxRows, &error)) {
                    fail(error, nowMs);
                    return;
                }
                const qint64 dbMax = (maxRows.isEmpty() || maxRows.at(0).isEmpty())
                    ? 0
                    : maxRows.at(0).at(0).toInteger();
                nextFreeId = std::max(nextFreeId, dbMax);
                maxLoaded = true;
            }
            do {
                ++nextFreeId;
            } while (presentIds.contains(nextFreeId));
            targetId = nextFreeId;
            rowParams[0] = DbParam::integerParam(targetId);
            std::fprintf(stderr, "%s: event sync: reallocated colliding %s LOCALID %lld -> %lld\n",
                         QCoreApplication::applicationName().toUtf8().constData(),
                         kTables[table].name, static_cast<long long>(rowId),
                         static_cast<long long>(targetId));
        }
        presentIds.insert(targetId);
        existingFingerprints.insert(fp);
        maxWritten = std::max(maxWritten, targetId);
        if (!m_db->execParams(insert, rowParams, &error)) {
            fail(error, nowMs);
            return;
        }
        inserted += 1;
    }
    if (transactional && !transaction.commit(&error)) {
        fail(error, nowMs);
        return;
    }
    m_stats.rowsInserted += inserted;
    m_stats.rowsSkipped += skipped;
    if (inserted > 0) {
        m_stats.localMax[table] = std::max(m_stats.localMax[table], maxWritten);
        m_cachedDigestMax[table] = -1;
        // 有新行写入时立即报告，对端接着发下一批。
        if (nowMs - m_lastReportMs >= 0) {
            report(nowMs, bus, process);
        }
    }
}

void EventSync::sendUnacked(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    QString error;
    QList<DbRow> rows;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString selectCols = selectColumnList(0, m_dialect);
    QList<DbParam> params;
    QString baseSql;
    if (m_unackedCursorId > 0) {
        baseSql = QStringLiteral(
                      "SELECT %1 FROM \"HTCOSLOG\" WHERE \"REMOTEID\" = 0 AND "
                      "(\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL) AND \"LOCALID\" < ? "
                      "ORDER BY \"LOCALID\" DESC")
                      .arg(selectCols);
        params << DbParam::integerParam(m_unackedCursorId);
    } else {
        baseSql = QStringLiteral(
                      "SELECT %1 FROM \"HTCOSLOG\" WHERE \"REMOTEID\" = 0 AND "
                      "(\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL) ORDER BY \"LOCALID\" DESC")
                      .arg(selectCols);
    }
    if (!m_db->queryRows(m_dialect.paged(baseSql, 0, kMaxUnacked), params, &rows, &error)) {
        fail(error, nowMs);
        return;
    }
    if (rows.isEmpty()) {
        m_unackedCursorId = 0;
        return;
    }
    QVector<qint64> ids;
    QStringList fps;
    qint64 lowestId = 0;
    for (int i = 0; i < rows.size() && i < kMaxUnacked; ++i) {
        if (!rows.at(i).isEmpty()) {
            const qint64 id = rows.at(i).at(0).toInteger();
            ids.push_back(id);
            fps << buildRowFingerprint(0, rows.at(i));
            lowestId = id;
        }
    }
    m_unackedCursorId = (rows.size() >= kMaxUnacked && lowestId > 1) ? lowestId : 0;
    if (ids.isEmpty()) {
        return;
    }
    QByteArray payload = header(kTagQuery);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << ids << fps;
    send(payload, bus, process);
}

void EventSync::answerUnacked(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                              const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    QVector<qint64> asked;
    in >> asked;
    if (in.status() != QDataStream::Ok || asked.isEmpty() || asked.size() > kMaxUnacked) {
        return;
    }
    QStringList askedFps;
    bool hasFps = false;
    if (!in.atEnd()) {
        in >> askedFps;
        hasFps = (in.status() == QDataStream::Ok && askedFps.size() == asked.size());
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const qint64 minAsked = *std::min_element(asked.begin(), asked.end());
    const qint64 maxAsked = *std::max_element(asked.begin(), asked.end());
    const qint64 windowLow = std::max<qint64>(0, minAsked - kDedupTailRows);
    const qint64 windowHigh = maxAsked + kDedupTailRows;
    const QString selectCols = selectColumnList(0, m_dialect);
    QList<DbParam> range;
    range << DbParam::integerParam(windowLow) << DbParam::integerParam(windowHigh);
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM \"HTCOSLOG\" "
                                        "WHERE \"REMOTEID\" = 0 AND \"FLAGACK\" = 1 AND "
                                        "\"LOCALID\" >= ? AND \"LOCALID\" <= ?")
                             .arg(selectCols),
                         range, &rows, &error)) {
        fail(error, nowMs);
        return;
    }
    if (m_stats.localMax[0] > windowHigh) {
        QList<DbRow> tailRows;
        const QString tailSql = QStringLiteral("SELECT %1 FROM \"HTCOSLOG\" "
                                               "WHERE \"REMOTEID\" = 0 AND \"FLAGACK\" = 1 "
                                               "ORDER BY \"LOCALID\" DESC")
                                    .arg(selectCols);
        if (!m_db->queryRows(m_dialect.paged(tailSql, 0, kDedupTailRows), QList<DbParam>(),
                             &tailRows, &error)) {
            fail(error, nowMs);
            return;
        }
        rows.append(tailRows);
    }
    struct AckedEntry {
        QString fp;
        QString person;
    };
    QHash<qint64, AckedEntry> ackedById;
    QHash<QString, QString> ackedByFp;
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        if (row.size() < 16) {
            continue;
        }
        const qint64 id = row.at(0).toInteger();
        AckedEntry entry;
        entry.fp = buildRowFingerprint(0, row);
        entry.person = row.at(15).text();
        ackedById.insert(id, entry);
        if (!entry.fp.isEmpty()) {
            ackedByFp.insert(entry.fp, entry.person);
        }
    }
    QVector<qint64> ids;
    QStringList persons;
    for (int i = 0; i < asked.size(); ++i) {
        const qint64 askedId = asked.at(i);
        if (hasFps) {
            const QString &askedFp = askedFps.at(i);
            if (ackedById.contains(askedId) && ackedById.value(askedId).fp == askedFp) {
                ids.push_back(askedId);
                persons << ackedById.value(askedId).person;
            } else if (ackedByFp.contains(askedFp)) {
                // 即使该变位在本机因撞号重分配到不同 LOCALID，仍按请求方 LOCALID 回传确认。
                ids.push_back(askedId);
                persons << ackedByFp.value(askedFp);
            }
        } else if (ackedById.contains(askedId)) {
            ids.push_back(askedId);
            persons << ackedById.value(askedId).person;
        }
    }
    if (ids.isEmpty()) {
        return;
    }
    QByteArray reply = header(kTagAnswer);
    QDataStream out(&reply, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << ids << persons;
    send(reply, bus, process);
}

void EventSync::applyAcks(const QByteArray &payload, qint64 nowMs)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    QVector<qint64> ids;
    QStringList persons;
    in >> ids >> persons;
    if (in.status() != QDataStream::Ok || ids.size() != persons.size() || ids.isEmpty()) {
        return;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString update = QStringLiteral(
        "UPDATE \"HTCOSLOG\" SET \"FLAGACK\" = 1, \"ACKPERSON\" = ? WHERE \"LOCALID\" = ? AND "
        "\"REMOTEID\" = 0 AND (\"FLAGACK\" = 0 OR \"FLAGACK\" IS NULL)");
    quint64 applied = 0;
    for (int i = 0; i < ids.size(); ++i) {
        QList<DbParam> params;
        params << DbParam::text(persons.at(i)) << DbParam::integerParam(ids.at(i));
        if (!m_db->execParams(update, params, &error)) {
            fail(error, nowMs);
            return;
        }
        applied += 1;
    }
    if (transactional && !transaction.commit(&error)) {
        fail(error, nowMs);
        return;
    }
    m_stats.acksApplied += applied;
}

}  // namespace standby
}  // namespace arp
