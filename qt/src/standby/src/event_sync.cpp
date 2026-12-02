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
// 按 LOCALID 分段取行：scada 的序号是连续的，一段 200 个号大约就是 200 行。
const qint64 kIdWindow = 200;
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

// oracle_structure.sql 中五张事件表的核心身份列（信号/遥控/调节对象 ID 与时间列下标），
// 用于区分「重发/同库重复行」与「双主期间撞号的真实不同事件」。
int signalColumnIndex(int table)
{
    switch (table) {
    case 0:
        return 5; // HTCOSLOG.YXID
    case 1:
        return 5; // HTSOELOG.YXID
    case 2:
        return 6; // HTBREAKLIMITLOG.SIGNALID
    case 3:
        return 5; // HTOPERATIONLOG.CTRLSIGID
    case 4:
        return 5; // HTVQCLOG.ACTDEVICEID
    default:
        return -1;
    }
}

const char *signalColumnName(int table)
{
    switch (table) {
    case 0:
    case 1:
        return "YXID";
    case 2:
        return "SIGNALID";
    case 3:
        return "CTRLSIGID";
    case 4:
        return "ACTDEVICEID";
    default:
        return "";
    }
}

int startTimeColumnIndex(int table)
{
    switch (table) {
    case 0:
    case 1:
        return 9;  // HTCOSLOG / HTSOELOG.STARTTIME
    case 2:
        return 10; // HTBREAKLIMITLOG.STARTTIME
    case 3:
        return 11; // HTOPERATIONLOG.STARTTIME
    case 4:
        return 2;  // HTVQCLOG.ACTTIME
    default:
        return -1;
    }
}

const char *timeColumnName(int table)
{
    switch (table) {
    case 0:
    case 1:
    case 2:
    case 3:
        return "STARTTIME";
    case 4:
        return "ACTTIME";
    default:
        return "STARTTIME";
    }
}

struct RowFingerprint {
    QString signalId;
    QString startTime;

    bool operator==(const RowFingerprint &other) const
    {
        return signalId == other.signalId && startTime == other.startTime;
    }
};

