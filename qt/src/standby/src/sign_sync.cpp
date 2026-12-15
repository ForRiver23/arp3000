#include "sign_sync.h"

#include "arp/db/transaction.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QHash>
#include <QIODevice>
#include <QList>
#include <QSet>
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
const int kPageRows = 200;
const int kTailDigestWindow = 256;
const int kDedupTailRows = 1024;
const qint64 kDigestRefreshMs = 1000;
const int kMaxActiveQuery = 1000;
const quint32 kStreamMagic = 0x53474e31u;
const quint32 kDataRowsMagicV2 = 0x53474e32u;
const quint32 kQueryMagicV2 = 0x53474e33u;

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
    const QString createCol = dialect.oracleLike()
        ? (dialect.dateText(QStringLiteral("\"CREATETIME\""))
           + QStringLiteral(" AS \"CREATETIME\""))
        : QStringLiteral("\"CREATETIME\"");
    const QString overCol = dialect.oracleLike()
        ? (dialect.dateText(QStringLiteral("\"OVERTIME\""))
           + QStringLiteral(" AS \"OVERTIME\""))
        : QStringLiteral("\"OVERTIME\"");
    return QStringLiteral(
               "\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", "
               "\"CREATEPERSON\", %1, \"OVERPERSON\", %2, \"SIGNONLINE\"")
        .arg(createCol, overCol);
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
    qint64 pointX = 0;
    qint64 pointY = 0;
    qint64 sizeX = 0;
    qint64 sizeY = 0;
    QString createPerson;
    QString createTime;

    bool operator==(const HisFingerprint &other) const
    {
        return modelId == other.modelId && equipId == other.equipId && pointX == other.pointX
            && pointY == other.pointY && sizeX == other.sizeX && sizeY == other.sizeY
            && createPerson == other.createPerson && createTime == other.createTime;
    }

    QString toKey() const
    {
        return QStringLiteral("%1\x1f%2\x1f%3\x1f%4\x1f%5\x1f%6\x1f%7\x1f%8")
            .arg(modelId)
            .arg(equipId)
            .arg(pointX)
            .arg(pointY)
            .arg(sizeX)
            .arg(sizeY)
            .arg(createPerson, createTime);
    }
};

struct DataFingerprint {
    QString picName;
    qint64 signType = 0;
    qint64 pointX = 0;
    qint64 pointY = 0;
    qint64 textColor = 0;
    qint64 backColor = 0;
    QString textName;
    qint64 showText = 0;
    QString linkedHisKey;

    bool operator==(const DataFingerprint &other) const
    {
        return picName == other.picName && signType == other.signType && pointX == other.pointX
            && pointY == other.pointY && textColor == other.textColor
            && backColor == other.backColor && textName == other.textName
            && showText == other.showText && linkedHisKey == other.linkedHisKey;
    }

    QString toKey() const
    {
        return QStringLiteral("%1\x1f%2\x1f%3\x1f%4\x1f%5\x1f%6\x1f%7\x1f%8\x1f%9")
            .arg(picName)
            .arg(signType)
            .arg(pointX)
            .arg(pointY)
            .arg(textColor)
            .arg(backColor)
            .arg(textName)
            .arg(showText)
            .arg(linkedHisKey);
    }
};

HisFingerprint hisFingerprintFromRow(const DbRow &row)
{
    HisFingerprint fp;
    if (row.size() >= 9) {
        fp.modelId = row.at(1).toInteger();
        fp.equipId = row.at(2).toInteger();
        fp.pointX = row.at(3).toInteger();
        fp.pointY = row.at(4).toInteger();
        fp.sizeX = row.at(5).toInteger();
        fp.sizeY = row.at(6).toInteger();
        fp.createPerson = row.at(7).text().trimmed();
        fp.createTime = normalizeDateText(row.at(8));
    }
    return fp;
}

DataFingerprint dataFingerprintFromRow(const DbRow &row,
                                       const QHash<qint64, QString> &hisFpKeyById)
{
    DataFingerprint fp;
    if (row.size() >= 11) {
        const qint64 signIndex = row.at(2).toInteger();
        fp.picName = row.at(3).text().trimmed();
        fp.signType = row.at(4).toInteger();
        fp.pointX = row.at(5).toInteger();
        fp.pointY = row.at(6).toInteger();
        fp.textColor = row.at(7).toInteger();
        fp.backColor = row.at(8).toInteger();
        fp.textName = row.at(9).text().trimmed();
        fp.showText = row.at(10).toInteger();
        if (hisFpKeyById.contains(signIndex)) {
            fp.linkedHisKey = hisFpKeyById.value(signIndex);
        }
    }
    return fp;
}

quint64 hashKey64(const QString &key)
{
    const QByteArray utf8 = key.toUtf8();
    quint64 h = 14695981039346656037ULL;
    h = fnv1aUpdate(h, utf8.constData(), utf8.size());
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ULL;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebULL;
    h ^= h >> 31;
    return h == 0 ? 1ULL : h;
}

