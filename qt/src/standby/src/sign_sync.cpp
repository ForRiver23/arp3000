#include "sign_sync.h"

#include "arp/db/transaction.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QHash>
#include <QIODevice>
#include <QList>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <cstdio>

namespace arp {
namespace standby {
namespace {

const char kTagReport = 'V';
const char kTagModels = 'M';
const char kTagHisRows = 'H';
const char kTagDataRows = 'D';
const char kTagQuery = 'Q';
const char kTagAnswer = 'A';

const qint64 kReportPeriodMs = 200;
const qint64 kQueryPeriodMs = 250;
const qint64 kResendQuietMs = 500;
const qint64 kRetryMs = 1000;
const int kRowBudget = 48000;
const int kMaxSingleRowBytes = 55000;
const int kMessagesPerReport = 4;
const qint64 kIdWindow = 200;
const int kMaxActiveQuery = 1000;
const quint32 kStreamMagic = 0x53474e31u;

const int kModelColumnCount = 18;
const int kHisColumnCount = 12;
const int kDataColumnCount = 12;

const char kModelColumns[] =
    "\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", \"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", "
    "\"SHOWTYPE\", \"BMPIMAGE\", \"SIGNDES\", \"COLOR\", \"BACKCOLOR\", \"TEXTPOS\", "
    "\"FONTPOINTSIZE\", \"FONTWEIGHT\", \"FONTORIENTATION\", \"FONTITALIC\", "
    "\"FONTUNDERLINE\", \"FONTFACENAME\"";

const char kHisInsertColumns[] =
    "\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", "
    "\"CREATEPERSON\", \"CREATETIME\", \"OVERPERSON\", \"OVERTIME\", \"SIGNONLINE\"";

const char kDataColumns[] =
    "\"LOCALID\", \"REMOTEID\", \"SIGNINDEX\", \"PICNAME\", \"SIGNTYPE\", \"POINTX\", "
    "\"POINTY\", \"TEXTCOLOR\", \"BACKCOLOR\", \"TEXTNAME\", \"SHOWTEXT\", \"NOACTIVE\"";

bool isHisDateColumn(int col)
{
    return col == 8 || col == 10;
}

QString hisSelectColumns(const arp::db::SqlDialect &dialect)
{
    return QStringLiteral(
               "\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", "
               "\"CREATEPERSON\", %1, \"OVERPERSON\", %2, \"SIGNONLINE\"")
        .arg(dialect.dateText(QStringLiteral("\"CREATETIME\"")),
             dialect.dateText(QStringLiteral("\"OVERTIME\"")));
}

QByteArray makeHeader(char tag)
{
    QByteArray out;
    out.append(SignSync::kPrefix);
    out.append(tag);
    return out;
}

quint64 fnv1aUpdate(quint64 hash, const void *data, int len)
{
    const quint8 *bytes = static_cast<const quint8 *>(data);
    for (int i = 0; i < len; ++i) {
        hash ^= static_cast<quint64>(bytes[i]);
        hash *= 1099511628211ULL;
    }
    return hash;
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

quint64 fnv1aUpdateValue(quint64 hash, const DbValue &value)
{
    quint8 kind = static_cast<quint8>(DbValue::Null);
    QByteArray encoded;
    const QByteArray *payload = &value.data;
    if (value.isText()) {
        kind = static_cast<quint8>(DbValue::Text);
    } else if (value.isBytes()) {
        kind = static_cast<quint8>(DbValue::Bytes);
    } else if (value.isInteger() || value.isReal()) {
        kind = static_cast<quint8>(DbValue::Text);
        encoded = value.text().toUtf8();
        payload = &encoded;
    }
    hash = fnv1aUpdate(hash, &kind, 1);
    const quint32 len = static_cast<quint32>(payload->size());
    hash = fnv1aUpdate(hash, &len, sizeof(len));
    if (!payload->isEmpty()) {
        hash = fnv1aUpdate(hash, payload->constData(), payload->size());
    }
    return hash;
}

QString normalizeDateText(const DbValue &value)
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

struct HisFingerprint {
    qint64 modelId = 0;
    qint64 equipId = 0;
    QString createPerson;
    QString createTime;

    bool operator==(const HisFingerprint &other) const
    {
        return modelId == other.modelId && equipId == other.equipId
            && createPerson == other.createPerson && createTime == other.createTime;
    }
};

struct DataFingerprint {
    QString picName;
    qint64 signType = 0;
    qint64 pointX = 0;
    qint64 pointY = 0;
    QString textName;

    bool operator==(const DataFingerprint &other) const
    {
        return picName == other.picName && signType == other.signType && pointX == other.pointX
            && pointY == other.pointY && textName == other.textName;
    }
};

bool hisRowIsClosed(const DbValue &overTime, const DbValue &signOnline)
{
    return signOnline.toInteger() == 0 || !normalizeDateText(overTime).isEmpty();
}

}  // namespace

SignSync::SignSync()
    : m_db(nullptr)
    , m_dialect()
    , m_enabled(false)
    , m_rolesResolved(false)
    , m_localPrimary(false)
    , m_lastReportMs(-kReportPeriodMs)
    , m_lastQueryMs(-kQueryPeriodMs)
    , m_retryAfterMs(0)
    , m_reportNow(false)
    , m_lastSentModelDigest(0)
    , m_lastSentModelMs(-kResendQuietMs)
    , m_lastSentHisAfter(-1)
    , m_lastSentHisMs(-kResendQuietMs)
    , m_lastSentDataAfter(-1)
    , m_lastSentDataMs(-kResendQuietMs)
{
}

void SignSync::configure(arp::db::Database *db, const QString &iniPath)
{
    m_db = db;
    m_iniPath = iniPath;
    m_enabled = db != nullptr && !iniPath.isEmpty();
}

bool SignSync::enabled() const
{
    return m_enabled;
}

bool SignSync::isSignMessage(const QByteArray &payload)
{
    return payload.size() >= 2 && payload.at(0) == kPrefix;
}

const SignSyncStats &SignSync::stats() const
{
    return m_stats;
}

bool SignSync::connect(QString *error)
{
    if (!m_db->isOpen()) {
        if (!m_db->loadFromIni(m_iniPath, error) || !m_db->open(error)) {
            return false;
        }
    }
    m_dialect = arp::db::SqlDialect(m_db->driver());
    return true;
}

void SignSync::fail(const QString &error, qint64 nowMs)
{
    if (m_stats.failures == 0 || error != m_stats.lastError) {
        std::fprintf(stderr, "%s: sign sync: %s\n",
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

bool SignSync::send(const QByteArray &payload, netbus::NetBus *bus, const QString &process)
{
    m_stats.messagesSent += 1;
    m_stats.bytesSent += static_cast<quint64>(payload.size());
    return bus->send(process, process, netbus::kBusTcp,
                     netbus::NodeEndpoint::fieldNamePlaceholder(), payload);
}

bool SignSync::refreshLocalState(QString *error)
{
    QList<DbRow> modelRows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM \"CFGSIGNMODEL\" ORDER BY \"SIGNID\"")
                             .arg(QLatin1String(kModelColumns)),
                         QList<DbParam>(), &modelRows, error)) {
        return false;
    }
    quint64 digest = 0;
    if (!modelRows.isEmpty()) {
        digest = 14695981039346656037ULL;
        for (int r = 0; r < modelRows.size(); ++r) {
            const DbRow &row = modelRows.at(r);
            for (int c = 0; c < kModelColumnCount && c < row.size(); ++c) {
                digest = fnv1aUpdateValue(digest, row.at(c));
            }
        }
        if (digest == 0) {
            digest = 1;
        }
    }
    m_stats.localModelDigest = digest;

    QList<DbRow> hisMaxRows;
    if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"ID\") FROM \"HISSIGNDATA\""),
                         QList<DbParam>(), &hisMaxRows, error)) {
        return false;
    }
    m_stats.localMaxHis = (hisMaxRows.isEmpty() || hisMaxRows.at(0).isEmpty())
                              ? 0
                              : hisMaxRows.at(0).at(0).toInteger();

