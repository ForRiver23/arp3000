#include "manual_port.h"

#include "arp/db/database.h"
#include "arp/realtime/live_data_source.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/ui/role.h"
#include "arp/ui/session.h"

#include <QByteArray>
#include <QDateTime>
#include <QList>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace arp {
namespace client {

namespace {

// 无人工命令事件时的兜底整表核对周期（毫秒）；收到人工命令后短窗口内加速对账。
const qint64 kFallbackScanMs = 5000;
const qint64 kReconcileWindowMs = 2000;
const qint64 kReconcileIntervalMs = 200;

// HTOPERATIONLOG.CTRLTYPE：遥测 101、遥信 102、遥脉 103（100 加点表类型，与遥控的 0 到 7 不重叠）。
qint64 operationType(int pointType)
{
    return 100 + pointType;
}

} // namespace

RtdbManualPort::RtdbManualPort(const ui::Session *session, const realtime::RtdbLiveDataSource *live)
    : m_session(session),
      m_live(live),
      m_db(0),
      m_cacheReady(false),
      m_dirty(true),
      m_lastScanMs(0),
      m_reconcileUntilMs(0),
      m_cursorReady(false)
{
}

void RtdbManualPort::setDatabase(db::Database *db)
{
    m_db = db;
}

bool RtdbManualPort::canOperate(QString *why) const
{
    // 先看登录和权限（操作员马上能做的事），再看实时库是否附着。
    QString reason;
    if (!m_session->isLoggedIn()) {
        reason = QObject::tr("请先登录");
    } else if (!m_session->allows(ui::Role::Operator)) {
        reason = QObject::tr("没有操作权限");
    } else if (m_live == 0 || !m_live->isAttached()) {
        reason = QObject::tr("实时库未连接");
    }
    if (why != 0) {
        *why = reason;
    }
    return reason.isEmpty();
}

QString RtdbManualPort::operatorName() const
{
    return m_session->userName();
}

bool RtdbManualPort::send(int action, int pointType, qint64 pointId, double value, QString *error)
{
    QString reason;
    if (!canOperate(&reason)) {
        if (error != 0) {
            *error = reason;
        }
        return false;
    }
    if ((action == 1 || action == 2) && !m_session->allows(ui::Role::Maintenance)) {
        if (error != 0) {
            *error = QObject::tr("人工置数仅维护账户可在调试对点中操作");
        }
        return false;
    }
    rtdb::ManualCommand command;
    std::memset(&command, 0, sizeof(command));
    command.action = action;
    command.pointType = pointType;
    command.pointId = pointId;
    command.value = value;
    command.CURRENTTIMETAG = 0;
    // operatorName 是 64 字节以 0 结尾的 UTF-8，超过的截断。
    const QByteArray name = operatorName().toUtf8();
    const std::size_t room = sizeof(command.operatorName) - 1;
    const std::size_t size = static_cast<std::size_t>(name.size());
    std::memcpy(command.operatorName, name.constData(), size < room ? size : room);
    const rtdb::WriteStatus status = rtdb::RtdbMng::instance().writeManual(command);
    if (status == rtdb::kOk) {
        m_dirty = true;
        m_reconcileUntilMs = QDateTime::currentMSecsSinceEpoch() + kReconcileWindowMs;
        return true;
    }
    if (error != 0) {
        if (status == rtdb::kQueueFull) {
            *error = QObject::tr("命令队列满，稍后再试");
        } else if (status == rtdb::kNotOpen) {
            *error = QObject::tr("实时库未连接");
        } else {
            *error = QObject::tr("实时库拒收");
        }
    }
    return false;
}

qint64 RtdbManualPort::operationMark() const
{
    if (m_db == 0 || !m_db->isOpen()) {
        return 0;
    }
    QList<DbRow> rows;
    QString error;
    if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"HTOPERATIONLOG\""),
                         QList<DbParam>(), &rows, &error)
        || rows.isEmpty() || rows.first().isEmpty() || rows.first().first().isNull()) {
        return 0;
    }
    return rows.first().first().toInteger(0);
}

