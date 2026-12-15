#include "arp/seqctrl/seq_runtime.h"

#include "arp/scada/records.h"
#include "arp/seqctrl/seq_store.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rtdb_state_view.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/sign_store.h"
#include "arp/wf/wf_config_loader.h"

#include <QtCore/QDateTime>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonParseError>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>

#include <algorithm>
#include <cmath>
#include <vector>

namespace arp {
namespace seqctrl {

namespace {

const int kMaxPendingAuditLogs = 2048;
const int kMaxPendingSgLogs = 512;
const int kMaxRpcLineBytes = 65536;

QStringList watchedConfigTables() {
    return QStringList() << QStringLiteral("SYSINFOTABLE") << QStringLiteral("CFGSITE")
                         << QStringLiteral("CFGBAY") << QStringLiteral("CFGEQUIP")
                         << QStringLiteral("CFGUNITMODEL") << QStringLiteral("RTUNITINFO")
                         << QStringLiteral("RTDIGITAL") << QStringLiteral("RTCONTROL")
                         << QStringLiteral("ARPSET") << QStringLiteral("SGCBTABLE61850")
                         << QStringLiteral("RTSCRIPTEXPRESSINFO")
                         << QStringLiteral("SEQDEVSTATUSGROUP") << QStringLiteral("SEQDEVSTATUS")
                         << QStringLiteral("SEQCTRLTICKET") << QStringLiteral("SEQCTRLTICKETITEM")
                         << QStringLiteral("CFGWFSYSPARAM") << QStringLiteral("CFGWFRULE")
                         << QStringLiteral("CFGWFRULEWARNINGTYPE")
                         << QStringLiteral("CFGWFDEFAULTOPERTERM")
                         << QStringLiteral("CFGWFEQUIPOPERTERM")
                         << QStringLiteral("CFGWFLINKDEFINE")
                         << QStringLiteral("CFGWFTICKETTEMPLATEPARA") << QStringLiteral("WFHOSTCFG")
                         << QStringLiteral("WFSIGMAP") << QStringLiteral("CFGWFEQUIPLOCK")
                         << QStringLiteral("STDWFLOCKTYPE") << QStringLiteral("CFGWFKEYCOMMPARAM")
                         << QStringLiteral("WFDEFAULTOPERTERM") << QStringLiteral("WFEQUIPOPERTERM")
                         << QStringLiteral("WFEQUIPLOCK") << QStringLiteral("CFGSIGNMODEL")
                         << QStringLiteral("HISSIGNDATA");
}

bool isMasterRole(int role) {
    return role == rtdb::NodeRoleMaster || role == rtdb::NodeRoleUnknown;
}

QString runStateName(RunState st) {
    switch (st) {
        case RunState::Idle:
            return QStringLiteral("idle");
        case RunState::Running:
            return QStringLiteral("running");
        case RunState::Paused:
            return QStringLiteral("paused");
        case RunState::WaitProceed:
            return QStringLiteral("wait_proceed");
        case RunState::WaitManualConfirm:
            return QStringLiteral("wait_manual_confirm");
        case RunState::Completed:
            return QStringLiteral("completed");
        case RunState::Aborted:
            return QStringLiteral("aborted");
        case RunState::Failed:
            return QStringLiteral("failed");
    }
    return QStringLiteral("unknown");
}

QString stepStatusName(StepStatus st) {
    switch (st) {
        case StepStatus::Pending:
            return QStringLiteral("pending");
        case StepStatus::Selecting:
            return QStringLiteral("selecting");
        case StepStatus::Executing:
            return QStringLiteral("executing");
        case StepStatus::Confirming:
            return QStringLiteral("confirming");
        case StepStatus::WaitingDelay:
            return QStringLiteral("waiting_delay");
        case StepStatus::WaitingManual:
            return QStringLiteral("waiting_manual");
        case StepStatus::Succeeded:
            return QStringLiteral("succeeded");
        case StepStatus::Skipped:
            return QStringLiteral("skipped");
        case StepStatus::Failed:
            return QStringLiteral("failed");
        case StepStatus::Aborted:
            return QStringLiteral("aborted");
    }
    return QStringLiteral("unknown");
}

qint64 jsonInt64(const QJsonObject &obj, const QString &key, qint64 def = 0) {
    const QJsonValue v = obj.value(key);
    if (v.isDouble()) {
        return static_cast<qint64>(std::llround(v.toDouble()));
    }
    if (v.isString()) {
        bool ok = false;
        const qint64 parsed = v.toString().trimmed().toLongLong(&ok);
        return ok ? parsed : def;
    }
    return def;
}

QString jsonString(const QJsonObject &obj, const QString &key, const QString &def = QString()) {
    const QJsonValue v = obj.value(key);
    return v.isString() ? v.toString() : def;
}

bool jsonBool(const QJsonObject &obj, const QString &key, bool def = false) {
    const QJsonValue v = obj.value(key);
    if (v.isBool()) {
        return v.toBool();
    }
    if (v.isDouble()) {
        return v.toDouble() != 0.0;
    }
    return def;
}

QJsonObject makeErrorResponse(const QString &err) {
    QJsonObject resp;
    resp.insert(QStringLiteral("ok"), false);
    resp.insert(QStringLiteral("error"), err);
    return resp;
}

QJsonObject makeOkSnapshot(const QJsonObject &snapshot) {
    QJsonObject resp;
    resp.insert(QStringLiteral("ok"), true);
    resp.insert(QStringLiteral("snapshot"), snapshot);
    return resp;
}

StartTicketRequest buildVirtualStartRequest(qint64 ticketId, const rtdb::CommandValue &cmd,
                                            const QString &defaultOrigin) {
    StartTicketRequest req;
    req.ticketId = ticketId;
    req.stepByStep = false;
    req.useSbo = true;
    const QString op =
        QString::fromUtf8(rtdb::utf8Field(cmd.operatorName, sizeof(cmd.operatorName)).c_str());
    req.operatorName = op.isEmpty() ? QStringLiteral("调度顺控") : op;
    req.supervisorName =
        QString::fromUtf8(rtdb::utf8Field(cmd.supervisorName, sizeof(cmd.supervisorName)).c_str());
    const QString src =
        QString::fromUtf8(rtdb::utf8Field(cmd.sourceName, sizeof(cmd.sourceName)).c_str());
    req.origin = src.isEmpty() ? defaultOrigin : src;
    // SEQ-04：完整保留并透传虚装置启动命令的原始来源、调度通道与网络端点，不在下游洗白为本地操作票。
    req.commandSource = cmd.source != rtdb::CommandSourceUnknown
                            ? cmd.source
                            : static_cast<qint64>(rtdb::CommandSourceTicket);
    req.sourceChannel = cmd.sourceChannel;
    req.peerEndpoint =
        QString::fromUtf8(rtdb::utf8Field(cmd.peerEndpoint, sizeof(cmd.peerEndpoint)).c_str());
    return req;
}

}  // namespace

SeqRuntime::SeqRuntime(QObject *parent)
    : QObject(parent),
      m_config(),
      m_ownedDb(),
      m_rtdb(nullptr),
      m_ownsRtdb(false),
      m_started(false),
      m_wfConfig(),
      m_wfRuleEval(),
      m_wfIntegrated(),
      m_wfGate(),
      m_liveView(),
      m_engine(),
      m_resultCursor(),
      m_configWatch(watchedConfigTables()),
      m_lastSignGen(0u),
      m_dbRetryAfterMonoMs(0),
      m_pendingAuditLogs(),
      m_pendingSgLogs(),
      m_stats(),
      m_activeSocketName(),
      m_server(nullptr),
      m_clientBuffers() {}

SeqRuntime::~SeqRuntime() { stop(); }

QString SeqRuntime::defaultSocketName(const QString &instanceName) {
    if (instanceName.trimmed().isEmpty()) {
        return QString();
    }
    return QStringLiteral("arp3000.%1.seqctrl").arg(instanceName.trimmed());
}

bool SeqRuntime::sendLocalCommand(const QString &socketName, const QJsonObject &request,
                                  QJsonObject *response, QString *error, int timeoutMs) {
    if (socketName.trimmed().isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("控制套接字名为空");
        }
        return false;
    }

