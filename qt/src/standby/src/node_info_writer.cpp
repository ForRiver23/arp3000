#include "node_info_writer.h"

#include <QCoreApplication>
#include <QList>

#include <cstdio>

namespace arp {
namespace standby {
namespace {

const qint64 kRetryMs = 1000;

}  // namespace

NodeInfoWriter::NodeInfoWriter()
    : m_db(nullptr)
    , m_enabled(false)
    , m_written(false)
    , m_retryAfterMs(0)
    , m_writes(0)
    , m_failures(0)
{
}

bool NodeInfoWriter::open(arp::db::Database *db, const QString &iniPath, QString *error)
{
    m_db = db;
    m_iniPath = iniPath;
    m_enabled = !iniPath.isEmpty() && db != nullptr;
    if (!m_enabled) {
        return true;
    }
    return m_db->isOpen() || (m_db->loadFromIni(iniPath, error) && m_db->open(error));
}

bool NodeInfoWriter::enabled() const
{
    return m_enabled;
}

int NodeInfoWriter::writes() const
{
    return m_writes;
}

int NodeInfoWriter::failures() const
{
    return m_failures;
}

bool NodeInfoWriter::writeRow(const QString &name, const NodeInfoState &state, QString *error)
{
    QList<DbParam> params;
    params << DbParam::integerParam(state.mainSlaveStatus)
           << DbParam::integerParam(state.nodeStatus)
           << DbParam::integerParam(state.card1Status)
           << DbParam::integerParam(state.card2Status) << DbParam::text(name.trimmed());
    qint64 affected = -1;
    const bool ok = m_db->execParams(
        QStringLiteral("UPDATE \"RTNODEINFO\" SET \"MAINSLAVESTATUS\" = ?, "
                       "\"NODESTATUS\" = ?, \"CARD1STATUS\" = ?, \"CARD2STATUS\" = ? "
                       "WHERE \"NODENAME\" = ?"),
        params, &affected, error);
    if (!ok) {
        return false;
    }
    if (affected == 0) {
        // MySQL 8 NO PAD 排序规则下库内 NODENAME 带尾随空格时精确匹配会命中 0 行，回退 TRIM 匹配。
        qint64 trimmedAffected = -1;
        if (!m_db->execParams(
                QStringLiteral("UPDATE \"RTNODEINFO\" SET \"MAINSLAVESTATUS\" = ?, "
                               "\"NODESTATUS\" = ?, \"CARD1STATUS\" = ?, \"CARD2STATUS\" = ? "
                               "WHERE TRIM(\"NODENAME\") = ?"),
                params, &trimmedAffected, error)) {
            return false;
        }
        if (trimmedAffected == 0) {
            std::fprintf(stderr, "%s: warning: RTNODEINFO update matched 0 rows for NODENAME=%s\n",
                         QCoreApplication::applicationName().toUtf8().constData(),
                         name.toUtf8().constData());
        }
    }
    return true;
}

bool NodeInfoWriter::update(const QString &localName, const NodeInfoState &local,
                            const QString &peerName, const NodeInfoState &peer, qint64 nowMs)
{
    if (!m_enabled) {
        return true;
    }
    if (m_written && local == m_lastLocal && peer == m_lastPeer) {
        return true;
    }
    if (nowMs < m_retryAfterMs) {
        return false;
    }
    QString error;
    bool ok = m_db->isOpen() || (m_db->loadFromIni(m_iniPath, &error) && m_db->open(&error));
    ok = ok && writeRow(localName, local, &error);
    ok = ok && (peerName.isEmpty() || writeRow(peerName, peer, &error));
    if (!ok) {
        if (m_failures == 0) {
            std::fprintf(stderr, "%s: cannot write RTNODEINFO: %s\n",
                         QCoreApplication::applicationName().toUtf8().constData(),
                         error.toUtf8().constData());
        }
        m_failures += 1;
        m_retryAfterMs = nowMs + kRetryMs;
        m_db->close();
        return false;
    }
    m_written = true;
    m_lastLocal = local;
    m_lastPeer = peer;
    m_writes += 1;
    return true;
}

}  // namespace standby
}  // namespace arp