bool loadHisFingerprintKeysForIds(arp::db::Database *db, const arp::db::SqlDialect &dialect,
                                  const QVector<qint64> &signIndices,
                                  QHash<qint64, QString> *outById, QString *error)
{
    outById->clear();
    bool hasValid = false;
    qint64 low = 0;
    qint64 high = 0;
    for (int i = 0; i < signIndices.size(); ++i) {
        const qint64 idx = signIndices.at(i);
        if (idx <= 0) {
            continue;
        }
        if (!hasValid) {
            low = idx;
            high = idx;
            hasValid = true;
        } else {
            low = std::min(low, idx);
            high = std::max(high, idx);
        }
    }
    if (!hasValid) {
        return true;
    }
    QList<DbRow> hisRows;
    if ((high - low) <= 4096) {
        QList<DbParam> range;
        range << DbParam::integerParam(low) << DbParam::integerParam(high);
        if (!db->queryRows(QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" "
                                          "WHERE \"ID\" >= ? AND \"ID\" <= ? ORDER BY \"ID\"")
                               .arg(hisSelectColumns(dialect)),
                           range, &hisRows, error)) {
            return false;
        }
    } else {
        // SIGNINDEX 跨度极大（含历史清理空洞）时按 IN 分批精确取，绝不全表扫空洞。
        QSet<qint64> uniqueSet;
        for (int i = 0; i < signIndices.size(); ++i) {
            if (signIndices.at(i) > 0) {
                uniqueSet.insert(signIndices.at(i));
            }
        }
        const QList<qint64> uniqueIds = uniqueSet.values();
        const int batchLimit = dialect.inListLimit();
        for (int from = 0; from < uniqueIds.size(); from += batchLimit) {
            const int count = std::min(batchLimit, uniqueIds.size() - from);
            QStringList marks;
            QList<DbParam> params;
            for (int j = 0; j < count; ++j) {
                marks << QStringLiteral("?");
                params << DbParam::integerParam(uniqueIds.at(from + j));
            }
            QList<DbRow> chunk;
            if (!db->queryRows(QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" WHERE \"ID\" IN (%2)")
                                   .arg(hisSelectColumns(dialect),
                                        marks.join(QStringLiteral(", "))),
                               params, &chunk, error)) {
                return false;
            }
            hisRows.append(chunk);
        }
    }
    for (int i = 0; i < hisRows.size(); ++i) {
        const DbRow &row = hisRows.at(i);
        if (row.size() >= 9) {
            const qint64 id = row.at(0).toInteger();
            if (!outById->contains(id)) {
                outById->insert(id, hisFingerprintFromRow(row).toKey());
            }
        }
    }
    return true;
}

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
    , m_localHisTailDigest(0)
    , m_localHisTailAfterId(0)
    , m_localDataTailDigest(0)
    , m_localDataTailAfterId(0)
    , m_cachedDigestMaxHis(-1)
    , m_cachedDigestMaxData(-1)
    , m_lastDigestRefreshMs(-kDigestRefreshMs)
    , m_peerHisTailDigest(0)
    , m_peerDataTailDigest(0)
    , m_hasPeerTailDigests(false)
    , m_lastTailHisSentMs(-kResendQuietMs)
    , m_lastTailDataSentMs(-kResendQuietMs)
    , m_activeHisCursorId(0)
    , m_activeDataCursorId(0)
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

bool SignSync::refreshTailDigests(QString *error)
{
    QList<DbRow> hisTail;
    const QString hisTailSql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" ORDER BY \"ID\" DESC")
                                   .arg(hisSelectColumns(m_dialect));
    if (!m_db->queryRows(m_dialect.paged(hisTailSql, 0, kTailDigestWindow), QList<DbParam>(),
                         &hisTail, error)) {
        return false;
    }
    quint64 hisSum = 0;
    quint64 hisXor = 0;
    qint64 minHisId = 0;
    for (int i = 0; i < hisTail.size(); ++i) {
        const DbRow &row = hisTail.at(i);
        if (row.size() < 9) {
            continue;
        }
        const qint64 id = row.at(0).toInteger();
        if (i == 0 || id < minHisId) {
            minHisId = id;
        }
        const quint64 h = hashKey64(hisFingerprintFromRow(row).toKey());
        hisSum += h;
        hisXor ^= (h * 0x9e3779b97f4a7c15ULL);
    }
    quint64 hisDigest = hisSum ^ ((hisXor << 1) | (hisXor >> 63));
    if (hisDigest == 0 && !hisTail.isEmpty()) {
        hisDigest = 1ULL;
    }
    m_localHisTailDigest = hisDigest;
    m_localHisTailAfterId
        = (hisTail.size() < kTailDigestWindow || minHisId <= 1) ? 0 : (minHisId - 1);
    m_cachedDigestMaxHis = m_stats.localMaxHis;

    QList<DbRow> dataTail;
    const QString dataTailSql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" "
                                               "ORDER BY \"LOCALID\" DESC")
                                    .arg(QLatin1String(kDataColumns));
    if (!m_db->queryRows(m_dialect.paged(dataTailSql, 0, kTailDigestWindow), QList<DbParam>(),
                         &dataTail, error)) {
        return false;
    }
    QVector<qint64> signIndices;
    signIndices.reserve(dataTail.size());
    for (int i = 0; i < dataTail.size(); ++i) {
        if (dataTail.at(i).size() >= 3) {
            signIndices.push_back(dataTail.at(i).at(2).toInteger());
        }
    }
    QHash<qint64, QString> hisFpById;
    if (!loadHisFingerprintKeysForIds(m_db, m_dialect, signIndices, &hisFpById, error)) {
        return false;
    }
    quint64 dataSum = 0;
    quint64 dataXor = 0;
    qint64 minDataId = 0;
    for (int i = 0; i < dataTail.size(); ++i) {
        const DbRow &row = dataTail.at(i);
        if (row.size() < 11) {
            continue;
        }
        const qint64 id = row.at(0).toInteger();
        if (i == 0 || id < minDataId) {
            minDataId = id;
        }
        const quint64 h = hashKey64(dataFingerprintFromRow(row, hisFpById).toKey());
        dataSum += h;
        dataXor ^= (h * 0x9e3779b97f4a7c15ULL);
    }
    quint64 dataDigest = dataSum ^ ((dataXor << 1) | (dataXor >> 63));
    if (dataDigest == 0 && !dataTail.isEmpty()) {
        dataDigest = 1ULL;
    }
    m_localDataTailDigest = dataDigest;
    m_localDataTailAfterId
        = (dataTail.size() < kTailDigestWindow || minDataId <= 1) ? 0 : (minDataId - 1);
    m_cachedDigestMaxData = m_stats.localMaxData;
    return true;
}