    QLocalSocket sock;
    sock.connectToServer(socketName);
    if (!sock.waitForConnected(timeoutMs)) {
        if (error != nullptr) {
            *error = QStringLiteral("连接顺控服务套接字 %1 失败：%2")
                         .arg(socketName, sock.errorString());
        }
        return false;
    }

    QByteArray line = QJsonDocument(request).toJson(QJsonDocument::Compact);
    line.append('\n');
    if (sock.write(line) != line.size() || !sock.waitForBytesWritten(timeoutMs)) {
        if (error != nullptr) {
            *error = QStringLiteral("发送顺控命令失败：%1").arg(sock.errorString());
        }
        return false;
    }

    QByteArray recvBuf;
    const qint64 deadlineMono = rtdb::RtdbMng::monotonicNowMs() + std::max(100, timeoutMs);
    while (recvBuf.indexOf('\n') < 0) {
        const qint64 remain = deadlineMono - rtdb::RtdbMng::monotonicNowMs();
        if (remain <= 0) {
            if (error != nullptr) {
                *error = QStringLiteral("等待顺控服务应答超时");
            }
            return false;
        }
        if (!sock.waitForReadyRead(static_cast<int>(remain))) {
            if (recvBuf.indexOf('\n') >= 0) {
                break;
            }
            if (error != nullptr) {
                *error = QStringLiteral("读取顺控服务应答失败：%1").arg(sock.errorString());
            }
            return false;
        }
        recvBuf.append(sock.readAll());
        if (recvBuf.size() > kMaxRpcLineBytes * 4) {
            if (error != nullptr) {
                *error = QStringLiteral("顺控服务应答超长");
            }
            return false;
        }
    }

    const int nl = recvBuf.indexOf('\n');
    const QByteArray payload = (nl >= 0) ? recvBuf.left(nl) : recvBuf;
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(payload, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error != nullptr) {
            *error = QStringLiteral("顺控服务返回非法的 JSON：%1").arg(parseErr.errorString());
        }
        return false;
    }
    if (response != nullptr) {
        *response = doc.object();
    }
    sock.disconnectFromServer();
    return true;
}

db::Database *SeqRuntime::activeDb() {
    return m_config.externalDb != nullptr ? m_config.externalDb : &m_ownedDb;
}

bool SeqRuntime::ensureDbOpen(qint64 nowMonoMs, QString *error) {
    db::Database *db = activeDb();
    if (db->isOpen()) {
        return true;
    }
    if (m_config.externalDb != nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("外部数据库连接未打开");
        }
        return false;
    }
    if (nowMonoMs > 0 && nowMonoMs < m_dbRetryAfterMonoMs) {
        return false;
    }
    QString err;
    if (!m_ownedDb.loadFromIni(m_config.dbConfigPath, &err) || !m_ownedDb.open(&err)) {
        recordDbError(err, nowMonoMs);
        if (error != nullptr) {
            *error = err;
        }
        return false;
    }
    return true;
}

void SeqRuntime::recordDbError(const QString &err, qint64 nowMonoMs) {
    m_stats.dbErrors += 1;
    m_stats.lastError = err;
    m_dbRetryAfterMonoMs = nowMonoMs + std::max(200, m_config.dbRetryPeriodMs);
    if (m_config.externalDb == nullptr && m_ownedDb.isOpen()) {
        m_ownedDb.close();
    }
}

int SeqRuntime::currentEffectiveRole(qint64 nowMonoMs) const {
    if (m_rtdb == nullptr) {
        return -1;
    }
    int role = m_rtdb->effectiveNodeRole(nowMonoMs);
    if (m_config.redundant && role != rtdb::NodeRoleMaster) {
        role = rtdb::NodeRoleStandby;
    }
    return role;
}

bool SeqRuntime::start(const SeqRuntimeConfig &config, QString *error) {
    stop();
    m_config = config;
    m_stats = SeqRuntimeStats();
    m_pendingAuditLogs.clear();
    m_pendingSgLogs.clear();
    m_dbRetryAfterMonoMs = 0;

    if (m_config.externalRtdb != nullptr) {
        m_rtdb = m_config.externalRtdb;
        m_ownsRtdb = false;
        if (!m_rtdb->isOpen()) {
            if (error != nullptr) {
                *error = QStringLiteral("注入的实时库尚未打开");
            }
            return false;
        }
    } else {
        if (m_config.instanceName.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("--instance 必填");
            }
            return false;
        }
        m_rtdb = &rtdb::RtdbMng::instance();
        const rtdb::WriteStatus ws = m_rtdb->attachShared(m_config.instanceName.toStdString());
        if (ws != rtdb::kOk) {
            if (error != nullptr) {
                *error = QStringLiteral("附着实时库实例 %1 失败（状态码=%2）")
                             .arg(m_config.instanceName)
                             .arg(static_cast<int>(ws));
            }
            m_rtdb = nullptr;
            return false;
        }
        m_ownsRtdb = true;
    }

    if (m_config.externalDb == nullptr && m_config.dbConfigPath.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("--db-config 必填");
        }
        stop();
        return false;
    }

    QString dbErr;
    if (!ensureDbOpen(0, &dbErr)) {
        if (error != nullptr) {
            *error = dbErr;
        }
        stop();
        return false;
    }

    m_wfRuleEval.reset(new wf::LuaRuleEvaluator());
    m_wfIntegrated.reset(new wf::IntegratedChecker(&m_wfConfig, m_wfRuleEval.get()));
    m_wfGate.reset(new wf::Gate(&m_wfConfig, nullptr));
    m_liveView.reset(new wf::RtdbStateView(m_rtdb));
    m_engine.setControlTimeoutMs(m_config.controlTimeoutMs);

    const rtdb::ConfigStamp initStamp = m_rtdb->configStamp();
    qint64 initVer = 0;
    QString verErr;
    if (!operate::readConfigVersion(activeDb(), &initVer, &verErr)) {
        initVer = initStamp.generation != 0u ? initStamp.version : -1;
    }
    m_configWatch.markLoaded(initStamp.generation, initVer);

    if (!reloadFromDatabase(true, &dbErr)) {
        if (error != nullptr) {
            *error = dbErr;
        }
        stop();
        return false;
    }

    m_resultCursor = m_rtdb->cursorAtEnd(rtdb::kQueueControlResult);
    m_lastSignGen = m_rtdb->signGeneration();

    const QString sockName = !m_config.controlSocketName.trimmed().isEmpty()
                                 ? m_config.controlSocketName.trimmed()
                                 : defaultSocketName(m_config.instanceName);
    if (m_config.enableLocalServer && !sockName.isEmpty()) {
        m_server = new QLocalServer(this);
        QLocalServer::removeServer(sockName);
        if (!m_server->listen(sockName)) {
            if (error != nullptr) {
                *error = QStringLiteral("监听本机控制套接字 %1 失败：%2")
                             .arg(sockName, m_server->errorString());
            }
            stop();
            return false;
        }
        m_activeSocketName = sockName;
        connect(m_server, &QLocalServer::newConnection, this, &SeqRuntime::onNewLocalConnection);
    }

    m_started = true;
    return true;
}