bool RtdbManualPort::resultSince(qint64 mark, int action, int pointType, qint64 pointId,
                                 QString *result) const
{
    if (m_db == 0 || !m_db->isOpen()) {
        return false;
    }
    QList<DbRow> rows;
    QString error;
    const QString sql = QStringLiteral(
        "SELECT \"OPERATIONRESULT\" FROM \"HTOPERATIONLOG\" "
        "WHERE \"CTRLSIGID\" = ? AND \"CTRLTYPE\" = ? AND \"OPERTYPE\" = ? AND \"LOCALID\" > ? "
        "ORDER BY \"LOCALID\" DESC");
    QList<DbParam> params;
    params << DbParam::integerParam(pointId) << DbParam::integerParam(operationType(pointType))
           << DbParam::integerParam(action) << DbParam::integerParam(mark);
    if (!m_db->queryRows(sql, params, &rows, &error) || rows.isEmpty()) {
        return false;
    }
    if (result != 0) {
        *result = rows.first().first().isNull() ? QString() : rows.first().first().text();
    }
    // 后台已将操作结果落库，下一次读取人工状态时强制刷新缓存以立刻反映最新状态。
    m_dirty = true;
    return true;
}

void RtdbManualPort::refreshCacheIfNeeded() const
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    rtdb::RtdbMng &db = rtdb::RtdbMng::instance();

    // 附着后第一次：游标放到队列末尾，不把附着前就在队列里的旧命令当成新命令（否则一附着就白白
    // 进 2 秒对账）；这一次缓存本来就要整表读一遍。
    if (!m_cursorReady) {
        rtdb::WriteStatus status = rtdb::kOk;
        const rtdb::QueueCursor end = db.cursorAtEnd(rtdb::kQueueManual, &status);
        if (status == rtdb::kOk) {
            m_manualCursor = end;
            m_cursorReady = true;
        }
    }

    // 通过人工操作队列游标感知本机或其他客户端下发的新人工命令，避免空闲时每秒全表扫描百万断面。
    std::vector<rtdb::ManualCommand> commands;
    std::uint64_t lost = 0;
    bool sawEvent = false;
    for (;;) {
        commands.clear();
        const int n = db.readManualSince(&m_manualCursor, &commands, 64, &lost);
        if (n > 0 || lost > 0) {
            sawEvent = true;
        }
        if (n < 64) {
            break;
        }
    }
    if (sawEvent) {
        m_dirty = true;
        m_reconcileUntilMs = now + kReconcileWindowMs;
    }

    const bool inReconcile = now <= m_reconcileUntilMs && (now - m_lastScanMs) >= kReconcileIntervalMs;
    const bool needScan = !m_cacheReady || m_dirty || inReconcile
                          || (now - m_lastScanMs) >= kFallbackScanMs;
    if (!needScan) {
        return;
    }

    std::vector<std::int64_t> ids;
    std::vector<int> values;
    for (int type = 1; type <= 3; ++type) {
        m_cachedStates[type].clear();
        ids.clear();
        values.clear();
        db.readManualPoints(type, &ids, &values);
        for (std::size_t i = 0; i < ids.size() && i < values.size(); ++i) {
            m_cachedStates[type].insert(static_cast<qint64>(ids[i]), values[i]);
        }
    }
    m_cacheReady = true;
    m_dirty = false;
    m_lastScanMs = now;
}

void RtdbManualPort::manualStates(int pointType, QHash<qint64, int> *states) const
{
    if (states == 0) {
        return;
    }
    states->clear();
    if (m_live == 0 || !m_live->isAttached()) {
        m_cacheReady = false;
        m_dirty = true;
        m_manualCursor.next = 0;
        m_cursorReady = false;
        for (int type = 1; type <= 3; ++type) {
            m_cachedStates[type].clear();
        }
        return;
    }
    if (pointType < 1 || pointType > 3) {
        return;
    }
    refreshCacheIfNeeded();
    *states = m_cachedStates[pointType];
}

} // namespace client
} // namespace arp