    QList<DbRow> dataMaxRows;
    if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"SIGNDATA\""),
                         QList<DbParam>(), &dataMaxRows, error)) {
        return false;
    }
    m_stats.localMaxData = (dataMaxRows.isEmpty() || dataMaxRows.at(0).isEmpty())
                               ? 0
                               : dataMaxRows.at(0).at(0).toInteger();
    return true;
}

void SignSync::tick(qint64 nowMs, bool rolesResolved, bool localPrimary, netbus::NetBus *bus,
                    const QString &process)
{
    m_rolesResolved = rolesResolved;
    m_localPrimary = localPrimary;
    if (!m_enabled || !rolesResolved || nowMs < m_retryAfterMs) {
        return;
    }
    if (m_reportNow || nowMs - m_lastReportMs >= kReportPeriodMs) {
        report(nowMs, bus, process);
    }
    if (nowMs >= m_retryAfterMs && nowMs - m_lastQueryMs >= kQueryPeriodMs) {
        m_lastQueryMs = nowMs;
        sendActiveQuery(nowMs, bus, process);
    }
}

void SignSync::report(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    m_reportNow = false;
    m_lastReportMs = nowMs;
    QString error;
    if (!connect(&error) || !refreshLocalState(&error)) {
        fail(error, nowMs);
        return;
    }
    QByteArray payload = makeHeader(kTagReport);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << m_stats.localModelDigest << m_stats.localMaxHis << m_stats.localMaxData;
    send(payload, bus, process);

    if (m_localPrimary && m_stats.localModelDigest != 0
        && m_stats.peerModelDigest != m_stats.localModelDigest) {
        sendModels(nowMs, bus, process);
    }
    if (m_stats.peerMaxHis >= 0 && m_stats.localMaxHis > m_stats.peerMaxHis) {
        sendHisRows(m_stats.peerMaxHis, nowMs, bus, process);
    }
    if (m_stats.peerMaxData >= 0 && m_stats.localMaxData > m_stats.peerMaxData) {
        sendDataRows(m_stats.peerMaxData, nowMs, bus, process);
    }
}