void SeqRuntime::stop() {
    if (m_started) {
        const qint64 nowUtcMs = QDateTime::currentMSecsSinceEpoch();
        const qint64 nowMonoMs = rtdb::RtdbMng::monotonicNowMs();
        const int role = currentEffectiveRole(nowMonoMs);
        if (m_engine.busy()) {
            m_engine.abort(QStringLiteral("顺控服务停机中止"), nowUtcMs, makeCallbacks());
        }
        flushPendingLogs(role, nowMonoMs);
    }

    if (m_server != nullptr) {
        m_server->close();
        delete m_server;
        m_server = nullptr;
    }
    const QList<QLocalSocket *> clients = m_clientBuffers.keys();
    for (int i = 0; i < clients.size(); ++i) {
        QLocalSocket *c = clients.at(i);
        if (c != nullptr) {
            c->disconnect(this);
            c->abort();
            c->deleteLater();
        }
    }
    m_clientBuffers.clear();
    m_activeSocketName.clear();

    m_wfGate.reset();
    m_wfIntegrated.reset();
    m_wfRuleEval.reset();
    m_liveView.reset();
    m_pendingAuditLogs.clear();
    m_pendingSgLogs.clear();

    if (m_ownsRtdb && m_rtdb != nullptr) {
        m_rtdb->close();
    }
    m_rtdb = nullptr;
    m_ownsRtdb = false;
    if (m_config.externalDb == nullptr && m_ownedDb.isOpen()) {
        m_ownedDb.close();
    }
    m_started = false;
}

bool SeqRuntime::reloadFromDatabase(bool initial, QString *error) {
    db::Database *db = activeDb();
    SeqCatalog catalog;
    if (!SeqStore::loadCatalog(db, &catalog, error)) {
        return false;
    }
    wf::WfTables wfTables;
    wf::WfConfigLoader wfLoader;
    if (!wfLoader.load(*db, &wfTables, error)) {
        return false;
    }
    m_wfConfig.reset(wfTables);
    // SEQ-05：仅 WFTYPE=1（一体化五防）绑定内置规则校验器；WFTYPE=2（独立五防）无外部驱动时传 nullptr，
    // 使 wf::Gate 返回 WfResultUnavailable（严禁硬绑 m_wfIntegrated 导致无规则误放行）。
    const arp::SYSINFOTABLE &sys = m_wfConfig.sysInfo();
    const wf::WfMode wfMode = wf::wfModeOf(sys.ISWFEXIST, sys.WFTYPE);
    wf::Checker *wfInner = (wfMode == wf::WfMode::Integrated) ? m_wfIntegrated.get() : nullptr;
    m_wfGate.reset(new wf::Gate(&m_wfConfig, wfInner));
    m_engine.setCatalog(catalog);
    if (!initial) {
        m_stats.configReloads += 1;
    }
    return true;
}

bool SeqRuntime::reloadSigns(qint64 nowMonoMs) {
    QString err;
    if (!ensureDbOpen(nowMonoMs, &err)) {
        return false;
    }
    QList<arp::CFGSIGNMODEL> models;
    QList<arp::HISSIGNDATA> signs;
    if (!wf::SignStore::loadModels(*activeDb(), &models, &err) ||
        !wf::SignStore::loadActiveSigns(*activeDb(), &signs, &err)) {
        recordDbError(err, nowMonoMs);
        return false;
    }
    m_wfConfig.setSignModels(models);
    m_wfConfig.setActiveSigns(signs);
    m_stats.signReloads += 1;
    return true;
}

SeqCallbacks SeqRuntime::makeCallbacks() {
    SeqCallbacks cb;
    cb.dispatchCommand = [this](const SeqCommandRequest &req, QString *err) -> qint64 {
        if (m_rtdb == nullptr || !m_rtdb->isOpen()) {
            if (err != nullptr) {
                *err = QStringLiteral("实时库未打开，无法下发控制命令");
            }
            return 0;
        }
        rtdb::CommandValue cmd = rtdb::CommandValue::empty();
        cmd.CTRLSIGNALID = req.signalId;
        cmd.targetKind = req.targetKind;
        cmd.CONTROLTYPE = req.controlType;
        cmd.OPERTYPE = req.operType;
        cmd.SETTINGVALUE = req.settingValue;
        cmd.controlStep = req.controlStep;
        cmd.wfResult = req.wfResult;
        cmd.wfRuleId = req.wfRuleId;
        cmd.ticketId = req.ticketId;
        cmd.ticketItem = req.ticketItem;
        cmd.requestId = rtdb::newRequestId();
        cmd.source = req.commandSource != rtdb::CommandSourceUnknown
                         ? req.commandSource
                         : static_cast<qint64>(rtdb::CommandSourceTicket);
        cmd.sourceChannel = req.sourceChannel;
        cmd.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
        rtdb::copyUtf8Field(req.operatorName.toUtf8().constData(), cmd.operatorName,
                            sizeof(cmd.operatorName));
        rtdb::copyUtf8Field(req.supervisorName.toUtf8().constData(), cmd.supervisorName,
                            sizeof(cmd.supervisorName));
        rtdb::copyUtf8Field(req.sourceName.toUtf8().constData(), cmd.sourceName,
                            sizeof(cmd.sourceName));
        rtdb::copyUtf8Field(req.peerEndpoint.toUtf8().constData(), cmd.peerEndpoint,
                            sizeof(cmd.peerEndpoint));
        const rtdb::WriteStatus ws = m_rtdb->writeCommand(cmd);
        if (ws != rtdb::kOk) {
            if (err != nullptr) {
                *err = QStringLiteral("写入命令队列失败（状态码=%1）").arg(static_cast<int>(ws));
            }
            return 0;
        }
        m_stats.commandsDispatched += 1;
        return cmd.requestId;
    };

    cb.emitAuditLog = [this](const SeqAuditLogEntry &entry) {
        if (m_pendingAuditLogs.size() < kMaxPendingAuditLogs) {
            m_pendingAuditLogs.append(entry);
        }
    };

    cb.emitRelaySettingLog = [this](const RelaySettingLogEntry &entry) {
        if (m_pendingSgLogs.size() < kMaxPendingSgLogs) {
            m_pendingSgLogs.append(entry);
        }
    };

    return cb;
}

