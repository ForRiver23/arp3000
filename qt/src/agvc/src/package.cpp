#include "arp/agvc/package.h"

#include "arp/core/binary_codec.h"
#include "arp/core/sealed_blob.h"
#include "arp/scada/records.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>

#include <cmath>

namespace arp {
namespace agvc {

namespace {

const char kPkgMagicBytes[8] = {'A', 'R', 'P', 'C', 'T', 'L', '2', '\0'};
const char kStateMagicBytes[8] = {'A', 'R', 'P', 'R', 'S', 'T', '2', '\0'};
const quint32 kPkgInnerMagic = 0x41475643u;    // "AGVC"
const quint32 kStateInnerMagic = 0x41525354u;  // "ARST"
const quint16 kSchemaVer = 2u;
const quint32 kMaxUnits = 65536u;

QByteArray pkgMagic()
{
    return QByteArray(kPkgMagicBytes, 8);
}

QByteArray stateMagic()
{
    return QByteArray(kStateMagicBytes, 8);
}

bool isTruthyEnv(const char* name)
{
    const QString v = QString::fromUtf8(qgetenv(name)).trimmed().toLower();
    return v == QLatin1String("1") || v == QLatin1String("true") || v == QLatin1String("yes")
           || v == QLatin1String("on");
}

QByteArray serializePackageBinary(const ObjectPackage& pkg)
{
    core::BinaryWriter w(1024);
    w.writeU32(kPkgInnerMagic);
    w.writeU16(kSchemaVer);
    w.writeU16(0u);

    w.writeI64(pkg.objectId);
    w.writeString(pkg.objectName);
    w.writeI64(pkg.objectType);
    w.writeI64(pkg.siteId);
    w.writeString(pkg.siteName);
    w.writeBool(pkg.debugMode);
    w.writeBool(pkg.remoteMode);

    w.writeI64(pkg.gridPYcId);
    w.writeI64(pkg.gridQYcId);
    w.writeI64(pkg.gridVYcId);
    w.writeI64(pkg.gridFreqYcId);
    w.writeI64(pkg.gridBreakerYxId);
    w.writeI64(pkg.emergencyStopYxId);
    w.writeI64(pkg.bayWfLockYxId);
    w.writeI64(pkg.dataBeatTimeoutMs);
    w.writeI64(pkg.sampleMaxAgeMs);
    w.writeI64(pkg.setpointTtlMs);

    w.writeBool(pkg.agc.enabled);
    w.writeI32(static_cast<qint32>(pkg.agc.targetSource));
    w.writeI32(static_cast<qint32>(pkg.agc.allocPolicy));
    w.writeDouble(pkg.agc.scheduleTargetMw);
    w.writeDouble(pkg.agc.pMinStationMw);
    w.writeDouble(pkg.agc.pMaxStationMw);
    w.writeDouble(pkg.agc.deadbandMw);
    w.writeDouble(pkg.agc.rampMwPerMin);
    w.writeDouble(pkg.agc.kp);
    w.writeDouble(pkg.agc.ki);
    w.writeDouble(pkg.agc.integralLimitMw);
    w.writeI32(pkg.agc.periodMs);

    w.writeBool(pkg.avc.enabled);
    w.writeI32(static_cast<qint32>(pkg.avc.mode));
    w.writeI32(static_cast<qint32>(pkg.avc.pqPolicy));
    w.writeDouble(pkg.avc.targetVoltageKv);
    w.writeDouble(pkg.avc.targetReactiveMvar);
    w.writeDouble(pkg.avc.targetPowerFactor);
    w.writeDouble(pkg.avc.vMinKv);
    w.writeDouble(pkg.avc.vMaxKv);
    w.writeDouble(pkg.avc.vEmergLowKv);
    w.writeDouble(pkg.avc.vEmergHighKv);
    w.writeDouble(pkg.avc.qMinStationMvar);
    w.writeDouble(pkg.avc.qMaxStationMvar);
    w.writeDouble(pkg.avc.vDeadbandKv);
    w.writeDouble(pkg.avc.qDeadbandMvar);
    w.writeDouble(pkg.avc.pfDeadband);
    w.writeDouble(pkg.avc.vGainMvarPerKv);
    w.writeDouble(pkg.avc.kp);
    w.writeDouble(pkg.avc.ki);
    w.writeDouble(pkg.avc.integralLimitMvar);
    w.writeDouble(pkg.avc.svgReserveRatio);
    w.writeDouble(pkg.avc.svgTransferStepMvar);
    w.writeI32(pkg.avc.periodMs);

    w.writeI32(static_cast<qint32>(pkg.pfr.mode));
    w.writeDouble(pkg.pfr.nominalFreqHz);
    w.writeDouble(pkg.pfr.deadbandHz);
    w.writeDouble(pkg.pfr.droopRatio);
    w.writeDouble(pkg.pfr.maxDeltaPMw);
    w.writeI64(pkg.pfr.externalActiveYxId);
    w.writeI32(pkg.pfr.softwarePeriodMs);

    const VirtualPointMap& vp = pkg.virtualPoints;
    w.writeI64(vp.virtualUnitId);
    w.writeI64(vp.agcTargetKind);
    w.writeI64(vp.agcTargetCmdId);
    w.writeI64(vp.avcTargetKind);
    w.writeI64(vp.avcTargetCmdId);
    w.writeI64(vp.agcEnableCmdId);
    w.writeI64(vp.avcEnableCmdId);
    w.writeI64(vp.debugModeCmdId);
    w.writeI64(vp.remoteModeCmdId);
    w.writeI64(vp.activePTargetYcId);
    w.writeI64(vp.activeQTargetYcId);
    w.writeI64(vp.pCapMaxYcId);
    w.writeI64(vp.pCapMinYcId);
    w.writeI64(vp.qCapMaxYcId);
    w.writeI64(vp.qCapMinYcId);
    w.writeI64(vp.agcIntegralYcId);
    w.writeI64(vp.avcIntegralYcId);
    w.writeI64(vp.agcRampedYcId);
    w.writeI64(vp.lockMaskYcId);
    w.writeI64(vp.packageCrcYcId);
    w.writeI64(vp.agcOnYxId);
    w.writeI64(vp.avcOnYxId);
    w.writeI64(vp.remoteYxId);
    w.writeI64(vp.debugYxId);
    w.writeI64(vp.lockedYxId);

    w.writeU32(static_cast<quint32>(pkg.units.size()));
    for (int i = 0; i < pkg.units.size(); ++i) {
        const UnitConfig& u = pkg.units.at(i);
        w.writeI64(u.unitId);
        w.writeI64(u.equipId);
        w.writeI64(u.bayId);
        w.writeI64(u.siteId);
        w.writeString(u.name);
        w.writeI32(static_cast<qint32>(u.kind));
        w.writeI32(u.priority);
        w.writeBool(u.enabled);
        w.writeBool(u.fastEthernetPcs);
        w.writeI64(u.pMeasYcId);
        w.writeI64(u.qMeasYcId);
        w.writeI64(u.onlineYxId);
        w.writeI64(u.commFaultYxId);
        w.writeI64(u.localLockYxId);
        w.writeI64(u.pSetTargetKind);
        w.writeI64(u.pSetTargetId);
        w.writeI32(u.pSetControlType);
        w.writeI64(u.qSetTargetKind);
        w.writeI64(u.qSetTargetId);
        w.writeI32(u.qSetControlType);
        w.writeDouble(u.pRated);
        w.writeDouble(u.pMin);
        w.writeDouble(u.pMax);
        w.writeDouble(u.qMin);
        w.writeDouble(u.qMax);
        w.writeDouble(u.sRated);
        w.writeDouble(u.pDeadband);
        w.writeDouble(u.qDeadband);
    }
    return w.takeBytes();
}

// 主备一致性指纹（CRC32 / SHA-256）排除易变运行开关（AGCISON / AVCISON / AGVCISDEBUG），
// 避免虚装置在线投退或调试切换后备机重读库时误判策略不一致触发升主闭锁。
QByteArray serializePackageForFingerprint(const ObjectPackage& pkg)
{
    ObjectPackage normalized = pkg;
    normalized.debugMode = false;
    normalized.agc.enabled = false;
    normalized.avc.enabled = false;
    return serializePackageBinary(normalized);
}

bool deserializePackageBinary(const QByteArray& data, ObjectPackage* out, QString* error)
{
    core::BinaryReader r(data);
    quint32 innerMagic = 0;
    quint16 schemaVer = 0;
    quint16 reserved = 0;
    r.readU32(&innerMagic);
    r.readU16(&schemaVer);
    r.readU16(&reserved);
    if (!r.ok() || innerMagic != kPkgInnerMagic || reserved != 0u) {
        if (error != nullptr) {
            *error = QStringLiteral("AGVC 策略包内部二进制头无效");
        }
        return false;
    }
    if (schemaVer != kSchemaVer) {
        if (error != nullptr) {
            *error = QStringLiteral("不支持的 AGVC 策略包结构版本：%1").arg(schemaVer);
        }
        return false;
    }

    ObjectPackage pkg;
    pkg.schemaVersion = static_cast<int>(schemaVer);
    r.readI64(&pkg.objectId);
    r.readString(&pkg.objectName);
    r.readI64(&pkg.objectType);
    r.readI64(&pkg.siteId);
    r.readString(&pkg.siteName);
    r.readBool(&pkg.debugMode);
    r.readBool(&pkg.remoteMode);

    r.readI64(&pkg.gridPYcId);
    r.readI64(&pkg.gridQYcId);
    r.readI64(&pkg.gridVYcId);
    r.readI64(&pkg.gridFreqYcId);
    r.readI64(&pkg.gridBreakerYxId);
    r.readI64(&pkg.emergencyStopYxId);
    r.readI64(&pkg.bayWfLockYxId);
    r.readI64(&pkg.dataBeatTimeoutMs);
    r.readI64(&pkg.sampleMaxAgeMs);
    r.readI64(&pkg.setpointTtlMs);

    qint32 agcSrc = 0;
    qint32 agcAlloc = 0;
    r.readBool(&pkg.agc.enabled);
    r.readI32(&agcSrc);
    r.readI32(&agcAlloc);
    r.readDouble(&pkg.agc.scheduleTargetMw);
    r.readDouble(&pkg.agc.pMinStationMw);
    r.readDouble(&pkg.agc.pMaxStationMw);
    r.readDouble(&pkg.agc.deadbandMw);
    r.readDouble(&pkg.agc.rampMwPerMin);
    r.readDouble(&pkg.agc.kp);
    r.readDouble(&pkg.agc.ki);
    r.readDouble(&pkg.agc.integralLimitMw);
    r.readI32(&pkg.agc.periodMs);
    pkg.agc.targetSource = static_cast<AgcTargetSource>(agcSrc);
    pkg.agc.allocPolicy = static_cast<AgcAllocPolicy>(agcAlloc);

    qint32 avcMode = 0;
    qint32 pqPolicy = 0;
    r.readBool(&pkg.avc.enabled);
    r.readI32(&avcMode);
    r.readI32(&pqPolicy);
    r.readDouble(&pkg.avc.targetVoltageKv);
    r.readDouble(&pkg.avc.targetReactiveMvar);
    r.readDouble(&pkg.avc.targetPowerFactor);
    r.readDouble(&pkg.avc.vMinKv);
    r.readDouble(&pkg.avc.vMaxKv);
    r.readDouble(&pkg.avc.vEmergLowKv);
    r.readDouble(&pkg.avc.vEmergHighKv);
    r.readDouble(&pkg.avc.qMinStationMvar);
    r.readDouble(&pkg.avc.qMaxStationMvar);
    r.readDouble(&pkg.avc.vDeadbandKv);
    r.readDouble(&pkg.avc.qDeadbandMvar);
    r.readDouble(&pkg.avc.pfDeadband);
    r.readDouble(&pkg.avc.vGainMvarPerKv);
    r.readDouble(&pkg.avc.kp);
    r.readDouble(&pkg.avc.ki);
    r.readDouble(&pkg.avc.integralLimitMvar);
    r.readDouble(&pkg.avc.svgReserveRatio);
    r.readDouble(&pkg.avc.svgTransferStepMvar);
    r.readI32(&pkg.avc.periodMs);
    pkg.avc.mode = static_cast<AvcMode>(avcMode);
    pkg.avc.pqPolicy = static_cast<PqConflictPolicy>(pqPolicy);

    qint32 pfrMode = 0;
    r.readI32(&pfrMode);
    r.readDouble(&pkg.pfr.nominalFreqHz);
    r.readDouble(&pkg.pfr.deadbandHz);
    r.readDouble(&pkg.pfr.droopRatio);
    r.readDouble(&pkg.pfr.maxDeltaPMw);
    r.readI64(&pkg.pfr.externalActiveYxId);
    r.readI32(&pkg.pfr.softwarePeriodMs);
    pkg.pfr.mode = static_cast<PfrMode>(pfrMode);

    VirtualPointMap& vp = pkg.virtualPoints;
    r.readI64(&vp.virtualUnitId);
    r.readI64(&vp.agcTargetKind);
    r.readI64(&vp.agcTargetCmdId);
    r.readI64(&vp.avcTargetKind);
    r.readI64(&vp.avcTargetCmdId);
    r.readI64(&vp.agcEnableCmdId);
    r.readI64(&vp.avcEnableCmdId);
    r.readI64(&vp.debugModeCmdId);
    r.readI64(&vp.remoteModeCmdId);
    r.readI64(&vp.activePTargetYcId);
    r.readI64(&vp.activeQTargetYcId);
    r.readI64(&vp.pCapMaxYcId);
    r.readI64(&vp.pCapMinYcId);
    r.readI64(&vp.qCapMaxYcId);
    r.readI64(&vp.qCapMinYcId);
    r.readI64(&vp.agcIntegralYcId);
    r.readI64(&vp.avcIntegralYcId);
    r.readI64(&vp.agcRampedYcId);
    r.readI64(&vp.lockMaskYcId);
    r.readI64(&vp.packageCrcYcId);
    r.readI64(&vp.agcOnYxId);
    r.readI64(&vp.avcOnYxId);
    r.readI64(&vp.remoteYxId);
    r.readI64(&vp.debugYxId);
    r.readI64(&vp.lockedYxId);

    quint32 unitCount = 0;
    if (!r.readCount(kMaxUnits, 160, &unitCount)) {
        if (error != nullptr) {
            *error = QStringLiteral("AGVC 策略包机组段解码失败");
        }
        return false;
    }
    pkg.units.reserve(static_cast<int>(unitCount));
    for (quint32 i = 0; i < unitCount; ++i) {
        UnitConfig u;
        qint32 kind = 0;
        r.readI64(&u.unitId);
        r.readI64(&u.equipId);
        r.readI64(&u.bayId);
        r.readI64(&u.siteId);
        r.readString(&u.name);
        r.readI32(&kind);
        r.readI32(&u.priority);
        r.readBool(&u.enabled);
        r.readBool(&u.fastEthernetPcs);
        r.readI64(&u.pMeasYcId);
        r.readI64(&u.qMeasYcId);
        r.readI64(&u.onlineYxId);
        r.readI64(&u.commFaultYxId);
        r.readI64(&u.localLockYxId);
        r.readI64(&u.pSetTargetKind);
        r.readI64(&u.pSetTargetId);
        r.readI32(&u.pSetControlType);
        r.readI64(&u.qSetTargetKind);
        r.readI64(&u.qSetTargetId);
        r.readI32(&u.qSetControlType);
        r.readDouble(&u.pRated);
        r.readDouble(&u.pMin);
        r.readDouble(&u.pMax);
        r.readDouble(&u.qMin);
        r.readDouble(&u.qMax);
        r.readDouble(&u.sRated);
        r.readDouble(&u.pDeadband);
        r.readDouble(&u.qDeadband);
        if (!r.ok()) {
            if (error != nullptr) {
                *error = QStringLiteral("AGVC 策略包机组项解码失败");
            }
            return false;
        }
        u.kind = static_cast<UnitKind>(kind);
        pkg.units.append(u);
    }

    if (!r.atEnd()) {
        if (error != nullptr) {
            *error = QStringLiteral("AGVC 策略包末尾存在未解析残余字节");
        }
        return false;
    }

    *out = pkg;
    return true;
}

bool writeFileAtomic(const QString& path, const QByteArray& bytes, QString* error)
{
    const QFileInfo fi(path);
    QDir dir(fi.absolutePath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (error != nullptr) {
            *error = QStringLiteral("无法创建目录：%1").arg(fi.absolutePath());
        }
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法写入文件 %1：%2").arg(path, file.errorString());
        }
        return false;
    }
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        if (error != nullptr) {
            *error = QStringLiteral("原子写入文件 %1 失败：%2").arg(path, file.errorString());
        }
        return false;
    }
    return true;
}

}  // namespace