bool SignSync::refreshLocalState(qint64 nowMs, QString *error)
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

    const bool periodicRefresh = (nowMs < m_lastDigestRefreshMs)
        || (nowMs - m_lastDigestRefreshMs >= kDigestRefreshMs);
    if (periodicRefresh || m_cachedDigestMaxHis != m_stats.localMaxHis
        || m_cachedDigestMaxData != m_stats.localMaxData) {
        m_lastDigestRefreshMs = nowMs;
        if (!refreshTailDigests(error)) {
            return false;
        }
    }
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
    if (!connect(&error) || !refreshLocalState(nowMs, &error)) {
        fail(error, nowMs);
        return;
    }
    QByteArray payload = makeHeader(kTagReport);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << m_stats.localModelDigest << m_stats.localMaxHis << m_stats.localMaxData
        << m_localHisTailDigest << m_localDataTailDigest;
    send(payload, bus, process);

    if (m_localPrimary && m_stats.localModelDigest != 0
        && m_stats.peerModelDigest != m_stats.localModelDigest) {
        sendModels(nowMs, bus, process);
    }
    if (m_stats.peerMaxHis >= 0) {
        if (m_stats.localMaxHis > m_stats.peerMaxHis) {
            const bool hisStalled = m_hasPeerTailDigests
                && (m_stats.peerMaxHis == m_lastSentHisAfter)
                && (nowMs >= m_lastSentHisMs && (nowMs - m_lastSentHisMs) >= kResendQuietMs)
                && (m_localHisTailDigest != m_peerHisTailDigest);
            if (hisStalled) {
                sendHisRows(m_localHisTailAfterId, true, nowMs, bus, process);
            } else {
                sendHisRows(m_stats.peerMaxHis, false, nowMs, bus, process);
            }
        } else if (m_hasPeerTailDigests && m_stats.localMaxHis == m_stats.peerMaxHis
                   && m_stats.localMaxHis > 0
                   && m_localHisTailDigest != m_peerHisTailDigest) {
            sendHisRows(m_localHisTailAfterId, true, nowMs, bus, process);
        }
    }
    if (m_stats.peerMaxData >= 0) {
        if (m_stats.localMaxData > m_stats.peerMaxData) {
            const bool dataStalled = m_hasPeerTailDigests
                && (m_stats.peerMaxData == m_lastSentDataAfter)
                && (nowMs >= m_lastSentDataMs && (nowMs - m_lastSentDataMs) >= kResendQuietMs)
                && (m_localDataTailDigest != m_peerDataTailDigest);
            if (dataStalled) {
                sendDataRows(m_localDataTailAfterId, true, nowMs, bus, process);
            } else {
                sendDataRows(m_stats.peerMaxData, false, nowMs, bus, process);
            }
        } else if (m_hasPeerTailDigests && m_stats.localMaxData == m_stats.peerMaxData
                   && m_stats.localMaxData > 0
                   && m_localDataTailDigest != m_peerDataTailDigest) {
            sendDataRows(m_localDataTailAfterId, true, nowMs, bus, process);
        }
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
        quint64 peerHisTail = 0;
        quint64 peerDataTail = 0;
        bool hasTail = false;
        if (!in.atEnd()) {
            in >> peerHisTail >> peerDataTail;
            hasTail = (in.status() == QDataStream::Ok);
        }
        if (hasTail) {
            m_hasPeerTailDigests = true;
            m_peerHisTailDigest = peerHisTail;
            m_peerDataTailDigest = peerDataTail;
        }
        const bool hisStalled = hasTail && (m_stats.localMaxHis > peerHis)
            && (peerHis == m_lastSentHisAfter)
            && (nowMs >= m_lastSentHisMs && (nowMs - m_lastSentHisMs) >= kResendQuietMs)
            && (m_localHisTailDigest != peerHisTail);
        const bool dataStalled = hasTail && (m_stats.localMaxData > peerData)
            && (peerData == m_lastSentDataAfter)
            && (nowMs >= m_lastSentDataMs && (nowMs - m_lastSentDataMs) >= kResendQuietMs)
            && (m_localDataTailDigest != peerDataTail);

        m_stats.peerModelDigest = peerDigest;
        m_stats.peerMaxHis = peerHis;
        m_stats.peerMaxData = peerData;
        if (m_localPrimary && m_stats.localModelDigest != 0
            && peerDigest != m_stats.localModelDigest) {
            sendModels(nowMs, bus, process);
        }
        if (m_stats.localMaxHis > peerHis) {
            if (hisStalled) {
                sendHisRows(m_localHisTailAfterId, true, nowMs, bus, process);
            } else {
                sendHisRows(peerHis, false, nowMs, bus, process);
            }
        } else if (m_stats.localMaxHis < peerHis) {
            m_reportNow = true;
        } else if (hasTail && m_stats.localMaxHis > 0
                   && m_localHisTailDigest != peerHisTail) {
            sendHisRows(m_localHisTailAfterId, true, nowMs, bus, process);
        }
        if (m_stats.localMaxData > peerData) {
            if (dataStalled) {
                sendDataRows(m_localDataTailAfterId, true, nowMs, bus, process);
            } else {
                sendDataRows(peerData, false, nowMs, bus, process);
            }
        } else if (m_stats.localMaxData < peerData) {
            m_reportNow = true;
        } else if (hasTail && m_stats.localMaxData > 0
                   && m_localDataTailDigest != peerDataTail) {
            sendDataRows(m_localDataTailAfterId, true, nowMs, bus, process);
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

void SignSync::sendHisRows(qint64 afterId, bool forceTail, qint64 nowMs, netbus::NetBus *bus,
                           const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (forceTail) {
        if (nowMs >= m_lastTailHisSentMs && (nowMs - m_lastTailHisSentMs) < kResendQuietMs) {
            return;
        }
        m_lastTailHisSentMs = nowMs;
    } else {
        if (afterId == m_lastSentHisAfter && nowMs >= m_lastSentHisMs
            && (nowMs - m_lastSentHisMs) < kResendQuietMs) {
            return;
        }
        m_lastSentHisAfter = afterId;
        m_lastSentHisMs = nowMs;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString baseSql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" WHERE \"ID\" > ? "
                                           "ORDER BY \"ID\"")
                                .arg(hisSelectColumns(m_dialect));
    const QString sql = m_dialect.paged(baseSql, 0, kPageRows);
    qint64 from = afterId;
    int messages = 0;
    bool exhausted = false;
    while (!exhausted && from < m_stats.localMaxHis && messages < kMessagesPerReport) {
        QByteArray rowsBytes;
        quint32 rowCount = 0;
        qint64 lastIncludedId = from;
        while (!exhausted && from < m_stats.localMaxHis && rowsBytes.size() < kRowBudget) {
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
                const qint64 rowId = row.isEmpty() ? (from + 1) : row.at(0).toInteger();
                QByteArray oneRow;
                QDataStream oneOut(&oneRow, QIODevice::WriteOnly);
                oneOut.setVersion(QDataStream::Qt_5_6);
                for (int c = 0; c < kHisColumnCount && c < row.size(); ++c) {
                    writeWireValue(oneOut, row.at(c));
                }
                // HISSIGNDATA 无主键：仅当切在不同 ID 边界时才按预算截断，防止同 ID 多行被 WHERE ID > ? 漏扫。
                if (rowCount > 0 && rowId != lastIncludedId
                    && rowsBytes.size() + oneRow.size() > kRowBudget) {
                    budgetReached = true;
                    break;
                }
                rowsBytes.append(oneRow);
                rowCount += 1;
                lastIncludedId = rowId;
                from = rowId > from ? rowId : from;
            }
            if (!budgetReached && rows.size() == kPageRows && from <= afterId) {
                from += 1;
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
    QVector<QString> fpKeys;
    QVector<bool> incomingClosed;
    QVector<DbParam> incomingOverPerson;
    QVector<DbParam> incomingOverTime;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        DbRow rawCells;
        rawCells.reserve(kHisColumnCount);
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
            } else if (c == 9) {
                overPersonVal = value;
            } else if (c == 10) {
                overTimeVal = value;
            } else if (c == 11) {
                onlineVal = value;
            }
            rawCells.append(value);
            params << (isHisDateColumn(static_cast<int>(c)) ? dateParamOf(value) : paramOf(value));
        }
        rows.push_back(params);
        fpKeys.push_back(hisFingerprintFromRow(rawCells).toKey());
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
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" "
                                        "WHERE \"ID\" >= ? AND \"ID\" <= ?")
                             .arg(hisSelectColumns(m_dialect)),
                         range, &existing, &error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> existingTail;
    const QString tailSql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" ORDER BY \"ID\" DESC")
                                .arg(hisSelectColumns(m_dialect));
    if (!m_db->queryRows(m_dialect.paged(tailSql, 0, kDedupTailRows), QList<DbParam>(),
                         &existingTail, &error)) {
        fail(error, nowMs);
        return;
    }
    existing.append(existingTail);

    struct ExistingHis {
        qint64 localId = 0;
        bool closed = false;
    };
    QSet<qint64> presentIds;
    QHash<QString, ExistingHis> existingByFp;
    for (int i = 0; i < existing.size(); ++i) {
        const DbRow &row = existing.at(i);
        if (row.size() >= 12) {
            const qint64 localId = row.at(0).toInteger();
            presentIds.insert(localId);
            const QString key = hisFingerprintFromRow(row).toKey();
            if (!existingByFp.contains(key)) {
                ExistingHis ex;
                ex.localId = localId;
                ex.closed = hisRowIsClosed(row.at(10), row.at(11));
                existingByFp.insert(key, ex);
            }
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
    qint64 nextFreeId = m_stats.localMaxHis;
    qint64 maxWritten = m_stats.localMaxHis;
    quint64 inserted = 0;
    quint64 closed = 0;
    for (int r = 0; r < rows.size(); ++r) {
        const QString &fpKey = fpKeys.at(r);
        if (existingByFp.contains(fpKey)) {
            ExistingHis ex = existingByFp.value(fpKey);
            if (!ex.closed && incomingClosed.at(r)) {
                QList<DbParam> upd;
                upd << incomingOverPerson.at(r) << incomingOverTime.at(r)
                    << DbParam::integerParam(ex.localId);
                if (!m_db->execParams(closeSql, upd, &error)) {
                    fail(error, nowMs);
                    return;
                }
                ex.closed = true;
                existingByFp.insert(fpKey, ex);
                closed += 1;
            }
            continue;
        }
        QList<DbParam> rowParams = rows.at(r);
        const qint64 rowId = ids.at(r);
        qint64 targetId = rowId;
        if (presentIds.contains(rowId)) {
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
            do {
                ++nextFreeId;
            } while (presentIds.contains(nextFreeId));
            targetId = nextFreeId;
            rowParams[0] = DbParam::integerParam(targetId);
            std::fprintf(stderr, "%s: sign sync: reallocated colliding HISSIGNDATA ID %lld -> %lld\n",
                         QCoreApplication::applicationName().toUtf8().constData(),
                         static_cast<long long>(rowId), static_cast<long long>(targetId));
        }
        presentIds.insert(targetId);
        ExistingHis placed;
        placed.localId = targetId;
        placed.closed = incomingClosed.at(r);
        existingByFp.insert(fpKey, placed);
        maxWritten = std::max(maxWritten, targetId);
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
        m_stats.localMaxHis = std::max(m_stats.localMaxHis, maxWritten);
        m_cachedDigestMaxHis = -1;
        report(nowMs, bus, process);
    }
}

void SignSync::sendDataRows(qint64 afterId, bool forceTail, qint64 nowMs, netbus::NetBus *bus,
                            const QString &process)
{
    if (nowMs < m_retryAfterMs) {
        return;
    }
    if (forceTail) {
        if (nowMs >= m_lastTailDataSentMs && (nowMs - m_lastTailDataSentMs) < kResendQuietMs) {
            return;
        }
        m_lastTailDataSentMs = nowMs;
    } else {
        if (afterId == m_lastSentDataAfter && nowMs >= m_lastSentDataMs
            && (nowMs - m_lastSentDataMs) < kResendQuietMs) {
            return;
        }
        m_lastSentDataAfter = afterId;
        m_lastSentDataMs = nowMs;
    }
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    const QString baseSql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" WHERE \"LOCALID\" > ? "
                                           "ORDER BY \"LOCALID\"")
                                .arg(QLatin1String(kDataColumns));
    const QString sql = m_dialect.paged(baseSql, 0, kPageRows);
    qint64 from = afterId;
    int messages = 0;
    bool exhausted = false;
    while (!exhausted && from < m_stats.localMaxData && messages < kMessagesPerReport) {
        QByteArray rowsBytes;
        quint32 rowCount = 0;
        while (!exhausted && from < m_stats.localMaxData && rowsBytes.size() < kRowBudget) {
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
            QVector<qint64> signIndices;
            signIndices.reserve(rows.size());
            for (int r = 0; r < rows.size(); ++r) {
                if (rows.at(r).size() >= 3) {
                    signIndices.push_back(rows.at(r).at(2).toInteger());
                }
            }
            QHash<qint64, QString> hisFpById;
            if (!loadHisFingerprintKeysForIds(m_db, m_dialect, signIndices, &hisFpById, &error)) {
                fail(error, nowMs);
                return;
            }
            bool budgetReached = false;
            for (int r = 0; r < rows.size(); ++r) {
                const DbRow &row = rows.at(r);
                QByteArray oneRow;
                QDataStream oneOut(&oneRow, QIODevice::WriteOnly);
                oneOut.setVersion(QDataStream::Qt_5_6);
                for (int c = 0; c < kDataColumnCount && c < row.size(); ++c) {
                    writeWireValue(oneOut, row.at(c));
                }
                const qint64 signIndex = row.size() >= 3 ? row.at(2).toInteger() : 0;
                const QString linkedHisKey = hisFpById.value(signIndex);
                oneOut << linkedHisKey;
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
        QByteArray payload = makeHeader(kTagDataRows);
        QDataStream out(&payload, QIODevice::Append);
        out.setVersion(QDataStream::Qt_5_6);
        out << kDataRowsMagicV2 << static_cast<quint32>(kDataColumnCount) << rowCount;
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
    const bool isV2 = (magic == kDataRowsMagicV2);
    if (in.status() != QDataStream::Ok || (!isV2 && magic != kStreamMagic)
        || cols != static_cast<quint32>(kDataColumnCount) || rowCount == 0 || rowCount > 100000u) {
        return;
    }
    QVector<QList<DbParam> > rows;
    QVector<qint64> ids;
    QVector<QString> fpKeys;
    QVector<QString> linkedHisKeys;
    QVector<bool> incomingClosed;
    for (quint32 r = 0; r < rowCount && in.status() == QDataStream::Ok; ++r) {
        QList<DbParam> params;
        DbRow rawCells;
        rawCells.reserve(kDataColumnCount);
        qint64 noActive = 0;
        for (quint32 c = 0; c < cols; ++c) {
            quint8 kind = 0;
            DbValue value;
            in >> kind >> value.data;
            value.kind = kind <= DbValue::Bytes ? static_cast<DbValue::Kind>(kind) : DbValue::Null;
            if (c == 0) {
                ids.push_back(value.toInteger());
            } else if (c == 11) {
                noActive = value.toInteger();
            }
            rawCells.append(value);
            params << paramOf(value);
        }
        QString linkedHisKey;
        if (isV2) {
            in >> linkedHisKey;
        }
        DataFingerprint fp = dataFingerprintFromRow(rawCells, QHash<qint64, QString>());
        fp.linkedHisKey = linkedHisKey;
        rows.push_back(params);
        fpKeys.push_back(fp.toKey());
        linkedHisKeys.push_back(linkedHisKey);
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
    if (!m_db->queryRows(QStringLiteral("SELECT %1 FROM \"SIGNDATA\" "
                                        "WHERE \"LOCALID\" >= ? AND \"LOCALID\" <= ?")
                             .arg(QLatin1String(kDataColumns)),
                         range, &existing, &error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> existingTail;
    const QString tailSql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" ORDER BY \"LOCALID\" DESC")
                                .arg(QLatin1String(kDataColumns));
    if (!m_db->queryRows(m_dialect.paged(tailSql, 0, kDedupTailRows), QList<DbParam>(),
                         &existingTail, &error)) {
        fail(error, nowMs);
        return;
    }
    existing.append(existingTail);

    QVector<qint64> existingSignIndices;
    existingSignIndices.reserve(existing.size());
    for (int i = 0; i < existing.size(); ++i) {
        if (existing.at(i).size() >= 3) {
            existingSignIndices.push_back(existing.at(i).at(2).toInteger());
        }
    }
    QHash<qint64, QString> localHisFpById;
    if (!loadHisFingerprintKeysForIds(m_db, m_dialect, existingSignIndices, &localHisFpById,
                                      &error)) {
        fail(error, nowMs);
        return;
    }
    // 构建本机最近 HISSIGNDATA 的「指纹 -> 本地 ID」映射，当对端 HISSIGNDATA 因撞号被重分配了新 ID 时，
    // 自动把来包 SIGNDATA.SIGNINDEX 重绑到本机对应的 HISSIGNDATA.ID，保证后续按 SIGNINDEX 摘牌不串号。
    QHash<QString, qint64> localHisIdByFp;
    {
        QList<DbRow> recentHis;
        const QString hisTailSql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" ORDER BY \"ID\" DESC")
                                       .arg(hisSelectColumns(m_dialect));
        if (!m_db->queryRows(m_dialect.paged(hisTailSql, 0, kDedupTailRows), QList<DbParam>(),
                             &recentHis, &error)) {
            fail(error, nowMs);
            return;
        }
        for (int i = 0; i < recentHis.size(); ++i) {
            const DbRow &row = recentHis.at(i);
            if (row.size() >= 9) {
                const QString hKey = hisFingerprintFromRow(row).toKey();
                if (!localHisIdByFp.contains(hKey)) {
                    localHisIdByFp.insert(hKey, row.at(0).toInteger());
                }
            }
        }
    }

    struct ExistingData {
        qint64 localId = 0;
        bool closed = false;
    };
    QSet<qint64> presentIds;
    QHash<QString, ExistingData> existingByFp;
    for (int i = 0; i < existing.size(); ++i) {
        const DbRow &row = existing.at(i);
        if (row.size() >= 12) {
            const qint64 localId = row.at(0).toInteger();
            presentIds.insert(localId);
            const QString key = dataFingerprintFromRow(row, localHisFpById).toKey();
            if (!existingByFp.contains(key)) {
                ExistingData ex;
                ex.localId = localId;
                ex.closed = row.at(11).toInteger() != 0;
                existingByFp.insert(key, ex);
            }
        }
    }
    const QString insertSql = QStringLiteral(
                                  "INSERT INTO \"SIGNDATA\" (%1) VALUES "
                                  "(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)")
                                  .arg(QLatin1String(kDataColumns));
    const QString closeSql = QStringLiteral(
        "UPDATE \"SIGNDATA\" SET \"NOACTIVE\" = 1 WHERE \"LOCALID\" = ? AND \"NOACTIVE\" = 0");
    bool maxLoaded = false;
    qint64 nextFreeId = m_stats.localMaxData;
    qint64 maxWritten = m_stats.localMaxData;
    quint64 inserted = 0;
    quint64 closed = 0;
    for (int r = 0; r < rows.size(); ++r) {
        const QString &fpKey = fpKeys.at(r);
        if (existingByFp.contains(fpKey)) {
            ExistingData ex = existingByFp.value(fpKey);
            if (!ex.closed && incomingClosed.at(r)) {
                QList<DbParam> key;
                key << DbParam::integerParam(ex.localId);
                if (!m_db->execParams(closeSql, key, &error)) {
                    fail(error, nowMs);
                    return;
                }
                ex.closed = true;
                existingByFp.insert(fpKey, ex);
                closed += 1;
            }
            continue;
        }
        QList<DbParam> rowParams = rows.at(r);
        const QString &linkedHis = linkedHisKeys.at(r);
        if (!linkedHis.isEmpty() && localHisIdByFp.contains(linkedHis)) {
            rowParams[2] = DbParam::integerParam(localHisIdByFp.value(linkedHis));
        }
        const qint64 rowId = ids.at(r);
        qint64 targetId = rowId;
        if (presentIds.contains(rowId)) {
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
            do {
                ++nextFreeId;
            } while (presentIds.contains(nextFreeId));
            targetId = nextFreeId;
            rowParams[0] = DbParam::integerParam(targetId);
        }
        presentIds.insert(targetId);
        ExistingData placed;
        placed.localId = targetId;
        placed.closed = incomingClosed.at(r);
        existingByFp.insert(fpKey, placed);
        maxWritten = std::max(maxWritten, targetId);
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
        m_stats.localMaxData = std::max(m_stats.localMaxData, maxWritten);
        m_cachedDigestMaxData = -1;
        report(nowMs, bus, process);
    }
}

void SignSync::sendActiveQuery(qint64 nowMs, netbus::NetBus *bus, const QString &process)
{
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return;
    }
    QList<DbRow> activeHis;
    QList<DbParam> hisParams;
    QString hisSql;
    if (m_activeHisCursorId > 0) {
        hisSql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" WHERE \"SIGNONLINE\" <> 0 AND "
                                "\"OVERTIME\" IS NULL AND \"ID\" < ? ORDER BY \"ID\" DESC")
                     .arg(hisSelectColumns(m_dialect));
        hisParams << DbParam::integerParam(m_activeHisCursorId);
    } else {
        hisSql = QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" WHERE \"SIGNONLINE\" <> 0 AND "
                                "\"OVERTIME\" IS NULL ORDER BY \"ID\" DESC")
                     .arg(hisSelectColumns(m_dialect));
    }
    if (!m_db->queryRows(m_dialect.paged(hisSql, 0, kMaxActiveQuery), hisParams, &activeHis,
                         &error)) {
        fail(error, nowMs);
        return;
    }
    if (activeHis.size() >= kMaxActiveQuery && !activeHis.last().isEmpty()) {
        const qint64 lowest = activeHis.last().at(0).toInteger();
        m_activeHisCursorId = lowest > 1 ? lowest : 0;
    } else {
        m_activeHisCursorId = 0;
    }

    QList<DbRow> activeData;
    QList<DbParam> dataParams;
    QString dataSql;
    if (m_activeDataCursorId > 0) {
        dataSql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" WHERE \"NOACTIVE\" = 0 "
                                 "AND \"LOCALID\" < ? ORDER BY \"LOCALID\" DESC")
                      .arg(QLatin1String(kDataColumns));
        dataParams << DbParam::integerParam(m_activeDataCursorId);
    } else {
        dataSql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" WHERE \"NOACTIVE\" = 0 "
                                 "ORDER BY \"LOCALID\" DESC")
                      .arg(QLatin1String(kDataColumns));
    }
    if (!m_db->queryRows(m_dialect.paged(dataSql, 0, kMaxActiveQuery), dataParams, &activeData,
                         &error)) {
        fail(error, nowMs);
        return;
    }
    if (activeData.size() >= kMaxActiveQuery && !activeData.last().isEmpty()) {
        const qint64 lowest = activeData.last().at(0).toInteger();
        m_activeDataCursorId = lowest > 1 ? lowest : 0;
    } else {
        m_activeDataCursorId = 0;
    }

    if (activeHis.isEmpty() && activeData.isEmpty()) {
        return;
    }
    QVector<qint64> signIndices;
    signIndices.reserve(activeData.size());
    for (int i = 0; i < activeData.size(); ++i) {
        if (activeData.at(i).size() >= 3) {
            signIndices.push_back(activeData.at(i).at(2).toInteger());
        }
    }
    QHash<qint64, QString> hisFpById;
    if (!loadHisFingerprintKeysForIds(m_db, m_dialect, signIndices, &hisFpById, &error)) {
        fail(error, nowMs);
        return;
    }

    QByteArray payload = makeHeader(kTagQuery);
    QDataStream out(&payload, QIODevice::Append);
    out.setVersion(QDataStream::Qt_5_6);
    out << kQueryMagicV2 << static_cast<quint32>(activeHis.size());
    for (int i = 0; i < activeHis.size(); ++i) {
        const DbRow &row = activeHis.at(i);
        const qint64 id = row.isEmpty() ? 0 : row.at(0).toInteger();
        out << id << hisFingerprintFromRow(row).toKey();
    }
    out << static_cast<quint32>(activeData.size());
    for (int i = 0; i < activeData.size(); ++i) {
        const DbRow &row = activeData.at(i);
        const qint64 id = row.isEmpty() ? 0 : row.at(0).toInteger();
        out << id << dataFingerprintFromRow(row, hisFpById).toKey();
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
    if (in.status() != QDataStream::Ok || magic != kQueryMagicV2
        || hisCount > static_cast<quint32>(kMaxActiveQuery)) {
        return;
    }
    struct AskedItem {
        qint64 id = 0;
        QString fpKey;
    };
    QVector<AskedItem> askedHis;
    askedHis.reserve(static_cast<int>(hisCount));
    qint64 hisLow = 0;
    qint64 hisHigh = 0;
    for (quint32 i = 0; i < hisCount && in.status() == QDataStream::Ok; ++i) {
        AskedItem item;
        in >> item.id >> item.fpKey;
        askedHis.push_back(item);
        if (i == 0 || item.id < hisLow) {
            hisLow = item.id;
        }
        if (i == 0 || item.id > hisHigh) {
            hisHigh = item.id;
        }
    }
    quint32 dataCount = 0;
    in >> dataCount;
    if (in.status() != QDataStream::Ok || dataCount > static_cast<quint32>(kMaxActiveQuery)) {
        return;
    }
    QVector<AskedItem> askedData;
    askedData.reserve(static_cast<int>(dataCount));
    qint64 dataLow = 0;
    qint64 dataHigh = 0;
    for (quint32 i = 0; i < dataCount && in.status() == QDataStream::Ok; ++i) {
        AskedItem item;
        in >> item.id >> item.fpKey;
        askedData.push_back(item);
        if (i == 0 || item.id < dataLow) {
            dataLow = item.id;
        }
        if (i == 0 || item.id > dataHigh) {
            dataHigh = item.id;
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
        const qint64 winLow = std::max<qint64>(0, hisLow - kDedupTailRows);
        const qint64 winHigh = hisHigh + kDedupTailRows;
        QList<DbRow> rows;
        QList<DbParam> range;
        range << DbParam::integerParam(winLow) << DbParam::integerParam(winHigh);
        if (!m_db->queryRows(
                QStringLiteral("SELECT %1 FROM \"HISSIGNDATA\" "
                               "WHERE \"ID\" >= ? AND \"ID\" <= ? AND "
                               "(\"SIGNONLINE\" = 0 OR \"OVERTIME\" IS NOT NULL)")
                    .arg(hisSelectColumns(m_dialect)),
                range, &rows, &error)) {
            fail(error, nowMs);
            return;
        }
        if (m_stats.localMaxHis > winHigh) {
            QList<DbRow> tailRows;
            const QString tailSql = QStringLiteral(
                                        "SELECT %1 FROM \"HISSIGNDATA\" WHERE "
                                        "(\"SIGNONLINE\" = 0 OR \"OVERTIME\" IS NOT NULL) "
                                        "ORDER BY \"ID\" DESC")
                                        .arg(hisSelectColumns(m_dialect));
            if (!m_db->queryRows(m_dialect.paged(tailSql, 0, kDedupTailRows), QList<DbParam>(),
                                 &tailRows, &error)) {
                fail(error, nowMs);
                return;
            }
            rows.append(tailRows);
        }
        struct ClosedHisMeta {
            QString fpKey;
            QString overPerson;
            QString overTime;
        };
        QHash<qint64, ClosedHisMeta> byId;
        QHash<QString, ClosedHisMeta> byFp;
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            if (row.size() < 12) {
                continue;
            }
            ClosedHisMeta meta;
            meta.fpKey = hisFingerprintFromRow(row).toKey();
            meta.overPerson = row.at(9).text();
            meta.overTime = normalizeDateText(row.at(10));
            byId.insert(row.at(0).toInteger(), meta);
            byFp.insert(meta.fpKey, meta);
        }
        for (int i = 0; i < askedHis.size(); ++i) {
            const AskedItem &req = askedHis.at(i);
            if (byId.contains(req.id) && byId.value(req.id).fpKey == req.fpKey) {
                const ClosedHisMeta &meta = byId.value(req.id);
                ClosedHis item;
                item.id = req.id;
                item.overPerson = meta.overPerson;
                item.overTime = meta.overTime;
                closedHis.push_back(item);
            } else if (byFp.contains(req.fpKey)) {
                // 即使该牌在本机曾因脑裂撞号重分配到另一 ID，仍按指纹识别并回传请求方 ID 使其收敛摘除。
                const ClosedHisMeta &meta = byFp.value(req.fpKey);
                ClosedHis item;
                item.id = req.id;
                item.overPerson = meta.overPerson;
                item.overTime = meta.overTime;
                closedHis.push_back(item);
            }
        }
    }

    QVector<qint64> closedData;
    if (!askedData.isEmpty()) {
        const qint64 winLow = std::max<qint64>(0, dataLow - kDedupTailRows);
        const qint64 winHigh = dataHigh + kDedupTailRows;
        QList<DbRow> rows;
        QList<DbParam> range;
        range << DbParam::integerParam(winLow) << DbParam::integerParam(winHigh);
        if (!m_db->queryRows(
                QStringLiteral("SELECT %1 FROM \"SIGNDATA\" "
                               "WHERE \"LOCALID\" >= ? AND \"LOCALID\" <= ? AND \"NOACTIVE\" <> 0")
                    .arg(QLatin1String(kDataColumns)),
                range, &rows, &error)) {
            fail(error, nowMs);
            return;
        }
        if (m_stats.localMaxData > winHigh) {
            QList<DbRow> tailRows;
            const QString tailSql = QStringLiteral("SELECT %1 FROM \"SIGNDATA\" "
                                                   "WHERE \"NOACTIVE\" <> 0 ORDER BY \"LOCALID\" DESC")
                                        .arg(QLatin1String(kDataColumns));
            if (!m_db->queryRows(m_dialect.paged(tailSql, 0, kDedupTailRows), QList<DbParam>(),
                                 &tailRows, &error)) {
                fail(error, nowMs);
                return;
            }
            rows.append(tailRows);
        }
        QVector<qint64> signIndices;
        signIndices.reserve(rows.size());
        for (int i = 0; i < rows.size(); ++i) {
            if (rows.at(i).size() >= 3) {
                signIndices.push_back(rows.at(i).at(2).toInteger());
            }
        }
        QHash<qint64, QString> hisFpById;
        if (!loadHisFingerprintKeysForIds(m_db, m_dialect, signIndices, &hisFpById, &error)) {
            fail(error, nowMs);
            return;
        }
        QHash<qint64, QString> closedById;
        QSet<QString> closedFps;
        for (int i = 0; i < rows.size(); ++i) {
            const DbRow &row = rows.at(i);
            if (row.size() < 12) {
                continue;
            }
            const QString fpKey = dataFingerprintFromRow(row, hisFpById).toKey();
            closedById.insert(row.at(0).toInteger(), fpKey);
            closedFps.insert(fpKey);
        }
        for (int i = 0; i < askedData.size(); ++i) {
            const AskedItem &req = askedData.at(i);
            if ((closedById.contains(req.id) && closedById.value(req.id) == req.fpKey)
                || closedFps.contains(req.fpKey)) {
                closedData.push_back(req.id);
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
        m_cachedDigestMaxHis = -1;
        m_cachedDigestMaxData = -1;
        report(nowMs, bus, process);
    }
}

}  // namespace standby
}  // namespace arp