void SeqRuntime::drainControlResults(qint64 nowUtcMs, qint64 nowMonoMs) {
    if (m_rtdb == nullptr) {
        return;
    }
    RtdbPointSource livePoints(m_rtdb);
    const SeqCallbacks cb = makeCallbacks();
    std::vector<rtdb::ControlResult> batch;
    std::uint64_t totalLost = 0;
    for (int round = 0; round < 8; ++round) {
        std::uint64_t roundLost = 0;
        const int n = m_rtdb->readControlResultSince(&m_resultCursor, &batch, 64, &roundLost);
        totalLost += roundLost;
        if (n <= 0) {
            break;
        }
        for (int i = 0; i < n; ++i) {
            const rtdb::ControlResult &r = batch[static_cast<std::size_t>(i)];
            if (r.source != rtdb::ControlResultSourceScada || r.requestId == 0) {
                continue;
            }
            m_stats.controlResultsHandled += 1;
            const bool ok = (r.resultCode == scada::control_result::Success);
            const QString reason =
                QString::fromUtf8(rtdb::utf8Field(r.reason, sizeof(r.reason)).c_str());
            m_engine.onControlResult(r.requestId, ok, reason, nowUtcMs, nowMonoMs, &livePoints, cb);
        }
        if (n < 64) {
            break;
        }
    }

    if (totalLost > 0) {
        m_stats.controlResultsLost += static_cast<quint64>(totalLost);
        const QString warnMsg =
            QStringLiteral("控制结果队列溢出丢失 %1 条回执").arg(static_cast<qulonglong>(totalLost));
        m_stats.lastError = warnMsg;
        if (m_engine.hasPendingControl()) {
            m_engine.abort(warnMsg + QStringLiteral("，故障安全中止在途控制"), nowUtcMs, cb);
        } else {
            SeqAuditLogEntry warn;
            warn.siteId = m_engine.snapshot().ticketId > 0
                              ? m_engine.catalog().tickets.value(m_engine.snapshot().ticketId).SITEID
                              : 0;
            warn.siteName = m_engine.catalog().siteNames.value(warn.siteId);
            warn.deviceId = m_engine.snapshot().ticketId;
            warn.deviceName = m_engine.snapshot().ticketName;
            warn.recType = 7;
            warn.actTactic = 8;
            warn.actResult = QStringLiteral("控制结果队列溢出告警");
            warn.actInfoAfter = warnMsg;
            warn.origStation = QStringLiteral("顺控服务");
            warn.operatorName = m_engine.snapshot().operatorName;
            warn.supervisorName = m_engine.snapshot().supervisorName;
            warn.utcMs = nowUtcMs;
            cb.emitAuditLog(warn);
        }
    }
}

void SeqRuntime::collectOwnedVirtualTargets(std::vector<rtdb::ControlTargetKey> *out) const {
    const SeqCatalog &cat = m_engine.catalog();
    auto addTarget = [&](qint64 kind, qint64 id) {
        if (id > 0) {
            rtdb::ControlTargetKey k;
            k.targetKind = kind;
            k.targetId = id;
            out->push_back(k);
        }
    };
    for (QHash<qint64, SeqTicket>::const_iterator it = cat.tickets.constBegin();
         it != cat.tickets.constEnd(); ++it) {
        addTarget(rtdb::SetpointTargetControl, it.value().LINKSEQYKID);
    }
    for (QHash<qint64, DevStatusGroup>::const_iterator it = cat.groups.constBegin();
         it != cat.groups.constEnd(); ++it) {
        addTarget(rtdb::SetpointTargetArpSet, it.value().LINKVIRTUALSEQYSID);
        addTarget(rtdb::SetpointTargetArpSet, it.value().LINKYSID);
    }
    std::sort(out->begin(), out->end(),
              [](const rtdb::ControlTargetKey &a, const rtdb::ControlTargetKey &b) {
                  return a.targetKind != b.targetKind ? a.targetKind < b.targetKind
                                                      : a.targetId < b.targetId;
              });
    out->erase(std::unique(out->begin(), out->end(),
                           [](const rtdb::ControlTargetKey &a, const rtdb::ControlTargetKey &b) {
                               return a.targetKind == b.targetKind && a.targetId == b.targetId;
                           }),
               out->end());
}

bool SeqRuntime::handleVirtualControlCmd(const rtdb::CommandValue &cmd, qint64 nowUtcMs,
                                         qint64 nowMonoMs, calc::PointSource *livePoints,
                                         const SeqCallbacks &cb, QString *reason) {
    const SeqCatalog &cat = m_engine.catalog();
    qint64 matchedTicketId = 0;
    for (QHash<qint64, SeqTicket>::const_iterator it = cat.tickets.constBegin();
         it != cat.tickets.constEnd(); ++it) {
        if (it.value().LINKSEQYKID == cmd.CTRLSIGNALID) {
            matchedTicketId = it.key();
            break;
        }
    }
    if (matchedTicketId <= 0) {
        *reason = QStringLiteral("未找到关联顺控票(LINKSEQYKID=%1)").arg(cmd.CTRLSIGNALID);
        return false;
    }
    if (cmd.OPERTYPE == scada::oper_type::Trip || cmd.OPERTYPE == scada::oper_type::Stop) {
        if (cmd.controlStep == scada::control_phase::Selected) {
            *reason = QStringLiteral("顺控急停/中止选择通过");
            return true;
        }
        if (m_engine.busy()) {
            m_engine.abort(QStringLiteral("调度/虚装置急停中止顺控"), nowUtcMs, cb);
        }
        *reason = QStringLiteral("已中止顺控执行");
        return true;
    }
    if (cmd.controlStep == scada::control_phase::Selected) {
        if (m_engine.busy()) {
            *reason = QStringLiteral("当前已有顺控票在执行，拒绝选择");
            return false;
        }
        *reason = QStringLiteral("顺控票启动选择通过");
        return true;
    }
    const StartTicketRequest req =
        buildVirtualStartRequest(matchedTicketId, cmd, QStringLiteral("虚装置顺控"));
    if (m_engine.startTicket(req, livePoints, nowUtcMs, nowMonoMs, cb, reason)) {
        *reason = QStringLiteral("已启动顺控票 %1").arg(matchedTicketId);
        return true;
    }
    return false;
}

bool SeqRuntime::handleVirtualStateCmd(const rtdb::CommandValue &cmd, qint64 nowUtcMs,
                                       qint64 nowMonoMs, calc::PointSource *livePoints,
                                       const SeqCallbacks &cb, QString *reason) {
    const SeqCatalog &cat = m_engine.catalog();
    qint64 matchedGroupId = 0;
    for (QHash<qint64, DevStatusGroup>::const_iterator it = cat.groups.constBegin();
         it != cat.groups.constEnd(); ++it) {
        if (it.value().LINKVIRTUALSEQYSID == cmd.CTRLSIGNALID ||
            it.value().LINKYSID == cmd.CTRLSIGNALID) {
            matchedGroupId = it.key();
            break;
        }
    }
    if (matchedGroupId <= 0) {
        *reason = QStringLiteral("未找到关联设备态组(YS=%1)").arg(cmd.CTRLSIGNALID);
        return false;
    }
    const qint64 targetStateNo = static_cast<qint64>(std::llround(cmd.SETTINGVALUE));
    DevStatus curState;
    qint64 ticketId = 0;
    if (!m_engine.evaluateGroupState(matchedGroupId, livePoints, &curState)) {
        *reason = QStringLiteral("设备态组 %1 当前设备态不可识别").arg(matchedGroupId);
        return false;
    }
    if (!m_engine.findTicketForTransition(matchedGroupId, curState.DEVSTATUSID, targetStateNo,
                                          &ticketId, reason)) {
        return false;
    }
    if (cmd.controlStep == scada::control_phase::Selected) {
        if (m_engine.busy()) {
            *reason = QStringLiteral("当前已有顺控票在执行，拒绝目标态选择");
            return false;
        }
        *reason = QStringLiteral("目标态顺控选择通过(票=%1)").arg(ticketId);
        return true;
    }
    const StartTicketRequest req =
        buildVirtualStartRequest(ticketId, cmd, QStringLiteral("一键顺控"));
    if (m_engine.startTicket(req, livePoints, nowUtcMs, nowMonoMs, cb, reason)) {
        *reason = QStringLiteral("已按目标态启动顺控票 %1").arg(ticketId);
        return true;
    }
    return false;
}