void SignSync::handleMessage(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                             const QString &process)
{
    if (!m_enabled || !isSignMessage(payload) || !m_rolesResolved) {
        return;
    }
    const char tag = payload.at(1);
    if (tag == kTagReport) {
        QDataStream in(payload.mid(2));
        in.setVersion(QDataStream::Qt_5_6);
        quint64 peerDigest = 0;
        qint64 peerHis = 0;
        qint64 peerData = 0;
        in >> peerDigest >> peerHis >> peerData;
        if (in.status() != QDataStream::Ok) {
            return;
        }
        m_stats.peerModelDigest = peerDigest;
        m_stats.peerMaxHis = peerHis;
        m_stats.peerMaxData = peerData;
        if (m_localPrimary && m_stats.localModelDigest != 0
            && peerDigest != m_stats.localModelDigest) {
            sendModels(nowMs, bus, process);
        }
        if (m_stats.localMaxHis > peerHis) {
            sendHisRows(peerHis, nowMs, bus, process);
        } else if (m_stats.localMaxHis < peerHis) {
            m_reportNow = true;
        }
        if (m_stats.localMaxData > peerData) {
            sendDataRows(peerData, nowMs, bus, process);
        } else if (m_stats.localMaxData < peerData) {
            m_reportNow = true;
        }
    } else if (tag == kTagModels) {
        applyModels(payload, nowMs, bus, process);
    } else if (tag == kTagHisRows) {
        applyHisRows(payload, nowMs, bus, process);
    } else if (tag == kTagDataRows) {
        applyDataRows(payload, nowMs, bus, process);
    } else if (tag == kTagQuery) {
        answerActiveQuery(payload, nowMs, bus, process);
    } else if (tag == kTagAnswer) {
        applyClosures(payload, nowMs, bus, process);
    }
}

void SignSync::sendModels(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (m_stats.localModelDigest == m_lastSentModelDigest
        && nowMs - m_lastSentModelMs < kResendQuietMs) {
        return;
    }
    m_lastSentModelDigest = m_stats.localModelDigest;
    m_lastSentModelMs = nowMs;
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM \"CFGSIGNMODEL\" ORDER BY \"SIGNID\"")
                             .arg(QLatin1String(kModelColumns)),
                         QList<DbParam>(), &rows, &error)) {
        fail(error, nowMs);
        return;
    }
    int idx = 0;
    while (idx < rows.size()) {
        QByteArray rowsBytes;
        QDataStream rowsOut(&rowsBytes, QIODevice::WriteOnly);
        rowsOut.setVersion(QDataStream::Qt_5_6);
        quint32 batchCount = 0;
        while (idx < rows.size()) {
            QByteArray oneRow;
            QDataStream oneOut(&oneRow, QIODevice::WriteOnly);
            oneOut.setVersion(QDataStream::Qt_5_6);
            const DbRow &row = rows.at(idx);
            for (int c = 0; c < kModelColumnCount && c < row.size(); ++c) {
                writeWireValue(oneOut, row.at(c));
            }
            if (oneRow.size() > kMaxSingleRowBytes) {
                // 单条模板图像超过单帧上限时仅清空 BLOB 保留闭锁规则字段，绝不丢弃闭锁语义。
                oneRow.clear();
                QDataStream fallbackOut(&oneRow, QIODevice::WriteOnly);
                fallbackOut.setVersion(QDataStream::Qt_5_6);
                for (int c = 0; c < kModelColumnCount && c < row.size(); ++c) {
                    if (c == 7) {
                        fallbackOut << static_cast<quint8>(DbValue::Null) << QByteArray();
                    } else {
                        writeWireValue(fallbackOut, row.at(c));
                    }
                }
            }
            if (batchCount > 0 && rowsBytes.size() + oneRow.size() > kRowBudget) {
                break;
            }
            rowsBytes.append(oneRow);
            batchCount += 1;
            idx += 1;
        }
        if (batchCount == 0) {
            break;
        }
        QByteArray payload = makeHeader(kTagModels);
        QDataStream out(&payload, QIODevice::Append);
        out.setVersion(QDataStream::Qt_5_6);
        out << kStreamMagic << static_cast<quint32>(kModelColumnCount) << batchCount;
        payload.append(rowsBytes);
        send(payload, bus, process);
    }
}

