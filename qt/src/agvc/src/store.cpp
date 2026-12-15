#include "arp/agvc/store.h"

#include "arp/agvc/package.h"
#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/db/transaction.h"
#include "arp/operate/online_modify.h"
#include "arp/scada/records.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QMutex>
#include <QtCore/QMutexLocker>
#include <QtCore/QPair>
#include <QtCore/QSet>
#include <QtCore/QThread>
#include <QtCore/QTime>

#include <algorithm>
#include <cmath>

namespace arp {
namespace agvc {

namespace {

bool fail(QString *error, const QString &message) {
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

QString truncateChars(const QString &text, int maxBytes) {
    if (maxBytes <= 0 || text.isEmpty()) {
        return QString();
    }
    const QByteArray utf8 = text.toUtf8();
    if (utf8.size() <= maxBytes) {
        return text;
    }
    int cut = maxBytes;
    while (cut > 0 && (static_cast<unsigned char>(utf8.at(cut)) & 0xC0u) == 0x80u) {
        --cut;
    }
    return QString::fromUtf8(utf8.constData(), cut);
}

DbParam optionalTruncatedText(const QString &text, int maxBytes) {
    return text.isEmpty() ? DbParam::nullParam() : DbParam::text(truncateChars(text, maxBytes));
}

QMutex &vqcSeqMutex() {
    static QMutex s_mutex;
    return s_mutex;
}

QDateTime wholeSecondUtc(qint64 utcMs) {
    const QDateTime dt =
        utcMs > 0 ? QDateTime::fromMSecsSinceEpoch(utcMs) : QDateTime::currentDateTime();
    const QTime t = dt.time();
    return QDateTime(dt.date(), QTime(t.hour(), t.minute(), t.second()));
}

qint64 readIntOr(const DbRow &row, int idx, qint64 fallback) {
    if (idx < 0 || idx >= row.size() || row.at(idx).isNull()) {
        return fallback;
    }
    return row.at(idx).toInteger(fallback);
}

double readRealOr(const DbRow &row, int idx, double fallback) {
    if (idx < 0 || idx >= row.size() || row.at(idx).isNull()) {
        return fallback;
    }
    return row.at(idx).toReal(fallback);
}

bool queryMaxId(db::Database *db, const QString &sql, qint64 *out, QString *error) {
    QList<DbRow> rows;
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    *out = 0;
    if (!rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
        *out = rows.first().first().toInteger(0);
    }
    return true;
}

bool rowExistsById(db::Database *db, const QString &tableName, const QString &keyCol, qint64 id,
                   bool *exists, QString *error) {
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(id);
    const QString sql = QStringLiteral("SELECT \"%1\" FROM \"%2\" WHERE \"%1\" = ?")
                            .arg(keyCol, tableName);
    if (!db->queryRows(sql, params, &rows, error)) {
        return false;
    }
    *exists = !rows.isEmpty();
    return true;
}

bool allocateFileId(db::Database *db, qint64 *outId, QString *error) {
    qint64 maxId = 0;
    if (!queryMaxId(db, QStringLiteral("SELECT MAX(\"FILEID\") FROM \"FILECONF\""), &maxId,
                    error)) {
        return false;
    }
    *outId = std::max<qint64>(maxId + 1, 1);
    return true;
}

bool loadVirtualPointsRow(db::Database *db, qint64 objectId, VirtualPointMap *vp, QString *error) {
    *vp = VirtualPointMap();
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(objectId);
    if (!db->queryRows(
            QStringLiteral(
                "SELECT \"VIRTUALUNITID\", \"AGCTARGETKIND\", \"AGCTARGETCMDID\", "
                "\"AVCTARGETKIND\", \"AVCTARGETCMDID\", \"AGCENABLECMDID\", \"AVCENABLECMDID\", "
                "\"DEBUGMODECMDID\", \"REMOTEMODECMDID\", \"ACTIVEPTARGETYCID\", "
                "\"ACTIVEQTARGETYCID\", \"PCAPMAXYCID\", \"PCAPMINYCID\", \"QCAPMAXYCID\", "
                "\"QCAPMINYCID\", \"AGCINTEGRALYCID\", \"AVCINTEGRALYCID\", \"AGCRAMPEDYCID\", "
                "\"LOCKMASKYCID\", \"PACKAGECRCYCID\", \"AGCONYXID\", \"AVCONYXID\", "
                "\"REMOTEYXID\", \"DEBUGYXID\", \"LOCKEDYXID\" "
                "FROM \"CFGAGVCVIRTUAL\" WHERE \"AGVCADJUSTOBJID\" = ?"),
            params, &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        return true;
    }
    const DbRow &r = rows.first();
    const VirtualPointMap def;
    vp->virtualUnitId = readIntOr(r, 0, def.virtualUnitId);
    vp->agcTargetKind = readIntOr(r, 1, def.agcTargetKind);
    vp->agcTargetCmdId = readIntOr(r, 2, def.agcTargetCmdId);
    vp->avcTargetKind = readIntOr(r, 3, def.avcTargetKind);
    vp->avcTargetCmdId = readIntOr(r, 4, def.avcTargetCmdId);
    vp->agcEnableCmdId = readIntOr(r, 5, def.agcEnableCmdId);
    vp->avcEnableCmdId = readIntOr(r, 6, def.avcEnableCmdId);
    vp->debugModeCmdId = readIntOr(r, 7, def.debugModeCmdId);
    vp->remoteModeCmdId = readIntOr(r, 8, def.remoteModeCmdId);
    vp->activePTargetYcId = readIntOr(r, 9, def.activePTargetYcId);
    vp->activeQTargetYcId = readIntOr(r, 10, def.activeQTargetYcId);
    vp->pCapMaxYcId = readIntOr(r, 11, def.pCapMaxYcId);
    vp->pCapMinYcId = readIntOr(r, 12, def.pCapMinYcId);
    vp->qCapMaxYcId = readIntOr(r, 13, def.qCapMaxYcId);
    vp->qCapMinYcId = readIntOr(r, 14, def.qCapMinYcId);
    vp->agcIntegralYcId = readIntOr(r, 15, def.agcIntegralYcId);
    vp->avcIntegralYcId = readIntOr(r, 16, def.avcIntegralYcId);
    vp->agcRampedYcId = readIntOr(r, 17, def.agcRampedYcId);
    vp->lockMaskYcId = readIntOr(r, 18, def.lockMaskYcId);
    vp->packageCrcYcId = readIntOr(r, 19, def.packageCrcYcId);
    vp->agcOnYxId = readIntOr(r, 20, def.agcOnYxId);
    vp->avcOnYxId = readIntOr(r, 21, def.avcOnYxId);
    vp->remoteYxId = readIntOr(r, 22, def.remoteYxId);
    vp->debugYxId = readIntOr(r, 23, def.debugYxId);
    vp->lockedYxId = readIntOr(r, 24, def.lockedYxId);
    return true;
}

bool loadUnitRows(db::Database *db, qint64 objectId, QVector<UnitConfig> *units, QString *error) {
    units->clear();
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(objectId);
    if (!db->queryRows(
            QStringLiteral(
                "SELECT \"UNITID\", \"EQUIPID\", \"BAYID\", \"SITEID\", \"UNITNAME\", "
                "\"UNITKIND\", \"PRIORITY\", \"ENABLED\", \"FASTETHERNETPCS\", "
                "\"PMEASYCID\", \"QMEASYCID\", \"ONLINEYXID\", \"COMMFAULTYXID\", "
                "\"LOCALLOCKYXID\", \"PSETTARGETKIND\", \"PSETTARGETID\", \"PSETCONTROLTYPE\", "
                "\"QSETTARGETKIND\", \"QSETTARGETID\", \"QSETCONTROLTYPE\", "
                "\"PRATED\", \"PMIN\", \"PMAX\", \"QMIN\", \"QMAX\", \"SRATED\", "
                "\"PDEADBAND\", \"QDEADBAND\" "
                "FROM \"CFGAGVCUNIT\" WHERE \"AGVCADJUSTOBJID\" = ? "
                "ORDER BY \"SEQNO\", \"UNITID\", \"ID\""),
            params, &rows, error)) {
        return false;
    }
    const UnitConfig def;
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &r = rows.at(i);
        UnitConfig u;
        u.unitId = readIntOr(r, 0, def.unitId);
        u.equipId = readIntOr(r, 1, def.equipId);
        u.bayId = readIntOr(r, 2, def.bayId);
        u.siteId = readIntOr(r, 3, def.siteId);
        u.name = (r.size() > 4 && !r.at(4).isNull()) ? r.at(4).text() : QString();
        u.kind = static_cast<UnitKind>(readIntOr(r, 5, static_cast<qint64>(def.kind)));
        u.priority = static_cast<int>(readIntOr(r, 6, def.priority));
        u.enabled = (readIntOr(r, 7, def.enabled ? 1 : 0) != 0);
        u.fastEthernetPcs = (readIntOr(r, 8, def.fastEthernetPcs ? 1 : 0) != 0);
        u.pMeasYcId = readIntOr(r, 9, def.pMeasYcId);
        u.qMeasYcId = readIntOr(r, 10, def.qMeasYcId);
        u.onlineYxId = readIntOr(r, 11, def.onlineYxId);
        u.commFaultYxId = readIntOr(r, 12, def.commFaultYxId);
        u.localLockYxId = readIntOr(r, 13, def.localLockYxId);
        u.pSetTargetKind = readIntOr(r, 14, def.pSetTargetKind);
        u.pSetTargetId = readIntOr(r, 15, def.pSetTargetId);
        u.pSetControlType = static_cast<qint32>(readIntOr(r, 16, def.pSetControlType));
        u.qSetTargetKind = readIntOr(r, 17, def.qSetTargetKind);
        u.qSetTargetId = readIntOr(r, 18, def.qSetTargetId);
        u.qSetControlType = static_cast<qint32>(readIntOr(r, 19, def.qSetControlType));
        u.pRated = readRealOr(r, 20, def.pRated);
        u.pMin = readRealOr(r, 21, def.pMin);
        u.pMax = readRealOr(r, 22, def.pMax);
        u.qMin = readRealOr(r, 23, def.qMin);
        u.qMax = readRealOr(r, 24, def.qMax);
        u.sRated = readRealOr(r, 25, def.sRated);
        u.pDeadband = readRealOr(r, 26, def.pDeadband);
        u.qDeadband = readRealOr(r, 27, def.qDeadband);
        units->push_back(u);
    }
    return true;
}

bool loadRelationalObject(db::Database *db, qint64 objectId, ObjectPackage *pkg, bool *foundParam,
                          QString *error) {
    *foundParam = false;
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(objectId);
    if (!db->queryRows(
            QStringLiteral(
                "SELECT \"SITENAME\", \"REMOTEMODE\", \"GRIDPYCID\", \"GRIDQYCID\", \"GRIDVYCID\", "
                "\"GRIDFREQYCID\", \"GRIDBREAKERYXID\", \"EMERGENCYSTOPYXID\", \"BAYWFLOCKYXID\", "
                "\"DATABEATTIMEOUTMS\", \"SAMPLEMAXAGEMS\", \"SETPOINTTTLMS\", "
                "\"AGCTARGETSOURCE\", \"AGCALLOCPOLICY\", \"AGCSCHEDULETARGETMW\", "
                "\"AGCPMINSTATIONMW\", \"AGCPMAXSTATIONMW\", \"AGCDEADBANDMW\", "
                "\"AGCRAMPMWPERMIN\", \"AGCKP\", \"AGCKI\", \"AGCINTEGRALLIMITMW\", "
                "\"AGCPERIODMS\", \"AVCMODE\", \"AVCPQPOLICY\", \"AVCTARGETVOLTAGEKV\", "
                "\"AVCTARGETREACTIVEMVAR\", \"AVCTARGETPOWERFACTOR\", \"AVCVMINKV\", "
                "\"AVCVMAXKV\", \"AVCVEMERGLOWKV\", \"AVCVEMERGHIGHKV\", \"AVCQMINSTATIONMVAR\", "
                "\"AVCQMAXSTATIONMVAR\", \"AVCVDEADBANDKV\", \"AVCQDEADBANDMVAR\", "
                "\"AVCPFDEADBAND\", \"AVCVGAINMVARPERKV\", \"AVCKP\", \"AVCKI\", "
                "\"AVCINTEGRALLIMITMVAR\", \"AVCSVGRESERVERATIO\", \"AVCSVGTRANSFERSTEPMVAR\", "
                "\"AVCPERIODMS\", \"PFRMODE\", \"PFRNOMINALFREQHZ\", \"PFRDEADBANDHZ\", "
                "\"PFRDROOPRATIO\", \"PFRMAXDELTAPMW\", \"PFREXTERNALACTIVEYXID\", "
                "\"PFRSOFTWAREPERIODMS\" "
                "FROM \"CFGAGVCPARAM\" WHERE \"AGVCADJUSTOBJID\" = ?"),
            params, &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        return true;
    }

    const DbRow &r = rows.first();
    ObjectPackage p;
    const ObjectPackage def;
    p.objectId = objectId;
    p.siteName = (r.size() > 0 && !r.at(0).isNull()) ? r.at(0).text() : QString();
    p.remoteMode = (readIntOr(r, 1, def.remoteMode ? 1 : 0) != 0);
    p.gridPYcId = readIntOr(r, 2, def.gridPYcId);
    p.gridQYcId = readIntOr(r, 3, def.gridQYcId);
    p.gridVYcId = readIntOr(r, 4, def.gridVYcId);
    p.gridFreqYcId = readIntOr(r, 5, def.gridFreqYcId);
    p.gridBreakerYxId = readIntOr(r, 6, def.gridBreakerYxId);
    p.emergencyStopYxId = readIntOr(r, 7, def.emergencyStopYxId);
    p.bayWfLockYxId = readIntOr(r, 8, def.bayWfLockYxId);
    p.dataBeatTimeoutMs = readIntOr(r, 9, def.dataBeatTimeoutMs);
    p.sampleMaxAgeMs = readIntOr(r, 10, def.sampleMaxAgeMs);
    p.setpointTtlMs = readIntOr(r, 11, def.setpointTtlMs);

    p.agc.targetSource = static_cast<AgcTargetSource>(
        readIntOr(r, 12, static_cast<qint64>(def.agc.targetSource)));
    p.agc.allocPolicy = static_cast<AgcAllocPolicy>(
        readIntOr(r, 13, static_cast<qint64>(def.agc.allocPolicy)));
    p.agc.scheduleTargetMw = readRealOr(r, 14, def.agc.scheduleTargetMw);
    p.agc.pMinStationMw = readRealOr(r, 15, def.agc.pMinStationMw);
    p.agc.pMaxStationMw = readRealOr(r, 16, def.agc.pMaxStationMw);
    p.agc.deadbandMw = readRealOr(r, 17, def.agc.deadbandMw);
    p.agc.rampMwPerMin = readRealOr(r, 18, def.agc.rampMwPerMin);
    p.agc.kp = readRealOr(r, 19, def.agc.kp);
    p.agc.ki = readRealOr(r, 20, def.agc.ki);
    p.agc.integralLimitMw = readRealOr(r, 21, def.agc.integralLimitMw);
    p.agc.periodMs = static_cast<int>(readIntOr(r, 22, def.agc.periodMs));

    p.avc.mode = static_cast<AvcMode>(readIntOr(r, 23, static_cast<qint64>(def.avc.mode)));
    p.avc.pqPolicy =
        static_cast<PqConflictPolicy>(readIntOr(r, 24, static_cast<qint64>(def.avc.pqPolicy)));
    p.avc.targetVoltageKv = readRealOr(r, 25, def.avc.targetVoltageKv);
    p.avc.targetReactiveMvar = readRealOr(r, 26, def.avc.targetReactiveMvar);
    p.avc.targetPowerFactor = readRealOr(r, 27, def.avc.targetPowerFactor);
    p.avc.vMinKv = readRealOr(r, 28, def.avc.vMinKv);
    p.avc.vMaxKv = readRealOr(r, 29, def.avc.vMaxKv);
    p.avc.vEmergLowKv = readRealOr(r, 30, def.avc.vEmergLowKv);
    p.avc.vEmergHighKv = readRealOr(r, 31, def.avc.vEmergHighKv);
    p.avc.qMinStationMvar = readRealOr(r, 32, def.avc.qMinStationMvar);
    p.avc.qMaxStationMvar = readRealOr(r, 33, def.avc.qMaxStationMvar);
    p.avc.vDeadbandKv = readRealOr(r, 34, def.avc.vDeadbandKv);
    p.avc.qDeadbandMvar = readRealOr(r, 35, def.avc.qDeadbandMvar);
    p.avc.pfDeadband = readRealOr(r, 36, def.avc.pfDeadband);
    p.avc.vGainMvarPerKv = readRealOr(r, 37, def.avc.vGainMvarPerKv);
    p.avc.kp = readRealOr(r, 38, def.avc.kp);
    p.avc.ki = readRealOr(r, 39, def.avc.ki);
    p.avc.integralLimitMvar = readRealOr(r, 40, def.avc.integralLimitMvar);
    p.avc.svgReserveRatio = readRealOr(r, 41, def.avc.svgReserveRatio);
    p.avc.svgTransferStepMvar = readRealOr(r, 42, def.avc.svgTransferStepMvar);
    p.avc.periodMs = static_cast<int>(readIntOr(r, 43, def.avc.periodMs));

    p.pfr.mode = static_cast<PfrMode>(readIntOr(r, 44, static_cast<qint64>(def.pfr.mode)));
    p.pfr.nominalFreqHz = readRealOr(r, 45, def.pfr.nominalFreqHz);
    p.pfr.deadbandHz = readRealOr(r, 46, def.pfr.deadbandHz);
    p.pfr.droopRatio = readRealOr(r, 47, def.pfr.droopRatio);
    p.pfr.maxDeltaPMw = readRealOr(r, 48, def.pfr.maxDeltaPMw);
    p.pfr.externalActiveYxId = readIntOr(r, 49, def.pfr.externalActiveYxId);
    p.pfr.softwarePeriodMs = static_cast<int>(readIntOr(r, 50, def.pfr.softwarePeriodMs));

    if (!loadVirtualPointsRow(db, objectId, &p.virtualPoints, error)
        || !loadUnitRows(db, objectId, &p.units, error)) {
        return false;
    }

    *pkg = p;
    *foundParam = true;
    return true;
}

bool loadLegacyBlobObject(db::Database *db, qint64 objectId, qint64 cfgFileId, ObjectPackage *pkg,
                          QString *error) {
    QList<DbRow> cfgRows;
    QList<DbParam> cfgParams;
    cfgParams << DbParam::integerParam(cfgFileId);
    if (!db->queryRows(QStringLiteral("SELECT \"FILETYPE\", \"FILECONTENT\" FROM \"FILECONF\" "
                                      "WHERE \"FILEID\" = ?"),
                       cfgParams, &cfgRows, error)) {
        return false;
    }
    if (cfgRows.isEmpty() || cfgRows.first().size() < 2) {
        return fail(error, QStringLiteral("调节对象 %1 指向的策略文件 FILEID=%2 不存在")
                               .arg(objectId)
                               .arg(cfgFileId));
    }
    const qint64 fileType = cfgRows.first().at(0).toInteger(0);
    if (fileType != kFileTypePackage) {
        return fail(error, QStringLiteral("调节对象 %1 的 FILEID=%2 类型不是策略包(%3)")
                               .arg(objectId)
                               .arg(cfgFileId)
                               .arg(fileType));
    }
    const QByteArray blob = cfgRows.first().at(1).bytes();
    if (blob.isEmpty()) {
        return fail(error, QStringLiteral("调节对象 %1 的策略包内容为空").arg(objectId));
    }
    QString decodeErr;
    if (!PackageCodec::decodePackage(blob, pkg, &decodeErr)) {
        return fail(error, QStringLiteral("调节对象 %1 策略包解码失败：%2")
                               .arg(objectId)
                               .arg(decodeErr));
    }
    return true;
}

void appendParamValues(const ObjectPackage &pkg, QList<DbParam> *p) {
    *p << optionalTruncatedText(pkg.siteName, 128)
       << DbParam::integerParam(pkg.remoteMode ? 1 : 0)
       << DbParam::integerParam(pkg.gridPYcId)
       << DbParam::integerParam(pkg.gridQYcId)
       << DbParam::integerParam(pkg.gridVYcId)
       << DbParam::integerParam(pkg.gridFreqYcId)
       << DbParam::integerParam(pkg.gridBreakerYxId)
       << DbParam::integerParam(pkg.emergencyStopYxId)
       << DbParam::integerParam(pkg.bayWfLockYxId)
       << DbParam::integerParam(pkg.dataBeatTimeoutMs)
       << DbParam::integerParam(pkg.sampleMaxAgeMs)
       << DbParam::integerParam(pkg.setpointTtlMs)
       << DbParam::integerParam(static_cast<qint64>(pkg.agc.targetSource))
       << DbParam::integerParam(static_cast<qint64>(pkg.agc.allocPolicy))
       << DbParam::realParam(pkg.agc.scheduleTargetMw)
       << DbParam::realParam(pkg.agc.pMinStationMw)
       << DbParam::realParam(pkg.agc.pMaxStationMw)
       << DbParam::realParam(pkg.agc.deadbandMw)
       << DbParam::realParam(pkg.agc.rampMwPerMin)
       << DbParam::realParam(pkg.agc.kp)
       << DbParam::realParam(pkg.agc.ki)
       << DbParam::realParam(pkg.agc.integralLimitMw)
       << DbParam::integerParam(pkg.agc.periodMs)
       << DbParam::integerParam(static_cast<qint64>(pkg.avc.mode))
       << DbParam::integerParam(static_cast<qint64>(pkg.avc.pqPolicy))
       << DbParam::realParam(pkg.avc.targetVoltageKv)
       << DbParam::realParam(pkg.avc.targetReactiveMvar)
       << DbParam::realParam(pkg.avc.targetPowerFactor)
       << DbParam::realParam(pkg.avc.vMinKv)
       << DbParam::realParam(pkg.avc.vMaxKv)
       << DbParam::realParam(pkg.avc.vEmergLowKv)
       << DbParam::realParam(pkg.avc.vEmergHighKv)
       << DbParam::realParam(pkg.avc.qMinStationMvar)
       << DbParam::realParam(pkg.avc.qMaxStationMvar)
       << DbParam::realParam(pkg.avc.vDeadbandKv)
       << DbParam::realParam(pkg.avc.qDeadbandMvar)
       << DbParam::realParam(pkg.avc.pfDeadband)
       << DbParam::realParam(pkg.avc.vGainMvarPerKv)
       << DbParam::realParam(pkg.avc.kp)
       << DbParam::realParam(pkg.avc.ki)
       << DbParam::realParam(pkg.avc.integralLimitMvar)
       << DbParam::realParam(pkg.avc.svgReserveRatio)
       << DbParam::realParam(pkg.avc.svgTransferStepMvar)
       << DbParam::integerParam(pkg.avc.periodMs)
       << DbParam::integerParam(static_cast<qint64>(pkg.pfr.mode))
       << DbParam::realParam(pkg.pfr.nominalFreqHz)
       << DbParam::realParam(pkg.pfr.deadbandHz)
       << DbParam::realParam(pkg.pfr.droopRatio)
       << DbParam::realParam(pkg.pfr.maxDeltaPMw)
       << DbParam::integerParam(pkg.pfr.externalActiveYxId)
       << DbParam::integerParam(pkg.pfr.softwarePeriodMs);
}

bool upsertParamRow(db::Database *db, const ObjectPackage &pkg, bool *existedOut, QString *error) {
    bool exists = false;
    if (!rowExistsById(db, QStringLiteral("CFGAGVCPARAM"), QStringLiteral("AGVCADJUSTOBJID"),
                       pkg.objectId, &exists, error)) {
        return false;
    }
    if (existedOut != nullptr) {
        *existedOut = exists;
    }
    if (!exists) {
        QList<DbParam> p;
        p << DbParam::integerParam(pkg.objectId);
        appendParamValues(pkg, &p);
        return db->execParams(
            QStringLiteral(
                "INSERT INTO \"CFGAGVCPARAM\" ("
                "\"AGVCADJUSTOBJID\", \"SITENAME\", \"REMOTEMODE\", \"GRIDPYCID\", \"GRIDQYCID\", "
                "\"GRIDVYCID\", \"GRIDFREQYCID\", \"GRIDBREAKERYXID\", \"EMERGENCYSTOPYXID\", "
                "\"BAYWFLOCKYXID\", \"DATABEATTIMEOUTMS\", \"SAMPLEMAXAGEMS\", \"SETPOINTTTLMS\", "
                "\"AGCTARGETSOURCE\", \"AGCALLOCPOLICY\", \"AGCSCHEDULETARGETMW\", "
                "\"AGCPMINSTATIONMW\", \"AGCPMAXSTATIONMW\", \"AGCDEADBANDMW\", "
                "\"AGCRAMPMWPERMIN\", \"AGCKP\", \"AGCKI\", \"AGCINTEGRALLIMITMW\", "
                "\"AGCPERIODMS\", \"AVCMODE\", \"AVCPQPOLICY\", \"AVCTARGETVOLTAGEKV\", "
                "\"AVCTARGETREACTIVEMVAR\", \"AVCTARGETPOWERFACTOR\", \"AVCVMINKV\", "
                "\"AVCVMAXKV\", \"AVCVEMERGLOWKV\", \"AVCVEMERGHIGHKV\", \"AVCQMINSTATIONMVAR\", "
                "\"AVCQMAXSTATIONMVAR\", \"AVCVDEADBANDKV\", \"AVCQDEADBANDMVAR\", "
                "\"AVCPFDEADBAND\", \"AVCVGAINMVARPERKV\", \"AVCKP\", \"AVCKI\", "
                "\"AVCINTEGRALLIMITMVAR\", \"AVCSVGRESERVERATIO\", \"AVCSVGTRANSFERSTEPMVAR\", "
                "\"AVCPERIODMS\", \"PFRMODE\", \"PFRNOMINALFREQHZ\", \"PFRDEADBANDHZ\", "
                "\"PFRDROOPRATIO\", \"PFRMAXDELTAPMW\", \"PFREXTERNALACTIVEYXID\", "
                "\"PFRSOFTWAREPERIODMS\") VALUES ("
                "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
            p, error);
    }

    QList<DbParam> p;
    appendParamValues(pkg, &p);
    p << DbParam::integerParam(pkg.objectId);
    return db->execParams(
        QStringLiteral(
            "UPDATE \"CFGAGVCPARAM\" SET \"SITENAME\" = ?, \"REMOTEMODE\" = ?, \"GRIDPYCID\" = ?, "
            "\"GRIDQYCID\" = ?, \"GRIDVYCID\" = ?, \"GRIDFREQYCID\" = ?, \"GRIDBREAKERYXID\" = ?, "
            "\"EMERGENCYSTOPYXID\" = ?, \"BAYWFLOCKYXID\" = ?, \"DATABEATTIMEOUTMS\" = ?, "
            "\"SAMPLEMAXAGEMS\" = ?, \"SETPOINTTTLMS\" = ?, \"AGCTARGETSOURCE\" = ?, "
            "\"AGCALLOCPOLICY\" = ?, \"AGCSCHEDULETARGETMW\" = ?, \"AGCPMINSTATIONMW\" = ?, "
            "\"AGCPMAXSTATIONMW\" = ?, \"AGCDEADBANDMW\" = ?, \"AGCRAMPMWPERMIN\" = ?, "
            "\"AGCKP\" = ?, \"AGCKI\" = ?, \"AGCINTEGRALLIMITMW\" = ?, \"AGCPERIODMS\" = ?, "
            "\"AVCMODE\" = ?, \"AVCPQPOLICY\" = ?, \"AVCTARGETVOLTAGEKV\" = ?, "
            "\"AVCTARGETREACTIVEMVAR\" = ?, \"AVCTARGETPOWERFACTOR\" = ?, \"AVCVMINKV\" = ?, "
            "\"AVCVMAXKV\" = ?, \"AVCVEMERGLOWKV\" = ?, \"AVCVEMERGHIGHKV\" = ?, "
            "\"AVCQMINSTATIONMVAR\" = ?, \"AVCQMAXSTATIONMVAR\" = ?, \"AVCVDEADBANDKV\" = ?, "
            "\"AVCQDEADBANDMVAR\" = ?, \"AVCPFDEADBAND\" = ?, \"AVCVGAINMVARPERKV\" = ?, "
            "\"AVCKP\" = ?, \"AVCKI\" = ?, \"AVCINTEGRALLIMITMVAR\" = ?, "
            "\"AVCSVGRESERVERATIO\" = ?, \"AVCSVGTRANSFERSTEPMVAR\" = ?, \"AVCPERIODMS\" = ?, "
            "\"PFRMODE\" = ?, \"PFRNOMINALFREQHZ\" = ?, \"PFRDEADBANDHZ\" = ?, "
            "\"PFRDROOPRATIO\" = ?, \"PFRMAXDELTAPMW\" = ?, \"PFREXTERNALACTIVEYXID\" = ?, "
            "\"PFRSOFTWAREPERIODMS\" = ? WHERE \"AGVCADJUSTOBJID\" = ?"),
        p, error);
}

void appendVirtualValues(const VirtualPointMap &vp, QList<DbParam> *p) {
    *p << DbParam::integerParam(vp.virtualUnitId)
       << DbParam::integerParam(vp.agcTargetKind)
       << DbParam::integerParam(vp.agcTargetCmdId)
       << DbParam::integerParam(vp.avcTargetKind)
       << DbParam::integerParam(vp.avcTargetCmdId)
       << DbParam::integerParam(vp.agcEnableCmdId)
       << DbParam::integerParam(vp.avcEnableCmdId)
       << DbParam::integerParam(vp.debugModeCmdId)
       << DbParam::integerParam(vp.remoteModeCmdId)
       << DbParam::integerParam(vp.activePTargetYcId)
       << DbParam::integerParam(vp.activeQTargetYcId)
       << DbParam::integerParam(vp.pCapMaxYcId)
       << DbParam::integerParam(vp.pCapMinYcId)
       << DbParam::integerParam(vp.qCapMaxYcId)
       << DbParam::integerParam(vp.qCapMinYcId)
       << DbParam::integerParam(vp.agcIntegralYcId)
       << DbParam::integerParam(vp.avcIntegralYcId)
       << DbParam::integerParam(vp.agcRampedYcId)
       << DbParam::integerParam(vp.lockMaskYcId)
       << DbParam::integerParam(vp.packageCrcYcId)
       << DbParam::integerParam(vp.agcOnYxId)
       << DbParam::integerParam(vp.avcOnYxId)
       << DbParam::integerParam(vp.remoteYxId)
       << DbParam::integerParam(vp.debugYxId)
       << DbParam::integerParam(vp.lockedYxId);
}

bool upsertVirtualRow(db::Database *db, qint64 objectId, const VirtualPointMap &vp,
                      bool *existedOut, QString *error) {
    bool exists = false;
    if (!rowExistsById(db, QStringLiteral("CFGAGVCVIRTUAL"), QStringLiteral("AGVCADJUSTOBJID"),
                       objectId, &exists, error)) {
        return false;
    }
    if (existedOut != nullptr) {
        *existedOut = exists;
    }
    if (!exists) {
        QList<DbParam> p;
        p << DbParam::integerParam(objectId);
        appendVirtualValues(vp, &p);
        return db->execParams(
            QStringLiteral(
                "INSERT INTO \"CFGAGVCVIRTUAL\" ("
                "\"AGVCADJUSTOBJID\", \"VIRTUALUNITID\", \"AGCTARGETKIND\", \"AGCTARGETCMDID\", "
                "\"AVCTARGETKIND\", \"AVCTARGETCMDID\", \"AGCENABLECMDID\", \"AVCENABLECMDID\", "
                "\"DEBUGMODECMDID\", \"REMOTEMODECMDID\", \"ACTIVEPTARGETYCID\", "
                "\"ACTIVEQTARGETYCID\", \"PCAPMAXYCID\", \"PCAPMINYCID\", \"QCAPMAXYCID\", "
                "\"QCAPMINYCID\", \"AGCINTEGRALYCID\", \"AVCINTEGRALYCID\", \"AGCRAMPEDYCID\", "
                "\"LOCKMASKYCID\", \"PACKAGECRCYCID\", \"AGCONYXID\", \"AVCONYXID\", "
                "\"REMOTEYXID\", \"DEBUGYXID\", \"LOCKEDYXID\") VALUES ("
                "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
            p, error);
    }

    QList<DbParam> p;
    appendVirtualValues(vp, &p);
    p << DbParam::integerParam(objectId);
    return db->execParams(
        QStringLiteral(
            "UPDATE \"CFGAGVCVIRTUAL\" SET \"VIRTUALUNITID\" = ?, \"AGCTARGETKIND\" = ?, "
            "\"AGCTARGETCMDID\" = ?, \"AVCTARGETKIND\" = ?, \"AVCTARGETCMDID\" = ?, "
            "\"AGCENABLECMDID\" = ?, \"AVCENABLECMDID\" = ?, \"DEBUGMODECMDID\" = ?, "
            "\"REMOTEMODECMDID\" = ?, \"ACTIVEPTARGETYCID\" = ?, \"ACTIVEQTARGETYCID\" = ?, "
            "\"PCAPMAXYCID\" = ?, \"PCAPMINYCID\" = ?, \"QCAPMAXYCID\" = ?, \"QCAPMINYCID\" = ?, "
            "\"AGCINTEGRALYCID\" = ?, \"AVCINTEGRALYCID\" = ?, \"AGCRAMPEDYCID\" = ?, "
            "\"LOCKMASKYCID\" = ?, \"PACKAGECRCYCID\" = ?, \"AGCONYXID\" = ?, \"AVCONYXID\" = ?, "
            "\"REMOTEYXID\" = ?, \"DEBUGYXID\" = ?, \"LOCKEDYXID\" = ? "
            "WHERE \"AGVCADJUSTOBJID\" = ?"),
        p, error);
}

void appendUnitValues(qint64 seqNo, const UnitConfig &u, QList<DbParam> *p) {
    *p << DbParam::integerParam(seqNo)
       << DbParam::integerParam(u.unitId)
       << DbParam::integerParam(u.equipId)
       << DbParam::integerParam(u.bayId)
       << DbParam::integerParam(u.siteId)
       << optionalTruncatedText(u.name, 128)
       << DbParam::integerParam(static_cast<qint64>(u.kind))
       << DbParam::integerParam(u.priority)
       << DbParam::integerParam(u.enabled ? 1 : 0)
       << DbParam::integerParam(u.fastEthernetPcs ? 1 : 0)
       << DbParam::integerParam(u.pMeasYcId)
       << DbParam::integerParam(u.qMeasYcId)
       << DbParam::integerParam(u.onlineYxId)
       << DbParam::integerParam(u.commFaultYxId)
       << DbParam::integerParam(u.localLockYxId)
       << DbParam::integerParam(u.pSetTargetKind)
       << DbParam::integerParam(u.pSetTargetId)
       << DbParam::integerParam(u.pSetControlType)
       << DbParam::integerParam(u.qSetTargetKind)
       << DbParam::integerParam(u.qSetTargetId)
       << DbParam::integerParam(u.qSetControlType)
       << DbParam::realParam(u.pRated)
       << DbParam::realParam(u.pMin)
       << DbParam::realParam(u.pMax)
       << DbParam::realParam(u.qMin)
       << DbParam::realParam(u.qMax)
       << DbParam::realParam(u.sRated)
       << DbParam::realParam(u.pDeadband)
       << DbParam::realParam(u.qDeadband);
}

bool upsertSingleUnitRow(db::Database *db, qint64 objectId, qint64 seqNo, const UnitConfig &u,
                         qint64 *rowIdOut, bool *wasUpdateOut, QString *error) {
    QList<DbRow> rows;
    QList<DbParam> qParams;
    qParams << DbParam::integerParam(objectId) << DbParam::integerParam(u.unitId);
    if (!db->queryRows(QStringLiteral("SELECT \"ID\", \"SEQNO\" FROM \"CFGAGVCUNIT\" "
                                      "WHERE \"AGVCADJUSTOBJID\" = ? AND \"UNITID\" = ? "
                                      "ORDER BY \"ID\""),
                       qParams, &rows, error)) {
        return false;
    }

    if (!rows.isEmpty()) {
        const qint64 rowId = rows.first().at(0).toInteger(0);
        const qint64 effectiveSeq = seqNo >= 0 ? seqNo : rows.first().at(1).toInteger(0);
        QList<DbParam> p;
        appendUnitValues(effectiveSeq, u, &p);
        p << DbParam::integerParam(rowId);
        if (!db->execParams(
                QStringLiteral(
                    "UPDATE \"CFGAGVCUNIT\" SET \"SEQNO\" = ?, \"UNITID\" = ?, \"EQUIPID\" = ?, "
                    "\"BAYID\" = ?, \"SITEID\" = ?, \"UNITNAME\" = ?, \"UNITKIND\" = ?, "
                    "\"PRIORITY\" = ?, \"ENABLED\" = ?, \"FASTETHERNETPCS\" = ?, "
                    "\"PMEASYCID\" = ?, \"QMEASYCID\" = ?, \"ONLINEYXID\" = ?, "
                    "\"COMMFAULTYXID\" = ?, \"LOCALLOCKYXID\" = ?, \"PSETTARGETKIND\" = ?, "
                    "\"PSETTARGETID\" = ?, \"PSETCONTROLTYPE\" = ?, \"QSETTARGETKIND\" = ?, "
                    "\"QSETTARGETID\" = ?, \"QSETCONTROLTYPE\" = ?, \"PRATED\" = ?, \"PMIN\" = ?, "
                    "\"PMAX\" = ?, \"QMIN\" = ?, \"QMAX\" = ?, \"SRATED\" = ?, \"PDEADBAND\" = ?, "
                    "\"QDEADBAND\" = ? WHERE \"ID\" = ?"),
                p, error)) {
            return false;
        }
        if (rowIdOut != nullptr) {
            *rowIdOut = rowId;
        }
        if (wasUpdateOut != nullptr) {
            *wasUpdateOut = true;
        }
        return true;
    }

    qint64 maxId = 0;
    if (!queryMaxId(db, QStringLiteral("SELECT MAX(\"ID\") FROM \"CFGAGVCUNIT\""), &maxId, error)) {
        return false;
    }
    qint64 nextSeq = seqNo;
    if (nextSeq < 0) {
        QList<DbRow> seqRows;
        QList<DbParam> sp;
        sp << DbParam::integerParam(objectId);
        if (!db->queryRows(QStringLiteral("SELECT MAX(\"SEQNO\") FROM \"CFGAGVCUNIT\" "
                                          "WHERE \"AGVCADJUSTOBJID\" = ?"),
                           sp, &seqRows, error)) {
            return false;
        }
        nextSeq = (!seqRows.isEmpty() && !seqRows.first().isEmpty()
                   && !seqRows.first().first().isNull())
                      ? (seqRows.first().first().toInteger(-1) + 1)
                      : 0;
    }

    const qint64 newId = std::max<qint64>(maxId + 1, 1);
    QList<DbParam> p;
    p << DbParam::integerParam(newId) << DbParam::integerParam(objectId);
    appendUnitValues(nextSeq, u, &p);
    if (!db->execParams(
            QStringLiteral(
                "INSERT INTO \"CFGAGVCUNIT\" ("
                "\"ID\", \"AGVCADJUSTOBJID\", \"SEQNO\", \"UNITID\", \"EQUIPID\", \"BAYID\", "
                "\"SITEID\", \"UNITNAME\", \"UNITKIND\", \"PRIORITY\", \"ENABLED\", "
                "\"FASTETHERNETPCS\", \"PMEASYCID\", \"QMEASYCID\", \"ONLINEYXID\", "
                "\"COMMFAULTYXID\", \"LOCALLOCKYXID\", \"PSETTARGETKIND\", \"PSETTARGETID\", "
                "\"PSETCONTROLTYPE\", \"QSETTARGETKIND\", \"QSETTARGETID\", \"QSETCONTROLTYPE\", "
                "\"PRATED\", \"PMIN\", \"PMAX\", \"QMIN\", \"QMAX\", \"SRATED\", \"PDEADBAND\", "
                "\"QDEADBAND\") VALUES ("
                "?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                "?, ?, ?, ?, ?)"),
            p, error)) {
        return false;
    }
    if (rowIdOut != nullptr) {
        *rowIdOut = newId;
    }
    if (wasUpdateOut != nullptr) {
        *wasUpdateOut = false;
    }
    return true;
}

bool syncObjectUnits(db::Database *db, qint64 objectId, const QVector<UnitConfig> &units,
                     QVector<operate::OnlineModifyChange> *changes, QString *error) {
    QList<DbRow> existingRows;
    QList<DbParam> qParams;
    qParams << DbParam::integerParam(objectId);
    if (!db->queryRows(QStringLiteral("SELECT \"ID\", \"UNITID\" FROM \"CFGAGVCUNIT\" "
                                      "WHERE \"AGVCADJUSTOBJID\" = ? ORDER BY \"ID\""),
                       qParams, &existingRows, error)) {
        return false;
    }

    QSet<qint64> desiredUnitIds;
    for (int i = 0; i < units.size(); ++i) {
        desiredUnitIds.insert(units.at(i).unitId);
    }

    for (int i = 0; i < existingRows.size(); ++i) {
        const qint64 rowId = existingRows.at(i).at(0).toInteger(0);
        const qint64 unitId = existingRows.at(i).at(1).toInteger(0);
        if (!desiredUnitIds.contains(unitId)) {
            QList<DbParam> delP;
            delP << DbParam::integerParam(rowId);
            if (!db->execParams(QStringLiteral("DELETE FROM \"CFGAGVCUNIT\" WHERE \"ID\" = ?"),
                                delP, error)) {
                return false;
            }
            if (changes != nullptr) {
                changes->push_back(
                    operate::OnlineModifyChange::remove(QStringLiteral("CFGAGVCUNIT"), rowId));
            }
        }
    }

    for (int i = 0; i < units.size(); ++i) {
        qint64 rowId = 0;
        bool wasUpdate = false;
        if (!upsertSingleUnitRow(db, objectId, i, units.at(i), &rowId, &wasUpdate, error)) {
            return false;
        }
        if (changes != nullptr) {
            changes->push_back(
                wasUpdate
                    ? operate::OnlineModifyChange::update(QStringLiteral("CFGAGVCUNIT"), rowId)
                    : operate::OnlineModifyChange::insert(QStringLiteral("CFGAGVCUNIT"), rowId));
        }
    }
    return true;
}

bool validateAgainstDb(db::Database *db, const ObjectPackage &pkg, QString *error) {
    ValidationCatalog catalog;
    if (!Store::loadValidationCatalog(db, &catalog, error)) {
        return false;
    }
    // 仅当库里存在四遥配置表数据时启用点表存在性校验；最小测试库仍做全部限值/防重校验。
    if (catalog.analogIds.isEmpty() && catalog.digitalIds.isEmpty()
        && catalog.arpSetIds.isEmpty() && catalog.controlIds.isEmpty()) {
        catalog.populated = false;
    }
    QVector<ValidationIssue> issues;
    if (!PackageValidator::validate(pkg, catalog, &issues)) {
        for (int i = 0; i < issues.size(); ++i) {
            if (issues.at(i).isError) {
                return fail(error, QStringLiteral("%1: %2")
                                       .arg(issues.at(i).field, issues.at(i).message));
            }
        }
        return fail(error, QStringLiteral("AGVC 配置静态校验未通过"));
    }
    return true;
}

bool ensureRelationalMaterialized(db::Database *db, const ObjectPackage &basePkg,
                                  QVector<operate::OnlineModifyChange> *changes, QString *error) {
    bool hasParam = false;
    if (!rowExistsById(db, QStringLiteral("CFGAGVCPARAM"), QStringLiteral("AGVCADJUSTOBJID"),
                       basePkg.objectId, &hasParam, error)) {
        return false;
    }
    if (hasParam) {
        return true;
    }
    bool existed = false;
    if (!upsertParamRow(db, basePkg, &existed, error)) {
        return false;
    }
    changes->push_back(
        operate::OnlineModifyChange::insert(QStringLiteral("CFGAGVCPARAM"), basePkg.objectId));
    if (!upsertVirtualRow(db, basePkg.objectId, basePkg.virtualPoints, &existed, error)) {
        return false;
    }
    changes->push_back(
        existed ? operate::OnlineModifyChange::update(QStringLiteral("CFGAGVCVIRTUAL"),
                                                      basePkg.objectId)
                : operate::OnlineModifyChange::insert(QStringLiteral("CFGAGVCVIRTUAL"),
                                                      basePkg.objectId));
    return syncObjectUnits(db, basePkg.objectId, basePkg.units, changes, error);
}

bool parseBoolText(const QString &raw, bool *out) {
    const QString s = raw.trimmed().toLower();
    if (s == QLatin1String("1") || s == QLatin1String("true") || s == QLatin1String("on")
        || s == QLatin1String("yes")) {
        *out = true;
        return true;
    }
    if (s == QLatin1String("0") || s == QLatin1String("false") || s == QLatin1String("off")
        || s == QLatin1String("no")) {
        *out = false;
        return true;
    }
    return false;
}

bool parseInt64Text(const QString &raw, qint64 *out) {
    bool ok = false;
    const qint64 v = raw.trimmed().toLongLong(&ok);
    if (!ok) {
        return false;
    }
    *out = v;
    return true;
}

bool parseDoubleText(const QString &raw, double *out) {
    bool ok = false;
    const double v = raw.trimmed().toDouble(&ok);
    if (!ok || !std::isfinite(v)) {
        return false;
    }
    *out = v;
    return true;
}

bool keyMatches(const QString &normKey, const char *dotKey, const char *colName) {
    return normKey == QString::fromLatin1(dotKey).toLower()
           || normKey == QString::fromLatin1(colName).toLower();
}

bool applyParamField(ObjectPackage *pkg, const QString &fieldKey, const QString &valueText,
                     QString *targetTableOut, QString *beforeOut, QString *afterOut,
                     QString *error) {
    const QString k = fieldKey.trimmed().toLower();
    const QString v = valueText.trimmed();
    if (k.isEmpty()) {
        return fail(error, QStringLiteral("参数名不能为空"));
    }

    // 1. AGVCADJUSTOBJ 级字段
    if (keyMatches(k, "objectName", "AGVCADJUSTOBJNAME")) {
        if (v.isEmpty()) {
            return fail(error, QStringLiteral("调节对象名称不能为空"));
        }
        *beforeOut = pkg->objectName;
        pkg->objectName = truncateChars(v, 128);
        *afterOut = pkg->objectName;
        *targetTableOut = QStringLiteral("AGVCADJUSTOBJ");
        return true;
    }
    if (keyMatches(k, "objectType", "AGVCADJUSTOBJTYPE")) {
        qint64 num = 0;
        if (!parseInt64Text(v, &num) || num < 1 || num > 3) {
            return fail(error, QStringLiteral("objectType 须为 1~3 的整数"));
        }
        *beforeOut = QString::number(pkg->objectType);
        pkg->objectType = num;
        *afterOut = QString::number(pkg->objectType);
        *targetTableOut = QStringLiteral("AGVCADJUSTOBJ");
        return true;
    }
    if (keyMatches(k, "siteId", "AGVCSITEID")) {
        qint64 num = 0;
        if (!parseInt64Text(v, &num)) {
            return fail(error, QStringLiteral("siteId 须为整数"));
        }
        *beforeOut = QString::number(pkg->siteId);
        pkg->siteId = num;
        *afterOut = QString::number(pkg->siteId);
        *targetTableOut = QStringLiteral("AGVCADJUSTOBJ");
        return true;
    }
    if (keyMatches(k, "agc.enabled", "AGCISON")) {
        bool flag = false;
        if (!parseBoolText(v, &flag)) {
            return fail(error, QStringLiteral("agc.enabled 须为 0/1 或 true/false"));
        }
        *beforeOut = QString::number(pkg->agc.enabled ? 1 : 0);
        pkg->agc.enabled = flag;
        *afterOut = QString::number(pkg->agc.enabled ? 1 : 0);
        *targetTableOut = QStringLiteral("AGVCADJUSTOBJ");
        return true;
    }
    if (keyMatches(k, "avc.enabled", "AVCISON")) {
        bool flag = false;
        if (!parseBoolText(v, &flag)) {
            return fail(error, QStringLiteral("avc.enabled 须为 0/1 或 true/false"));
        }
        *beforeOut = QString::number(pkg->avc.enabled ? 1 : 0);
        pkg->avc.enabled = flag;
        *afterOut = QString::number(pkg->avc.enabled ? 1 : 0);
        *targetTableOut = QStringLiteral("AGVCADJUSTOBJ");
        return true;
    }
    if (keyMatches(k, "debugMode", "AGVCISDEBUG")) {
        bool flag = false;
        if (!parseBoolText(v, &flag)) {
            return fail(error, QStringLiteral("debugMode 须为 0/1 或 true/false"));
        }
        *beforeOut = QString::number(pkg->debugMode ? 1 : 0);
        pkg->debugMode = flag;
        *afterOut = QString::number(pkg->debugMode ? 1 : 0);
        *targetTableOut = QStringLiteral("AGVCADJUSTOBJ");
        return true;
    }

    // 2. CFGAGVCPARAM 字符串/布尔/枚举字段
    if (keyMatches(k, "siteName", "SITENAME")) {
        *beforeOut = pkg->siteName;
        pkg->siteName = truncateChars(v, 128);
        *afterOut = pkg->siteName;
        *targetTableOut = QStringLiteral("CFGAGVCPARAM");
        return true;
    }
    if (keyMatches(k, "remoteMode", "REMOTEMODE")) {
        bool flag = false;
        if (!parseBoolText(v, &flag)) {
            return fail(error, QStringLiteral("remoteMode 须为 0/1 或 true/false"));
        }
        *beforeOut = QString::number(pkg->remoteMode ? 1 : 0);
        pkg->remoteMode = flag;
        *afterOut = QString::number(pkg->remoteMode ? 1 : 0);
        *targetTableOut = QStringLiteral("CFGAGVCPARAM");
        return true;
    }

    struct EnumDesc {
        const char *dotKey;
        const char *colName;
        int minVal;
        int maxVal;
    };
    const EnumDesc kEnumDescs[] = {
        {"agc.targetSource", "AGCTARGETSOURCE", 0, 2},
        {"agc.allocPolicy", "AGCALLOCPOLICY", 0, 2},
        {"avc.mode", "AVCMODE", 0, 2},
        {"avc.pqPolicy", "AVCPQPOLICY", 0, 1},
        {"pfr.mode", "PFRMODE", 0, 2},
    };
    for (int i = 0; i < static_cast<int>(sizeof(kEnumDescs) / sizeof(kEnumDescs[0])); ++i) {
        if (keyMatches(k, kEnumDescs[i].dotKey, kEnumDescs[i].colName)) {
            qint64 num = 0;
            if (!parseInt64Text(v, &num) || num < kEnumDescs[i].minVal
                || num > kEnumDescs[i].maxVal) {
                return fail(error, QStringLiteral("%1 须为 %2~%3 的整数")
                                       .arg(fieldKey)
                                       .arg(kEnumDescs[i].minVal)
                                       .arg(kEnumDescs[i].maxVal));
            }
            qint64 oldVal = 0;
            if (i == 0) {
                oldVal = static_cast<qint64>(pkg->agc.targetSource);
                pkg->agc.targetSource = static_cast<AgcTargetSource>(num);
            } else if (i == 1) {
                oldVal = static_cast<qint64>(pkg->agc.allocPolicy);
                pkg->agc.allocPolicy = static_cast<AgcAllocPolicy>(num);
            } else if (i == 2) {
                oldVal = static_cast<qint64>(pkg->avc.mode);
                pkg->avc.mode = static_cast<AvcMode>(num);
            } else if (i == 3) {
                oldVal = static_cast<qint64>(pkg->avc.pqPolicy);
                pkg->avc.pqPolicy = static_cast<PqConflictPolicy>(num);
            } else {
                oldVal = static_cast<qint64>(pkg->pfr.mode);
                pkg->pfr.mode = static_cast<PfrMode>(num);
            }
            *beforeOut = QString::number(oldVal);
            *afterOut = QString::number(num);
            *targetTableOut = QStringLiteral("CFGAGVCPARAM");
            return true;
        }
    }

    // 3. CFGAGVCPARAM 整型字段
    struct IntField {
        const char *dotKey;
        const char *colName;
        qint64 *target;
    };
    const IntField kParamIntFields[] = {
        {"gridPYcId", "GRIDPYCID", &pkg->gridPYcId},
        {"gridQYcId", "GRIDQYCID", &pkg->gridQYcId},
        {"gridVYcId", "GRIDVYCID", &pkg->gridVYcId},
        {"gridFreqYcId", "GRIDFREQYCID", &pkg->gridFreqYcId},
        {"gridBreakerYxId", "GRIDBREAKERYXID", &pkg->gridBreakerYxId},
        {"emergencyStopYxId", "EMERGENCYSTOPYXID", &pkg->emergencyStopYxId},
        {"bayWfLockYxId", "BAYWFLOCKYXID", &pkg->bayWfLockYxId},
        {"dataBeatTimeoutMs", "DATABEATTIMEOUTMS", &pkg->dataBeatTimeoutMs},
        {"sampleMaxAgeMs", "SAMPLEMAXAGEMS", &pkg->sampleMaxAgeMs},
        {"setpointTtlMs", "SETPOINTTTLMS", &pkg->setpointTtlMs},
        {"pfr.externalActiveYxId", "PFREXTERNALACTIVEYXID", &pkg->pfr.externalActiveYxId},
    };
    for (int i = 0; i < static_cast<int>(sizeof(kParamIntFields) / sizeof(kParamIntFields[0]));
         ++i) {
        if (keyMatches(k, kParamIntFields[i].dotKey, kParamIntFields[i].colName)) {
            qint64 num = 0;
            if (!parseInt64Text(v, &num)) {
                return fail(error, QStringLiteral("%1 须为整数").arg(fieldKey));
            }
            *beforeOut = QString::number(*kParamIntFields[i].target);
            *kParamIntFields[i].target = num;
            *afterOut = QString::number(num);
            *targetTableOut = QStringLiteral("CFGAGVCPARAM");
            return true;
        }
    }

    struct PeriodField {
        const char *dotKey;
        const char *colName;
        int *target;
    };
    const PeriodField kPeriodFields[] = {
        {"agc.periodMs", "AGCPERIODMS", &pkg->agc.periodMs},
        {"avc.periodMs", "AVCPERIODMS", &pkg->avc.periodMs},
        {"pfr.softwarePeriodMs", "PFRSOFTWAREPERIODMS", &pkg->pfr.softwarePeriodMs},
    };
    for (int i = 0; i < static_cast<int>(sizeof(kPeriodFields) / sizeof(kPeriodFields[0])); ++i) {
        if (keyMatches(k, kPeriodFields[i].dotKey, kPeriodFields[i].colName)) {
            qint64 num = 0;
            if (!parseInt64Text(v, &num) || num <= 0 || num > 3600000) {
                return fail(error, QStringLiteral("%1 须为 1~3600000 的整数").arg(fieldKey));
            }
            *beforeOut = QString::number(*kPeriodFields[i].target);
            *kPeriodFields[i].target = static_cast<int>(num);
            *afterOut = QString::number(num);
            *targetTableOut = QStringLiteral("CFGAGVCPARAM");
            return true;
        }
    }

    // 4. CFGAGVCPARAM 浮点字段
    struct DoubleField {
        const char *dotKey;
        const char *colName;
        double *target;
    };
    const DoubleField kParamDoubleFields[] = {
        {"agc.scheduleTargetMw", "AGCSCHEDULETARGETMW", &pkg->agc.scheduleTargetMw},
        {"agc.pMinStationMw", "AGCPMINSTATIONMW", &pkg->agc.pMinStationMw},
        {"agc.pMaxStationMw", "AGCPMAXSTATIONMW", &pkg->agc.pMaxStationMw},
        {"agc.deadbandMw", "AGCDEADBANDMW", &pkg->agc.deadbandMw},
        {"agc.rampMwPerMin", "AGCRAMPMWPERMIN", &pkg->agc.rampMwPerMin},
        {"agc.kp", "AGCKP", &pkg->agc.kp},
        {"agc.ki", "AGCKI", &pkg->agc.ki},
        {"agc.integralLimitMw", "AGCINTEGRALLIMITMW", &pkg->agc.integralLimitMw},
        {"avc.targetVoltageKv", "AVCTARGETVOLTAGEKV", &pkg->avc.targetVoltageKv},
        {"avc.targetReactiveMvar", "AVCTARGETREACTIVEMVAR", &pkg->avc.targetReactiveMvar},
        {"avc.targetPowerFactor", "AVCTARGETPOWERFACTOR", &pkg->avc.targetPowerFactor},
        {"avc.vMinKv", "AVCVMINKV", &pkg->avc.vMinKv},
        {"avc.vMaxKv", "AVCVMAXKV", &pkg->avc.vMaxKv},
        {"avc.vEmergLowKv", "AVCVEMERGLOWKV", &pkg->avc.vEmergLowKv},
        {"avc.vEmergHighKv", "AVCVEMERGHIGHKV", &pkg->avc.vEmergHighKv},
        {"avc.qMinStationMvar", "AVCQMINSTATIONMVAR", &pkg->avc.qMinStationMvar},
        {"avc.qMaxStationMvar", "AVCQMAXSTATIONMVAR", &pkg->avc.qMaxStationMvar},
        {"avc.vDeadbandKv", "AVCVDEADBANDKV", &pkg->avc.vDeadbandKv},
        {"avc.qDeadbandMvar", "AVCQDEADBANDMVAR", &pkg->avc.qDeadbandMvar},
        {"avc.pfDeadband", "AVCPFDEADBAND", &pkg->avc.pfDeadband},
        {"avc.vGainMvarPerKv", "AVCVGAINMVARPERKV", &pkg->avc.vGainMvarPerKv},
        {"avc.kp", "AVCKP", &pkg->avc.kp},
        {"avc.ki", "AVCKI", &pkg->avc.ki},
        {"avc.integralLimitMvar", "AVCINTEGRALLIMITMVAR", &pkg->avc.integralLimitMvar},
        {"avc.svgReserveRatio", "AVCSVGRESERVERATIO", &pkg->avc.svgReserveRatio},
        {"avc.svgTransferStepMvar", "AVCSVGTRANSFERSTEPMVAR", &pkg->avc.svgTransferStepMvar},
        {"pfr.nominalFreqHz", "PFRNOMINALFREQHZ", &pkg->pfr.nominalFreqHz},
        {"pfr.deadbandHz", "PFRDEADBANDHZ", &pkg->pfr.deadbandHz},
        {"pfr.droopRatio", "PFRDROOPRATIO", &pkg->pfr.droopRatio},
        {"pfr.maxDeltaPMw", "PFRMAXDELTAPMW", &pkg->pfr.maxDeltaPMw},
    };
    const int kDoubleFieldCount =
        static_cast<int>(sizeof(kParamDoubleFields) / sizeof(kParamDoubleFields[0]));
    for (int i = 0; i < kDoubleFieldCount; ++i) {
        if (keyMatches(k, kParamDoubleFields[i].dotKey, kParamDoubleFields[i].colName)) {
            double num = 0.0;
            if (!parseDoubleText(v, &num)) {
                return fail(error, QStringLiteral("%1 须为有限实数").arg(fieldKey));
            }
            *beforeOut = QString::number(*kParamDoubleFields[i].target, 'g', 10);
            *kParamDoubleFields[i].target = num;
            *afterOut = QString::number(num, 'g', 10);
            *targetTableOut = QStringLiteral("CFGAGVCPARAM");
            return true;
        }
    }

    // 5. CFGAGVCVIRTUAL 字段
    VirtualPointMap &vp = pkg->virtualPoints;
    const IntField kVirtualFields[] = {
        {"virtual.virtualUnitId", "VIRTUALUNITID", &vp.virtualUnitId},
        {"virtual.agcTargetKind", "AGCTARGETKIND", &vp.agcTargetKind},
        {"virtual.agcTargetCmdId", "AGCTARGETCMDID", &vp.agcTargetCmdId},
        {"virtual.avcTargetKind", "AVCTARGETKIND", &vp.avcTargetKind},
        {"virtual.avcTargetCmdId", "AVCTARGETCMDID", &vp.avcTargetCmdId},
        {"virtual.agcEnableCmdId", "AGCENABLECMDID", &vp.agcEnableCmdId},
        {"virtual.avcEnableCmdId", "AVCENABLECMDID", &vp.avcEnableCmdId},
        {"virtual.debugModeCmdId", "DEBUGMODECMDID", &vp.debugModeCmdId},
        {"virtual.remoteModeCmdId", "REMOTEMODECMDID", &vp.remoteModeCmdId},
        {"virtual.activePTargetYcId", "ACTIVEPTARGETYCID", &vp.activePTargetYcId},
        {"virtual.activeQTargetYcId", "ACTIVEQTARGETYCID", &vp.activeQTargetYcId},
        {"virtual.pCapMaxYcId", "PCAPMAXYCID", &vp.pCapMaxYcId},
        {"virtual.pCapMinYcId", "PCAPMINYCID", &vp.pCapMinYcId},
        {"virtual.qCapMaxYcId", "QCAPMAXYCID", &vp.qCapMaxYcId},
        {"virtual.qCapMinYcId", "QCAPMINYCID", &vp.qCapMinYcId},
        {"virtual.agcIntegralYcId", "AGCINTEGRALYCID", &vp.agcIntegralYcId},
        {"virtual.avcIntegralYcId", "AVCINTEGRALYCID", &vp.avcIntegralYcId},
        {"virtual.agcRampedYcId", "AGCRAMPEDYCID", &vp.agcRampedYcId},
        {"virtual.lockMaskYcId", "LOCKMASKYCID", &vp.lockMaskYcId},
        {"virtual.packageCrcYcId", "PACKAGECRCYCID", &vp.packageCrcYcId},
        {"virtual.agcOnYxId", "AGCONYXID", &vp.agcOnYxId},
        {"virtual.avcOnYxId", "AVCONYXID", &vp.avcOnYxId},
        {"virtual.remoteYxId", "REMOTEYXID", &vp.remoteYxId},
        {"virtual.debugYxId", "DEBUGYXID", &vp.debugYxId},
        {"virtual.lockedYxId", "LOCKEDYXID", &vp.lockedYxId},
    };
    for (int i = 0; i < static_cast<int>(sizeof(kVirtualFields) / sizeof(kVirtualFields[0])); ++i) {
        if (keyMatches(k, kVirtualFields[i].dotKey, kVirtualFields[i].colName)) {
            qint64 num = 0;
            if (!parseInt64Text(v, &num)) {
                return fail(error, QStringLiteral("%1 须为整数").arg(fieldKey));
            }
            *beforeOut = QString::number(*kVirtualFields[i].target);
            *kVirtualFields[i].target = num;
            *afterOut = QString::number(num);
            *targetTableOut = QStringLiteral("CFGAGVCVIRTUAL");
            return true;
        }
    }

    return fail(error, QStringLiteral("未知的 AGVC 配置参数名：%1").arg(fieldKey));
}

}  // namespace

bool Store::loadSystemAgvcOn(db::Database *db, bool *agvcOn, QString *error) {
    if (db == nullptr || !db->isOpen() || agvcOn == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    *agvcOn = false;
    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT \"AGVCON\" FROM \"SYSINFOTABLE\""), QList<DbParam>(),
                       &rows, error)) {
        return false;
    }
    if (!rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
        *agvcOn = (rows.first().first().toInteger(0) != 0);
    }
    return true;
}

bool Store::loadObjects(db::Database *db, QVector<LoadedObject> *out, QString *error) {
    if (db == nullptr || !db->isOpen() || out == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    out->clear();

    QList<DbRow> objRows;
    if (!db->queryRows(
            QStringLiteral("SELECT \"AGVCADJUSTOBJID\", \"AGVCADJUSTOBJNAME\", "
                           "\"AGVCADJUSTOBJTYPE\", \"FILECFGINFOID\", \"FILERUNSTATEID\", "
                           "\"AGCISON\", \"AVCISON\", \"AGVCISDEBUG\", \"AGVCSITEID\" "
                           "FROM \"AGVCADJUSTOBJ\" ORDER BY \"AGVCADJUSTOBJID\""),
            QList<DbParam>(), &objRows, error)) {
        return false;
    }

    for (int i = 0; i < objRows.size(); ++i) {
        const DbRow &row = objRows.at(i);
        if (row.size() < 9) {
            continue;
        }
        const qint64 objectId = row.at(0).toInteger(0);
        const QString dbName = row.at(1).text().trimmed();
        const qint64 objType = row.at(2).toInteger(AdjustObjRenewableAgvc);
        const qint64 cfgFileId = row.at(3).toInteger(0);
        const qint64 runStateFileId = row.at(4).toInteger(0);
        const bool agcOn = (row.at(5).toInteger(0) != 0);
        const bool avcOn = (row.at(6).toInteger(0) != 0);
        const bool debugMode = (row.at(7).toInteger(0) != 0);
        const qint64 siteId = row.at(8).toInteger(-1);

        LoadedObject loaded;
        bool foundRelational = false;
        if (!loadRelationalObject(db, objectId, &loaded.package, &foundRelational, error)) {
            return false;
        }

        if (foundRelational) {
            loaded.loadedFromRelational = true;
            loaded.package.objectId = objectId;
            loaded.package.objectName =
                dbName.isEmpty() ? QStringLiteral("AGVC_%1").arg(objectId) : dbName;
            loaded.package.objectType =
                objType > 0 ? objType : static_cast<qint64>(AdjustObjRenewableAgvc);
            loaded.package.siteId = siteId;
            loaded.package.agc.enabled = agcOn;
            loaded.package.avc.enabled = avcOn;
            loaded.package.debugMode = debugMode;
            loaded.package.crc32 =
                PackageCodec::computePackageCrc32(loaded.package, &loaded.package.sha256);
            loaded.package.siteKeyProtected = false;
        } else {
            if (cfgFileId <= 0) {
                continue;
            }
            if (!loadLegacyBlobObject(db, objectId, cfgFileId, &loaded.package, error)) {
                return false;
            }
            loaded.loadedFromRelational = false;
            loaded.package.objectId = objectId;
            if (!dbName.isEmpty()) {
                loaded.package.objectName = dbName;
            }
            if (objType > 0) {
                loaded.package.objectType = objType;
            }
            loaded.package.siteId = siteId;
            loaded.package.agc.enabled = agcOn;
            loaded.package.avc.enabled = avcOn;
            loaded.package.debugMode = debugMode;
            loaded.package.crc32 =
                PackageCodec::computePackageCrc32(loaded.package, &loaded.package.sha256);
        }

        loaded.agcOn = agcOn;
        loaded.avcOn = avcOn;
        loaded.debugMode = debugMode;
        loaded.fileCfgInfoId = cfgFileId;
        loaded.fileRunStateId = runStateFileId;

        if (runStateFileId > 0) {
            QList<DbRow> stateRows;
            QList<DbParam> stateParams;
            stateParams << DbParam::integerParam(runStateFileId);
            QString stateErr;
            if (db->queryRows(QStringLiteral("SELECT \"FILETYPE\", \"FILECONTENT\" "
                                             "FROM \"FILECONF\" WHERE \"FILEID\" = ?"),
                              stateParams, &stateRows, &stateErr)
                && !stateRows.isEmpty() && stateRows.first().size() >= 2
                && stateRows.first().at(0).toInteger(0) == kFileTypeRunState) {
                const QByteArray snapBlob = stateRows.first().at(1).bytes();
                RuntimeSnapshot snap;
                if (!snapBlob.isEmpty()
                    && PackageCodec::decodeRuntimeSnapshot(snapBlob, &snap, &stateErr)
                    && snap.objectId == objectId) {
                    loaded.hasSnapshot = true;
                    loaded.snapshot = snap;
                }
            }
        }

        out->push_back(loaded);
    }

    return true;
}

bool Store::loadObjectById(db::Database *db, qint64 objectId, ObjectPackage *out,
                               QString *error) {
    if (out == nullptr) {
        return fail(error, QStringLiteral("输出参数为空"));
    }
    QVector<LoadedObject> all;
    if (!loadObjects(db, &all, error)) {
        return false;
    }
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).package.objectId == objectId) {
            *out = all.at(i).package;
            return true;
        }
    }
    return fail(error, QStringLiteral("未找到调节对象 AGVCADJUSTOBJID=%1").arg(objectId));
}

bool Store::loadLegacyPackageByFileId(db::Database *db, qint64 objectId, qint64 fileCfgInfoId,
                                      ObjectPackage *out, QString *error) {
    if (db == nullptr || !db->isOpen() || out == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    if (objectId <= 0 || fileCfgInfoId <= 0) {
        return fail(error, QStringLiteral("调节对象编号或策略文件编号无效"));
    }
    return loadLegacyBlobObject(db, objectId, fileCfgInfoId, out, error);
}

bool Store::publishPackage(db::Database *db, const ObjectPackage &pkg,
                               const QString &operatorName, qint64 *configVersionOut,
                               QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (pkg.objectId <= 0) {
        return fail(error, QStringLiteral("AGVCADJUSTOBJID 必须为正整数"));
    }
    if (!validateAgainstDb(db, pkg, error)) {
        return false;
    }

    QByteArray encoded;
    quint32 crc32 = 0;
    QString sha256;
    if (!PackageCodec::encodePackage(pkg, &encoded, &crc32, &sha256, error)) {
        return false;
    }

    const QString user = operatorName.trimmed().isEmpty()
                             ? QStringLiteral("agvc_admin")
                             : truncateChars(operatorName.trimmed(), 80);
    const db::SqlDialect dialect = db->dialect();
    const QDateTime nowDt = wholeSecondUtc(0);
    const QString fileName = QStringLiteral("agvc_obj_%1.arpctl").arg(pkg.objectId);

    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    // 1. 同步写入加密镜像至 FILECONF(21)，兼容离线审计与旧版读取。
    QList<DbRow> objRows;
    QList<DbParam> objParams;
    objParams << DbParam::integerParam(pkg.objectId);
    if (!db->queryRows(QStringLiteral("SELECT \"FILECFGINFOID\" FROM \"AGVCADJUSTOBJ\" "
                                      "WHERE \"AGVCADJUSTOBJID\" = ?"),
                       objParams, &objRows, error)) {
        return false;
    }
    const bool objExists = !objRows.isEmpty();
    qint64 fileCfgId = (objExists && !objRows.first().isEmpty())
                           ? objRows.first().at(0).toInteger(0)
                           : 0;

    bool fileRowExists = false;
    if (fileCfgId > 0) {
        if (!rowExistsById(db, QStringLiteral("FILECONF"), QStringLiteral("FILEID"), fileCfgId,
                           &fileRowExists, error)) {
            return false;
        }
    }
    if (!fileRowExists) {
        if (fileCfgId <= 0 && !allocateFileId(db, &fileCfgId, error)) {
            return false;
        }
        QList<DbParam> insFile;
        insFile << DbParam::integerParam(fileCfgId) << DbParam::integerParam(1)
                << DbParam::integerParam(kFileTypePackage) << DbParam::text(fileName)
                << DbParam::bytes(encoded) << db::SqlDialect::dateParam(nowDt);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"FILECONF\" (\"FILEID\", \"FILEVERSION\", "
                               "\"FILETYPE\", \"FILENAME\", \"FILECONTENT\", \"LASTMODIFYTIME\") "
                               "VALUES (?, ?, ?, ?, ?, %1)")
                    .arg(dialect.dateSlot()),
                insFile, error)) {
            return false;
        }
    } else {
        QList<DbParam> updFile;
        updFile << DbParam::integerParam(kFileTypePackage) << DbParam::text(fileName)
                << DbParam::bytes(encoded) << db::SqlDialect::dateParam(nowDt)
                << DbParam::integerParam(fileCfgId);
        if (!db->execParams(
                QStringLiteral("UPDATE \"FILECONF\" SET \"FILEVERSION\" = "
                               "COALESCE(\"FILEVERSION\", 0) + 1, \"FILETYPE\" = ?, "
                               "\"FILENAME\" = ?, \"FILECONTENT\" = ?, \"LASTMODIFYTIME\" = %1 "
                               "WHERE \"FILEID\" = ?")
                    .arg(dialect.dateSlot()),
                updFile, error)) {
            return false;
        }
    }