void SeqRuntime::drainVirtualCommands(int effectiveRole, qint64 nowUtcMs, qint64 nowMonoMs) {
    if (m_rtdb == nullptr) {
        return;
    }
    std::vector<rtdb::ControlTargetKey> ownedTargets;
    collectOwnedVirtualTargets(&ownedTargets);
    if (ownedTargets.empty()) {
        return;
    }

    RtdbPointSource livePoints(m_rtdb);
    const SeqCallbacks cb = makeCallbacks();

    rtdb::CommandValue cmd = rtdb::CommandValue::empty();
    while (m_rtdb->popVirtualDownForTargets(&ownedTargets[0], ownedTargets.size(), &cmd)) {
        m_stats.virtualCommandsHandled += 1;

        bool accepted = false;
        QString reason;
        if (!isMasterRole(effectiveRole)) {
            reason = QStringLiteral("备机禁止执行顺控虚装置命令");
        } else if (cmd.controlStep == scada::control_phase::Cancel) {
            accepted = true;
            reason = QStringLiteral("顺控虚装置撤销确认");
        } else if (cmd.targetKind == rtdb::SetpointTargetControl) {
            accepted = handleVirtualControlCmd(cmd, nowUtcMs, nowMonoMs, &livePoints, cb, &reason);
        } else if (cmd.targetKind == rtdb::SetpointTargetArpSet) {
            accepted = handleVirtualStateCmd(cmd, nowUtcMs, nowMonoMs, &livePoints, cb, &reason);
        }

        if (accepted) {
            m_stats.virtualCommandsAccepted += 1;
        } else {
            m_stats.virtualCommandsRejected += 1;
        }

        rtdb::ControlResult res = rtdb::ControlResult::empty();
        res.CTRLSIGNALID = cmd.CTRLSIGNALID;
        res.targetKind = cmd.targetKind;
        res.controlStep = cmd.controlStep;
        res.resultCode =
            accepted ? scada::control_result::Success : scada::control_result::Rejected;
        res.CURRENTTIMETAG = nowUtcMs;
        res.source = rtdb::ControlResultSourceFront;
        res.requestId = cmd.requestId;
        rtdb::copyUtf8Field(reason.toUtf8().constData(), res.reason, sizeof(res.reason));
        m_rtdb->writeControlResult(res);
    }
}

void SeqRuntime::flushPendingLogs(int effectiveRole, qint64 nowMonoMs) {
    if (!isMasterRole(effectiveRole)) {
        m_pendingAuditLogs.clear();
        m_pendingSgLogs.clear();
        return;
    }
    if (m_pendingAuditLogs.isEmpty() && m_pendingSgLogs.isEmpty()) {
        return;
    }
    QString err;
    if (!ensureDbOpen(nowMonoMs, &err)) {
        return;
    }

    if (!m_pendingAuditLogs.isEmpty()) {
        if (SeqStore::appendAuditLogs(activeDb(), m_pendingAuditLogs, &err)) {
            m_stats.auditLogsWritten += static_cast<quint64>(m_pendingAuditLogs.size());
            m_pendingAuditLogs.clear();
        } else {
            recordDbError(err, nowMonoMs);
            return;
        }
    }

    while (!m_pendingSgLogs.isEmpty()) {
        const RelaySettingLogEntry entry = m_pendingSgLogs.first();
        if (SeqStore::appendRelaySettingLog(activeDb(), entry, &err)) {
            m_stats.sgLogsWritten += 1;
            m_pendingSgLogs.removeFirst();
        } else {
            recordDbError(err, nowMonoMs);
            return;
        }
    }
}

bool SeqRuntime::tick(qint64 nowUtcMs, qint64 nowMonoMs) {
    if (!m_started || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return false;
    }
    m_stats.ticks += 1;

    // 1. 挂牌门铃：无论是否执行中，标志牌变化立刻热刷新以保证硬闭锁零盲区。
    const quint32 signGen = m_rtdb->signGeneration();
    if (signGen != m_lastSignGen && reloadSigns(nowMonoMs)) {
        m_lastSignGen = signGen;
    }

    // 2. 配置改库按表过滤热重载：执行中延迟到本票结束，且无关表改动不触发全量查库重装。
    const rtdb::ConfigStamp cfgStamp = m_rtdb->configStamp();
    if (!m_engine.busy() && m_configWatch.changed(cfgStamp.generation)) {
        QString err;
        if (ensureDbOpen(nowMonoMs, &err)) {
            QString why;
            if (m_configWatch.needsReload(cfgStamp.generation, cfgStamp.version, activeDb(), &why,
                                          &err)) {
                qint64 preVer = cfgStamp.version;
                QString verErr;
                if (!operate::readConfigVersion(activeDb(), &preVer, &verErr)) {
                    preVer = cfgStamp.generation != 0u ? cfgStamp.version : -1;
                }
                if (reloadFromDatabase(false, &err)) {
                    m_configWatch.reloaded(cfgStamp.generation, preVer);
                    m_lastSignGen = m_rtdb->signGeneration();
                } else {
                    recordDbError(err, nowMonoMs);
                }
            } else if (!err.isEmpty()) {
                recordDbError(err, nowMonoMs);
            }
        }
    }

    // 3. 主备角色判定：降备立即中止在途顺控并停发一切命令。
    const int effectiveRole = currentEffectiveRole(nowMonoMs);
    const SeqCallbacks cb = makeCallbacks();
    if (!isMasterRole(effectiveRole) && m_engine.busy()) {
        m_engine.abort(QStringLiteral("主备角色降备，自动中止顺控"), nowUtcMs, cb);
    }

    // 4. 消费来自 arp_scada 的遥控/遥设结果与虚装置顺控下行命令。
    drainControlResults(nowUtcMs, nowMonoMs);
    drainVirtualCommands(effectiveRole, nowUtcMs, nowMonoMs);

    // 5. 推进顺控核心状态机（每拍守护 ERROREXPID、超时、发令、双确认与延时）。
    if (isMasterRole(effectiveRole) && m_liveView) {
        RtdbPointSource livePoints(m_rtdb);
        m_engine.tick(nowUtcMs, nowMonoMs, &livePoints, *m_liveView, m_wfGate.get(), cb);
    }

    // 6. 落盘顺控审计与保护定值区切换历史。
    flushPendingLogs(effectiveRole, nowMonoMs);
    return true;
}