QByteArray PackageCodec::envSecret()
{
    QByteArray key = qgetenv("ARP_AGVC_KEY");
    if (!key.isEmpty()) {
        return key;
    }
    key = qgetenv("ARP_FEP_KEY");
    if (!key.isEmpty()) {
        return key;
    }
    return qgetenv("ARP_NETBUS_SECRET");
}

bool PackageCodec::envRequireSiteKey()
{
    return isTruthyEnv("ARP_AGVC_REQUIRE_KEY") || isTruthyEnv("ARP_FEP_REQUIRE_KEY");
}

quint32 PackageCodec::computeCrc32(const QByteArray& bytes)
{
    quint32 crc = 0xFFFFFFFFu;
    const uchar* p = reinterpret_cast<const uchar*>(bytes.constData());
    const int n = bytes.size();
    for (int i = 0; i < n; ++i) {
        crc ^= static_cast<quint32>(p[i]);
        for (int b = 0; b < 8; ++b) {
            const quint32 mask = static_cast<quint32>(-(static_cast<qint32>(crc & 1u)));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

quint32 PackageCodec::computePackageCrc32(const ObjectPackage& pkg, QString* sha256Hex)
{
    const QByteArray fingerprint = serializePackageForFingerprint(pkg);
    if (sha256Hex != nullptr) {
        *sha256Hex = QString::fromLatin1(
            QCryptographicHash::hash(fingerprint, QCryptographicHash::Sha256).toHex());
    }
    return computeCrc32(fingerprint);
}

bool PackageCodec::encodePackageWithSecret(const ObjectPackage& pkg, const QByteArray& secret,
                                               bool requireSiteKey, QByteArray* outBytes,
                                               quint32* crc32Out, QString* sha256Hex,
                                               QString* error)
{
    if (outBytes == nullptr) {
        return false;
    }
    const QByteArray canonical = serializePackageBinary(pkg);
    QString sha;
    const quint32 crc = computePackageCrc32(pkg, &sha);
    if (!core::sealBlob(pkgMagic(), canonical, secret, requireSiteKey, outBytes, error)) {
        return false;
    }
    if (crc32Out != nullptr) {
        *crc32Out = crc;
    }
    if (sha256Hex != nullptr) {
        *sha256Hex = sha;
    }
    return true;
}

bool PackageCodec::encodePackage(const ObjectPackage& pkg, QByteArray* outBytes,
                                     quint32* crc32Out, QString* sha256Hex, QString* error)
{
    return encodePackageWithSecret(pkg, envSecret(), envRequireSiteKey(), outBytes, crc32Out,
                                   sha256Hex, error);
}

bool PackageCodec::decodePackageWithSecret(const QByteArray& rawBytes, const QByteArray& secret,
                                               bool requireSiteKey, ObjectPackage* out,
                                               QString* error)
{
    if (out == nullptr) {
        return false;
    }
    QByteArray canonical;
    core::SealInfo info;
    if (!core::unsealBlob(pkgMagic(), rawBytes, secret, requireSiteKey, &canonical, &info, error)) {
        return false;
    }
    ObjectPackage pkg;
    if (!deserializePackageBinary(canonical, &pkg, error)) {
        return false;
    }
    pkg.crc32 = computePackageCrc32(pkg, &pkg.sha256);
    pkg.siteKeyProtected = info.siteKeyProtected;
    *out = pkg;
    return true;
}

bool PackageCodec::decodePackage(const QByteArray& rawBytes, ObjectPackage* out, QString* error)
{
    return decodePackageWithSecret(rawBytes, envSecret(), envRequireSiteKey(), out, error);
}

bool PackageCodec::savePackageFile(const QString& path, const ObjectPackage& pkg,
                                       QString* error)
{
    QByteArray bytes;
    if (!encodePackage(pkg, &bytes, nullptr, nullptr, error)) {
        return false;
    }
    return writeFileAtomic(path, bytes, error);
}

bool PackageCodec::loadPackageFile(const QString& path, ObjectPackage* out, QString* error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法打开 AGVC 策略包 %1：%2").arg(path, f.errorString());
        }
        return false;
    }
    return decodePackage(f.readAll(), out, error);
}

bool PackageCodec::encodeRuntimeSnapshot(const RuntimeSnapshot& snap, QByteArray* outBytes,
                                             QString* error)
{
    if (outBytes == nullptr) {
        return false;
    }
    core::BinaryWriter w(128);
    w.writeU32(kStateInnerMagic);
    w.writeU16(kSchemaVer);
    w.writeU16(0u);
    w.writeI64(snap.objectId);
    w.writeBool(snap.agcOn);
    w.writeBool(snap.avcOn);
    w.writeBool(snap.debugMode);
    w.writeBool(snap.remoteMode);
    w.writeDouble(snap.activePTargetMw);
    w.writeDouble(snap.activeAvcTarget);
    w.writeDouble(snap.agcIntegralMw);
    w.writeDouble(snap.avcIntegralMvar);
    w.writeDouble(snap.agcRampedTargetMw);
    w.writeI64(snap.savedAtUtcMs);
    return core::sealBlob(stateMagic(), w.bytes(), envSecret(), envRequireSiteKey(), outBytes,
                          error);
}

bool PackageCodec::decodeRuntimeSnapshot(const QByteArray& rawBytes, RuntimeSnapshot* out,
                                             QString* error)
{
    if (out == nullptr) {
        return false;
    }
    QByteArray plain;
    if (!core::unsealBlob(stateMagic(), rawBytes, envSecret(), envRequireSiteKey(), &plain,
                          nullptr, error)) {
        return false;
    }
    core::BinaryReader r(plain);
    quint32 magic = 0;
    quint16 ver = 0;
    quint16 reserved = 0;
    r.readU32(&magic);
    r.readU16(&ver);
    r.readU16(&reserved);
    if (!r.ok() || magic != kStateInnerMagic || ver != kSchemaVer || reserved != 0u) {
        if (error != nullptr) {
            *error = QStringLiteral("AGVC 运行态快照二进制头无效");
        }
        return false;
    }
    RuntimeSnapshot snap;
    r.readI64(&snap.objectId);
    r.readBool(&snap.agcOn);
    r.readBool(&snap.avcOn);
    r.readBool(&snap.debugMode);
    r.readBool(&snap.remoteMode);
    r.readDouble(&snap.activePTargetMw);
    r.readDouble(&snap.activeAvcTarget);
    r.readDouble(&snap.agcIntegralMw);
    r.readDouble(&snap.avcIntegralMvar);
    r.readDouble(&snap.agcRampedTargetMw);
    r.readI64(&snap.savedAtUtcMs);
    if (!r.atEnd()) {
        if (error != nullptr) {
            *error = QStringLiteral("AGVC 运行态快照数据损坏或存在残余字节");
        }
        return false;
    }
    *out = snap;
    return true;
}

bool PackageValidator::validate(const ObjectPackage& pkg, const ValidationCatalog& catalog,
                                QVector<ValidationIssue>* issues)
{
    QVector<ValidationIssue> localIssues;
    auto addErr = [&](const QString& field, const QString& msg) {
        localIssues.append(ValidationIssue(true, field, msg));
    };

    if (pkg.objectId <= 0) {
        addErr(QStringLiteral("objectId"), QStringLiteral("调节对象编号必须大于 0"));
    }
    if (pkg.dataBeatTimeoutMs < 0 || pkg.sampleMaxAgeMs < 0 || pkg.setpointTtlMs < 0) {
        addErr(QStringLiteral("setpointTtlMs"),
               QStringLiteral("心跳超时、采样新鲜度与设点有效时长不能为负数"));
    }

    // AGVC-07：基础控制参数合法性不因 !enabled 跳过（运行期可通过虚装置或标志位随时投运）。
    if (!std::isfinite(pkg.agc.pMinStationMw) || !std::isfinite(pkg.agc.pMaxStationMw)
        || pkg.agc.pMinStationMw > pkg.agc.pMaxStationMw) {
        addErr(QStringLiteral("agc.pMinStationMw"), QStringLiteral("全站有功下限不能大于上限"));
    }
    if (!std::isfinite(pkg.agc.scheduleTargetMw)) {
        addErr(QStringLiteral("agc.scheduleTargetMw"),
               QStringLiteral("AGC 计划目标必须为有限实数"));
    }
    if (pkg.agc.deadbandMw < 0.0 || !std::isfinite(pkg.agc.deadbandMw)) {
        addErr(QStringLiteral("agc.deadbandMw"), QStringLiteral("AGC 死区必须为非负有限数"));
    }
    if (pkg.agc.rampMwPerMin <= 0.0 || !std::isfinite(pkg.agc.rampMwPerMin)) {
        addErr(QStringLiteral("agc.rampMwPerMin"), QStringLiteral("AGC 斜坡速率必须大于 0"));
    }
    if (pkg.agc.kp < 0.0 || !std::isfinite(pkg.agc.kp) || pkg.agc.ki < 0.0
        || !std::isfinite(pkg.agc.ki) || pkg.agc.integralLimitMw < 0.0
        || !std::isfinite(pkg.agc.integralLimitMw)) {
        addErr(QStringLiteral("agc.kp"),
               QStringLiteral("AGC 比例/积分增益与积分限幅必须为非负有限数"));
    }
    if (pkg.agc.periodMs <= 0) {
        addErr(QStringLiteral("agc.periodMs"), QStringLiteral("AGC 调节周期必须大于 0"));
    }
    if (pkg.agc.enabled && pkg.gridPYcId <= 0) {
        addErr(QStringLiteral("gridPYcId"), QStringLiteral("投入 AGC 时必须绑定并网点有功遥测"));
    }

    if (!std::isfinite(pkg.avc.vMinKv) || !std::isfinite(pkg.avc.vMaxKv)
        || pkg.avc.vMinKv >= pkg.avc.vMaxKv) {
        addErr(QStringLiteral("avc.vMinKv"), QStringLiteral("母线电压下限必须小于上限"));
    }
    if (!std::isfinite(pkg.avc.vEmergLowKv) || !std::isfinite(pkg.avc.vEmergHighKv)
        || pkg.avc.vEmergLowKv >= pkg.avc.vEmergHighKv) {
        addErr(QStringLiteral("avc.vEmergLowKv"),
               QStringLiteral("紧急电压让渡下限必须小于上限"));
    }
    if (!std::isfinite(pkg.avc.qMinStationMvar) || !std::isfinite(pkg.avc.qMaxStationMvar)
        || pkg.avc.qMinStationMvar > pkg.avc.qMaxStationMvar) {
        addErr(QStringLiteral("avc.qMinStationMvar"), QStringLiteral("全站无功下限不能大于上限"));
    }
    if (!std::isfinite(pkg.avc.targetVoltageKv) || !std::isfinite(pkg.avc.targetReactiveMvar)
        || !std::isfinite(pkg.avc.targetPowerFactor)
        || std::fabs(pkg.avc.targetPowerFactor) < 0.5
        || std::fabs(pkg.avc.targetPowerFactor) > 1.0) {
        addErr(QStringLiteral("avc.targetPowerFactor"),
               QStringLiteral("AVC 目标值无效（功率因数绝对值须在 [0.5, 1.0] 之间）"));
    }
    if (pkg.avc.vDeadbandKv < 0.0 || !std::isfinite(pkg.avc.vDeadbandKv)
        || pkg.avc.qDeadbandMvar < 0.0 || !std::isfinite(pkg.avc.qDeadbandMvar)
        || pkg.avc.pfDeadband < 0.0 || !std::isfinite(pkg.avc.pfDeadband)) {
        addErr(QStringLiteral("avc.vDeadbandKv"), QStringLiteral("AVC 死区必须为非负有限数"));
    }
    if (pkg.avc.vGainMvarPerKv <= 0.0 || !std::isfinite(pkg.avc.vGainMvarPerKv)) {
        addErr(QStringLiteral("avc.vGainMvarPerKv"),
               QStringLiteral("AVC 电压无功灵敏度增益必须大于 0"));
    }
    if (pkg.avc.kp < 0.0 || !std::isfinite(pkg.avc.kp) || pkg.avc.ki < 0.0
        || !std::isfinite(pkg.avc.ki) || pkg.avc.integralLimitMvar < 0.0
        || !std::isfinite(pkg.avc.integralLimitMvar)) {
        addErr(QStringLiteral("avc.kp"),
               QStringLiteral("AVC 比例/积分增益与积分限幅必须为非负有限数"));
    }
    if (!std::isfinite(pkg.avc.svgReserveRatio) || pkg.avc.svgReserveRatio < 0.0
        || pkg.avc.svgReserveRatio > 1.0) {
        addErr(QStringLiteral("avc.svgReserveRatio"),
               QStringLiteral("SVG 裕度置换阈值须在 [0, 1] 之间"));
    }
    if (pkg.avc.svgTransferStepMvar < 0.0 || !std::isfinite(pkg.avc.svgTransferStepMvar)) {
        addErr(QStringLiteral("avc.svgTransferStepMvar"),
               QStringLiteral("SVG 单步置换量必须为非负有限数"));
    }
    if (pkg.avc.periodMs <= 0) {
        addErr(QStringLiteral("avc.periodMs"), QStringLiteral("AVC 调节周期必须大于 0"));
    }
    if (pkg.avc.enabled) {
        if (pkg.avc.mode == AvcMode::Voltage && pkg.gridVYcId <= 0) {
            addErr(QStringLiteral("gridVYcId"),
                   QStringLiteral("电压模式 AVC 必须绑定并网点母线电压遥测"));
        }
        if (pkg.avc.mode == AvcMode::Reactive && pkg.gridQYcId <= 0) {
            addErr(QStringLiteral("gridQYcId"),
                   QStringLiteral("无功模式 AVC 必须绑定并网点无功遥测"));
        }
        if (pkg.avc.mode == AvcMode::PowerFactor && (pkg.gridPYcId <= 0 || pkg.gridQYcId <= 0)) {
            addErr(QStringLiteral("gridQYcId"),
                   QStringLiteral("功率因数模式 AVC 必须同时绑定并网点有功与无功遥测"));
        }
    }

    if (pkg.pfr.nominalFreqHz <= 0.0 || !std::isfinite(pkg.pfr.nominalFreqHz)
        || pkg.pfr.droopRatio <= 0.0 || !std::isfinite(pkg.pfr.droopRatio)) {
        addErr(QStringLiteral("pfr.droopRatio"),
               QStringLiteral("一次调频额定频率与调差系数必须大于 0"));
    }
    if (pkg.pfr.deadbandHz < 0.0 || !std::isfinite(pkg.pfr.deadbandHz)
        || pkg.pfr.maxDeltaPMw < 0.0 || !std::isfinite(pkg.pfr.maxDeltaPMw)
        || pkg.pfr.softwarePeriodMs <= 0) {
        addErr(QStringLiteral("pfr.deadbandHz"),
               QStringLiteral("一次调频死区、限幅与软件周期配置非法"));
    }
    if (pkg.pfr.mode == PfrMode::Software && pkg.gridFreqYcId <= 0) {
        addErr(QStringLiteral("gridFreqYcId"),
               QStringLiteral("软件一次调频必须绑定并网点频率遥测"));
    }
    if (pkg.units.isEmpty()) {
        addErr(QStringLiteral("units"), QStringLiteral("可控设备池为空"));
    }

    QSet<qint64> analogSet;
    QSet<qint64> calcAnalogSet;
    QSet<qint64> digitalSet;
    QSet<qint64> calcDigitalSet;
    QSet<qint64> arpSetIds;
    QHash<qint64, qint64> controlTypeById;
    if (catalog.populated) {
        for (int i = 0; i < catalog.analogIds.size(); ++i) {
            analogSet.insert(catalog.analogIds.at(i));
        }
        for (int i = 0; i < catalog.calcAnalogIds.size(); ++i) {
            calcAnalogSet.insert(catalog.calcAnalogIds.at(i));
        }
        for (int i = 0; i < catalog.digitalIds.size(); ++i) {
            digitalSet.insert(catalog.digitalIds.at(i));
        }
        for (int i = 0; i < catalog.calcDigitalIds.size(); ++i) {
            calcDigitalSet.insert(catalog.calcDigitalIds.at(i));
        }
        for (int i = 0; i < catalog.arpSetIds.size(); ++i) {
            arpSetIds.insert(catalog.arpSetIds.at(i));
        }
        const int nCtrl = qMin(catalog.controlIds.size(), catalog.controlTypes.size());
        for (int i = 0; i < nCtrl; ++i) {
            controlTypeById.insert(catalog.controlIds.at(i), catalog.controlTypes.at(i));
        }
    }

    auto checkInputYc = [&](const QString& f, qint64 id) {
        if (id > 0 && catalog.populated && !analogSet.contains(id)) {
            addErr(f, QStringLiteral("遥测点 %1 在配置库 RTANALOG 中不存在").arg(id));
        }
    };
    auto checkInputYx = [&](const QString& f, qint64 id) {
        if (id > 0 && catalog.populated && !digitalSet.contains(id)) {
            addErr(f, QStringLiteral("遥信点 %1 在配置库 RTDIGITAL 中不存在").arg(id));
        }
    };
    QSet<qint64> usedVirtualOutYcs;
    QSet<qint64> usedVirtualOutYxs;
    auto checkVirtualOutYc = [&](const QString& f, qint64 id) {
        if (id <= 0) {
            return;
        }
        if (usedVirtualOutYcs.contains(id)) {
            addErr(f, QStringLiteral("虚装置返送遥测 %1 被多个状态输出重复绑定").arg(id));
        } else {
            usedVirtualOutYcs.insert(id);
        }
        if (!catalog.populated) {
            return;
        }
        if (!analogSet.contains(id)) {
            addErr(f, QStringLiteral("虚装置返送遥测 %1 在 RTANALOG 中不存在").arg(id));
        } else if (calcAnalogSet.contains(id)) {
            addErr(f, QStringLiteral("虚装置返送遥测 %1 为计算点（CALCID>0），禁止与 arp_rtcalc 双写").arg(id));
        }
    };
    auto checkVirtualOutYx = [&](const QString& f, qint64 id) {
        if (id <= 0) {
            return;
        }
        if (usedVirtualOutYxs.contains(id)) {
            addErr(f, QStringLiteral("虚装置返送遥信 %1 被多个状态位重复绑定").arg(id));
        } else {
            usedVirtualOutYxs.insert(id);
        }
        if (!catalog.populated) {
            return;
        }
        if (!digitalSet.contains(id)) {
            addErr(f, QStringLiteral("虚装置返送遥信 %1 在 RTDIGITAL 中不存在").arg(id));
        } else if (calcDigitalSet.contains(id)) {
            addErr(f, QStringLiteral("虚装置返送遥信 %1 为计算点（CALCID>0），禁止与 arp_rtcalc 双写").arg(id));
        }
    };

    checkInputYc(QStringLiteral("gridPYcId"), pkg.gridPYcId);
    checkInputYc(QStringLiteral("gridQYcId"), pkg.gridQYcId);
    checkInputYc(QStringLiteral("gridVYcId"), pkg.gridVYcId);
    checkInputYc(QStringLiteral("gridFreqYcId"), pkg.gridFreqYcId);
    checkInputYx(QStringLiteral("gridBreakerYxId"), pkg.gridBreakerYxId);
    checkInputYx(QStringLiteral("emergencyStopYxId"), pkg.emergencyStopYxId);
    checkInputYx(QStringLiteral("bayWfLockYxId"), pkg.bayWfLockYxId);
    checkInputYx(QStringLiteral("pfr.externalActiveYxId"), pkg.pfr.externalActiveYxId);

    const VirtualPointMap& vp = pkg.virtualPoints;
    checkVirtualOutYc(QStringLiteral("virtualPoints.activePTargetYcId"), vp.activePTargetYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.activeQTargetYcId"), vp.activeQTargetYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.pCapMaxYcId"), vp.pCapMaxYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.pCapMinYcId"), vp.pCapMinYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.qCapMaxYcId"), vp.qCapMaxYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.qCapMinYcId"), vp.qCapMinYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.agcIntegralYcId"), vp.agcIntegralYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.avcIntegralYcId"), vp.avcIntegralYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.agcRampedYcId"), vp.agcRampedYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.lockMaskYcId"), vp.lockMaskYcId);
    checkVirtualOutYc(QStringLiteral("virtualPoints.packageCrcYcId"), vp.packageCrcYcId);
    checkVirtualOutYx(QStringLiteral("virtualPoints.agcOnYxId"), vp.agcOnYxId);
    checkVirtualOutYx(QStringLiteral("virtualPoints.avcOnYxId"), vp.avcOnYxId);
    checkVirtualOutYx(QStringLiteral("virtualPoints.remoteYxId"), vp.remoteYxId);
    checkVirtualOutYx(QStringLiteral("virtualPoints.debugYxId"), vp.debugYxId);
    checkVirtualOutYx(QStringLiteral("virtualPoints.lockedYxId"), vp.lockedYxId);

    QSet<QPair<qint64, qint64> > usedTargets;
    auto checkVirtualCmdTarget = [&](const QString& f, qint64 kind, qint64 id) {
        if (id <= 0) {
            return;
        }
        if (kind != rtdb::SetpointTargetControl && kind != rtdb::SetpointTargetArpSet) {
            addErr(f, QStringLiteral("虚装置命令目标表种类非法：%1").arg(kind));
            return;
        }
        const QPair<qint64, qint64> key(kind, id);
        if (usedTargets.contains(key)) {
            addErr(f, QStringLiteral("虚装置命令目标 (%1, %2) 存在重复绑定冲突").arg(kind).arg(id));
        } else {
            usedTargets.insert(key);
        }
        if (catalog.populated) {
            if (kind == rtdb::SetpointTargetArpSet) {
                if (!arpSetIds.contains(id)) {
                    addErr(f, QStringLiteral("虚装置命令目标 ARPSET:%1 在配置库中不存在").arg(id));
                }
            } else if (!controlTypeById.contains(id)) {
                addErr(f, QStringLiteral("虚装置命令目标 RTCONTROL:%1 在配置库中不存在").arg(id));
            }
        }
    };
    checkVirtualCmdTarget(QStringLiteral("virtualPoints.agcTargetCmdId"), vp.agcTargetKind,
                          vp.agcTargetCmdId);
    checkVirtualCmdTarget(QStringLiteral("virtualPoints.avcTargetCmdId"), vp.avcTargetKind,
                          vp.avcTargetCmdId);
    checkVirtualCmdTarget(QStringLiteral("virtualPoints.agcEnableCmdId"),
                          rtdb::SetpointTargetControl, vp.agcEnableCmdId);
    checkVirtualCmdTarget(QStringLiteral("virtualPoints.avcEnableCmdId"),
                          rtdb::SetpointTargetControl, vp.avcEnableCmdId);
    checkVirtualCmdTarget(QStringLiteral("virtualPoints.debugModeCmdId"),
                          rtdb::SetpointTargetControl, vp.debugModeCmdId);
    checkVirtualCmdTarget(QStringLiteral("virtualPoints.remoteModeCmdId"),
                          rtdb::SetpointTargetControl, vp.remoteModeCmdId);

    auto checkSetpointTarget = [&](const QString& f, qint64 kind, qint64 id, qint32 ctrlType) {
        if (id <= 0) {
            return;
        }
        if (kind != rtdb::SetpointTargetControl && kind != rtdb::SetpointTargetArpSet) {
            addErr(f, QStringLiteral("非法控制目标表种类：%1").arg(kind));
            return;
        }
        if (ctrlType >= 0 && !scada::control_type::isAutoMergeAllowed(ctrlType)) {
            addErr(f, QStringLiteral("自动遥调目标禁止绑定非设点控制类型（CONTROLTYPE=%1）").arg(ctrlType));
        }
        const QPair<qint64, qint64> key(kind, id);
        if (usedTargets.contains(key)) {
            addErr(f, QStringLiteral("控制目标 (%1, %2) 被多个机组或虚点命令重复绑定")
                          .arg(kind)
                          .arg(id));
        } else {
            usedTargets.insert(key);
        }
        if (catalog.populated) {
            if (kind == rtdb::SetpointTargetArpSet) {
                if (!arpSetIds.contains(id)) {
                    addErr(f, QStringLiteral("遥设目标 ARPSET:%1 在配置库中不存在").arg(id));
                }
            } else {
                if (!controlTypeById.contains(id)) {
                    addErr(f, QStringLiteral("遥调目标 RTCONTROL:%1 在配置库中不存在").arg(id));
                } else {
                    const qint64 dbType = controlTypeById.value(id);
                    if (!scada::control_type::isAutoMergeAllowed(dbType)) {
                        addErr(f, QStringLiteral("RTCONTROL:%1 的 CONTROLTYPE=%2 属于合并禁区（遥控/步调），严禁接入自动遥调邮箱")
                                      .arg(id)
                                      .arg(dbType));
                    }
                }
            }
        }
    };

    QSet<qint64> usedUnitIds;
    for (int i = 0; i < pkg.units.size(); ++i) {
        const UnitConfig& u = pkg.units.at(i);
        const QString prefix = QStringLiteral("units[%1]").arg(i);
        if (u.unitId <= 0) {
            addErr(prefix + QStringLiteral(".unitId"), QStringLiteral("机组编号必须大于 0"));
        } else if (usedUnitIds.contains(u.unitId)) {
            addErr(prefix + QStringLiteral(".unitId"),
                   QStringLiteral("机组编号 %1 在同一调节对象中重复").arg(u.unitId));
        } else {
            usedUnitIds.insert(u.unitId);
        }
        if (!std::isfinite(u.pMin) || !std::isfinite(u.pMax) || u.pMin > u.pMax) {
            addErr(prefix + QStringLiteral(".pMin"), QStringLiteral("机组有功下限不能大于上限"));
        }
        if (!std::isfinite(u.qMin) || !std::isfinite(u.qMax) || u.qMin > u.qMax) {
            addErr(prefix + QStringLiteral(".qMin"), QStringLiteral("机组无功下限不能大于上限"));
        }
        if (!std::isfinite(u.pRated) || u.pRated < 0.0
            || (u.kind != UnitKind::Svg && u.pSetTargetId > 0 && u.pRated <= 0.0)) {
            addErr(prefix + QStringLiteral(".pRated"),
                   QStringLiteral("可调有功机组的额定功率必须大于 0"));
        }
        if (!std::isfinite(u.sRated) || u.sRated < 0.0 || !std::isfinite(u.pDeadband)
            || u.pDeadband < 0.0 || !std::isfinite(u.qDeadband) || u.qDeadband < 0.0) {
            addErr(prefix + QStringLiteral(".sRated"), QStringLiteral("额定视在功率与死区不能为负"));
        }
        if (u.pSetTargetId > 0 && u.kind != UnitKind::Svg && u.pMeasYcId <= 0) {
            addErr(prefix + QStringLiteral(".pMeasYcId"),
                   QStringLiteral("可调有功机组必须绑定实测有功遥测"));
        }
        if (u.qSetTargetId > 0 && u.qMeasYcId <= 0) {
            addErr(prefix + QStringLiteral(".qMeasYcId"),
                   QStringLiteral("可调无功机组必须绑定实测无功遥测"));
        }
        checkInputYc(prefix + QStringLiteral(".pMeasYcId"), u.pMeasYcId);
        checkInputYc(prefix + QStringLiteral(".qMeasYcId"), u.qMeasYcId);
        checkInputYx(prefix + QStringLiteral(".onlineYxId"), u.onlineYxId);
        checkInputYx(prefix + QStringLiteral(".commFaultYxId"), u.commFaultYxId);
        checkInputYx(prefix + QStringLiteral(".localLockYxId"), u.localLockYxId);
        checkSetpointTarget(prefix + QStringLiteral(".pSetTargetId"), u.pSetTargetKind,
                            u.pSetTargetId, u.pSetControlType);
        checkSetpointTarget(prefix + QStringLiteral(".qSetTargetId"), u.qSetTargetKind,
                            u.qSetTargetId, u.qSetControlType);
    }

    bool ok = true;
    for (int i = 0; i < localIssues.size(); ++i) {
        if (localIssues.at(i).isError) {
            ok = false;
            break;
        }
    }
    if (issues != nullptr) {
        *issues = localIssues;
    }
    return ok;
}

}  // namespace agvc
}  // namespace arp