QString normalizeDateFingerprint(const DbValue &value)
{
    if (value.isNull()) {
        return QString();
    }
    const QDateTime dt = arp::db::SqlDialect::dateOf(value);
    if (dt.isValid()) {
        return dt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    return value.text().trimmed();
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

QString selectColumnList(int table, const arp::db::SqlDialect &dialect)
{
    const QStringList cols = tableColumns(table);
    QStringList parts;
    parts.reserve(cols.size());
    for (int c = 0; c < cols.size(); ++c) {
        const QString quoted = arp::db::SqlDialect::quote(cols.at(c));
        parts << (isDateColumn(table, c) ? dialect.dateText(quoted) : quoted);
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
{
    for (int t = 0; t < kEventTableCount; ++t) {
        m_lastSentAfter[t] = -1;
        m_lastSentMs[t] = -kResendQuietMs;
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

bool EventSync::readMax(QString *error)
{
    for (int t = 0; t < kEventTableCount; ++t) {
        QList<DbRow> rows;
        if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"LOCALID\") FROM %1 WHERE \"REMOTEID\" = 0")
                                 .arg(arp::db::SqlDialect::quote(tableName(t))),
                             QList<DbParam>(), &rows, error)) {
            return false;
        }
        m_stats.localMax[t]
            = (rows.isEmpty() || rows.at(0).isEmpty()) ? 0 : rows.at(0).at(0).toInteger();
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
    if (!connect(&error) || !readMax(&error)) {
        fail(error, nowMs);
        return;
    }
    QByteArray payload = header(kTagReport);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    for (int t = 0; t < kEventTableCount; ++t) {
        out << m_stats.localMax[t];
    }
    send(payload, bus, process);
    // 已知对端落后时直接把新行推过去，不等对端下一次报告。
    for (int t = 0; t < kEventTableCount; ++t) {
        if (m_stats.peerMax[t] >= 0 && m_stats.localMax[t] > m_stats.peerMax[t]) {
            sendRows(t, m_stats.peerMax[t], nowMs, bus, process);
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
        for (int t = 0; t < kEventTableCount; ++t) {
            m_stats.peerMax[t] = peer[t];
            if (m_stats.localMax[t] > peer[t]) {
                sendRows(t, peer[t], nowMs, bus, process);
            } else if (m_stats.localMax[t] < peer[t]) {
                // 本机落后：下一轮立即报告，对端据此把行发过来。
                m_reportNow = true;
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

void EventSync::sendRows(int table, qint64 afterId, qint64 nowMs, netbus::NetBus *bus,
                         const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (afterId == m_lastSentAfter[table] && nowMs - m_lastSentMs[table] < kResendQuietMs) {
        return;
    }
    m_lastSentAfter[table] = afterId;
    m_lastSentMs[table] = nowMs;
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE \"REMOTEID\" = 0 AND \"LOCALID\" > ? "
                                       "AND \"LOCALID\" <= ? ORDER BY \"LOCALID\"")
                            .arg(selectColumnList(table, m_dialect),
                                 arp::db::SqlDialect::quote(tableName(table)));
    const int columns = columnCount(table);
    qint64 from = afterId;
    int messages = 0;
    while (from < m_stats.localMax[table] && messages < kMessagesPerReport) {
        QByteArray body;
        QDataStream out(&body, QIODevice::WriteOnly);
        out.setVersion(QDataStream::Qt_5_6);
        quint32 rowCount = 0;
        QByteArray rowsBytes;
        QDataStream rowsOut(&rowsBytes, QIODevice::WriteOnly);
        rowsOut.setVersion(QDataStream::Qt_5_6);
        // 一条报文装到预算为止；一段 LOCALID 取完还有余量就接着取下一段。
        while (from < m_stats.localMax[table] && rowsBytes.size() < kRowBudget) {
            const qint64 to = std::min(m_stats.localMax[table], from + kIdWindow);
            QList<DbRow> rows;
            QList<DbParam> params;
            params << DbParam::integerParam(from) << DbParam::integerParam(to);
            if (!m_db->queryRows(sql, params, &rows, &error)) {
                fail(error, nowMs);
                return;
            }
            for (int r = 0; r < rows.size(); ++r) {
                const DbRow &row = rows.at(r);
                for (int c = 0; c < columns && c < row.size(); ++c) {
                    writeWireValue(rowsOut, row.at(c));
                }
                rowCount += 1;
            }
            from = to;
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
    const int sigCol = signalColumnIndex(table);
    const int timeCol = startTimeColumnIndex(table);
    QVector<QList<DbParam> > rows;
    QVector<qint64> ids;
    QVector<RowFingerprint> fingerprints;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        RowFingerprint fp;
        for (quint32 c = 0; c < columns; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                ids.push_back(value.toInteger());
            }
            if (static_cast<int>(c) == sigCol) {
                fp.signalId = value.text().trimmed();
            } else if (static_cast<int>(c) == timeCol) {
                fp.startTime = normalizeDateFingerprint(value);
            }
            params << (isDateColumn(table, static_cast<int>(c)) ? dateParamOf(value)
                                                                : paramOf(value));
        }
        rows.push_back(params);
        fingerprints.push_back(fp);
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
    // 查询目标库区间内已有的 LOCALID 及其指纹（信号 ID + STARTTIME）：
    // 指纹一致为同库/重发重复行，跳过；指纹不同为双主脑裂撞号的不同事件，重分配新 LOCALID 保留不丢审计。
    const qint64 low = *std::min_element(ids.begin(), ids.end());
    const qint64 high = *std::max_element(ids.begin(), ids.end());
    QList<DbRow> existing;
    QList<DbParam> range;
    range << DbParam::integerParam(low) << DbParam::integerParam(high);
    const QString quotedTable = arp::db::SqlDialect::quote(tableName(table));
    const QString quotedSigCol = arp::db::SqlDialect::quote(QString::fromLatin1(signalColumnName(table)));
    const QString startTimeExpr =
        m_dialect.dateText(arp::db::SqlDialect::quote(QString::fromLatin1(timeColumnName(table))));
    if (!m_db->queryRows(QStringLiteral("SELECT \"LOCALID\", %1, %2 FROM %3 WHERE \"REMOTEID\" = 0 "
                                        "AND \"LOCALID\" >= ? AND \"LOCALID\" <= ?")
                             .arg(quotedSigCol, startTimeExpr, quotedTable),
                         range, &existing, &error)) {
        fail(error, nowMs);
        return;
    }
    QHash<qint64, RowFingerprint> present;
    for (int i = 0; i < existing.size(); ++i) {
        if (existing.at(i).size() >= 3) {
            RowFingerprint fp;
            fp.signalId = existing.at(i).at(1).text().trimmed();
            fp.startTime = normalizeDateFingerprint(existing.at(i).at(2));
            present.insert(existing.at(i).at(0).toInteger(), fp);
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
    qint64 nextFreeId = std::max(m_stats.localMax[table], high);
    qint64 maxWritten = high;
    quint64 inserted = 0;
    quint64 skipped = 0;
    for (int r = 0; r < rows.size(); ++r) {
        QList<DbParam> rowParams = rows.at(r);
        const qint64 rowId = ids.at(r);
        if (present.contains(rowId)) {
            if (present.value(rowId) == fingerprints.at(r)) {
                skipped += 1;
                continue;
            }
            if (!maxLoaded) {
                QList<DbRow> maxRows;
                if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"LOCALID\") FROM %1 WHERE \"REMOTEID\" = 0")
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
            const qint64 reallocatedId = ++nextFreeId;
            rowParams[0] = DbParam::integerParam(reallocatedId);
            present.insert(reallocatedId, fingerprints.at(r));
            maxWritten = std::max(maxWritten, reallocatedId);
            std::fprintf(stderr, "%s: event sync: reallocated colliding %s LOCALID %lld -> %lld\n",
                         QCoreApplication::applicationName().toUtf8().constData(),
                         kTables[table].name, static_cast<long long>(rowId),
                         static_cast<long long>(reallocatedId));
        } else {
            present.insert(rowId, fingerprints.at(r));
        }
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
    m_stats.localMax[table] = std::max(m_stats.localMax[table], maxWritten);
    // 应用完立即报告，对端接着发下一批。
    if (nowMs - m_lastReportMs >= 0) {
        report(nowMs, bus, process);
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
    const QString baseSql = QStringLiteral(
        "SELECT \"LOCALID\" FROM \"HTCOSLOG\" WHERE \"REMOTEID\" = 0 AND "
        "\"FLAGACK\" = 0 ORDER BY \"LOCALID\" DESC");
    if (!m_db->queryRows(m_dialect.paged(baseSql, 0, kMaxUnacked), QList<DbParam>(), &rows,
                         &error)) {
        fail(error, nowMs);
        return;
    }
    if (rows.isEmpty()) {
        return;
    }
    QVector<qint64> ids;
    for (int i = 0; i < rows.size() && i < kMaxUnacked; ++i) {
        if (!rows.at(i).isEmpty()) {
            ids.push_back(rows.at(i).at(0).toInteger());
        }
    }
    if (ids.isEmpty()) {
        return;
    }
    QByteArray payload = header(kTagQuery);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << ids;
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
    QSet<qint64> wanted;
    for (int i = 0; i < asked.size(); ++i) {
        wanted.insert(asked.at(i));
    }
    QList<DbParam> range;
    range << DbParam::integerParam(*std::min_element(asked.begin(), asked.end()))
          << DbParam::integerParam(*std::max_element(asked.begin(), asked.end()));
    QString error;
    QList<DbRow> rows;
    if (!connect(&error)
        || !m_db->queryRows(QStringLiteral("SELECT \"LOCALID\", \"ACKPERSON\" FROM \"HTCOSLOG\" "
                                           "WHERE \"REMOTEID\" = 0 AND \"FLAGACK\" = 1 AND "
                                           "\"LOCALID\" >= ? AND \"LOCALID\" <= ?"),
                            range, &rows, &error)) {
        fail(error, nowMs);
        return;
    }
    QVector<qint64> ids;
    QStringList persons;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 2) {
            continue;
        }
        const qint64 id = rows.at(i).at(0).toInteger();
        if (wanted.contains(id)) {
            ids.push_back(id);
            persons << rows.at(i).at(1).text();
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