QJsonObject SeqRuntime::buildSnapshotJson() const {
    const ExecutionSnapshot &snap = m_engine.snapshot();
    QJsonObject obj;
    obj.insert(QStringLiteral("busy"), m_engine.busy());
    obj.insert(QStringLiteral("state"), runStateName(snap.state));
    obj.insert(QStringLiteral("stateCode"), static_cast<int>(snap.state));
    obj.insert(QStringLiteral("isStandaloneSg"), snap.isStandaloneSg);
    obj.insert(QStringLiteral("ticketId"), snap.ticketId);
    obj.insert(QStringLiteral("ticketName"), snap.ticketName);
    obj.insert(QStringLiteral("groupId"), snap.groupId);
    obj.insert(QStringLiteral("currentStepIndex"), snap.currentStepIndex);
    obj.insert(QStringLiteral("startedAtUtcMs"), snap.startedAtUtcMs);
    obj.insert(QStringLiteral("finishedAtUtcMs"), snap.finishedAtUtcMs);
    obj.insert(QStringLiteral("operatorName"), snap.operatorName);
    obj.insert(QStringLiteral("supervisorName"), snap.supervisorName);
    obj.insert(QStringLiteral("message"), snap.message);

    QJsonArray stepsArr;
    for (int i = 0; i < snap.steps.size(); ++i) {
        const StepProgress &sp = snap.steps.at(i);
        QJsonObject sObj;
        sObj.insert(QStringLiteral("itemId"), sp.itemId);
        sObj.insert(QStringLiteral("itemNo"), sp.itemNo);
        sObj.insert(QStringLiteral("desc"), sp.desc);
        sObj.insert(QStringLiteral("actionType"), sp.actionType);
        sObj.insert(QStringLiteral("status"), stepStatusName(sp.status));
        sObj.insert(QStringLiteral("statusCode"), static_cast<int>(sp.status));
        sObj.insert(QStringLiteral("message"), sp.message);
        stepsArr.append(sObj);
    }
    obj.insert(QStringLiteral("steps"), stepsArr);
    return obj;
}

QJsonObject SeqRuntime::handleStatusCommand(int effectiveRole) const {
    QJsonObject resp = buildSnapshotJson();
    resp.insert(QStringLiteral("ok"), true);
    resp.insert(QStringLiteral("effectiveRole"), effectiveRole);
    QJsonObject st;
    st.insert(QStringLiteral("ticks"), static_cast<double>(m_stats.ticks));
    st.insert(QStringLiteral("commandsDispatched"),
              static_cast<double>(m_stats.commandsDispatched));
    st.insert(QStringLiteral("controlResultsHandled"),
              static_cast<double>(m_stats.controlResultsHandled));
    st.insert(QStringLiteral("controlResultsLost"),
              static_cast<double>(m_stats.controlResultsLost));
    st.insert(QStringLiteral("virtualCommandsHandled"),
              static_cast<double>(m_stats.virtualCommandsHandled));
    st.insert(QStringLiteral("configReloads"), static_cast<double>(m_stats.configReloads));
    st.insert(QStringLiteral("signReloads"), static_cast<double>(m_stats.signReloads));
    st.insert(QStringLiteral("auditLogsWritten"), static_cast<double>(m_stats.auditLogsWritten));
    st.insert(QStringLiteral("sgLogsWritten"), static_cast<double>(m_stats.sgLogsWritten));
    st.insert(QStringLiteral("dbErrors"), static_cast<double>(m_stats.dbErrors));
    resp.insert(QStringLiteral("stats"), st);
    return resp;
}

QJsonObject SeqRuntime::handleListCommand(calc::PointSource *livePoints) const {
    const SeqCatalog &cat = m_engine.catalog();
    QJsonObject resp;
    resp.insert(QStringLiteral("ok"), true);

    QJsonArray groupsArr;
    QList<qint64> gIds = cat.groups.keys();
    std::sort(gIds.begin(), gIds.end());
    for (int i = 0; i < gIds.size(); ++i) {
        const DevStatusGroup &g = cat.groups.value(gIds.at(i));
        QJsonObject gObj;
        gObj.insert(QStringLiteral("groupId"), g.DEVSTATUSGROUPID);
        gObj.insert(QStringLiteral("name"), g.DEVSTATUSGROUPNAME);
        gObj.insert(QStringLiteral("siteId"), g.SITEID);
        gObj.insert(QStringLiteral("bayId"), g.BAYID);
        gObj.insert(QStringLiteral("linkYsId"), g.LINKYSID);
        gObj.insert(QStringLiteral("linkVirtualYsId"), g.LINKVIRTUALSEQYSID);
        DevStatus cur;
        if (m_engine.evaluateGroupState(g.DEVSTATUSGROUPID, livePoints, &cur)) {
            gObj.insert(QStringLiteral("currentStateId"), cur.DEVSTATUSID);
            gObj.insert(QStringLiteral("currentStateNo"), cur.DEVSTATUSINGROUPNO);
            gObj.insert(QStringLiteral("currentStateName"), cur.DEVSTATUSNAME);
        } else {
            gObj.insert(QStringLiteral("currentStateId"), 0);
            gObj.insert(QStringLiteral("currentStateNo"), -1);
            gObj.insert(QStringLiteral("currentStateName"), QStringLiteral("未知"));
        }
        groupsArr.append(gObj);
    }
    resp.insert(QStringLiteral("groups"), groupsArr);

    QJsonArray ticketsArr;
    QList<qint64> tIds = cat.tickets.keys();
    std::sort(tIds.begin(), tIds.end());
    for (int i = 0; i < tIds.size(); ++i) {
        const SeqTicket &t = cat.tickets.value(tIds.at(i));
        QJsonObject tObj;
        tObj.insert(QStringLiteral("ticketId"), t.SEQCTRLTICKETID);
        tObj.insert(QStringLiteral("name"), t.SEQCTRLTICKETNAME);
        tObj.insert(QStringLiteral("groupId"), t.DEVSTATUSGROUPID);
        tObj.insert(QStringLiteral("sourceStateId"), t.SOURCEDEVSTATEID);
        tObj.insert(QStringLiteral("targetStateId"), t.TARGETDEVSTATEID);
        tObj.insert(QStringLiteral("linkSeqYkId"), t.LINKSEQYKID);
        tObj.insert(QStringLiteral("itemCount"), t.items.size());
        ticketsArr.append(tObj);
    }
    resp.insert(QStringLiteral("tickets"), ticketsArr);

    QJsonArray sgcbsArr;
    QList<qint64> uIds = cat.sgcbsByUnit.keys();
    std::sort(uIds.begin(), uIds.end());
    for (int i = 0; i < uIds.size(); ++i) {
        const SgcbMeta &sg = cat.sgcbsByUnit.value(uIds.at(i));
        QJsonObject sObj;
        sObj.insert(QStringLiteral("unitId"), sg.deviceId);
        sObj.insert(QStringLiteral("unitName"), sg.unitName);
        sObj.insert(QStringLiteral("ldName"), sg.ldName);
        sObj.insert(QStringLiteral("sgcbName"), sg.sgcbName);
        sgcbsArr.append(sObj);
    }
    resp.insert(QStringLiteral("sgcbs"), sgcbsArr);
    return resp;
}

