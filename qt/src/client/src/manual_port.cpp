#include "manual_port.h"

#include "wf_service.h"

#include "arp/db/database.h"
#include "arp/realtime/live_data_source.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/ui/role.h"
#include "arp/ui/session.h"
#include "arp/wf/operation.h"
#include "arp/wf/wf_convention.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QEventLoop>
#include <QList>
#include <QPointer>
#include <QSysInfo>
#include <QTimer>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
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

// 堆上共享的异步五防回复状态：即使等待超时返回，晚到回调仅写入堆对象且通过 QPointer 判空事件循环，
// 杜绝捕获栈局部变量引用导致的悬垂写栈（UAF）。
struct SharedWfReply {
    bool completed;
    wf::CheckResult result;
    QPointer<QEventLoop> loop;

    SharedWfReply() : completed(false) {}
};

// 对无法定位到具体 RTCONTROL/设备行的请求（如 ARPSET 遥设或未关联设备的调试遥调），
// 仍检查全站闭锁标示牌（BANOBJECT == 全站）或模板缺失牌。
bool checkSiteWideSignBlock(const wf::WfConfig &config, qint64 operType, QString *error)
{
    const QList<arp::HISSIGNDATA> &active = config.tables().activeSigns;
    for (int i = 0; i < active.size(); ++i) {
        const arp::HISSIGNDATA &sign = active.at(i);
        if (sign.SIGNONLINE == 0 || sign.OVERTIME.isValid()) {
            continue;
        }
        const arp::CFGSIGNMODEL *model = config.findSignModel(sign.MODELID);
        const bool siteScope =
            model == 0 || model->BANOBJECT == wf::kSignBanObjectSite;
        const bool bans =
            model == 0 || wf::signBansOperation(model->BANTYPE, operType);
        if (siteScope && bans) {
            const QString name =
                (model != 0 && !model->SIGNNAME.trimmed().isEmpty())
                    ? model->SIGNNAME.trimmed()
                    : QObject::tr("标示牌 %1").arg(sign.MODELID);
            if (error != 0) {
                *error = QObject::tr("挂牌硬闭锁：全站闭锁牌 %1").arg(name);
            }
            return true;
        }
    }
    return false;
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

RtdbDebugControlPort::RtdbDebugControlPort(const ui::Session *session,
                                           const realtime::RtdbLiveDataSource *live,
                                           WfService *wf)
    : m_session(session),
      m_live(live),
      m_wf(wf),
      m_wfTimeoutMs(0),
      m_alive(new bool(true))
{
}

RtdbDebugControlPort::~RtdbDebugControlPort()
{
    *m_alive = false;
}

void RtdbDebugControlPort::setWfTimeoutMs(int ms)
{
    m_wfTimeoutMs = ms;
}

bool RtdbDebugControlPort::canControl(QString *why) const
{
    QString reason;
    if (m_session == 0 || !m_session->isLoggedIn()) {
        reason = QObject::tr("请先使用维护账户登录");
    } else if (!m_session->allows(ui::Role::Maintenance)) {
        reason = QObject::tr("调试发令仅维护账户可用");
    } else if (m_live == 0 || !m_live->isAttached()) {
        reason = QObject::tr("实时库未连接");
    }
    if (why != 0) {
        *why = reason;
    }
    return reason.isEmpty();
}

bool RtdbDebugControlPort::send(const realtime::DebugControlRequest &request, qint64 *requestId,
                                QString *error)
{
    if (requestId != 0) {
        *requestId = 0;
    }
    if (!canControl(error)) {
        return false;
    }

    // 默认未经五防（0），绝不默认 Passed（1）。
    qint64 wfResult = wf::WfResultNotChecked;
    qint64 wfRuleId = 0;
    const bool isCancel = (request.controlStep == 3);
    const bool isSwitchCtrl =
        (request.targetKind == 0) && (request.controlType < 4 || request.controlType > 7);
    const arp::RTCONTROL *ctrlRow =
        (request.targetKind == 0 && m_wf != 0) ? m_wf->config().findControl(request.signalId)
                                               : 0;
    const bool needsGate =
        (request.targetKind == 0 && request.operType != 2)
        && (isSwitchCtrl || (ctrlRow != 0 && ctrlRow->NEEDWFCHECK != 0));

    if (!isCancel) {
        if (needsGate) {
            // 开关遥控及配置了 NEEDWFCHECK!=0 的 RTCONTROL 遥调统一经过 Gate：
            // 先强制执行安全挂牌硬闭锁（即使 NEEDWFCHECK==0 或 ISWFEXIST==0），
            // 再按配置决定是否执行规则/独立五防装置校验。
            if (m_wf == 0 || m_wf->gate() == 0) {
                if (error != 0) {
                    *error = QObject::tr("五防与挂牌校验服务不可用，已拒绝下发");
                }
                return false;
            }
            wf::OperationRequest wfReq;
            wfReq.CTRLSIGNALID = request.signalId;
            wfReq.OPERTYPE = request.operType;
            wfReq.operatorName = m_session->userName();
            wfReq.supervisorName = m_session->userName();

            const std::shared_ptr<SharedWfReply> reply(new SharedWfReply());
            const std::shared_ptr<bool> alive = m_alive;
            QEventLoop waitLoop;
            QTimer timeoutTimer;
            timeoutTimer.setSingleShot(true);
            reply->loop = &waitLoop;
            QObject::connect(&timeoutTimer, &QTimer::timeout, &waitLoop, &QEventLoop::quit);

            m_wf->gate()->check(wfReq, m_wf->liveView(),
                                [reply](const wf::CheckResult &res) {
                                    reply->result = res;
                                    reply->completed = true;
                                    if (!reply->loop.isNull() && reply->loop->isRunning()) {
                                        reply->loop->quit();
                                    }
                                });

            if (!reply->completed && QCoreApplication::instance() != 0) {
                const int waitMs =
                    m_wfTimeoutMs > 0 ? m_wfTimeoutMs : wf::kDeviceAnswerTimeoutMs;
                timeoutTimer.start(waitMs);
                waitLoop.exec(QEventLoop::ExcludeUserInputEvents);
                timeoutTimer.stop();
            }

            if (!(*alive)) {
                if (error != 0) {
                    *error = QObject::tr("调试控制通道已释放，命令已取消");
                }
                return false;
            }
            if (!canControl(error)) {
                return false;
            }
            if (!reply->completed) {
                if (error != 0) {
                    *error = QObject::tr("五防校验超时未应答，已拒绝下发");
                }
                return false;
            }
            if (!reply->result.allowed) {
                if (error != 0) {
                    *error = reply->result.message.isEmpty()
                                 ? QObject::tr("五防或挂牌校验未通过，已拒绝下发")
                                 : reply->result.message;
                }
                return false;
            }
            wfResult = reply->result.wfResult;
            wfRuleId = reply->result.RULEID;
        } else if (m_wf != 0) {
            // 遥调/遥设/急停无开关五防规则，但仍强制执行客户端挂牌硬闭锁校验；wfResult 保持 NotChecked(0)。
            m_wf->refreshActiveSigns();
            if (request.targetKind == 0) {
                const wf::SignBlockInfo signBlock =
                    m_wf->config().checkSignBlock(0, request.signalId, request.operType);
                if (signBlock.blocked) {
                    if (error != 0) {
                        *error = QObject::tr("挂牌硬闭锁：%1").arg(signBlock.reason);
                    }
                    return false;
                }
                if (m_wf->config().findControl(request.signalId) == 0
                    && checkSiteWideSignBlock(m_wf->config(), request.operType, error)) {
                    return false;
                }
            } else if (checkSiteWideSignBlock(m_wf->config(), request.operType, error)) {
                return false;
            }
        }
    }

    rtdb::CommandValue command = rtdb::CommandValue::empty();
    command.requestId = rtdb::newRequestId();
    command.targetKind = request.targetKind;
    command.CTRLSIGNALID = request.signalId;
    command.CONTROLTYPE = request.targetKind == 1 ? 6 : request.controlType;
    command.OPERTYPE = request.operType;
    command.SETTINGVALUE = request.settingValue;
    command.controlStep = request.controlStep;
    command.wfResult = wfResult;
    command.wfRuleId = wfRuleId;

    const std::string userUtf8 = m_session->userName().toUtf8().toStdString();
    rtdb::copyUtf8Field(userUtf8, command.operatorName, sizeof(command.operatorName));
    rtdb::copyUtf8Field(userUtf8, command.supervisorName, sizeof(command.supervisorName));
    command.source = rtdb::CommandSourceMaintDebug;
    rtdb::copyUtf8Field(QSysInfo::machineHostName().toUtf8().toStdString(), command.sourceName,
                        sizeof(command.sourceName));
    command.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();

    const rtdb::WriteStatus status = rtdb::RtdbMng::instance().writeCommand(command);
    if (status == rtdb::kOk) {
        if (requestId != 0) {
            *requestId = command.requestId;
        }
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

quint64 RtdbDebugControlPort::mark() const
{
    return rtdb::RtdbMng::instance().cursorAtEnd(rtdb::kQueueControlResult).next;
}

QList<realtime::DebugControlOutcome> RtdbDebugControlPort::resultsSince(quint64 *mark, bool *lost)
{
    const int kBatch = 64;
    QList<realtime::DebugControlOutcome> out;
    if (lost != 0) {
        *lost = false;
    }
    rtdb::QueueCursor cursor;
    cursor.next = mark != 0 ? *mark : 0;
    std::vector<rtdb::ControlResult> rows;
    int got = kBatch;
    while (got == kBatch) {
        rows.clear();
        std::uint64_t skipped = 0;
        got = rtdb::RtdbMng::instance().readControlResultSince(&cursor, &rows, kBatch, &skipped);
        if (lost != 0 && skipped != 0) {
            *lost = true;
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const rtdb::ControlResult &row = rows[i];
            if (row.source != rtdb::ControlResultSourceScada) {
                continue;
            }
            realtime::DebugControlOutcome item;
            item.requestId = row.requestId;
            item.targetKind = static_cast<int>(row.targetKind);
            item.signalId = row.CTRLSIGNALID;
            item.controlStep = static_cast<int>(row.controlStep);
            item.resultCode = static_cast<int>(row.resultCode);
            item.reason = QString::fromStdString(rtdb::utf8Field(row.reason, sizeof(row.reason)));
            out.append(item);
        }
    }
    if (mark != 0) {
        *mark = cursor.next;
    }
    return out;
}

} // namespace client
} // namespace arp