void SignSync::applyModels(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                           const QString &process)
{
    if (nowMs < m_retryAfterMs || m_localPrimary) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint32 cols = 0;
    quint32 rowCount = 0;
    in >> magic >> cols >> rowCount;
    if (in.status() != QDataStream::Ok || magic != kStreamMagic
        || cols != static_cast<quint32>(kModelColumnCount) || rowCount == 0 || rowCount > 10000u) {
        return;
    }
    QVector<qint64> signIds;
    QVector<QList<DbParam> > rows;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        qint64 signId = 0;
        for (quint32 c = 0; c < cols; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                signId = value.toInteger();
            }
            params << paramOf(value);
        }
        signIds.push_back(signId);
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
    arp::db::Transaction tx(m_db);
    if (transactional && !tx.begin(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString delSql = QStringLiteral("DELETE FROM \"CFGSIGNMODEL\" WHERE \"SIGNID\" = ?");
    const QString insSql = QStringLiteral(
                               "INSERT INTO \"CFGSIGNMODEL\" (%1) VALUES "
                               "(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
                               .arg(QLatin1String(kModelColumns));
    for (int i = 0; i < rows.size(); ++i) {
        QList<DbParam> key;
        key << DbParam::integerParam(signIds.at(i));
        if (!m_db->execParams(delSql, key, &error)
            || !m_db->execParams(insSql, rows.at(i), &error)) {
            fail(error, nowMs);
            return;
        }
    }
    if (transactional && !tx.commit(&error)) {
        fail(error, nowMs);
        return;
    }
    m_stats.modelsApplied += static_cast<quint64>(rows.size());
    m_stats.appliedOps += 1;
    report(nowMs, bus, process);
}

void SignSync::sendHisRows(qint64 afterId, qint64 nowMs, netbus::NetBus *bus,
                           const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (afterId == m_lastSentHisAfter && nowMs - m_lastSentHisMs < kResendQuietMs) {
        return;
    }
    m_lastSentHisAfter = afterId;
    m_lastSentHisMs = nowMs;
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString sql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" WHERE \"ID\" > ? "
                                       "AND \"ID\" <= ? ORDER BY \"ID\"")
                            .arg(hisSelectColumns(m_dialect));
    qint64 from = afterId;
    int messages = 0;
    while (from < m_stats.localMaxHis && messages < kMessagesPerReport) {
        QByteArray rowsBytes;
        QDataStream rowsOut(&rowsBytes, QIODevice::WriteOnly);
        rowsOut.setVersion(QDataStream::Qt_5_6);
        quint32 rowCount = 0;
        while (from < m_stats.localMaxHis && rowsBytes.size() < kRowBudget) {
            const qint64 to = std::min(m_stats.localMaxHis, from + kIdWindow);
            QList<DbRow> rows;
            QList<DbParam> params;
            params << DbParam::integerParam(from) << DbParam::integerParam(to);
            if (!m_db->queryRows(sql, params, &rows, &error)) {
                fail(error, nowMs);
                return;
            }
            for (int r = 0; r < rows.size(); ++r) {
                const DbRow &row = rows.at(r);
                for (int c = 0; c < kHisColumnCount && c < row.size(); ++c) {
                    writeWireValue(rowsOut, row.at(c));
                }
                rowCount += 1;
            }
            from = to;
        }
        if (rowCount == 0) {
            break;
        }
        QByteArray payload = makeHeader(kTagHisRows);
        QDataStream out(&payload, QIODevice::Append);
        out.setVersion(QDataStream::Qt_5_6);
        out << kStreamMagic << static_cast<quint32>(kHisColumnCount) << rowCount;
        payload.append(rowsBytes);
        send(payload, bus, process);
        messages += 1;
    }
}

void SignSync::applyHisRows(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                            const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint32 cols = 0;
    quint32 rowCount = 0;
    in >> magic >> cols >> rowCount;
    if (in.status() != QDataStream::Ok || magic != kStreamMagic
        || cols != static_cast<quint32>(kHisColumnCount) || rowCount == 0 || rowCount > 100000u) {
        return;
    }
    QVector<QList<DbParam> > rows;
    QVector<qint64> ids;
    QVector<HisFingerprint> fingerprints;
    QVector<bool> incomingClosed;
    QVector<DbParam> incomingOverPerson;
    QVector<DbParam> incomingOverTime;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        HisFingerprint fp;
        DbValue overPersonVal;
        DbValue overTimeVal;
        DbValue onlineVal;
        for (quint32 c = 0; c < cols; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                ids.push_back(value.toInteger());
            } else if (c == 1) {
                fp.modelId = value.toInteger();
            } else if (c == 2) {
                fp.equipId = value.toInteger();
            } else if (c == 7) {
                fp.createPerson = value.text().trimmed();
            } else if (c == 8) {
                fp.createTime = normalizeDateText(value);
            } else if (c == 9) {
                overPersonVal = value;
            } else if (c == 10) {
                overTimeVal = value;
            } else if (c == 11) {
                onlineVal = value;
            }
            params << (isHisDateColumn(static_cast<int>(c)) ? dateParamOf(value) : paramOf(value));
        }
        rows.push_back(params);
        fingerprints.push_back(fp);
        incomingClosed.push_back(hisRowIsClosed(overTimeVal, onlineVal));
        incomingOverPerson.push_back(paramOf(overPersonVal));
        incomingOverTime.push_back(dateParamOf(overTimeVal));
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
    arp::db::Transaction tx(m_db);
    if (transactional && !tx.begin(&error)) {
        fail(error, nowMs);
        return;
    }
    const qint64 low = *std::min_element(ids.begin(), ids.end());
    const qint64 high = *std::max_element(ids.begin(), ids.end());
    QList<DbRow> existing;
    QList<DbParam> range;
    range << DbParam::integerParam(low) << DbParam::integerParam(high);
    if (!m_db->queryRows(
            QStringLiteral("SELECT \"ID\", \"MODELID\", \"EQUIPID\", \"CREATEPERSON\", %1, %2, "
                           "\"SIGNONLINE\" FROM \"HISSIGNDATA\" WHERE \"ID\" >= ? AND \"ID\" <= ?")
                .arg(m_dialect.dateText(QStringLiteral("\"CREATETIME\"")),
                     m_dialect.dateText(QStringLiteral("\"OVERTIME\""))),
            range, &existing, &error)) {
        fail(error, nowMs);
        return;
    }
    struct ExistingHis {
        HisFingerprint fp;
        bool closed = false;
    };
    QHash<qint64, ExistingHis> present;
    for (int i = 0; i < existing.size(); ++i) {
        const DbRow &row = existing.at(i);
        if (row.size() >= 7) {
            ExistingHis ex;
            ex.fp.modelId = row.at(1).toInteger();
            ex.fp.equipId = row.at(2).toInteger();
            ex.fp.createPerson = row.at(3).text().trimmed();
            ex.fp.createTime = normalizeDateText(row.at(4));
            ex.closed = hisRowIsClosed(row.at(5), row.at(6));
            present.insert(row.at(0).toInteger(), ex);
        }
    }
    const QString slot = m_dialect.dateSlot();
    const QString insertSql = QStringLiteral(
                                  "INSERT INTO \"HISSIGNDATA\" (%1) VALUES "
                                  "(?, ?, ?, ?, ?, ?, ?, ?, %2, ?, %2, ?)")
                                  .arg(QLatin1String(kHisInsertColumns), slot);
    const QString closeSql = QStringLiteral(
                                 "UPDATE \"HISSIGNDATA\" SET \"OVERPERSON\" = ?, \"OVERTIME\" = %1, "
                                 "\"SIGNONLINE\" = 0 WHERE \"ID\" = ? AND \"SIGNONLINE\" <> 0")
                                 .arg(slot);
    bool maxLoaded = false;
    qint64 nextFreeId = std::max(m_stats.localMaxHis, high);
    qint64 maxWritten = high;
    quint64 inserted = 0;
    quint64 closed = 0;
    for (int r = 0; r < rows.size(); ++r) {
        QList<DbParam> rowParams = rows.at(r);
        const qint64 rowId = ids.at(r);
        if (present.contains(rowId)) {
            const ExistingHis &ex = present.value(rowId);
            if (ex.fp == fingerprints.at(r)) {
                if (!ex.closed && incomingClosed.at(r)) {
                    QList<DbParam> upd;
                    upd << incomingOverPerson.at(r) << incomingOverTime.at(r)
                        << DbParam::integerParam(rowId);
                    if (!m_db->execParams(closeSql, upd, &error)) {
                        fail(error, nowMs);
                        return;
                    }
                    closed += 1;
                }
                continue;
            }
            if (!maxLoaded) {
                QList<DbRow> maxRows;
                if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"ID\") FROM \"HISSIGNDATA\""),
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
            ExistingHis placed;
            placed.fp = fingerprints.at(r);
            placed.closed = incomingClosed.at(r);
            present.insert(reallocatedId, placed);
            maxWritten = std::max(maxWritten, reallocatedId);
            std::fprintf(stderr, "%s: sign sync: reallocated colliding HISSIGNDATA ID %lld -> %lld\n",
                         QCoreApplication::applicationName().toUtf8().constData(),
                         static_cast<long long>(rowId), static_cast<long long>(reallocatedId));
        } else {
            ExistingHis placed;
            placed.fp = fingerprints.at(r);
            placed.closed = incomingClosed.at(r);
            present.insert(rowId, placed);
        }
        if (!m_db->execParams(insertSql, rowParams, &error)) {
            fail(error, nowMs);
            return;
        }
        inserted += 1;
    }
    if (transactional && !tx.commit(&error)) {
        fail(error, nowMs);
        return;
    }
    m_stats.historyInserted += inserted;
    m_stats.historyClosed += closed;
    if (inserted > 0 || closed > 0) {
        m_stats.appliedOps += 1;
    }
    m_stats.localMaxHis = std::max(m_stats.localMaxHis, maxWritten);
    report(nowMs, bus, process);
}