QJsonObject SeqRuntime::handleRehearseCommand(const QJsonObject &request,
                                              calc::PointSource *livePoints) const {
    const qint64 ticketId = jsonInt64(request, QStringLiteral("ticketId"), 0);
    if (ticketId <= 0) {
        return makeErrorResponse(QStringLiteral("ticketId 必须为正整数"));
    }
    const QString op = jsonString(request, QStringLiteral("operator"), QStringLiteral("值班员"));
    const QString sup = jsonString(request, QStringLiteral("supervisor"));
    const RehearsalReport rep =
        m_engine.rehearse(ticketId, *m_liveView, livePoints, m_wfGate.get(), op, sup);
    QJsonObject resp;
    resp.insert(QStringLiteral("ok"), true);
    resp.insert(QStringLiteral("passed"), rep.passed);
    resp.insert(QStringLiteral("ticketId"), rep.ticketId);
    resp.insert(QStringLiteral("ticketName"), rep.ticketName);
    resp.insert(QStringLiteral("failedItemNo"), rep.failedItemNo);
    resp.insert(QStringLiteral("summary"), rep.summary);
    QJsonArray itemsArr;
    for (int i = 0; i < rep.items.size(); ++i) {
        const RehearsalItemResult &ir = rep.items.at(i);
        QJsonObject iObj;
        iObj.insert(QStringLiteral("itemNo"), ir.itemNo);
        iObj.insert(QStringLiteral("desc"), ir.desc);
        iObj.insert(QStringLiteral("passed"), ir.passed);
        iObj.insert(QStringLiteral("message"), ir.message);
        itemsArr.append(iObj);
    }
    resp.insert(QStringLiteral("items"), itemsArr);
    return resp;
}

QJsonObject SeqRuntime::handleStartCommand(const QJsonObject &request, bool byState,
                                           int effectiveRole, qint64 nowUtcMs, qint64 nowMonoMs,
                                           calc::PointSource *livePoints, const SeqCallbacks &cb) {
    if (!isMasterRole(effectiveRole)) {
        return makeErrorResponse(QStringLiteral("当前节点为备机，禁止启动顺控"));
    }
    if (request.contains(QStringLiteral("skipSourceCheck")) &&
        jsonBool(request, QStringLiteral("skipSourceCheck"), false)) {
        return makeErrorResponse(
            QStringLiteral("本机 RPC 禁止跳过起始设备态校验（skipSourceCheck）"));
    }
    if (request.contains(QStringLiteral("useSbo")) &&
        !jsonBool(request, QStringLiteral("useSbo"), true)) {
        return makeErrorResponse(QStringLiteral("本机 RPC 禁止关闭选择返校直控（useSbo=false）"));
    }
    StartTicketRequest req;
    QString err;
    if (byState) {
        const qint64 groupId = jsonInt64(request, QStringLiteral("groupId"), 0);
        const qint64 targetStateNo = jsonInt64(request, QStringLiteral("targetStateNo"), -1);
        if (groupId <= 0) {
            return makeErrorResponse(QStringLiteral("groupId 必须为正整数"));
        }
        if (targetStateNo < 0) {
            return makeErrorResponse(QStringLiteral("targetStateNo 非法"));
        }
        DevStatus curState;
        if (!m_engine.evaluateGroupState(groupId, livePoints, &curState)) {
            return makeErrorResponse(QStringLiteral("设备态组 %1 当前设备态不可识别").arg(groupId));
        }
        if (!m_engine.findTicketForTransition(groupId, curState.DEVSTATUSID, targetStateNo,
                                              &req.ticketId, &err)) {
            return makeErrorResponse(err);
        }
        req.origin = jsonString(request, QStringLiteral("origin"), QStringLiteral("一键顺控"));
    } else {
        req.ticketId = jsonInt64(request, QStringLiteral("ticketId"), 0);
        if (req.ticketId <= 0) {
            return makeErrorResponse(QStringLiteral("ticketId 必须为正整数"));
        }
        req.skipSourceCheck = false;
        req.origin = jsonString(request, QStringLiteral("origin"), QStringLiteral("顺控服务"));
    }
    req.stepByStep = jsonBool(request, QStringLiteral("stepByStep"), false);
    req.useSbo = true;
    req.operatorName =
        jsonString(request, QStringLiteral("operator"), QStringLiteral("值班员")).trimmed();
    req.supervisorName = jsonString(request, QStringLiteral("supervisor")).trimmed();
    const arp::SYSINFOTABLE &sys = m_wfConfig.sysInfo();
    const bool requireOper = (sys.YKOPERCHECK != 0 || sys.YTYKOPERPERSONCHECK != 0);
    const bool requireSup = (sys.YKMON != 0 || sys.YTYKMONPERSONCHECK != 0);
    if (requireOper && req.operatorName.isEmpty()) {
        return makeErrorResponse(QStringLiteral("系统已启用操作人核验，请提供操作人（operator）"));
    }
    if (requireSup) {
        if (req.supervisorName.isEmpty()) {
            return makeErrorResponse(
                QStringLiteral("系统已启用监护人核验，请提供监护人（supervisor）"));
        }
        if (requireOper && req.supervisorName == req.operatorName) {
            return makeErrorResponse(QStringLiteral("监护人不能与操作人相同"));
        }
    }
    if (!m_engine.startTicket(req, livePoints, nowUtcMs, nowMonoMs, cb, &err)) {
        return makeErrorResponse(err);
    }
    flushPendingLogs(effectiveRole, nowMonoMs);
    QJsonObject resp = makeOkSnapshot(buildSnapshotJson());
    if (byState) {
        resp.insert(QStringLiteral("ticketId"), req.ticketId);
    }
    return resp;
}

QJsonObject SeqRuntime::handleSwitchSgCommand(const QJsonObject &request, int effectiveRole,
                                              qint64 nowUtcMs, qint64 nowMonoMs,
                                              const SeqCallbacks &cb) {
    if (!isMasterRole(effectiveRole)) {
        return makeErrorResponse(QStringLiteral("当前节点为备机，禁止切换保护定值区"));
    }
    if (request.contains(QStringLiteral("useSbo")) &&
        !jsonBool(request, QStringLiteral("useSbo"), true)) {
        return makeErrorResponse(
            QStringLiteral("本机 RPC 禁止关闭定值区选择返校（useSbo=false）"));
    }
    SettingGroupRequest req;
    const QJsonValue tkVal = request.value(QStringLiteral("targetKind"));
    if (tkVal.isString()) {
        const QString tkStr = tkVal.toString().trimmed().toLower();
        if (tkStr == QStringLiteral("control")) {
            req.targetKind = rtdb::SetpointTargetControl;
        } else if (tkStr == QStringLiteral("arpset") || tkStr == QStringLiteral("setpoint") ||
                   tkStr.isEmpty()) {
            req.targetKind = rtdb::SetpointTargetArpSet;
        } else {
            return makeErrorResponse(QStringLiteral("非法 targetKind：%1").arg(tkStr));
        }
    } else {
        req.targetKind =
            jsonInt64(request, QStringLiteral("targetKind"), rtdb::SetpointTargetArpSet);
        if (req.targetKind != rtdb::SetpointTargetControl &&
            req.targetKind != rtdb::SetpointTargetArpSet) {
            return makeErrorResponse(QStringLiteral("非法 targetKind：%1").arg(req.targetKind));
        }
    }
    req.targetSignalId = jsonInt64(request, QStringLiteral("signalId"), 0);
    if (req.targetSignalId <= 0) {
        return makeErrorResponse(QStringLiteral("signalId 必须为正整数"));
    }
    const qint64 tg = jsonInt64(request, QStringLiteral("targetGroup"), 0);
    const qint64 og = jsonInt64(request, QStringLiteral("oldGroup"), 0);
    if (tg < 1 || tg > 255) {
        return makeErrorResponse(QStringLiteral("targetGroup 超出合法范围（1~255）"));
    }
    if (og < 0 || og > 255) {
        return makeErrorResponse(QStringLiteral("oldGroup 超出合法范围（0~255）"));
    }
    req.targetGroup = static_cast<quint32>(tg);
    req.oldGroup = static_cast<quint32>(og);
    req.useSbo = true;
    req.operatorName =
        jsonString(request, QStringLiteral("operator"), QStringLiteral("值班员")).trimmed();
    req.supervisorName = jsonString(request, QStringLiteral("supervisor")).trimmed();
    req.origin = jsonString(request, QStringLiteral("origin"), QStringLiteral("顺控定值区"));
    const arp::SYSINFOTABLE &sys = m_wfConfig.sysInfo();
    const bool requireOper = (sys.YKOPERCHECK != 0 || sys.YTYKOPERPERSONCHECK != 0);
    const bool requireSup = (sys.YKMON != 0 || sys.YTYKMONPERSONCHECK != 0);
    if (requireOper && req.operatorName.isEmpty()) {
        return makeErrorResponse(QStringLiteral("系统已启用操作人核验，请提供操作人（operator）"));
    }
    if (requireSup) {
        if (req.supervisorName.isEmpty()) {
            return makeErrorResponse(
                QStringLiteral("系统已启用监护人核验，请提供监护人（supervisor）"));
        }
        if (requireOper && req.supervisorName == req.operatorName) {
            return makeErrorResponse(QStringLiteral("监护人不能与操作人相同"));
        }
    }
    QString err;
    if (!m_engine.startSettingGroupSwitch(req, nowUtcMs, nowMonoMs, cb, &err)) {
        return makeErrorResponse(err);
    }
    flushPendingLogs(effectiveRole, nowMonoMs);
    return makeOkSnapshot(buildSnapshotJson());
}

