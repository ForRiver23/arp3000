#include "arp/front/iec61850_port_channel.h"

#include "arp/front/front_log.h"
#include "arp/front/iec61850_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/scada/records.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>

#include <cstdint>
#include <vector>

namespace arp {
namespace front {

namespace {

const int kControlTickMs = 100;
const int kEntryIdSaveDebounceMs = 1000;
const int kMaxSoeDedupeEntries = 4096;
const qint64 kSoeDedupeWindowMs = 10000;
const qint64 kStaleReportGuardWindowMs = 60000;
// NS3000-S VARASSOCTABLE61850.APPDATATYPE: 1=遥测(RTANALOG), 2=遥信(RTDIGITAL), 3=遥脉(RTPOWER)。
const int kAppTypeAnalog = 1;
const int kAppTypeDigital = 2;
const int kAppTypePower = 3;
// NS3000-S MMSDATATYPE: 16=Dbpos 双点。
const int kMmsTypeDbpos = 16;
// 品质无效位 IV（与 scada quality.h / 104 转发一致）。
const int kQualityInvalid = 0x80;

QString shortDataSetName(const QString& ref)
{
    const int dollar = ref.lastIndexOf(QLatin1Char('$'));
    return dollar >= 0 ? ref.mid(dollar + 1) : ref;
}

QString normalizeDataSetRef(const QString& ref)
{
    QString out = ref.trimmed();
    const int slash = out.indexOf(QLatin1Char('/'));
    if (slash >= 0) {
        const int dot = out.indexOf(QLatin1Char('.'), slash + 1);
        if (dot >= 0 && out.indexOf(QLatin1Char('$'), slash + 1) < 0) {
            out[dot] = QLatin1Char('$');
        }
    }
    return out;
}

bool dataSetMatches(const QString& cfgFull, const QString& cfgShort, const QString& rptRef,
                    const QString& rptShort)
{
    if (cfgFull.isEmpty() || rptRef.isEmpty()) {
        return false;
    }
    const QString cfgNorm = normalizeDataSetRef(cfgFull);
    const QString rptNorm = normalizeDataSetRef(rptRef);
    if (cfgNorm == rptNorm) {
        return true;
    }
    // 两侧均携带逻辑设备域名前缀（含 '/'）但完整引用不同：属于跨 LD 同名数据集，严禁按短名误匹配串点。
    if (cfgNorm.contains(QLatin1Char('/')) && rptNorm.contains(QLatin1Char('/'))) {
        return false;
    }
    return !cfgShort.isEmpty() && cfgShort == rptShort;
}

bool decodeDigitalValue(const protocol::BerNode& node, int mmsDataType, double* outVal,
                        bool* outInvalidPos)
{
    if (outInvalidPos != nullptr) {
        *outInvalidPos = false;
    }
    if (outVal == nullptr) {
        return false;
    }
    if (node.isContext(protocol::MmsDataBoolean)) {
        bool b = false;
        if (!node.asBool(&b)) {
            return false;
        }
        *outVal = b ? 1.0 : 0.0;
        return true;
    }
    if (node.isContext(protocol::MmsDataBitString)) {
        QByteArray bits;
        int unused = 0;
        if (!node.asBitString(&bits, &unused) || bits.isEmpty()) {
            return false;
        }
        const int bitCount = bits.size() * 8 - unused;
        if (mmsDataType == kMmsTypeDbpos || bitCount == 2) {
            const int dbpos = protocol::iec61850DbposToScada(bits, unused);
            if (dbpos < 0) {
                return false;
            }
            *outVal = static_cast<double>(dbpos);
            if (outInvalidPos != nullptr && (dbpos == 2 || dbpos == 3)) {
                // 双点中间态(2)或坏态(3)：同步标出无效位置，避免下游误作有效合位。
                *outInvalidPos = true;
            }
            return true;
        }
        *outVal = node.bitAt(0) ? 1.0 : 0.0;
        return true;
    }
    if (node.isContext(protocol::MmsDataInteger)) {
        qint64 v = 0;
        if (!node.asInt64(&v)) {
            return false;
        }
        *outVal = static_cast<double>(v);
        return true;
    }
    if (node.isContext(protocol::MmsDataUnsigned)) {
        quint64 v = 0;
        if (!node.asUint64(&v)) {
            return false;
        }
        *outVal = static_cast<double>(v);
        return true;
    }
    return false;
}

bool decodeNumericValue(const protocol::BerNode& node, double* outVal)
{
    if (outVal == nullptr) {
        return false;
    }
    if (node.isContext(protocol::MmsDataFloat)) {
        return node.asFloat32(outVal) && std::isfinite(*outVal);
    }
    if (node.isContext(protocol::MmsDataInteger)) {
        qint64 v = 0;
        if (!node.asInt64(&v)) {
            return false;
        }
        *outVal = static_cast<double>(v);
        return true;
    }
    if (node.isContext(protocol::MmsDataUnsigned)) {
        quint64 v = 0;
        if (!node.asUint64(&v)) {
            return false;
        }
        *outVal = static_cast<double>(v);
        return true;
    }
    return false;
}

// 从 DO 级构造节点同层扫描可选 13 位 Quality 与 8 字节 UtcTime（无显式 SOE 关联时用）。
void scanSiblingQualityAndTime(const protocol::BerNode& root, int* status, qint64* timeMs,
                               bool* hasTime)
{
    if (!root.constructed) {
        return;
    }
    for (int i = 0; i < root.children.size(); ++i) {
        const protocol::BerNode& child = root.children.at(i);
        if (child.isContext(protocol::MmsDataBitString)) {
            QByteArray bits;
            int unused = 0;
            if (child.asBitString(&bits, &unused) && bits.size() * 8 - unused == 13) {
                *status = protocol::iec61850QualityToScada(bits, unused);
            }
        } else if (child.isContext(protocol::MmsDataUtcTime)) {
            qint64 ms = 0;
            if (child.asUtcTimeMs(&ms)) {
                *timeMs = ms;
                *hasTime = true;
            }
        }
    }
}

}  // namespace

Iec61850PortChannel::Iec61850PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_iec61850(nullptr)
    , m_iecDriver(nullptr)
    , m_vars()
    , m_soes()
    , m_varsByDsFcda()
    , m_soesByDsFcda()
    , m_soesByQDsFcda()
    , m_iecControlIndex()
    , m_entryIds()
    , m_entryIdsDirty(false)
    , m_entryIdSaveTimer()
    , m_lastPointTimeMs()
    , m_lastDigital61850Quality()
    , m_lastDigital61850Val()
    , m_lastControlTargetKind()
    , m_recentSoeOrder()
    , m_recentSoeMap()
    , m_pending()
    , m_controlTimer()
{
    compileBindings();
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
    m_entryIdSaveTimer.setSingleShot(true);
    m_entryIdSaveTimer.setInterval(kEntryIdSaveDebounceMs);
    connect(&m_entryIdSaveTimer, SIGNAL(timeout()), this, SLOT(onEntryIdSaveTimer()));
}

Iec61850PortChannel::~Iec61850PortChannel()
{
    destroySession();
}

void Iec61850PortChannel::compileBindings()
{
    m_vars.clear();
    m_soes.clear();
    m_varsByDsFcda.clear();
    m_soesByDsFcda.clear();
    m_soesByQDsFcda.clear();
    m_iecControlIndex.clear();
    QHash<qint64, PointBinding> analogEng;
    QHash<qint64, PointBinding> powerEng;
    const QVector<PointBinding>& allPoints = portConfig().points;
    for (int i = 0; i < allPoints.size(); ++i) {
        const PointBinding& pt = allPoints.at(i);
        if (pt.role == protocol::RoleAnalog) {
            analogEng.insert(pt.signalId, pt);
        } else if (pt.role == protocol::RolePower) {
            powerEng.insert(pt.signalId, pt);
        }
    }
    const Iec61850UnitConfig& u = portConfig().iec61850;
    for (int i = 0; i < u.vars.size(); ++i) {
        const Iec61850VarBinding& src = u.vars.at(i);
        ParsedVar pv;
        if (!protocol::parseIec61850LevelPath(src.mmsLevel, &pv.path)) {
            continue;
        }
        pv.scadaLinkId = src.scadaLinkId;
        pv.appDataType = src.appDataType;
        pv.mmsDataType = src.mmsDataType;
        pv.dataSetName = src.dataSetName;
        pv.shortDataSet = shortDataSetName(src.dataSetName);
        if (src.appDataType == kAppTypeAnalog && analogEng.contains(src.scadaLinkId)) {
            pv.engineering = analogEng.value(src.scadaLinkId);
        } else if (src.appDataType == kAppTypePower && powerEng.contains(src.scadaLinkId)) {
            pv.engineering = powerEng.value(src.scadaLinkId);
        }
        const int idx = m_vars.size();
        m_vars.append(pv);
        if (!pv.dataSetName.isEmpty()) {
            m_varsByDsFcda[pv.shortDataSet][pv.path.fcdaIndex0].append(idx);
        }
    }
    for (int i = 0; i < u.soes.size(); ++i) {
        const Iec61850SoeBinding& src = u.soes.at(i);
        ParsedSoe ps;
        if (!protocol::parseIec61850LevelPath(src.stValLevel, &ps.stValPath)) {
            continue;
        }
        ps.scadaLinkId = src.scadaLinkId;
        ps.dataSetName = src.dataSetName;
        ps.shortDataSet = shortDataSetName(src.dataSetName);
        if (src.qLevel != QStringLiteral("-1") && !src.qLevel.isEmpty()) {
            protocol::parseIec61850LevelPath(src.qLevel, &ps.qPath);
        }
        if (src.tLevel != QStringLiteral("-1") && !src.tLevel.isEmpty()) {
            protocol::parseIec61850LevelPath(src.tLevel, &ps.tPath);
        }
        const int idx = m_soes.size();
        m_soes.append(ps);
        if (!ps.dataSetName.isEmpty()) {
            m_soesByDsFcda[ps.shortDataSet][ps.stValPath.fcdaIndex0].append(idx);
            if (ps.qPath.valid && ps.qPath.fcdaIndex0 != ps.stValPath.fcdaIndex0) {
                m_soesByQDsFcda[ps.shortDataSet][ps.qPath.fcdaIndex0].append(idx);
            }
        }
    }
    for (int i = 0; i < u.controls.size(); ++i) {
        const ControlKey key = u.controls.at(i).key();
        if (!m_iecControlIndex.contains(key)) {
            m_iecControlIndex.insert(key, i);
        }
    }
}

QString Iec61850PortChannel::entryIdFilePath() const
{
    const Iec61850UnitConfig& u = portConfig().iec61850;
    const qint64 id = u.unitId > 0 ? u.unitId : -portConfig().port.PORTID;
    if (!u.entryIdDir.isEmpty()) {
        return QDir(u.entryIdDir)
            .filePath(QStringLiteral("unit_%1_entryids.dat").arg(static_cast<qlonglong>(id)));
    }
    const QString dir = QDir(QDir::tempPath()).filePath(QStringLiteral("arp3000_61850_entryids"));
    // 未指定目录时按 IED 名与端口地址加短哈希隔离，避免多实例共用临时目录互相覆盖 EntryID。
    const QByteArray scope = QStringLiteral("%1|%2|%3|%4")
                                 .arg(u.iedName)
                                 .arg(portConfig().port.net.PARANETADDR)
                                 .arg(portConfig().port.net.PARANETPORT)
                                 .arg(static_cast<qlonglong>(portConfig().port.PORTID))
                                 .toUtf8();
    const QString tag = QString::fromLatin1(
        QCryptographicHash::hash(scope, QCryptographicHash::Sha1).toHex().left(8));
    return QDir(dir).filePath(
        QStringLiteral("unit_%1_%2_entryids.dat").arg(static_cast<qlonglong>(id)).arg(tag));
}

QHash<QString, QByteArray> Iec61850PortChannel::loadEntryIds() const
{
    QHash<QString, QByteArray> result;
    QFile file(entryIdFilePath());
    if (!file.open(QIODevice::ReadOnly)) {
        return result;
    }
    while (!file.atEnd()) {
        const QByteArray rawLine = file.readLine().trimmed();
        if (rawLine.isEmpty()) {
            continue;
        }
        const int eq = rawLine.indexOf('=');
        if (eq <= 0 || eq + 1 >= rawLine.size()) {
            continue;
        }
        const QString key = QString::fromUtf8(rawLine.left(eq)).trimmed();
        const QByteArray eid = QByteArray::fromHex(rawLine.mid(eq + 1).trimmed());
        if (!key.isEmpty() && !eid.isEmpty()) {
            result.insert(key, eid);
        }
    }
    return result;
}

void Iec61850PortChannel::saveEntryIds() const
{
    const QString path = entryIdFilePath();
    const QFileInfo info(path);
    QDir().mkpath(info.absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        logError(name() + QStringLiteral(" 无法写入 EntryID 持久化文件：%1").arg(path));
        return;
    }
    for (QHash<QString, QByteArray>::const_iterator it = m_entryIds.constBegin();
         it != m_entryIds.constEnd(); ++it) {
        if (it.value().isEmpty()) {
            continue;
        }
        QByteArray line = it.key().toUtf8();
        line.append('=');
        line.append(it.value().toHex());
        line.append('\n');
        file.write(line);
    }
    if (!file.commit()) {
        logError(name() + QStringLiteral(" 原子提交 EntryID 文件失败：%1").arg(path));
    }
}

bool Iec61850PortChannel::buildSession()
{
    protocol::ProtocolName pname;
    pname.protocolsId = portConfig().binding.protocolsId;
    pname.protocolId = kProtocolIdIec61850;
    pname.protocolName = QStringLiteral("IEC 61850");
    pname.realProtocolId = QStringLiteral("IEC61850-MMS");
    pname.tagInfo = QStringLiteral("61850");

    m_iec61850 = new protocol::Iec61850ClientSession(pname);
    m_iec61850->setCommPort(portConfig().port);
    m_iec61850->setTimeoutConfig(portConfig().timeout);

    const Iec61850UnitConfig& u = portConfig().iec61850;
    protocol::Iec61850SessionConfig scfg;
    scfg.iedName = u.iedName;
    scfg.osi = u.osi;
    scfg.aRcbNo = u.aRcbNo > 0 ? u.aRcbNo : 1;
    scfg.bRcbNo = u.bRcbNo > 0 ? u.bRcbNo : 2;
    scfg.keepaliveIntervalMs = u.keepaliveIntervalMs > 0 ? u.keepaliveIntervalMs : 20000;
    scfg.requestTimeoutMs = u.requestTimeoutMs > 0 ? u.requestTimeoutMs : 5000;
    scfg.rcbSilentTimeoutMs = u.rcbSilentTimeoutMs;
    scfg.awaitCommandTermination = u.awaitCommandTermination;
    scfg.rcbs = u.rcbs;
    m_iec61850->setConfig(scfg);

    m_entryIds = loadEntryIds();
    m_entryIdsDirty = false;
    m_lastPointTimeMs.clear();
    m_iec61850->setInitialEntryIds(m_entryIds);

    if (dualRequested()) {
        protocol::DualNetBinding binding = portConfig().binding;
        // IEC 61850 双网并行独立建链：双网同时收发报告，由通道层按 (YXID, 值, 时标) 去重 SOE。
        binding.doubleMainOrMainSlave = 1;
        m_iec61850->setDualNet(binding);
    }

    m_iecDriver = new Iec61850FrontDriver(m_iec61850, transport(protocol::NetSideA),
                                          transport(protocol::NetSideB), this);
    m_driver = m_iecDriver;
    connect(m_iecDriver, SIGNAL(reportReceived(arp::protocol::Iec61850ReportEvent)), this,
            SLOT(onReport(arp::protocol::Iec61850ReportEvent)));
    connect(m_iecDriver, SIGNAL(controlEventReceived(arp::protocol::Iec61850ControlEvent)), this,
            SLOT(onControlEvent(arp::protocol::Iec61850ControlEvent)));
    connect(m_iecDriver, SIGNAL(entryIdUpdated(QString, QByteArray)), this,
            SLOT(onEntryIdUpdated(QString, QByteArray)));

    if (m_pending.active) {
        m_pending.active = false;
        completeActiveControl(arp::scada::control_result::Timeout);
    }
    m_controlTimer.start();
    return true;
}

void Iec61850PortChannel::destroySession()
{
    flushEntryIds();
    m_controlTimer.stop();
    delete m_iec61850;
    m_iec61850 = nullptr;
    m_iecDriver = nullptr;
}

void Iec61850PortChannel::onStopping()
{
    flushEntryIds();
}

void Iec61850PortChannel::flushEntryIds()
{
    m_entryIdSaveTimer.stop();
    if (!m_entryIdsDirty) {
        return;
    }
    m_entryIdsDirty = false;
    saveEntryIds();
}

void Iec61850PortChannel::onEntryIdSaveTimer()
{
    flushEntryIds();
}

bool Iec61850PortChannel::acceptReportTime(int appType, qint64 signalId, bool hasExplicitTime,
                                           qint64 timeMs, bool isGiOrIntegrity)
{
    if (!hasExplicitTime || timeMs <= 0) {
        return true;
    }
    const qint64 key = (static_cast<qint64>(appType) << 48) ^ signalId;
    const QHash<qint64, qint64>::const_iterator it = m_lastPointTimeMs.constFind(key);
    const qint64 guardWindowMs = isGiOrIntegrity ? kStaleReportGuardWindowMs
                                                 : (24LL * 3600LL * 1000LL);
    if (it != m_lastPointTimeMs.constEnd() && timeMs < it.value()
        && (it.value() - timeMs) < guardWindowMs) {
        // 双网慢网旧包或 BRCB 重连回放的历史变位报告（24h 内旧于当前断面时标）不覆盖最新断面。
        return false;
    }
    m_lastPointTimeMs.insert(key, timeMs);
    return true;
}

const Iec61850ControlBinding* Iec61850PortChannel::findIec61850Control(int targetKind,
                                                                       qint64 ctrlSignalId) const
{
    const QHash<ControlKey, int>::const_iterator it =
        m_iecControlIndex.constFind(ControlKey(targetKind, ctrlSignalId));
    if (it == m_iecControlIndex.constEnd()) {
        return nullptr;
    }
    const QVector<Iec61850ControlBinding>& list = portConfig().iec61850.controls;
    const int idx = it.value();
    return (idx >= 0 && idx < list.size()) ? &list.at(idx) : nullptr;
}

bool Iec61850PortChannel::supportsCommand(const ControlBinding& binding,
                                          const rtdb::CommandValue& command) const
{
    Q_UNUSED(binding);
    Q_UNUSED(command);
    return m_iecDriver != nullptr;
}

bool Iec61850PortChannel::isControlBusy() const
{
    return m_pending.active;
}

bool Iec61850PortChannel::startScheduledCommand(const ScheduledCommand& item)
{
    if (m_iecDriver == nullptr || m_pending.active) {
        return false;
    }
    const ControlBinding& binding = item.binding;
    const rtdb::CommandValue& command = item.command;
    const qint64 ctrlId = command.CTRLSIGNALID;
    const int targetKind = static_cast<int>(command.targetKind);
    const int step = static_cast<int>(command.controlStep);
    const Iec61850ControlBinding* cb = findIec61850Control(targetKind, ctrlId);
    if (cb == nullptr || cb->mmsVarName.isEmpty()) {
        return false;
    }

    QString varRef = cb->mmsVarName;
    const bool useDedicatedStopDo =
        command.OPERTYPE == arp::scada::oper_type::Stop && !cb->stopMmsVarName.isEmpty()
        && !cb->stopMmsVarName.contains(QStringLiteral("$cStopVal_Ex"));
    if (command.OPERTYPE == arp::scada::oper_type::Stop && !cb->stopMmsVarName.isEmpty()) {
        varRef = cb->stopMmsVarName;
    }
    const int effControlType =
        (targetKind == rtdb::SetpointTargetArpSet && cb->controlType != 0)
            ? cb->controlType
            : static_cast<int>(command.CONTROLTYPE);
    int ctlValMode = 0;
    const bool isSgcb = varRef.contains(QStringLiteral("$SP$SGCB"))
                        || varRef.endsWith(QStringLiteral("$ActSG"));
    const bool isSp = !isSgcb && arp::scada::control_type::isSetpoint(effControlType);
    double numVal = (isSp && hasControlEngineering(binding))
                        ? reverseControlEngineering(binding, command.SETTINGVALUE)
                        : command.SETTINGVALUE;
    bool boolVal = command.OPERTYPE == arp::scada::oper_type::Close;
    if (effControlType == arp::scada::control_type::SetpointFloat
        || effControlType == arp::scada::control_type::SetpointNormalized) {
        ctlValMode = 2;
    } else if (effControlType == arp::scada::control_type::SetpointScaled) {
        ctlValMode = 1;
    } else if (effControlType == arp::scada::control_type::RegulatingStep) {
        if (useDedicatedStopDo) {
            // 独立 SPC 急停 DO：写布尔 true。
            ctlValMode = 0;
            boolVal = true;
        } else {
            // IEC 61850 Tcmd 2-bit BitString：0=stop, 1=lower(Trip), 2=higher(Close)。
            ctlValMode = 3;
            if (command.OPERTYPE == arp::scada::oper_type::Stop) {
                numVal = 0.0;
            } else if (command.OPERTYPE == arp::scada::oper_type::Trip) {
                numVal = 1.0;
            } else {
                numVal = 2.0;
            }
        }
    }

    const qint64 now = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    m_pending.active = true;
    m_pending.ctrlSignalId = ctrlId;
    m_pending.targetKind = targetKind;
    m_pending.controlStep = step;
    m_pending.deadlineMs = now + portConfig().controlTimeoutMs;
    m_lastControlTargetKind.insert(ctrlId, targetKind);

    const quint8 checkBits =
        cb->checkBits >= 0
            ? static_cast<quint8>(cb->checkBits & 0x03)
            : static_cast<quint8>(portConfig().iec61850.controlCheckBits & 0x03);
    if (!m_iecDriver->requestControl(ctrlId, varRef, step, boolVal, ctlValMode, numVal,
                                     checkBits)) {
        m_pending.active = false;
        return false;
    }
    return true;
}

void Iec61850PortChannel::onControlTimer()
{
    if (!m_pending.active
        || static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) < m_pending.deadlineMs) {
        return;
    }
    m_pending.active = false;
    if (m_iec61850 != nullptr) {
        m_iec61850->cancelOutstanding();
    }
    completeActiveControl(arp::scada::control_result::Timeout);
}

void Iec61850PortChannel::onControlEvent(const protocol::Iec61850ControlEvent& event)
{
    int result = arp::scada::control_result::Rejected;
    if (event.success) {
        result = arp::scada::control_result::Success;
    } else if (event.addCause == -2) {
        result = arp::scada::control_result::Timeout;
    } else if (event.addCause == -3) {
        result = arp::scada::control_result::NotSelected;
    }
    if (!event.success && !event.detail.isEmpty()) {
        logError(name() + QStringLiteral(" 61850 遥控 %1 拒绝：%2")
                              .arg(static_cast<qlonglong>(event.ctrlSignalId))
                              .arg(event.detail));
    }
    if (m_pending.active && m_pending.ctrlSignalId == event.ctrlSignalId
        && m_pending.controlStep == event.controlStep) {
        m_pending.active = false;
        completeActiveControl(result);
    }
}

void Iec61850PortChannel::onEntryIdUpdated(const QString& rcbKey, const QByteArray& entryId)
{
    if (rcbKey.isEmpty() || entryId.isEmpty()) {
        return;
    }
    if (m_entryIds.value(rcbKey) == entryId) {
        return;
    }
    m_entryIds.insert(rcbKey, entryId);
    m_entryIdsDirty = true;
    if (!m_entryIdSaveTimer.isActive()) {
        m_entryIdSaveTimer.start();
    }
}

bool Iec61850PortChannel::isDuplicateSoe(qint64 yxSignalId, int value, qint64 timeMs, qint64 nowMs)
{
    while (!m_recentSoeOrder.empty()
           && nowMs - m_recentSoeOrder.front().recvMs > kSoeDedupeWindowMs) {
        const SoeDedupeEntry& front = m_recentSoeOrder.front();
        const QHash<SoeDedupeKey, qint64>::iterator mapIt = m_recentSoeMap.find(front.key);
        if (mapIt != m_recentSoeMap.end() && mapIt.value() == front.recvMs) {
            m_recentSoeMap.erase(mapIt);
        }
        m_recentSoeOrder.pop_front();
    }
    const SoeDedupeKey key(yxSignalId, value, timeMs);
    const QHash<SoeDedupeKey, qint64>::const_iterator it = m_recentSoeMap.constFind(key);
    if (it != m_recentSoeMap.constEnd() && nowMs - it.value() <= kSoeDedupeWindowMs) {
        return true;
    }
    while (static_cast<int>(m_recentSoeOrder.size()) >= kMaxSoeDedupeEntries) {
        const SoeDedupeEntry& front = m_recentSoeOrder.front();
        const QHash<SoeDedupeKey, qint64>::iterator mapIt = m_recentSoeMap.find(front.key);
        if (mapIt != m_recentSoeMap.end() && mapIt.value() == front.recvMs) {
            m_recentSoeMap.erase(mapIt);
        }
        m_recentSoeOrder.pop_front();
    }
    SoeDedupeEntry entry;
    entry.key = key;
    entry.recvMs = nowMs;
    m_recentSoeOrder.push_back(entry);
    m_recentSoeMap.insert(key, nowMs);
    return false;
}

void Iec61850PortChannel::onReport(const protocol::Iec61850ReportEvent& event)
{
    if (sink() == nullptr) {
        return;
    }
    const protocol::MmsReport& rpt = event.report;
    const QString rptShort = shortDataSetName(rpt.dataSetRef);
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const qint64 monoNowMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    const qint64 defaultTimeMs = rpt.hasTimeOfEntry ? rpt.timeOfEntryMs : nowMs;
    const int count = qMin(rpt.includedIndices0.size(), rpt.values.size());
    std::vector<rtdb::AnalogValue> analogBatch;
    std::vector<rtdb::DigitalValue> digitalBatch;
    std::vector<rtdb::PowerValue> powerBatch;
    std::vector<rtdb::SoeValue> soeBatch;
    std::vector<std::int64_t> invalidYcIds;
    std::vector<std::int64_t> invalidYxIds;
    std::vector<std::int64_t> invalidYmIds;

    const QHash<QString, QHash<int, QVector<int> > >::const_iterator soeDsIt =
        m_soesByDsFcda.constFind(rptShort);
    const QHash<QString, QHash<int, QVector<int> > >::const_iterator soeQDsIt =
        m_soesByQDsFcda.constFind(rptShort);
    const QHash<QString, QHash<int, QVector<int> > >::const_iterator varDsIt =
        m_varsByDsFcda.constFind(rptShort);
    QHash<int, int> reportPosByFcda;
    reportPosByFcda.reserve(count);
    for (int i = 0; i < count; ++i) {
        reportPosByFcda.insert(rpt.includedIndices0.at(i), i);
    }
    QSet<qint64> handledDigital;

    for (int i = 0; i < count; ++i) {
        const int fcdaIdx0 = rpt.includedIndices0.at(i);
        const protocol::BerNode& root = rpt.values.at(i);
        const quint8 reason = i < rpt.reasonCodes.size() ? rpt.reasonCodes.at(i) : 0;
        // 防 GI/完整性风暴：仅当 ReasonCode 包含 dchg(0x40) 时才入 SOE 队列。
        const bool emitSoe = (reason & protocol::kReasonDchg) != 0;
        const bool isGiOrIntegrity =
            (reason & (protocol::kReasonGi | protocol::kReasonIntegrity)) != 0;
        handledDigital.clear();

        if (rpt.isValueFailed(i)) {
            // AccessResult::failure [0] 占位：保持与数据集 1:1 下标对齐，本成员置无效品质，不左移后续成员。
            logThrottled(static_cast<qint64>(fcdaIdx0) + 1000000LL,
                         QStringLiteral("IEC 61850 报告数据集 %1 成员 #%2 访问失败（DataAccessError=%3），置无效品质")
                             .arg(rpt.dataSetRef)
                             .arg(fcdaIdx0)
                             .arg(rpt.valueErrorCode(i)));
            if (soeDsIt != m_soesByDsFcda.constEnd()) {
                const QHash<int, QVector<int> >::const_iterator fcdaIt =
                    soeDsIt.value().constFind(fcdaIdx0);
                if (fcdaIt != soeDsIt.value().constEnd()) {
                    const QVector<int>& soeIndices = fcdaIt.value();
                    for (int si = 0; si < soeIndices.size(); ++si) {
                        const ParsedSoe& soe = m_soes.at(soeIndices.at(si));
                        if (!dataSetMatches(soe.dataSetName, soe.shortDataSet, rpt.dataSetRef,
                                            rptShort)) {
                            continue;
                        }
                        handledDigital.insert(soe.scadaLinkId);
                        if (!acceptReportTime(kAppTypeDigital, soe.scadaLinkId, rpt.hasTimeOfEntry,
                                              defaultTimeMs, isGiOrIntegrity)) {
                            continue;
                        }
                        m_lastDigital61850Quality.insert(
                            soe.scadaLinkId,
                            m_lastDigital61850Quality.value(soe.scadaLinkId, 0) | kQualityInvalid);
                        invalidYxIds.push_back(static_cast<std::int64_t>(soe.scadaLinkId));
                    }
                }
            }
            if (soeQDsIt != m_soesByQDsFcda.constEnd()) {
                const QHash<int, QVector<int> >::const_iterator qFcdaIt =
                    soeQDsIt.value().constFind(fcdaIdx0);
                if (qFcdaIt != soeQDsIt.value().constEnd()) {
                    const QVector<int>& soeIndices = qFcdaIt.value();
                    for (int si = 0; si < soeIndices.size(); ++si) {
                        const ParsedSoe& soe = m_soes.at(soeIndices.at(si));
                        if (!dataSetMatches(soe.dataSetName, soe.shortDataSet, rpt.dataSetRef,
                                            rptShort)
                            || reportPosByFcda.contains(soe.stValPath.fcdaIndex0)) {
                            continue;
                        }
                        const bool alreadyHandled = handledDigital.contains(soe.scadaLinkId);
                        handledDigital.insert(soe.scadaLinkId);
                        if (!acceptReportTime(kAppTypeDigital, soe.scadaLinkId, rpt.hasTimeOfEntry,
                                              defaultTimeMs, isGiOrIntegrity)) {
                            continue;
                        }
                        m_lastDigital61850Quality.insert(
                            soe.scadaLinkId,
                            m_lastDigital61850Quality.value(soe.scadaLinkId, 0) | kQualityInvalid);
                        if (!alreadyHandled) {
                            invalidYxIds.push_back(static_cast<std::int64_t>(soe.scadaLinkId));
                        }
                    }
                }
            }
            if (varDsIt != m_varsByDsFcda.constEnd()) {
                const QHash<int, QVector<int> >::const_iterator varFcdaIt =
                    varDsIt.value().constFind(fcdaIdx0);
                if (varFcdaIt != varDsIt.value().constEnd()) {
                    const QVector<int>& varIndices = varFcdaIt.value();
                    for (int vi = 0; vi < varIndices.size(); ++vi) {
                        const ParsedVar& var = m_vars.at(varIndices.at(vi));
                        if (!dataSetMatches(var.dataSetName, var.shortDataSet, rpt.dataSetRef,
                                            rptShort)) {
                            continue;
                        }
                        if (var.appDataType == kAppTypeAnalog) {
                            invalidYcIds.push_back(static_cast<std::int64_t>(var.scadaLinkId));
                        } else if (var.appDataType == kAppTypeDigital) {
                            if (!handledDigital.contains(var.scadaLinkId)) {
                                invalidYxIds.push_back(static_cast<std::int64_t>(var.scadaLinkId));
                                handledDigital.insert(var.scadaLinkId);
                            }
                        } else if (var.appDataType == kAppTypePower) {
                            invalidYmIds.push_back(static_cast<std::int64_t>(var.scadaLinkId));
                        }
                    }
                }
            }
            continue;
        }

        // 1. 先按 SOEASSOCTABLE61850 解码遥信（支持 DO 级同 FCDA 与 DA 级跨 FCDA 的 STVALLEVEL/QLEVEL/TLEVEL）。
        if (soeDsIt != m_soesByDsFcda.constEnd()) {
            const QHash<int, QVector<int> >::const_iterator fcdaIt =
                soeDsIt.value().constFind(fcdaIdx0);
            if (fcdaIt != soeDsIt.value().constEnd()) {
                const QVector<int>& soeIndices = fcdaIt.value();
                for (int si = 0; si < soeIndices.size(); ++si) {
                    const ParsedSoe& soe = m_soes.at(soeIndices.at(si));
                    if (!dataSetMatches(soe.dataSetName, soe.shortDataSet, rpt.dataSetRef,
                                        rptShort)) {
                        continue;
                    }
                    const protocol::BerNode* valNode = root.nodeAtPath(soe.stValPath.memberPath);
                    if (valNode == nullptr) {
                        continue;
                    }
                    double val = 0.0;
                    bool invalidPos = false;
                    if (!decodeDigitalValue(*valNode, 0, &val, &invalidPos)) {
                        continue;
                    }
                    int rawQuality = m_lastDigital61850Quality.value(soe.scadaLinkId, 0);
                    bool hasNewQuality = false;
                    if (soe.qPath.valid) {
                        const int qPos = reportPosByFcda.value(soe.qPath.fcdaIndex0, -1);
                        if (qPos >= 0) {
                            if (rpt.isValueFailed(qPos)) {
                                rawQuality |= kQualityInvalid;
                                hasNewQuality = true;
                            } else {
                                const protocol::BerNode* qNode =
                                    rpt.values.at(qPos).nodeAtPath(soe.qPath.memberPath);
                                if (qNode != nullptr) {
                                    QByteArray qBits;
                                    int qUnused = 0;
                                    if (qNode->asBitString(&qBits, &qUnused)) {
                                        rawQuality = protocol::iec61850QualityToScada(qBits, qUnused);
                                        hasNewQuality = true;
                                    }
                                }
                            }
                        }
                    }
                    int status = rawQuality;
                    if (invalidPos) {
                        status |= kQualityInvalid;
                    }
                    qint64 timeMs = defaultTimeMs;
                    bool hasExplicitTime = rpt.hasTimeOfEntry;
                    if (soe.tPath.valid) {
                        const int tPos = reportPosByFcda.value(soe.tPath.fcdaIndex0, -1);
                        if (tPos >= 0 && !rpt.isValueFailed(tPos)) {
                            const protocol::BerNode* tNode =
                                rpt.values.at(tPos).nodeAtPath(soe.tPath.memberPath);
                            qint64 tVal = 0;
                            if (tNode != nullptr && tNode->asUtcTimeMs(&tVal)) {
                                timeMs = tVal;
                                hasExplicitTime = true;
                            }
                        }
                    }
                    handledDigital.insert(soe.scadaLinkId);
                    if (!acceptReportTime(kAppTypeDigital, soe.scadaLinkId, hasExplicitTime,
                                          timeMs, isGiOrIntegrity)) {
                        continue;
                    }
                    if (hasNewQuality) {
                        m_lastDigital61850Quality.insert(soe.scadaLinkId, rawQuality);
                    }
                    m_lastDigital61850Val.insert(soe.scadaLinkId, val);
                    // 双网并行收到同一 dchg 报告时，提前去重以同时避免对 Rtdb::kQueueYx 重复入队。
                    if (emitSoe
                        && isDuplicateSoe(soe.scadaLinkId, static_cast<int>(val), timeMs,
                                          monoNowMs)) {
                        continue;
                    }
                    rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
                    dig.YXSIGNALID = soe.scadaLinkId;
                    dig.REALVALUE = val;
                    dig.STATUS = status;
                    dig.CURRENTTIMETAG = timeMs;
                    digitalBatch.push_back(dig);
                    if (emitSoe) {
                        rtdb::SoeValue soeVal = rtdb::SoeValue::empty();
                        soeVal.YXSIGNALID = soe.scadaLinkId;
                        soeVal.REALVALUE = val;
                        soeVal.STATUS = status;
                        soeVal.CURRENTTIMETAG = timeMs;
                        soeBatch.push_back(soeVal);
                    }
                }
            }
        }

        // 1b. DA 级 FCDA 纯品质变化（qchg 报告仅含 q FCDA、未含 stVal FCDA）时同步刷新遥信品质。
        if (soeQDsIt != m_soesByQDsFcda.constEnd()) {
            const QHash<int, QVector<int> >::const_iterator qFcdaIt =
                soeQDsIt.value().constFind(fcdaIdx0);
            if (qFcdaIt != soeQDsIt.value().constEnd()) {
                const QVector<int>& soeIndices = qFcdaIt.value();
                for (int si = 0; si < soeIndices.size(); ++si) {
                    const ParsedSoe& soe = m_soes.at(soeIndices.at(si));
                    if (!dataSetMatches(soe.dataSetName, soe.shortDataSet, rpt.dataSetRef, rptShort)
                        || reportPosByFcda.contains(soe.stValPath.fcdaIndex0)) {
                        continue;
                    }
                    const protocol::BerNode* qNode = root.nodeAtPath(soe.qPath.memberPath);
                    QByteArray qBits;
                    int qUnused = 0;
                    if (qNode == nullptr || !qNode->asBitString(&qBits, &qUnused)) {
                        continue;
                    }
                    const int rawQuality = protocol::iec61850QualityToScada(qBits, qUnused);
                    qint64 timeMs = defaultTimeMs;
                    bool hasExplicitTime = rpt.hasTimeOfEntry;
                    if (soe.tPath.valid) {
                        const int tPos = reportPosByFcda.value(soe.tPath.fcdaIndex0, -1);
                        if (tPos >= 0 && !rpt.isValueFailed(tPos)) {
                            const protocol::BerNode* tNode =
                                rpt.values.at(tPos).nodeAtPath(soe.tPath.memberPath);
                            qint64 tVal = 0;
                            if (tNode != nullptr && tNode->asUtcTimeMs(&tVal)) {
                                timeMs = tVal;
                                hasExplicitTime = true;
                            }
                        }
                    }
                    handledDigital.insert(soe.scadaLinkId);
                    if (!acceptReportTime(kAppTypeDigital, soe.scadaLinkId, hasExplicitTime,
                                          timeMs, isGiOrIntegrity)) {
                        continue;
                    }
                    m_lastDigital61850Quality.insert(soe.scadaLinkId, rawQuality);
                    if (!m_lastDigital61850Val.contains(soe.scadaLinkId)) {
                        continue;
                    }
                    const double lastVal = m_lastDigital61850Val.value(soe.scadaLinkId);
                    int status = rawQuality;
                    if (lastVal == 2.0 || lastVal == 3.0) {
                        status |= kQualityInvalid;
                    }
                    rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
                    dig.YXSIGNALID = soe.scadaLinkId;
                    dig.REALVALUE = lastVal;
                    dig.STATUS = status;
                    dig.CURRENTTIMETAG = timeMs;
                    digitalBatch.push_back(dig);
                }
            }
        }

        // 2. 按 VARASSOCTABLE61850 解码遥测、其余遥信与遥脉。
        if (varDsIt == m_varsByDsFcda.constEnd()) {
            continue;
        }
        const QHash<int, QVector<int> >::const_iterator varFcdaIt =
            varDsIt.value().constFind(fcdaIdx0);
        if (varFcdaIt == varDsIt.value().constEnd()) {
            continue;
        }
        int siblingStatus = 0;
        qint64 siblingTimeMs = defaultTimeMs;
        bool hasSiblingTime = false;
        scanSiblingQualityAndTime(root, &siblingStatus, &siblingTimeMs, &hasSiblingTime);

        const QVector<int>& varIndices = varFcdaIt.value();
        for (int vi = 0; vi < varIndices.size(); ++vi) {
            const ParsedVar& var = m_vars.at(varIndices.at(vi));
            if (!dataSetMatches(var.dataSetName, var.shortDataSet, rpt.dataSetRef, rptShort)) {
                continue;
            }
            if (var.appDataType == kAppTypeDigital && handledDigital.contains(var.scadaLinkId)) {
                continue;
            }
            const protocol::BerNode* valNode = root.nodeAtPath(var.path.memberPath);
            if (valNode == nullptr) {
                continue;
            }
            const qint64 timeMs = hasSiblingTime ? siblingTimeMs : defaultTimeMs;
            const bool hasExplicitTime = hasSiblingTime || rpt.hasTimeOfEntry;
            if (var.appDataType == kAppTypeAnalog) {
                double val = 0.0;
                if (decodeNumericValue(*valNode, &val)) {
                    if (acceptReportTime(kAppTypeAnalog, var.scadaLinkId, hasExplicitTime, timeMs,
                                         isGiOrIntegrity)) {
                        rtdb::AnalogValue analog = rtdb::AnalogValue::empty();
                        analog.YCSIGNALID = var.scadaLinkId;
                        analog.REALVALUE = applyPointEngineering(var.engineering, val);
                        analog.STATUS = siblingStatus;
                        analog.CURRENTTIMETAG = timeMs;
                        analogBatch.push_back(analog);
                    }
                } else if (valNode->isContext(protocol::MmsDataFloat)) {
                    std::vector<std::int64_t> badYc(1, static_cast<std::int64_t>(var.scadaLinkId));
                    std::vector<std::int64_t> emptyIds;
                    sink()->markInvalidBatch(badYc, emptyIds, emptyIds, timeMs);
                }
            } else if (var.appDataType == kAppTypeDigital) {
                double val = 0.0;
                bool invalidPos = false;
                if (decodeDigitalValue(*valNode, var.mmsDataType, &val, &invalidPos)
                    && acceptReportTime(kAppTypeDigital, var.scadaLinkId, hasExplicitTime, timeMs,
                                        isGiOrIntegrity)) {
                    if (emitSoe
                        && isDuplicateSoe(var.scadaLinkId, static_cast<int>(val), timeMs,
                                          monoNowMs)) {
                        continue;
                    }
                    const int digStatus =
                        invalidPos ? (siblingStatus | kQualityInvalid) : siblingStatus;
                    rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
                    dig.YXSIGNALID = var.scadaLinkId;
                    dig.REALVALUE = val;
                    dig.STATUS = digStatus;
                    dig.CURRENTTIMETAG = timeMs;
                    digitalBatch.push_back(dig);
                    if (emitSoe) {
                        rtdb::SoeValue soeVal = rtdb::SoeValue::empty();
                        soeVal.YXSIGNALID = var.scadaLinkId;
                        soeVal.REALVALUE = val;
                        soeVal.STATUS = digStatus;
                        soeVal.CURRENTTIMETAG = timeMs;
                        soeBatch.push_back(soeVal);
                    }
                }
            } else if (var.appDataType == kAppTypePower) {
                double val = 0.0;
                if (decodeNumericValue(*valNode, &val)) {
                    if (acceptReportTime(kAppTypePower, var.scadaLinkId, hasExplicitTime, timeMs,
                                         isGiOrIntegrity)) {
                        rtdb::PowerValue power = rtdb::PowerValue::empty();
                        power.YMSIGNALID = var.scadaLinkId;
                        power.REALVALUE = applyPointEngineering(var.engineering, val);
                        power.STATUS = siblingStatus;
                        power.CURRENTTIMETAG = timeMs;
                        powerBatch.push_back(power);
                    }
                } else if (valNode->isContext(protocol::MmsDataFloat)) {
                    std::vector<std::int64_t> emptyIds;
                    std::vector<std::int64_t> badYm(1, static_cast<std::int64_t>(var.scadaLinkId));
                    sink()->markInvalidBatch(emptyIds, emptyIds, badYm, timeMs);
                }
            }
        }
    }
    if (!digitalBatch.empty()) {
        sink()->writeDigitalBatch(digitalBatch);
    }
    if (!soeBatch.empty()) {
        sink()->writeSoeBatch(soeBatch);
    }
    if (!analogBatch.empty()) {
        sink()->writeAnalogBatch(analogBatch);
    }
    if (!powerBatch.empty()) {
        sink()->writePowerBatch(powerBatch);
    }
    if (!invalidYcIds.empty() || !invalidYxIds.empty() || !invalidYmIds.empty()) {
        sink()->markInvalidBatch(invalidYcIds, invalidYxIds, invalidYmIds, defaultTimeMs);
    }
}

}  // namespace front
}  // namespace arp