void SignSync::sendDataRows(qint64 afterId, qint64 nowMs, netbus::NetBus *bus,
                            const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (afterId == m_lastSentDataAfter && nowMs - m_lastSentDataMs < kResendQuietMs) {
        return;
    }
    m_lastSentDataAfter = afterId;
    m_lastSentDataMs = nowMs;
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString sql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" WHERE \"LOCALID\" > ? "
                                       "AND \"LOCALID\" <= ? ORDER BY \"LOCALID\"")
                            .arg(QLatin1String(kDataColumns));
    qint64 from = afterId;
    int messages = 0;
    while (from < m_stats.localMaxData && messages < kMessagesPerReport) {
        QByteArray rowsBytes;
        QDataStream rowsOut(&rowsBytes, QIODevice::WriteOnly);
        rowsOut.setVersion(QDataStream::Qt_5_6);
        quint32 rowCount = 0;
        while (from < m_stats.localMaxData && rowsBytes.size() < kRowBudget) {
            const qint64 to = std::min(m_stats.localMaxData, from + kIdWindow);
            QList<DbRow> rows;
            QList<DbParam> params;
            params << DbParam::integerParam(from) << DbParam::integerParam(to);
            if (!m_db->queryRows(sql, params, &rows, &error)) {
                fail(error, nowMs);
                return;
            }
            for (int r = 0; r < rows.size(); ++r) {
                const DbRow &row = rows.at(r);
                for (int c = 0; c < kDataColumnCount && c < row.size(); ++c) {
                    writeWireValue(rowsOut, row.at(c));
                }
                rowCount += 1;
            }
            from = to;
        }
        if (rowCount == 0) {
            break;
        }
        QByteArray payload = makeHeader(kTagDataRows);
        QDataStream out(&payload, QIODevice::Append);
        out.setVersion(QDataStream::Qt_5_6);
        out << kStreamMagic << static_cast<quint32>(kDataColumnCount) << rowCount;
        payload.append(rowsBytes);
        send(payload, bus, process);
        messages += 1;
    }
}