QJsonObject SeqRuntime::handleLocalJson(const QJsonObject &request, qint64 nowUtcMs,
                                        qint64 nowMonoMs) {
    m_stats.rpcRequestsHandled += 1;
    if (!m_started || m_rtdb == nullptr || !m_liveView) {
        return makeErrorResponse(QStringLiteral("顺控运行时尚未就绪"));
    }

    const QString cmd = jsonString(request, QStringLiteral("cmd")).trimmed().toLower();
    const int effectiveRole = currentEffectiveRole(nowMonoMs);
    RtdbPointSource livePoints(m_rtdb);
    const SeqCallbacks cb = makeCallbacks();

    if (cmd == QStringLiteral("status")) {
        return handleStatusCommand(effectiveRole);
    }
    if (cmd == QStringLiteral("list")) {
        return handleListCommand(&livePoints);
    }
    if (cmd == QStringLiteral("rehearse")) {
        return handleRehearseCommand(request, &livePoints);
    }
    if (cmd == QStringLiteral("start") || cmd == QStringLiteral("start_state")) {
        return handleStartCommand(request, cmd == QStringLiteral("start_state"), effectiveRole,
                                  nowUtcMs, nowMonoMs, &livePoints, cb);
    }
    if (cmd == QStringLiteral("switch_sg")) {
        return handleSwitchSgCommand(request, effectiveRole, nowUtcMs, nowMonoMs, cb);
    }

    if (cmd == QStringLiteral("proceed") || cmd == QStringLiteral("confirm") ||
        cmd == QStringLiteral("pause") || cmd == QStringLiteral("resume") ||
        cmd == QStringLiteral("abort")) {
        if (!isMasterRole(effectiveRole)) {
            return makeErrorResponse(
                QStringLiteral("当前节点为备机，禁止执行顺控运行控制命令：%1").arg(cmd));
        }
    }

    QString err;
    if (cmd == QStringLiteral("proceed")) {
        return m_engine.proceed(nowMonoMs, &err) ? makeOkSnapshot(buildSnapshotJson())
                                                 : makeErrorResponse(err);
    }
    if (cmd == QStringLiteral("confirm")) {
        if (!m_engine.confirm(nowUtcMs, nowMonoMs, &livePoints, cb, &err)) {
            return makeErrorResponse(err);
        }
        flushPendingLogs(effectiveRole, nowMonoMs);
        return makeOkSnapshot(buildSnapshotJson());
    }
    if (cmd == QStringLiteral("pause")) {
        return m_engine.pause(&err) ? makeOkSnapshot(buildSnapshotJson()) : makeErrorResponse(err);
    }
    if (cmd == QStringLiteral("resume")) {
        return m_engine.resume(nowMonoMs, &err) ? makeOkSnapshot(buildSnapshotJson())
                                                : makeErrorResponse(err);
    }
    if (cmd == QStringLiteral("abort")) {
        QString reason =
            jsonString(request, QStringLiteral("reason"), QStringLiteral("运行人员中止顺控"))
                .trimmed();
        if (reason.isEmpty()) {
            reason = QStringLiteral("运行人员中止顺控");
        } else if (reason.size() > 256) {
            reason = reason.left(256);
        }
        m_engine.abort(reason, nowUtcMs, cb);
        flushPendingLogs(effectiveRole, nowMonoMs);
        return makeOkSnapshot(buildSnapshotJson());
    }

    return makeErrorResponse(QStringLiteral("不支持的顺控命令：%1").arg(cmd));
}

void SeqRuntime::onNewLocalConnection() {
    if (m_server == nullptr) {
        return;
    }
    while (m_server->hasPendingConnections()) {
        QLocalSocket *sock = m_server->nextPendingConnection();
        if (sock == nullptr) {
            continue;
        }
        m_clientBuffers.insert(sock, QByteArray());
        connect(sock, &QLocalSocket::readyRead, this, &SeqRuntime::onClientReadyRead);
        connect(sock, &QLocalSocket::disconnected, this, &SeqRuntime::onClientDisconnected);
    }
}

void SeqRuntime::onClientReadyRead() {
    QLocalSocket *sock = qobject_cast<QLocalSocket *>(sender());
    if (sock == nullptr || !m_clientBuffers.contains(sock)) {
        return;
    }
    QByteArray &buf = m_clientBuffers[sock];
    buf.append(sock->readAll());
    if (buf.size() > kMaxRpcLineBytes * 2) {
        QByteArray errLine = QJsonDocument(makeErrorResponse(QStringLiteral("请求报文超长")))
                                 .toJson(QJsonDocument::Compact);
        errLine.append('\n');
        sock->write(errLine);
        sock->flush();
        sock->disconnectFromServer();
        return;
    }

    int nl = buf.indexOf('\n');
    while (nl >= 0) {
        const QByteArray line = buf.left(nl).trimmed();
        buf.remove(0, nl + 1);
        if (!line.isEmpty()) {
            QJsonParseError parseErr;
            const QJsonDocument doc = QJsonDocument::fromJson(line, &parseErr);
            QJsonObject resp;
            if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
                resp = makeErrorResponse(
                    QStringLiteral("JSON 解析失败：%1").arg(parseErr.errorString()));
            } else {
                const qint64 nowUtcMs = QDateTime::currentMSecsSinceEpoch();
                const qint64 nowMonoMs = rtdb::RtdbMng::monotonicNowMs();
                resp = handleLocalJson(doc.object(), nowUtcMs, nowMonoMs);
            }
            QByteArray out = QJsonDocument(resp).toJson(QJsonDocument::Compact);
            out.append('\n');
            sock->write(out);
            sock->flush();
        }
        nl = buf.indexOf('\n');
    }
}

void SeqRuntime::onClientDisconnected() {
    QLocalSocket *sock = qobject_cast<QLocalSocket *>(sender());
    if (sock == nullptr) {
        return;
    }
    m_clientBuffers.remove(sock);
    sock->deleteLater();
}

}  // namespace seqctrl
}  // namespace arp
