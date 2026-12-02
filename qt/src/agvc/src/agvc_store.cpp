#include "arp/agvc/agvc_store.h"

#include "arp/agvc/agvc_package.h"
#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/db/transaction.h"
#include "arp/operate/online_modify.h"
#include "arp/scada/records.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QTime>

#include <algorithm>

namespace arp {
namespace agvc {

namespace {

bool fail(QString* error, const QString& message)
{
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

QString truncateChars(const QString& text, int maxChars)
{
    if (text.size() <= maxChars) {
        return text;
    }
    return text.left(maxChars);
}

DbParam optionalTruncatedText(const QString& text, int maxChars)
{
    if (text.isEmpty()) {
        return DbParam::nullParam();
    }
    return DbParam::text(truncateChars(text, maxChars));
}

QDateTime wholeSecondUtc(qint64 utcMs)
{
    const QDateTime dt =
        utcMs > 0 ? QDateTime::fromMSecsSinceEpoch(utcMs) : QDateTime::currentDateTime();
    const QTime t = dt.time();
    return QDateTime(dt.date(), QTime(t.hour(), t.minute(), t.second()));
}

bool queryMaxId(db::Database* db, const QString& sql, qint64* out, QString* error)
{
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

bool fileExists(db::Database* db, qint64 fileId, bool* exists, QString* error)
{
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(fileId);
    if (!db->queryRows(QStringLiteral("SELECT \"FILEID\" FROM \"FILECONF\" WHERE \"FILEID\" = ?"),
                       params, &rows, error)) {
        return false;
    }
    *exists = !rows.isEmpty();
    return true;
}

bool allocateFileId(db::Database* db, qint64* outId, QString* error)
{
    qint64 maxId = 0;
    if (!queryMaxId(db, QStringLiteral("SELECT MAX(\"FILEID\") FROM \"FILECONF\""), &maxId,
                    error)) {
        return false;
    }
    *outId = std::max<qint64>(maxId + 1, 1);
    return true;
}

}  // namespace

bool AgvcStore::loadSystemAgvcOn(db::Database* db, bool* agvcOn, QString* error)
{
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

bool AgvcStore::loadObjects(db::Database* db, QVector<LoadedObject>* out, QString* error)
{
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
        const DbRow& row = objRows.at(i);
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

        if (cfgFileId <= 0) {
            continue;
        }

        QList<DbRow> cfgRows;
        QList<DbParam> cfgParams;
        cfgParams << DbParam::integerParam(cfgFileId);
        if (!db->queryRows(
                QStringLiteral("SELECT \"FILETYPE\", \"FILECONTENT\" FROM \"FILECONF\" "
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

        LoadedObject loaded;
        QString decodeErr;
        if (!AgvcPackageCodec::decodePackage(blob, &loaded.package, &decodeErr)) {
            return fail(error, QStringLiteral("调节对象 %1 策略包解码失败：%2")
                                   .arg(objectId)
                                   .arg(decodeErr));
        }

        // 以数据库行同步元数据与投退标志，保持规范策略包 CRC32 不被改写。
        loaded.package.objectId = objectId;
        if (!dbName.isEmpty()) {
            loaded.package.objectName = dbName;
        }
        if (objType > 0) {
            loaded.package.objectType = objType;
        }
        loaded.package.siteId = siteId;
        loaded.agcOn = agcOn;
        loaded.avcOn = avcOn;
        loaded.debugMode = debugMode;
        loaded.package.agc.enabled = agcOn;
        loaded.package.avc.enabled = avcOn;
        loaded.package.debugMode = debugMode;
        loaded.fileCfgInfoId = cfgFileId;
        loaded.fileRunStateId = runStateFileId;

        if (runStateFileId > 0) {
            QList<DbRow> stateRows;
            QList<DbParam> stateParams;
            stateParams << DbParam::integerParam(runStateFileId);
            QString stateErr;
            if (db->queryRows(
                    QStringLiteral("SELECT \"FILETYPE\", \"FILECONTENT\" FROM \"FILECONF\" "
                                   "WHERE \"FILEID\" = ?"),
                    stateParams, &stateRows, &stateErr) &&
                !stateRows.isEmpty() && stateRows.first().size() >= 2 &&
                stateRows.first().at(0).toInteger(0) == kFileTypeRunState) {
                const QByteArray snapBlob = stateRows.first().at(1).bytes();
                RuntimeSnapshot snap;
                if (!snapBlob.isEmpty() &&
                    AgvcPackageCodec::decodeRuntimeSnapshot(snapBlob, &snap, &stateErr) &&
                    snap.objectId == objectId) {
                    loaded.hasSnapshot = true;
                    loaded.snapshot = snap;
                }
            }
        }

        out->push_back(loaded);
    }

    return true;
}

bool AgvcStore::loadObjectById(db::Database* db, qint64 objectId, ObjectPackage* out,
                               QString* error)
{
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

bool AgvcStore::publishPackage(db::Database* db, const ObjectPackage& pkg,
                               const QString& operatorName, qint64* configVersionOut,
                               QString* error)
{
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (pkg.objectId <= 0) {
        return fail(error, QStringLiteral("AGVCADJUSTOBJID 必须为正整数"));
    }

    QByteArray encoded;
    quint32 crc32 = 0;
    QString sha256;
    if (!AgvcPackageCodec::encodePackage(pkg, &encoded, &crc32, &sha256, error)) {
        return false;
    }

    const QString user = operatorName.trimmed().isEmpty() ? QStringLiteral("agvc_admin")
                                                          : truncateChars(operatorName.trimmed(), 80);
    const db::SqlDialect dialect = db->dialect();
    const QDateTime nowDt = wholeSecondUtc(0);
    const QString fileName =
        QStringLiteral("agvc_obj_%1.arpctl").arg(pkg.objectId);

    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    // 1. 查 AGVCADJUSTOBJ 是否已存在，确定 FILECFGINFOID 与 INSERT/UPDATE 类别。
    QList<DbRow> objRows;
    QList<DbParam> objParams;
    objParams << DbParam::integerParam(pkg.objectId);
    if (!db->queryRows(
            QStringLiteral("SELECT \"FILECFGINFOID\" FROM \"AGVCADJUSTOBJ\" "
                           "WHERE \"AGVCADJUSTOBJID\" = ?"),
            objParams, &objRows, error)) {
        return false;
    }
    const bool objExists = !objRows.isEmpty();
    qint64 fileCfgId = 0;
    if (objExists && !objRows.first().isEmpty()) {
        fileCfgId = objRows.first().at(0).toInteger(0);
    }

    bool fileRowExists = false;
    if (fileCfgId > 0) {
        if (!fileExists(db, fileCfgId, &fileRowExists, error)) {
            return false;
        }
    }
    if (!fileRowExists) {
        if (fileCfgId <= 0) {
            if (!allocateFileId(db, &fileCfgId, error)) {
                return false;
            }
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
                QStringLiteral("UPDATE \"FILECONF\" SET \"FILEVERSION\" = COALESCE(\"FILEVERSION\", 0) + 1, "
                               "\"FILETYPE\" = ?, \"FILENAME\" = ?, \"FILECONTENT\" = ?, "
                               "\"LASTMODIFYTIME\" = %1 WHERE \"FILEID\" = ?")
                    .arg(dialect.dateSlot()),
                updFile, error)) {
            return false;
        }
    }

    // 2. 插入或更新 AGVCADJUSTOBJ。
    const QString objName =
        pkg.objectName.trimmed().isEmpty()
            ? QStringLiteral("AGVC_%1").arg(pkg.objectId)
            : truncateChars(pkg.objectName.trimmed(), 128);
    if (!objExists) {
        QList<DbParam> insObj;
        insObj << DbParam::integerParam(pkg.objectId) << DbParam::text(objName)
               << DbParam::integerParam(pkg.objectType > 0
                                            ? pkg.objectType
                                            : static_cast<qint64>(AdjustObjRenewableAgvc))
               << DbParam::integerParam(fileCfgId)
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
        updObj << DbParam::text(objName)
               << DbParam::integerParam(pkg.objectType > 0
                                            ? pkg.objectType
                                            : static_cast<qint64>(AdjustObjRenewableAgvc))
               << DbParam::integerParam(fileCfgId)
               << DbParam::integerParam(pkg.agc.enabled ? 1 : 0)
               << DbParam::integerParam(pkg.avc.enabled ? 1 : 0)
               << DbParam::integerParam(pkg.debugMode ? 1 : 0)
               << DbParam::integerParam(pkg.siteId)
               << DbParam::integerParam(pkg.objectId);
        if (!db->execParams(
                QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"AGVCADJUSTOBJNAME\" = ?, "
                               "\"AGVCADJUSTOBJTYPE\" = ?, \"FILECFGINFOID\" = ?, "
                               "\"AGCISON\" = ?, \"AVCISON\" = ?, \"AGVCISDEBUG\" = ?, "
                               "\"AGVCSITEID\" = ? WHERE \"AGVCADJUSTOBJID\" = ?"),
                updObj, error)) {
            return false;
        }
    }

    // 3. 归档策略发布快照至 HTAGVCFILE（HTAGVCFILETYPE = 1），避免同秒主键撞号。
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

    const QString histFileName =
        truncateChars(QStringLiteral("agvc_%1_%2.arpctl")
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

    // 4. 在同一事务内写入在线改库版本日志（触发 arp_rtdbmng configStamp 通知控制进程热重载）。
    operate::OnlineModifyRequest modReq;
    modReq.summary = truncateChars(
        QStringLiteral("发布 AGVC 策略包 obj=%1 crc=%2")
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

    operate::OnlineModifyLog modLog(db);
    if (!modLog.commit(modReq, configVersionOut, error)) {
        return false;
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

bool AgvcStore::saveRuntimeSnapshot(db::Database* db, qint64 objectId,
                                    const RuntimeSnapshot& snap, QString* error)
{
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }
    if (objectId <= 0) {
        return fail(error, QStringLiteral("无效的 AGVCADJUSTOBJID"));
    }

    QByteArray encoded;
    if (!AgvcPackageCodec::encodeRuntimeSnapshot(snap, &encoded, error)) {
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
    if (!db->queryRows(
            QStringLiteral("SELECT \"FILERUNSTATEID\" FROM \"AGVCADJUSTOBJ\" "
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
        if (!fileExists(db, stateFileId, &fileRowExists, error)) {
            return false;
        }
    }

    // 冷启动运行态快照只直写 FILECONF(22) 与 AGVCADJUSTOBJ.FILERUNSTATEID，绝不写 CFGMODIFYINDEXLOG。
    if (!fileRowExists) {
        if (stateFileId <= 0) {
            if (!allocateFileId(db, &stateFileId, error)) {
                return false;
            }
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
        if (!db->execParams(
                QStringLiteral("UPDATE \"AGVCADJUSTOBJ\" SET \"FILERUNSTATEID\" = ? "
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
                QStringLiteral("UPDATE \"FILECONF\" SET \"FILEVERSION\" = COALESCE(\"FILEVERSION\", 0) + 1, "
                               "\"FILETYPE\" = ?, \"FILENAME\" = ?, \"FILECONTENT\" = ?, "
                               "\"LASTMODIFYTIME\" = %1 WHERE \"FILEID\" = ?")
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

bool AgvcStore::updateObjectFlags(db::Database* db, qint64 objectId, bool agcOn, bool avcOn,
                                  bool debugMode, QString* error)
{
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

bool AgvcStore::loadValidationCatalog(db::Database* db, ValidationCatalog* catalog, QString* error)
{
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
    if (!db->queryRows(QStringLiteral("SELECT \"CTRLSIGNALID\", \"CONTROLTYPE\" FROM \"RTCONTROL\""),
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

bool AgvcStore::loadActiveSignBlocks(db::Database* db, ActiveSignBlocks* blocks, QString* error)
{
    if (db == nullptr || !db->isOpen() || blocks == nullptr) {
        return fail(error, QStringLiteral("数据库连接未打开或参数无效"));
    }
    blocks->equipIds.clear();
    blocks->bayIds.clear();
    blocks->siteIds.clear();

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

    QHash<qint64, qint64> equipToBay;
    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"EQUIPID\", \"BAYID\" FROM \"CFGEQUIP\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            equipToBay.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).toInteger(0));
        }
    }

    QHash<qint64, qint64> bayToSite;
    rows.clear();
    if (!db->queryRows(QStringLiteral("SELECT \"BAYID\", \"SITEID\" FROM \"CFGBAY\""),
                       QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2) {
            bayToSite.insert(rows.at(i).at(0).toInteger(0), rows.at(i).at(1).toInteger(0));
        }
    }

    rows.clear();
    if (!db->queryRows(
            QStringLiteral("SELECT \"MODELID\", \"EQUIPID\" FROM \"HISSIGNDATA\" "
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
            const qint64 bayId = equipToBay.value(equipId, 0);
            if (bayId > 0) {
                blocks->bayIds.insert(bayId);
            }
        } else if (banObject == scada::sign_ban_object::Site) {
            const qint64 bayId = equipToBay.value(equipId, 0);
            const qint64 siteId = bayToSite.value(bayId, 0);
            if (siteId > 0) {
                blocks->siteIds.insert(siteId);
            }
        }
    }

    return true;
}

bool AgvcStore::appendVqcLogs(db::Database* db, const QVector<VqcLogEntry>& entries, QString* error)
{
    if (entries.isEmpty()) {
        return true;
    }
    if (db == nullptr || !db->isOpen()) {
        return fail(error, QStringLiteral("配置库未打开"));
    }

    const db::SqlDialect dialect = db->dialect();
    const bool transactional = db->supportsTransactions() && !db->inTransaction();
    db::Transaction tx(db);
    if (transactional && !tx.begin(error)) {
        return false;
    }

    // 1. 仅读取并推进 HTLOCALID.VQCID 单列，严禁覆盖 COSID/SOEID/OPERATIONID 等列。
    QList<DbRow> localRows;
    if (!db->queryRows(QStringLiteral("SELECT \"VQCID\" FROM \"HTLOCALID\""), QList<DbParam>(),
                       &localRows, error)) {
        return false;
    }
    qint64 vqcSeq = 0;
    if (localRows.isEmpty()) {
        if (!db->exec(
                QStringLiteral("INSERT INTO \"HTLOCALID\" (\"FAULTCURVEID\", \"VQCID\", "
                               "\"COSID\", \"SOEID\", \"OVERLIMITID\", \"OPERATIONID\") "
                               "VALUES (0, 0, 0, 0, 0, 0)"),
                error)) {
            return false;
        }
    } else if (!localRows.first().isEmpty()) {
        vqcSeq = localRows.first().at(0).toInteger(0);
    }

    qint64 maxLocalId = 0;
    if (!queryMaxId(
            db,
            QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"HTVQCLOG\" WHERE \"REMOTEID\" = 0"),
            &maxLocalId, error)) {
        return false;
    }
    qint64 nextId = std::max(vqcSeq, maxLocalId);

    const QString insertSql =
        QStringLiteral("INSERT INTO \"HTVQCLOG\" ("
                       "\"LOCALID\", \"REMOTEID\", \"ACTTIME\", \"SITEID\", \"SITENAME\", "
                       "\"ACTDEVICEID\", \"ACTDEVICENAME\", \"TFUNITNAME\", \"ADJUSTSITE\", "
                       "\"RECTYPE\", \"ACTTACTIC\", \"ACTRESULT\", \"ACTSET\", "
                       "\"ACTINFOBEFORE\", \"ACTINFOAFTER\", \"ORIGSTATION\", \"OPERATORNAME\", "
                       "\"SUPERVISORNAME\", \"FLAGACK\", \"ACKPERSON\") "
                       "VALUES (?, 0, %1, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 0, ?)")
            .arg(dialect.dateSlot());

    for (int i = 0; i < entries.size(); ++i) {
        const VqcLogEntry& e = entries.at(i);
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
          << DbParam::nullParam()  // SUPERVISORNAME
          << DbParam::nullParam(); // ACKPERSON
        if (!db->execParams(insertSql, p, error)) {
            return false;
        }
    }

    QList<DbParam> updSeq;
    updSeq << DbParam::integerParam(nextId);
    if (!db->execParams(QStringLiteral("UPDATE \"HTLOCALID\" SET \"VQCID\" = ?"), updSeq, error)) {
        return false;
    }

    if (transactional && !tx.commit(error)) {
        return false;
    }
    return true;
}

}  // namespace agvc
}  // namespace arp