void SignSync::applyDataRows(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                             const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint32 cols = 0;
    quint32 rowCount = 0;
    in >> magic >> cols >> rowCount;
    if (in.status() != QDataStream::Ok || magic != kStreamMagic
        || cols != static_cast<quint32>(kDataColumnCount) || rowCount == 0 || rowCount > 100000u) {
        return;
    }
    QVector<QList<DbParam> > rows;
    QVector<qint64> ids;
    QVector<DataFingerprint> fingerprints;
    QVector<bool> incomingClosed;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        DataFingerprint fp;
        qint64 noActive = 0;
        for (quint32 c = 0; c < cols; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                ids.push_back(value.toInteger());
            } else if (c == 3) {
                fp.picName = value.text().trimmed();
            } else if (c == 4) {
                fp.signType = value.toInteger();
            } else if (c == 5) {
                fp.pointX = value.toInteger();
            } else if (c == 6) {
                fp.pointY = value.toInteger();
            } else if (c == 9) {
                fp.textName = value.text().trimmed();
            } else if (c == 11) {
                noActive = value.toInteger();
            }
            params << paramOf(value);
        }
        rows.push_back(params);
        fingerprints.push_back(fp);
        incomingClosed.push_back(noActive != 0);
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
    arp::db::Transaction tx(m_db);
    if (transactional && !tx.begin(&error)) {
        fail(error, nowMs);
        return;
    }
    const qint64 low = *std::min_element(ids.begin(), ids.end());
    const qint64 high = *std::max_element(ids.begin(), ids.end());
    QList<DbRow> existing;
    QList<DbParam> range;
    range << DbParam::integerParam(low) << DbParam::integerParam(high);
    if (!m_db->queryRows(
            QStringLiteral("SELECT \"LOCALID\", \"PICNAME\", \"SIGNTYPE\", \"POINTX\", \"POINTY\", "
                           "\"TEXTNAME\", \"NOACTIVE\" FROM \"SIGNDATA\" "
                           "WHERE \"LOCALID\" >= ? AND \"LOCALID\" <= ?"),
            range, &existing, &error)) {
        fail(error, nowMs);
        return;
    }
    struct ExistingData {
        DataFingerprint fp;
        bool closed = false;
    };
    QHash<qint64, ExistingData> present;
    for (int i = 0; i < existing.size(); ++i) {
        const DbRow &row = existing.at(i);
        if (row.size() >= 7) {
            ExistingData ex;
            ex.fp.picName = row.at(1).text().trimmed();
            ex.fp.signType = row.at(2).toInteger();
            ex.fp.pointX = row.at(3).toInteger();
            ex.fp.pointY = row.at(4).toInteger();
            ex.fp.textName = row.at(5).text().trimmed();
            ex.closed = row.at(6).toInteger() != 0;
            present.insert(row.at(0).toInteger(), ex);
        }
    }
    const QString insertSql = QStringLiteral(
                                  "INSERT INTO \"SIGNDATA\" (%1) VALUES "
                                  "(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
                                  .arg(QLatin1String(kDataColumns));
    const QString closeSql = QStringLiteral(
        "UPDATE \"SIGNDATA\" SET \"NOACTIVE\" = 1 WHERE \"LOCALID\" = ? AND \"NOACTIVE\" = 0");
    bool maxLoaded = false;
    qint64 nextFreeId = std::max(m_stats.localMaxData, high);
    qint64 maxWritten = high;
    quint64 inserted = 0;
    quint64 closed = 0;
    for (int r = 0; r < rows.size(); ++r) {
        QList<DbParam> rowParams = rows.at(r);
        const qint64 rowId = ids.at(r);
        if (present.contains(rowId)) {
            const ExistingData &ex = present.value(rowId);
            if (ex.fp == fingerprints.at(r)) {
                if (!ex.closed && incomingClosed.at(r)) {
                    QList<DbParam> key;
                    key << DbParam::integerParam(rowId);
                    if (!m_db->execParams(closeSql, key, &error)) {
                        fail(error, nowMs);
                        return;
                    }
                    closed += 1;
                }
                continue;
            }
            if (!maxLoaded) {
                QList<DbRow> maxRows;
                if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"SIGNDATA\""),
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
            ExistingData placed;
            placed.fp = fingerprints.at(r);
            placed.closed = incomingClosed.at(r);
            present.insert(reallocatedId, placed);
            maxWritten = std::max(maxWritten, reallocatedId);
        } else {
            ExistingData placed;
            placed.fp = fingerprints.at(r);
            placed.closed = incomingClosed.at(r);
            present.insert(rowId, placed);
        }
        if (!m_db->execParams(insertSql, rowParams, &error)) {
            fail(error, nowMs);
            return;
        }
        inserted += 1;
    }
    if (transactional && !tx.commit(&error)) {
        fail(error, nowMs);
        return;
    }
    m_stats.signDataInserted += inserted;
    m_stats.signDataClosed += closed;
    if (inserted > 0 || closed > 0) {
        m_stats.appliedOps += 1;
    }
    m_stats.localMaxData = std::max(m_stats.localMaxData, maxWritten);
    report(nowMs, bus, process);
}

