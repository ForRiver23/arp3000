#include "event_sync.h"

#include "arp/db/transaction.h"

#include <QCoreApplication>
#include <QDataStream>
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
     "OPERATIONRESULT, FLAGACK, ACKPERSON"}};

QString tableName(int table)
{
    return QString::fromLatin1(kTables[table].name);
}

int columnCount(int table)
{
    return QString::fromLatin1(kTables[table].columns).split(QLatin1Char(',')).size();
}

qint64 integerOf(const DbValue &cell)
{
    bool ok = false;
    const qint64 value = cell.text().toLongLong(&ok);
    return ok ? value : static_cast<qint64>(cell.text().toDouble());
}

QByteArray header(char tag)
{
    QByteArray out;
    out.append(EventSync::kPrefix);
    out.append(tag);
    return out;
}

DbParam paramOf(const DbValue &value)
{
    if (value.isNull()) {
        return DbParam::nullParam();
    }
    if (value.isBytes()) {
        return DbParam::bytes(value.bytes());
    }
    return DbParam::text(value.text());
}

}  // namespace

EventSync::EventSync()
    : m_db(nullptr)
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
    return m_db->isOpen() || (m_db->loadFromIni(m_iniPath, error) && m_db->open(error));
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
        if (!m_db->queryRows(QStringLiteral("SELECT MAX(LOCALID) FROM %1 WHERE REMOTEID = 0")
                                 .arg(tableName(t)),
                             QList<DbParam>(), &rows, error)) {
            return false;
        }
        m_stats.localMax[t]
            = rows.isEmpty() || rows.at(0).at(0).isNull() ? 0 : integerOf(rows.at(0).at(0));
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
    if (nowMs - m_lastQueryMs >= kQueryPeriodMs) {
        m_lastQueryMs = nowMs;
        sendUnacked(bus, process);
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
        qint64 peer[kEventTableCount] = {0, 0, 0, 0};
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
        answerUnacked(payload, bus, process);
    } else if (tag == kTagAnswer) {
        applyAcks(payload);
    }
}

void EventSync::sendRows(int table, qint64 afterId, qint64 nowMs, netbus::NetBus *bus,
                         const QString &process)
{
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
    const QString sql = QStringLiteral("SELECT %1 FROM %2 WHERE REMOTEID = 0 AND LOCALID > ? "
                                       "AND LOCALID <= ? ORDER BY LOCALID")
                            .arg(QString::fromLatin1(kTables[table].columns), tableName(table));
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
                    rowsOut << static_cast<quint8>(row.at(c).kind) << row.at(c).data;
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
    if (in.status() != QDataStream::Ok || magic != kStreamMagic || table >= kEventTableCount
        || static_cast<int>(columns) != columnCount(table) || rowCount > 100000u) {
        return;
    }
    QVector<QList<DbParam> > rows;
    QVector<qint64> ids;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        for (quint32 c = 0; c < columns; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                ids.push_back(integerOf(value));
            }
            params << paramOf(value);
        }
        rows.push_back(params);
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
    // 目标库里这段 LOCALID 已有的行跳过（共用一个库、重发、双主期间各自编过同号的行）。
    const qint64 low = *std::min_element(ids.begin(), ids.end());
    const qint64 high = *std::max_element(ids.begin(), ids.end());
    QList<DbRow> existing;
    QList<DbParam> range;
    range << DbParam::integerParam(low) << DbParam::integerParam(high);
    if (!m_db->queryRows(QStringLiteral("SELECT LOCALID FROM %1 WHERE REMOTEID = 0 AND "
                                        "LOCALID >= ? AND LOCALID <= ?")
                             .arg(tableName(table)),
                         range, &existing, &error)) {
        fail(error, nowMs);
        return;
    }
    QSet<qint64> present;
    for (int i = 0; i < existing.size(); ++i) {
        present.insert(integerOf(existing.at(i).at(0)));
    }
    QStringList marks;
    for (quint32 c = 0; c < columns; ++c) {
        marks << QStringLiteral("?");
    }
    const QString insert = QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
                               .arg(tableName(table), QString::fromLatin1(kTables[table].columns),
                                    marks.join(QStringLiteral(", ")));
    quint64 inserted = 0;
    quint64 skipped = 0;
    for (int r = 0; r < rows.size(); ++r) {
        if (present.contains(ids.at(r))) {
            skipped += 1;
            continue;
        }
        if (!m_db->execParams(insert, rows.at(r), &error)) {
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
    m_stats.localMax[table] = std::max(m_stats.localMax[table], high);
    // 应用完立即报告，对端接着发下一批。
    if (nowMs - m_lastReportMs >= 0) {
        report(nowMs, bus, process);
    }
}

void EventSync::sendUnacked(netbus::NetBus *bus, const QString &process)
{
    QString error;
    QList<DbRow> rows;
    if (!connect(&error)
        || !m_db->queryRows(QStringLiteral("SELECT LOCALID FROM HTCOSLOG WHERE REMOTEID = 0 AND "
                                           "(FLAGACK = 0 OR FLAGACK IS NULL) ORDER BY LOCALID DESC"),
                            QList<DbParam>(), &rows, &error)) {
        m_stats.lastError = error;
        return;
    }
    if (rows.isEmpty()) {
        return;
    }
    QVector<qint64> ids;
    for (int i = 0; i < rows.size() && i < kMaxUnacked; ++i) {
        ids.push_back(integerOf(rows.at(i).at(0)));
    }
    QByteArray payload = header(kTagQuery);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << ids;
    send(payload, bus, process);
}

void EventSync::answerUnacked(const QByteArray &payload, netbus::NetBus *bus,
                              const QString &process)
{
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
        || !m_db->queryRows(QStringLiteral("SELECT LOCALID, ACKPERSON FROM HTCOSLOG WHERE "
                                           "REMOTEID = 0 AND FLAGACK = 1 AND LOCALID >= ? AND "
                                           "LOCALID <= ?"),
                            range, &rows, &error)) {
        m_stats.lastError = error;
        return;
    }
    QVector<qint64> ids;
    QStringList persons;
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 id = integerOf(rows.at(i).at(0));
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

void EventSync::applyAcks(const QByteArray &payload)
{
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
        m_stats.lastError = error;
        return;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(&error)) {
        m_stats.lastError = error;
        return;
    }
    const QString update = QStringLiteral(
        "UPDATE HTCOSLOG SET FLAGACK = 1, ACKPERSON = ? WHERE LOCALID = ? AND REMOTEID = 0 "
        "AND (FLAGACK = 0 OR FLAGACK IS NULL)");
    quint64 applied = 0;
    for (int i = 0; i < ids.size(); ++i) {
        QList<DbParam> params;
        params << DbParam::text(persons.at(i)) << DbParam::integerParam(ids.at(i));
        if (!m_db->execParams(update, params, &error)) {
            m_stats.lastError = error;
            return;
        }
        applied += 1;
    }
    if (transactional && !transaction.commit(&error)) {
        m_stats.lastError = error;
        return;
    }
    m_stats.acksApplied += applied;
}

}  // namespace standby
}  // namespace arp