    // 2. 插入或更新 AGVCADJUSTOBJ。
    const QString objName = pkg.objectName.trimmed().isEmpty()
                                ? QStringLiteral("AGVC_%1").arg(pkg.objectId)
                                : truncateChars(pkg.objectName.trimmed(), 128);
    const qint64 effectiveType =
        pkg.objectType > 0 ? pkg.objectType : static_cast<qint64>(AdjustObjRenewableAgvc);
    if (!objExists) {
        QList<DbParam> insObj;
        insObj << DbParam::integerParam(pkg.objectId) << DbParam::text(objName)
               << DbParam::integerParam(effectiveType) << DbParam::integerParam(fileCfgId)
               << DbParam::integerParam(pkg.agc.enabled ? 1 : 0)
               << DbParam::integerParam(pkg.avc.enabled ? 1 : 0)
               << DbParam::integerParam(pkg.debugMode ? 1 : 0)
               << DbParam::integerParam(pkg.siteId);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"AGVCADJUSTOBJ\" (\"AGVCADJUSTOBJID\", "
                               "\"AGVCADJUSTOBJNAME\", \"AGVCADJUSTOBJTYPE\", \"FILECFGINFOID\", "
                               "\"AGCISON\", \"AVCISON\", \"AGVCISDEBUG\", \"AGVCSITEID\") "
                               "VALUES (?, ?, ?, ?, ?, ?, ?, ?)"),
                insObj, error)) {
            return false;
        }
    } else {
        QList<DbParam> updObj;
        updObj << DbParam::text(objName) << DbParam::integerParam(effectiveType)
               << DbParam::integerParam(fileCfgId)
               << DbParam::integerParam(pkg.agc.enabled ? 1 : 0)
               << DbParam::integerParam(pkg.avc.enabled ? 1 : 0)
               << DbParam::integerParam(pkg.debugMode ? 1 : 0)
               << DbParam::integerParam(pkg.siteId) << DbParam::integerParam(pkg.objectId);
        if (!db->execParams(
                QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGVCADJUSTOBJNAME\" = ?, "
                               "\"AGVCADJUSTOBJTYPE\" = ?, \"FILECFGINFOID\" = ?, "
                               "\"AGCISON\" = ?, \"AVCISON\" = ?, \"AGVCISDEBUG\" = ?, "
                               "\"AGVCSITEID\" = ? WHERE \"AGVCADJUSTOBJID\" = ?"),
                updObj, error)) {
            return false;
        }
    }

    // 3. 写入主关系配置表：CFGAGVCPARAM + CFGAGVCVIRTUAL + CFGAGVCUNIT。
    bool paramExisted = false;
    bool virtualExisted = false;
    QVector<operate::OnlineModifyChange> unitChanges;
    if (!upsertParamRow(db, pkg, &paramExisted, error)
        || !upsertVirtualRow(db, pkg.objectId, pkg.virtualPoints, &virtualExisted, error)
        || !syncObjectUnits(db, pkg.objectId, pkg.units, &unitChanges, error)) {
        return false;
    }

    // 4. 归档策略发布快照至 HTAGVCFILE（HTAGVCFILETYPE = 1），避免同秒主键撞号。
    qint64 maxHistId = 0;
    if (!queryMaxId(db, QStringLiteral("SELECT MAX(\"ID\") FROM \"HTAGVCFILE\""), &maxHistId,
                    error)) {
        return false;
    }
    QDateTime snapDt = nowDt;
    for (int attempt = 0; attempt < 32; ++attempt) {
        QList<DbRow> dupRows;
        QList<DbParam> dupParams;
        dupParams << DbParam::integerParam(pkg.objectId) << db::SqlDialect::dateParam(snapDt)
                  << DbParam::integerParam(kHtAgvcFileSnapshot);
        if (!db->queryRows(
                QStringLiteral("SELECT \"ID\" FROM \"HTAGVCFILE\" WHERE \"AGVCADJUSTOBJID\" = ? "
                               "AND \"HTAGVCFILEDATE\" = %1 AND \"HTAGVCFILETYPE\" = ?")
                    .arg(dialect.dateSlot()),
                dupParams, &dupRows, error)) {
            return false;
        }
        if (dupRows.isEmpty()) {
            break;
        }
        snapDt = snapDt.addSecs(1);
    }

    const QString histFileName = truncateChars(
        QStringLiteral("agvc_%1_%2.arpctl")
            .arg(pkg.objectId)
            .arg(QString::number(crc32, 16).rightJustified(8, QLatin1Char('0'))),
        128);
    QList<DbParam> insHist;
    insHist << DbParam::integerParam(pkg.objectId) << db::SqlDialect::dateParam(snapDt)
            << DbParam::integerParam(kHtAgvcFileSnapshot) << DbParam::text(histFileName)
            << DbParam::bytes(encoded) << DbParam::integerParam(maxHistId + 1);
    if (!db->execParams(
            QStringLiteral("INSERT INTO \"HTAGVCFILE\" (\"AGVCADJUSTOBJID\", \"HTAGVCFILEDATE\", "
                           "\"HTAGVCFILETYPE\", \"HTAGVCFILENAME\", \"HTAGVCFILECONTENT\", \"ID\") "
                           "VALUES (?, %1, ?, ?, ?, ?)")
                .arg(dialect.dateSlot()),
            insHist, error)) {
        return false;
    }

    // 5. 同事务写在线改库版本日志（触发 configStamp 通知控制进程无扰热重载）。
    operate::OnlineModifyRequest modReq;
    modReq.summary = truncateChars(
        QStringLiteral("发布 AGVC 策略 obj=%1 crc=%2")
            .arg(pkg.objectId)
            .arg(QString::number(crc32, 16).rightJustified(8, QLatin1Char('0'))),
        80);
    modReq.modifyUser = user;
    modReq.saveUser = user;
    modReq.source = operate::OnlineModifySourceDbConfig;
    modReq.changes.push_back(fileRowExists
                                 ? operate::OnlineModifyChange::update(QStringLiteral("FILECONF"),
                                                                       fileCfgId)
                                 : operate::OnlineModifyChange::insert(QStringLiteral("FILECONF"),
                                                                       fileCfgId));
    modReq.changes.push_back(objExists ? operate::OnlineModifyChange::update(
                                             QStringLiteral("AGVCADJUSTOBJ"), pkg.objectId)
                                       : operate::OnlineModifyChange::insert(
                                             QStringLiteral("AGVCADJUSTOBJ"), pkg.objectId));
    modReq.changes.push_back(paramExisted ? operate::OnlineModifyChange::update(
                                                QStringLiteral("CFGAGVCPARAM"), pkg.objectId)
                                          : operate::OnlineModifyChange::insert(
                                                QStringLiteral("CFGAGVCPARAM"), pkg.objectId));
    modReq.changes.push_back(virtualExisted ? operate::OnlineModifyChange::update(
                                                  QStringLiteral("CFGAGVCVIRTUAL"), pkg.objectId)
                                            : operate::OnlineModifyChange::insert(
                                                  QStringLiteral("CFGAGVCVIRTUAL"), pkg.objectId));
    for (int i = 0; i < unitChanges.size(); ++i) {
        modReq.changes.push_back(unitChanges.at(i));
    }

    operate::OnlineModifyLog modLog(db);
    if (!modLog.commit(modReq, configVersionOut, error)) {
        return false;
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

bool Store::updateParamField(db::Database *db, qint64 objectId, const QString &fieldKey,
                                 const QString &valueText, const QString &operatorName,
                                 qint64 *configVersionOut, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (objectId <= 0) {
        return fail(error, QStringLiteral("AGVCADJUSTOBJID 必须为正整数"));
    }

    ObjectPackage pkg;
    if (!loadObjectById(db, objectId, &pkg, error)) {
        return false;
    }

    ObjectPackage updated = pkg;
    QString targetTable;
    QString beforeVal;
    QString afterVal;
    if (!applyParamField(&updated, fieldKey, valueText, &targetTable, &beforeVal, &afterVal,
                         error)) {
        return false;
    }
    if (!validateAgainstDb(db, updated, error)) {
        return false;
    }

    const QString user = operatorName.trimmed().isEmpty()
                             ? QStringLiteral("agvc_admin")
                             : truncateChars(operatorName.trimmed(), 80);

    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    QVector<operate::OnlineModifyChange> changes;
    if (!ensureRelationalMaterialized(db, pkg, &changes, error)) {
        return false;
    }

    if (targetTable == QLatin1String("AGVCADJUSTOBJ")) {
        QList<DbParam> upd;
        upd << DbParam::text(updated.objectName)
            << DbParam::integerParam(updated.objectType)
            << DbParam::integerParam(updated.agc.enabled ? 1 : 0)
            << DbParam::integerParam(updated.avc.enabled ? 1 : 0)
            << DbParam::integerParam(updated.debugMode ? 1 : 0)
            << DbParam::integerParam(updated.siteId)
            << DbParam::integerParam(objectId);
        if (!db->execParams(
                QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGVCADJUSTOBJNAME\" = ?, "
                               "\"AGVCADJUSTOBJTYPE\" = ?, \"AGCISON\" = ?, \"AVCISON\" = ?, "
                               "\"AGVCISDEBUG\" = ?, \"AGVCSITEID\" = ? "
                               "WHERE \"AGVCADJUSTOBJID\" = ?"),
                upd, error)) {
            return false;
        }
    } else if (targetTable == QLatin1String("CFGAGVCPARAM")) {
        if (!upsertParamRow(db, updated, nullptr, error)) {
            return false;
        }
    } else {
        if (!upsertVirtualRow(db, objectId, updated.virtualPoints, nullptr, error)) {
            return false;
        }
    }

    operate::OnlineModifyChange mainChange =
        operate::OnlineModifyChange::update(targetTable, objectId);
    mainChange.contentBefore =
        truncateChars(QStringLiteral("%1=%2").arg(fieldKey.trimmed(), beforeVal), 1024);
    mainChange.contentAfter =
        truncateChars(QStringLiteral("%1=%2").arg(fieldKey.trimmed(), afterVal), 1024);
    changes.push_back(mainChange);

    operate::OnlineModifyRequest modReq;
    modReq.summary = truncateChars(
        QStringLiteral("修改 AGVC 参数 obj=%1 %2=%3")
            .arg(objectId)
            .arg(fieldKey.trimmed(), afterVal),
        80);
    modReq.modifyUser = user;
    modReq.saveUser = user;
    modReq.source = operate::OnlineModifySourceDbConfig;
    modReq.changes = changes;

    operate::OnlineModifyLog modLog(db);
    if (!modLog.commit(modReq, configVersionOut, error)) {
        return false;
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

bool Store::upsertUnit(db::Database *db, qint64 objectId, const UnitConfig &unit,
                           const QString &operatorName, qint64 *configVersionOut, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (objectId <= 0 || unit.unitId <= 0) {
        return fail(error, QStringLiteral("调节对象编号和机组编号必须为正整数"));
    }

    ObjectPackage pkg;
    if (!loadObjectById(db, objectId, &pkg, error)) {
        return false;
    }

    ObjectPackage updated = pkg;
    bool replaced = false;
    for (int i = 0; i < updated.units.size(); ++i) {
        if (updated.units.at(i).unitId == unit.unitId) {
            updated.units[i] = unit;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        updated.units.push_back(unit);
    }
    if (!validateAgainstDb(db, updated, error)) {
        return false;
    }

    const QString user = operatorName.trimmed().isEmpty()
                             ? QStringLiteral("agvc_admin")
                             : truncateChars(operatorName.trimmed(), 80);

    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    QVector<operate::OnlineModifyChange> changes;
    if (!ensureRelationalMaterialized(db, pkg, &changes, error)) {
        return false;
    }

    qint64 rowId = 0;
    bool wasUpdate = false;
    if (!upsertSingleUnitRow(db, objectId, -1, unit, &rowId, &wasUpdate, error)) {
        return false;
    }
    changes.push_back(
        wasUpdate ? operate::OnlineModifyChange::update(QStringLiteral("CFGAGVCUNIT"), rowId)
                  : operate::OnlineModifyChange::insert(QStringLiteral("CFGAGVCUNIT"), rowId));

    operate::OnlineModifyRequest modReq;
    modReq.summary = truncateChars(
        QStringLiteral("%1 AGVC 机组 obj=%2 unit=%3")
            .arg(wasUpdate ? QStringLiteral("更新") : QStringLiteral("新增"))
            .arg(objectId)
            .arg(unit.unitId),
        80);
    modReq.modifyUser = user;
    modReq.saveUser = user;
    modReq.source = operate::OnlineModifySourceDbConfig;
    modReq.changes = changes;

    operate::OnlineModifyLog modLog(db);
    if (!modLog.commit(modReq, configVersionOut, error)) {
        return false;
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

bool Store::deleteUnit(db::Database *db, qint64 objectId, qint64 unitId,
                           const QString &operatorName, qint64 *configVersionOut, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (objectId <= 0 || unitId <= 0) {
        return fail(error, QStringLiteral("调节对象编号和机组编号必须为正整数"));
    }

    ObjectPackage pkg;
    if (!loadObjectById(db, objectId, &pkg, error)) {
        return false;
    }

    ObjectPackage updated = pkg;
    int removeIdx = -1;
    for (int i = 0; i < updated.units.size(); ++i) {
        if (updated.units.at(i).unitId == unitId) {
            removeIdx = i;
            break;
        }
    }
    if (removeIdx < 0) {
        return fail(error, QStringLiteral("调节对象 %1 中不存在机组 UNITID=%2")
                               .arg(objectId)
                               .arg(unitId));
    }
    updated.units.remove(removeIdx);
    if (!validateAgainstDb(db, updated, error)) {
        return false;
    }

    const QString user = operatorName.trimmed().isEmpty()
                             ? QStringLiteral("agvc_admin")
                             : truncateChars(operatorName.trimmed(), 80);

    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    QVector<operate::OnlineModifyChange> changes;
    if (!ensureRelationalMaterialized(db, pkg, &changes, error)) {
        return false;
    }

    QList<DbRow> rows;
    QList<DbParam> qParams;
    qParams << DbParam::integerParam(objectId) << DbParam::integerParam(unitId);
    if (!db->queryRows(QStringLiteral("SELECT \"ID\" FROM \"CFGAGVCUNIT\" "
                                      "WHERE \"AGVCADJUSTOBJID\" = ? AND \"UNITID\" = ?"),
                       qParams, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const qint64 rowId = rows.at(i).at(0).toInteger(0);
        QList<DbParam> delP;
        delP << DbParam::integerParam(rowId);
        if (!db->execParams(QStringLiteral("DELETE FROM \"CFGAGVCUNIT\" WHERE \"ID\" = ?"), delP,
                            error)) {
            return false;
        }
        changes.push_back(
            operate::OnlineModifyChange::remove(QStringLiteral("CFGAGVCUNIT"), rowId));
    }

    operate::OnlineModifyRequest modReq;
    modReq.summary = truncateChars(
        QStringLiteral("删除 AGVC 机组 obj=%1 unit=%2").arg(objectId).arg(unitId), 80);
    modReq.modifyUser = user;
    modReq.saveUser = user;
    modReq.source = operate::OnlineModifySourceDbConfig;
    modReq.changes = changes;

    operate::OnlineModifyLog modLog(db);
    if (!modLog.commit(modReq, configVersionOut, error)) {
        return false;
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

bool Store::saveRuntimeSnapshot(db::Database *db, qint64 objectId, const RuntimeSnapshot &snap,
                                    QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (objectId <= 0) {
        return fail(error, QStringLiteral("无效的 AGVCADJUSTOBJID"));
    }

    QByteArray encoded;
    if (!PackageCodec::encodeRuntimeSnapshot(snap, &encoded, error)) {
        return false;
    }

    const db::SqlDialect dialect = db->dialect();
    const QDateTime nowDt = wholeSecondUtc(snap.savedAtUtcMs);
    const QString fileName = QStringLiteral("agvc_runstate_%1.arprst").arg(objectId);

    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    QList<DbRow> objRows;
    QList<DbParam> objParams;
    objParams << DbParam::integerParam(objectId);
    if (!db->queryRows(QStringLiteral("SELECT \"FILERUNSTATEID\" FROM \"AGVCADJUSTOBJ\" "
                                      "WHERE \"AGVCADJUSTOBJID\" = ?"),
                       objParams, &objRows, error)) {
        return false;
    }
    if (objRows.isEmpty()) {
        return fail(error, QStringLiteral("调节对象 %1 不存在").arg(objectId));
    }
    qint64 stateFileId = objRows.first().at(0).toInteger(0);

    bool fileRowExists = false;
    if (stateFileId > 0) {
        if (!rowExistsById(db, QStringLiteral("FILECONF"), QStringLiteral("FILEID"), stateFileId,
                           &fileRowExists, error)) {
            return false;
        }
    }

    // 冷启动运行态快照只直写 FILECONF(22) 与 AGVCADJUSTOBJ.FILERUNSTATEID，绝不写 CFGMODIFYINDEXLOG。
    if (!fileRowExists) {
        if (stateFileId <= 0 && !allocateFileId(db, &stateFileId, error)) {
            return false;
        }
        QList<DbParam> insFile;
        insFile << DbParam::integerParam(stateFileId) << DbParam::integerParam(1)
                << DbParam::integerParam(kFileTypeRunState) << DbParam::text(fileName)
                << DbParam::bytes(encoded) << db::SqlDialect::dateParam(nowDt);
        if (!db->execParams(
                QStringLiteral("INSERT INTO \"FILECONF\" (\"FILEID\", \"FILEVERSION\", "
                               "\"FILETYPE\", \"FILENAME\", \"FILECONTENT\", \"LASTMODIFYTIME\") "
                               "VALUES (?, ?, ?, ?, ?, %1)")
                    .arg(dialect.dateSlot()),
                insFile, error)) {
            return false;
        }
        QList<DbParam> updObj;
        updObj << DbParam::integerParam(stateFileId) << DbParam::integerParam(objectId);
        if (!db->execParams(QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"FILERUNSTATEID\" = ? "
                                           "WHERE \"AGVCADJUSTOBJID\" = ?"),
                            updObj, error)) {
            return false;
        }
    } else {
        QList<DbParam> updFile;
        updFile << DbParam::integerParam(kFileTypeRunState) << DbParam::text(fileName)
                << DbParam::bytes(encoded) << db::SqlDialect::dateParam(nowDt)
                << DbParam::integerParam(stateFileId);
        if (!db->execParams(
                QStringLiteral("UPDATE \"FILECONF\" SET \"FILEVERSION\" = "
                               "COALESCE(\"FILEVERSION\", 0) + 1, \"FILETYPE\" = ?, "
                               "\"FILENAME\" = ?, \"FILECONTENT\" = ?, \"LASTMODIFYTIME\" = %1 "
                               "WHERE \"FILEID\" = ?")
                    .arg(dialect.dateSlot()),
                updFile, error)) {
            return false;
        }
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

bool Store::updateObjectFlags(db::Database *db, qint64 objectId, bool agcOn, bool avcOn,
                                  bool debugMode, QString *error) {
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    QList<DbParam> params;
    params << DbParam::integerParam(agcOn ? 1 : 0) << DbParam::integerParam(avcOn ? 1 : 0)
           << DbParam::integerParam(debugMode ? 1 : 0) << DbParam::integerParam(objectId);
    return db->execParams(
        QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGCISON\" = ?, \"AVCISON\" = ?, "
                       "\"AGVCISDEBUG\" = ? WHERE \"AGVCADJUSTOBJID\" = ?"),
        params, error);
}

bool Store::loadValidationCatalog(db::Database *db, ValidationCatalog *catalog,
                                      QString *error) {
    if (db == nullptr || !db->isOpen() || catalog == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    *catalog = ValidationCatalog();

    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT \"YCSIGNALID\", \"CALCID\" FROM \"RTANALOG\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 2) {
            continue;
        }
        const qint64 id = rows.at(i).at(0).toInteger(0);
        const qint64 calcId = rows.at(i).at(1).toInteger(0);
        catalog->analogIds.push_back(id);
        if (calcId > 0) {
            catalog->calcAnalogIds.push_back(id);
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"YXSIGNALID\", \"CALCID\" FROM \"RTDIGITAL\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 2) {
            continue;
        }
        const qint64 id = rows.at(i).at(0).toInteger(0);
        const qint64 calcId = rows.at(i).at(1).toInteger(0);
        catalog->digitalIds.push_back(id);
        if (calcId > 0) {
            catalog->calcDigitalIds.push_back(id);
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"YSSIGNALID\" FROM \"ARPSET\""), QList<DbParam>(),
                       &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows.at(i).isEmpty()) {
            catalog->arpSetIds.push_back(rows.at(i).at(0).toInteger(0));
        }
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"CTRLSIGNALID\", \"CONTROLTYPE\" FROM \"RTCONTROL\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 2) {
            continue;
        }
        catalog->controlIds.push_back(rows.at(i).at(0).toInteger(0));
        catalog->controlTypes.push_back(rows.at(i).at(1).toInteger(0));
    }

    catalog->populated = true;
    return true;
}

bool Store::loadActiveSignBlocks(db::Database *db, ActiveSignBlocks *blocks, QString *error) {
    if (db == nullptr || !db->isOpen() || blocks == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    blocks->equipIds.clear();
    blocks->bayIds.clear();
    blocks->siteIds.clear();
    blocks->equipToBay.clear();
    blocks->bayToSite.clear();

    QHash<qint64, QPair<qint64, qint64> > models;  // signId -> (banObject, banType)
    QList<DbRow> rows;
    if (!db->queryRows(
            QStringLiteral("SELECT \"SIGNID\", \"BANOBJECT\", \"BANTYPE\" FROM \"CFGSIGNMODEL\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 3) {
            continue;
        }
        models.insert(rows.at(i).at(0).toInteger(0),
                      qMakePair(rows.at(i).at(1).toInteger(0), rows.at(i).at(2).toInteger(0)));
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"EQUIPID\", \"BAYID\" FROM \"CFGEQUIP\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            blocks->equipToBay.insert(rows.at(i).at(0).toInteger(0),
                                      rows.at(i).at(1).toInteger(0));
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"BAYID\", \"SITEID\" FROM \"CFGBAY\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            blocks->bayToSite.insert(rows.at(i).at(0).toInteger(0),
                                     rows.at(i).at(1).toInteger(0));
        }
    }

    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"MODELID\", \"EQUIPID\" FROM \"HISSIGNDATA\" "
                                      "WHERE \"SIGNONLINE\" <> 0 AND \"OVERTIME\" IS NULL"),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 2) {
            continue;
        }
        const qint64 modelId = rows.at(i).at(0).toInteger(0);
        const qint64 equipId = rows.at(i).at(1).toInteger(0);
        if (!models.contains(modelId)) {
            // 缺失牌模板时 fail-closed 保守封锁该设备，严禁跳过放行。
            if (equipId > 0) {
                blocks->equipIds.insert(equipId);
            }
            continue;
        }
        const QPair<qint64, qint64> rule = models.value(modelId);
        const qint64 banObject = rule.first;
        const qint64 banType = rule.second;
        if (banType == scada::sign_ban_type::None) {
            continue;
        }
        if (banObject == scada::sign_ban_object::Equip) {
            if (equipId > 0) {
                blocks->equipIds.insert(equipId);
            }
        } else if (banObject == scada::sign_ban_object::Bay) {
            const qint64 bayId = blocks->equipToBay.value(equipId, 0);
            if (bayId > 0) {
                blocks->bayIds.insert(bayId);
            }
            if (equipId > 0) {
                // 同时封锁挂牌设备本身，查无 bayId 时亦保持 fail-closed。
                blocks->equipIds.insert(equipId);
            }
        } else if (banObject == scada::sign_ban_object::Site) {
            const qint64 bayId = blocks->equipToBay.value(equipId, 0);
            const qint64 siteId = blocks->bayToSite.value(bayId, 0);
            if (siteId > 0) {
                blocks->siteIds.insert(siteId);
            } else if (bayId > 0) {
                blocks->bayIds.insert(bayId);
            }
            if (equipId > 0) {
                // 查无 bayId/siteId 时保守降级封锁该设备。
                blocks->equipIds.insert(equipId);
            }
        } else {
            // 未知 BANOBJECT 保守封锁该设备，严禁静默放行。
            if (equipId > 0) {
                blocks->equipIds.insert(equipId);
            }
        }
    }

    return true;
}

bool Store::appendVqcLogs(db::Database *db, const QVector<VqcLogEntry> &entries,
                              QString *error) {
    if (entries.isEmpty()) {
        return true;
    }
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }

    QMutexLocker locker(&vqcSeqMutex());
    const db::SqlDialect dialect = db->dialect();
    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    const int maxAttempts = transactional ? 8 : 1;

    const QString insertSql =
        QStringLiteral("INSERT INTO \"HTVQCLOG\" ("
                       "\"LOCALID\", \"REMOTEID\", \"ACTTIME\", \"SITEID\", \"SITENAME\", "
                       "\"ACTDEVICEID\", \"ACTDEVICENAME\", \"TFUNITNAME\", \"ADJUSTSITE\", "
                       "\"RECTYPE\", \"ACTTACTIC\", \"ACTRESULT\", \"ACTSET\", "
                       "\"ACTINFOBEFORE\", \"ACTINFOAFTER\", \"ORIGSTATION\", \"OPERATORNAME\", "
                       "\"SUPERVISORNAME\", \"FLAGACK\", \"ACKPERSON\") "
                       "VALUES (?, 0, %1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?)")
            .arg(dialect.dateSlot());

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        QString attemptErr;
        db::Transaction tx(db);
        if (transactional && !tx.begin(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        // 1. 事务内先原地 UPDATE HTLOCALID.VQCID 抢占写锁（防与 seqctrl 并发撞 HTVQCLOG 主键），严禁改其他列。
        if (!db->exec(QStringLiteral("UPDATE \"HTLOCALID\" SET \"VQCID\" = \"VQCID\""),
                      &attemptErr)) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        QList<DbRow> localRows;
        if (!db->queryRows(QStringLiteral("SELECT \"VQCID\" FROM \"HTLOCALID\""), QList<DbParam>(),
                           &localRows, &attemptErr)) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        qint64 vqcSeq = 0;
        if (localRows.isEmpty()) {
            if (!db->exec(
                    QStringLiteral("INSERT INTO \"HTLOCALID\" (\"FAULTCURVEID\", \"VQCID\", "
                                   "\"COSID\", \"SOEID\", \"OVERLIMITID\", \"OPERATIONID\", "
                                   "\"RELAYSETTINGID\") VALUES (0, 0, 0, 0, 0, 0, 0)"),
                    &attemptErr)
                || !db->exec(QStringLiteral("UPDATE \"HTLOCALID\" SET \"VQCID\" = \"VQCID\""),
                             &attemptErr)) {
                if (!transactional || attempt + 1 == maxAttempts) {
                    return fail(error, attemptErr);
                }
                QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
                continue;
            }
        } else {
            for (int r = 0; r < localRows.size(); ++r) {
                if (!localRows.at(r).isEmpty() && !localRows.at(r).at(0).isNull()) {
                    vqcSeq = std::max(vqcSeq, localRows.at(r).at(0).toInteger(0));
                }
            }
        }

        qint64 maxLocalId = 0;
        if (!queryMaxId(
                db,
                QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"HTVQCLOG\" WHERE \"REMOTEID\" = 0"),
                &maxLocalId, &attemptErr)) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        qint64 nextId = std::max(vqcSeq, maxLocalId);
        bool rowFailed = false;

        for (int i = 0; i < entries.size(); ++i) {
            const VqcLogEntry &e = entries.at(i);
            nextId += 1;
            QList<DbParam> p;
            p << DbParam::integerParam(nextId)
              << db::SqlDialect::dateParam(wholeSecondUtc(e.utcMs))
              << DbParam::integerParam(e.siteId)
              << optionalTruncatedText(e.siteName, 80)
              << DbParam::integerParam(e.deviceId)
              << optionalTruncatedText(e.deviceName, 80)
              << optionalTruncatedText(e.tfUnitName, 80)
              << DbParam::integerParam(e.adjustSite)
              << DbParam::integerParam(e.recType)
              << DbParam::integerParam(e.actTactic)
              << optionalTruncatedText(e.actResult, 80)
              << optionalTruncatedText(e.actSet, 512)
              << optionalTruncatedText(e.actInfoBefore, 512)
              << optionalTruncatedText(e.actInfoAfter, 512)
              << optionalTruncatedText(e.origStation, 80)
              << optionalTruncatedText(e.operatorName, 80)
              << DbParam::nullParam()
              << DbParam::nullParam();
            if (!db->execParams(insertSql, p, &attemptErr)) {
                rowFailed = true;
                break;
            }
        }

        QList<DbParam> updSeq;
        updSeq << DbParam::integerParam(nextId);
        if (rowFailed
            || !db->execParams(QStringLiteral("UPDATE \"HTLOCALID\" SET \"VQCID\" = ?"), updSeq,
                               &attemptErr)
            || (transactional && !tx.commit(&attemptErr))) {
            if (!transactional || attempt + 1 == maxAttempts) {
                return fail(error, attemptErr);
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        return true;
    }
    return false;
}

}  // namespace agvc
}  // namespace arp