void SignSync::sendActiveQuery(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> activeHis;
    const QString hisSql = QStringLiteral(
                               "SELECT \"ID\", \"MODELID\", \"EQUIPID\", \"CREATEPERSON\", %1 "
                               "FROM \"HISSIGNDATA\" WHERE \"SIGNONLINE\" <> 0 AND "
                               "\"OVERTIME\" IS NULL ORDER BY \"ID\" DESC")
                               .arg(m_dialect.dateText(QStringLiteral("\"CREATETIME\"")));
    if (!m_db->queryRows(m_dialect.paged(hisSql, 0, kMaxActiveQuery), QList<DbParam>(), &activeHis,
                         &error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> activeData;
    const QString dataSql = QStringLiteral(
        "SELECT \"LOCALID\", \"PICNAME\", \"SIGNTYPE\", \"POINTX\", \"POINTY\", \"TEXTNAME\" "
        "FROM \"SIGNDATA\" WHERE \"NOACTIVE\" = 0 ORDER BY \"LOCALID\" DESC");
    if (!m_db->queryRows(m_dialect.paged(dataSql, 0, kMaxActiveQuery), QList<DbParam>(),
                         &activeData, &error)) {
        fail(error, nowMs);
        return;
    }
    if (activeHis.isEmpty() && activeData.isEmpty()) {
        return;
    }
    QByteArray payload = makeHeader(kTagQuery);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << kStreamMagic << static_cast<quint32>(activeHis.size());
    for (int i = 0; i < activeHis.size(); ++i) {
        const DbRow &row = activeHis.at(i);
        out << row.at(0).toInteger() << row.at(1).toInteger() << row.at(2).toInteger()
            << row.at(3).text().trimmed() << normalizeDateText(row.at(4));
    }
    out << static_cast<quint32>(activeData.size());
    for (int i = 0; i < activeData.size(); ++i) {
        const DbRow &row = activeData.at(i);
        out << row.at(0).toInteger() << row.at(1).text().trimmed() << row.at(2).toInteger()
            << row.at(3).toInteger() << row.at(4).toInteger() << row.at(5).text().trimmed();
    }
    send(payload, bus, process);
}

void SignSync::answerActiveQuery(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                                 const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint32 hisCount = 0;
    in >> magic >> hisCount;
    if (in.status() != QDataStream::Ok || magic != kStreamMagic
        || hisCount > static_cast<quint32>(kMaxActiveQuery)) {
        return;
    }
    QHash<qint64, HisFingerprint> askedHis;
    qint64 hisLow = 0;
    qint64 hisHigh = 0;
    for (quint32 i = 0; i < hisCount && in.status() == QDataStream::Ok; ++i) {
        qint64 id = 0;
        HisFingerprint fp;
        in >> id >> fp.modelId >> fp.equipId >> fp.createPerson >> fp.createTime;
        askedHis.insert(id, fp);
        if (i == 0 || id < hisLow) {
            hisLow = id;
        }
        if (i == 0 || id > hisHigh) {
            hisHigh = id;
        }
    }
    quint32 dataCount = 0;
    in >> dataCount;
    if (in.status() != QDataStream::Ok || dataCount > static_cast<quint32>(kMaxActiveQuery)) {
        return;
    }
    QHash<qint64, DataFingerprint> askedData;
    qint64 dataLow = 0;
    qint64 dataHigh = 0;
    for (quint32 i = 0; i < dataCount && in.status() == QDataStream::Ok; ++i) {
        qint64 id = 0;
        DataFingerprint fp;
        in >> id >> fp.picName >> fp.signType >> fp.pointX >> fp.pointY >> fp.textName;
        askedData.insert(id, fp);
        if (i == 0 || id < dataLow) {
            dataLow = id;
        }
        if (i == 0 || id > dataHigh) {
            dataHigh = id;
        }
    }
    if (in.status() != QDataStream::Ok) {
        return;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }

    struct ClosedHis {
        qint64 id = 0;
        QString overPerson;
        QString overTime;
    };
    QVector<ClosedHis> closedHis;
    if (!askedHis.isEmpty()) {
        QList<DbRow> rows;
        QList<DbParam> range;
        range << DbParam::integerParam(hisLow) << DbParam::integerParam(hisHigh);
        if (!m_db->queryRows(
                QStringLiteral("SELECT \"ID\", \"MODELID\", \"EQUIPID\", \"CREATEPERSON\", %1, "
                               "\"OVERPERSON\", %2, \"SIGNONLINE\" FROM \"HISSIGNDATA\" "
                               "WHERE \"ID\" >= ? AND \"ID\" <= ? AND "
                               "(\"SIGNONLINE\" = 0 OR \"OVERTIME\" IS NOT NULL)")
                    .arg(m_dialect.dateText(QStringLiteral("\"CREATETIME\"")),
                         m_dialect.dateText(QStringLiteral("\"OVERTIME\""))),
                range, &rows, &error)) {
            fail(error, nowMs);
            return;
        }
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            if (row.size() < 8) {
                continue;
            }
            const qint64 id = row.at(0).toInteger();
            if (!askedHis.contains(id)) {
                continue;
            }
            HisFingerprint fp;
            fp.modelId = row.at(1).toInteger();
            fp.equipId = row.at(2).toInteger();
            fp.createPerson = row.at(3).text().trimmed();
            fp.createTime = normalizeDateText(row.at(4));
            if (askedHis.value(id) == fp) {
                ClosedHis item;
                item.id = id;
                item.overPerson = row.at(5).text();
                item.overTime = normalizeDateText(row.at(6));
                closedHis.push_back(item);
            }
        }
    }

    QVector<qint64> closedData;
    if (!askedData.isEmpty()) {
        QList<DbRow> rows;
        QList<DbParam> range;
        range << DbParam::integerParam(dataLow) << DbParam::integerParam(dataHigh);
        if (!m_db->queryRows(
                QStringLiteral("SELECT \"LOCALID\", \"PICNAME\", \"SIGNTYPE\", \"POINTX\", "
                               "\"POINTY\", \"TEXTNAME\" FROM \"SIGNDATA\" "
                               "WHERE \"LOCALID\" >= ? AND \"LOCALID\" <= ? AND \"NOACTIVE\" <> 0"),
                range, &rows, &error)) {
            fail(error, nowMs);
            return;
        }
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            if (row.size() < 6) {
                continue;
            }
            const qint64 id = row.at(0).toInteger();
            if (!askedData.contains(id)) {
                continue;
            }
            DataFingerprint fp;
            fp.picName = row.at(1).text().trimmed();
            fp.signType = row.at(2).toInteger();
            fp.pointX = row.at(3).toInteger();
            fp.pointY = row.at(4).toInteger();
            fp.textName = row.at(5).text().trimmed();
            if (askedData.value(id) == fp) {
                closedData.push_back(id);
            }
        }
    }

    if (closedHis.isEmpty() && closedData.isEmpty()) {
        return;
    }
    QByteArray reply = makeHeader(kTagAnswer);
    QDataStream out(&reply, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << kStreamMagic << static_cast<quint32>(closedHis.size());
    for (int i = 0; i < closedHis.size(); ++i) {
        out << closedHis.at(i).id << closedHis.at(i).overPerson << closedHis.at(i).overTime;
    }
    out << static_cast<quint32>(closedData.size());
    for (int i = 0; i < closedData.size(); ++i) {
        out << closedData.at(i);
    }
    send(reply, bus, process);
}

void SignSync::applyClosures(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                             const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    QDataStream in(payload.mid(2));
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint32 hisCount = 0;
    in >> magic >> hisCount;
    if (in.status() != QDataStream::Ok || magic != kStreamMagic
        || hisCount > static_cast<quint32>(kMaxActiveQuery)) {
        return;
    }
    struct ClosedHis {
        qint64 id = 0;
        QString overPerson;
        QString overTime;
    };
    QVector<ClosedHis> hisUpdates;
    for (quint32 i = 0; i < hisCount && in.status() == QDataStream::Ok; ++i) {
        ClosedHis item;
        in >> item.id >> item.overPerson >> item.overTime;
        hisUpdates.push_back(item);
    }
    quint32 dataCount = 0;
    in >> dataCount;
    if (in.status() != QDataStream::Ok || dataCount > static_cast<quint32>(kMaxActiveQuery)) {
        return;
    }
    QVector<qint64> dataUpdates;
    for (quint32 i = 0; i < dataCount && in.status() == QDataStream::Ok; ++i) {
        qint64 id = 0;
        in >> id;
        dataUpdates.push_back(id);
    }
    if (in.status() != QDataStream::Ok || (hisUpdates.isEmpty() && dataUpdates.isEmpty())) {
        return;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction tx(m_db);
    if (transactional && !tx.begin(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString closeHisSql = QStringLiteral(
                                    "UPDATE \"HISSIGNDATA\" SET \"OVERPERSON\" = ?, "
                                    "\"OVERTIME\" = %1, \"SIGNONLINE\" = 0 "
                                    "WHERE \"ID\" = ? AND \"SIGNONLINE\" <> 0")
                                    .arg(m_dialect.dateSlot());
    const QString closeDataSql = QStringLiteral(
        "UPDATE \"SIGNDATA\" SET \"NOACTIVE\" = 1 WHERE \"LOCALID\" = ? AND \"NOACTIVE\" = 0");
    quint64 closedHis = 0;
    for (int i = 0; i < hisUpdates.size(); ++i) {
        const ClosedHis &item = hisUpdates.at(i);
        QList<DbParam> params;
        params << (item.overPerson.isEmpty() ? DbParam::nullParam()
                                             : DbParam::text(item.overPerson));
        const QDateTime dt = QDateTime::fromString(item.overTime, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        params << (dt.isValid() ? arp::db::SqlDialect::dateParam(dt)
                                : (item.overTime.isEmpty() ? DbParam::nullParam()
                                                           : DbParam::text(item.overTime)));
        params << DbParam::integerParam(item.id);
        qint64 affected = 0;
        if (!m_db->execParams(closeHisSql, params, &affected, &error)) {
            fail(error, nowMs);
            return;
        }
        if (affected > 0) {
            closedHis += static_cast<quint64>(affected);
        }
    }
    quint64 closedData = 0;
    for (int i = 0; i < dataUpdates.size(); ++i) {
        QList<DbParam> params;
        params << DbParam::integerParam(dataUpdates.at(i));
        qint64 affected = 0;
        if (!m_db->execParams(closeDataSql, params, &affected, &error)) {
            fail(error, nowMs);
            return;
        }
        if (affected > 0) {
            closedData += static_cast<quint64>(affected);
        }
    }
    if (transactional && !tx.commit(&error)) {
        fail(error, nowMs);
        return;
    }
    m_stats.historyClosed += closedHis;
    m_stats.signDataClosed += closedData;
    if (closedHis > 0 || closedData > 0) {
        m_stats.appliedOps += 1;
        report(nowMs, bus, process);
    }
}

}  // namespace standby
}  // namespace arp
