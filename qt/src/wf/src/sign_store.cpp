#include "arp/wf/sign_store.h"

#include "sql_support.h"

#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/operate/online_modify.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QThread>

#include <mutex>

namespace arp {
namespace wf {

namespace {

void setError(QString *error, const QString &message) {
    if (error != nullptr) {
        *error = message;
    }
}

arp::CFGSIGNMODEL modelOf(const DbRow &row) {
    sql::Cells c(row);
    arp::CFGSIGNMODEL m;
    m.SIGNID = c.integer();
    m.SIGNNAME = c.text();
    m.BANOBJECT = c.integer();
    m.BANTYPE = c.integer();
    m.ORGSIZEX = c.integer();
    m.ORGSIZEY = c.integer();
    m.SHOWTYPE = c.integer();
    const DbValue &blobCell = row.value(7);
    if (!blobCell.isNull()) {
        m.BMPIMAGE = blobCell.isBytes() ? blobCell.bytes() : blobCell.data;
    }
    // 跳过 BMPIMAGE 列继续读后续列。
    (void)c.text();
    m.SIGNDES = c.text();
    m.COLOR = c.integer();
    m.BACKCOLOR = c.integer();
    m.TEXTPOS = c.integer();
    m.FONTPOINTSIZE = c.integer();
    m.FONTWEIGHT = c.integer();
    m.FONTORIENTATION = c.integer();
    m.FONTITALIC = c.integer();
    m.FONTUNDERLINE = c.integer();
    m.FONTFACENAME = c.text();
    return m;
}

arp::HISSIGNDATA historySignOf(const DbRow &row) {
    sql::Cells c(row);
    arp::HISSIGNDATA s;
    s.ID = c.integer();
    s.MODELID = c.integer();
    s.EQUIPID = c.integer();
    s.POINTX = c.integer();
    s.POINTY = c.integer();
    s.SIZEX = c.integer();
    s.SIZEY = c.integer();
    s.CREATEPERSON = c.text();
    s.CREATETIME = c.date();
    s.OVERPERSON = c.text();
    s.OVERTIME = c.date();
    s.SIGNONLINE = c.integer();
    return s;
}

QString historySelect(const db::Database &db) {
    return QStringLiteral(
               "SELECT \"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", \"POINTY\", \"SIZEX\", "
               "\"SIZEY\", \"CREATEPERSON\", %1, \"OVERPERSON\", %2, \"SIGNONLINE\" "
               "FROM \"HISSIGNDATA\" ")
        .arg(sql::dateColumn(db, "\"CREATETIME\""), sql::dateColumn(db, "\"OVERTIME\""));
}

std::recursive_mutex &signStoreWriteMutex() {
    static std::recursive_mutex s_mutex;
    return s_mutex;
}

bool acquireSignWriteLock(db::Database *db, qint64 fallbackModelId, QString *error) {
    // 通过对 CFGSIGNMODEL 最小主键行执行原地 UPDATE 获取跨连接写锁（SQLite 升级写事务，
    // Oracle/DM8/MySQL InnoDB 持有行级排他锁至事务结束），串行化无主键 HISSIGNDATA 的取号写入。
    QList<DbRow> minRows;
    if (!db->queryRows(QStringLiteral("SELECT MIN(\"SIGNID\") FROM \"CFGSIGNMODEL\""),
                       QList<DbParam>(), &minRows, error)) {
        return false;
    }
    qint64 lockId = fallbackModelId;
    if (!minRows.isEmpty() && !minRows.first().isEmpty() && !minRows.first().first().isNull()) {
        const qint64 minId = minRows.first().first().toInteger();
        if (minId > 0) {
            lockId = minId;
        }
    }
    if (lockId <= 0) {
        return true;
    }
    QList<DbParam> params;
    params << sql::integerParam(lockId);
    return db->execParams(
        QStringLiteral("UPDATE \"CFGSIGNMODEL\" SET \"SIGNID\" = \"SIGNID\" WHERE \"SIGNID\" = ?"),
        params, error);
}

}  // namespace

SignStore::SignStore(db::Database *db) : m_db(db) {}

void SignStore::setSignDoorbell(const SignDoorbell &doorbell) { m_signDoorbell = doorbell; }

void SignStore::notifySignsCommitted(qint64 version) const {
    if (rtdb::RtdbMng::instance().isOpen()) {
        if (version > 0) {
            rtdb::RtdbMng::instance().publishConfigVersion(version);
        }
        rtdb::RtdbMng::instance().bumpSignGeneration();
    }
    if (m_signDoorbell) {
        m_signDoorbell();
    }
}

bool SignStore::loadModels(db::Database &db, QList<arp::CFGSIGNMODEL> *out, QString *error) {
    if (out == nullptr) {
        setError(error, QCoreApplication::translate("arp::wf::SignStore", "标志牌模板出参为空"));
        return false;
    }
    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    QList<DbRow> rows;
    const QString statement = QStringLiteral(
        "SELECT \"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", \"BANTYPE\", \"ORGSIZEX\", "
        "\"ORGSIZEY\", \"SHOWTYPE\", \"BMPIMAGE\", \"SIGNDES\", \"COLOR\", \"BACKCOLOR\", "
        "\"TEXTPOS\", \"FONTPOINTSIZE\", \"FONTWEIGHT\", \"FONTORIENTATION\", \"FONTITALIC\", "
        "\"FONTUNDERLINE\", \"FONTFACENAME\" FROM \"CFGSIGNMODEL\" ORDER BY \"SIGNID\"");
    if (!db.queryRows(statement, QList<DbParam>(), &rows, error)) {
        if (error != nullptr) {
            *error = QStringLiteral("CFGSIGNMODEL: %1").arg(*error);
        }
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        out->append(modelOf(rows.at(i)));
    }
    return true;
}

bool SignStore::loadActiveSigns(db::Database &db, QList<arp::HISSIGNDATA> *out, QString *error) {
    if (out == nullptr) {
        setError(error, QCoreApplication::translate("arp::wf::SignStore", "在线挂牌出参为空"));
        return false;
    }
    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    QList<DbRow> rows;
    const QString statement =
        historySelect(db)
        + QStringLiteral("WHERE \"SIGNONLINE\" <> 0 AND \"OVERTIME\" IS NULL ORDER BY \"ID\"");
    if (!db.queryRows(statement, QList<DbParam>(), &rows, error)) {
        if (error != nullptr) {
            *error = QStringLiteral("HISSIGNDATA: %1").arg(*error);
        }
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        out->append(historySignOf(rows.at(i)));
    }
    return true;
}

bool SignStore::listModels(QList<arp::CFGSIGNMODEL> *out, QString *error) const {
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    return loadModels(*m_db, out, error);
}

bool SignStore::saveModel(const arp::CFGSIGNMODEL &model, QString *error) {
    return saveModel(model, QString(), error);
}

bool SignStore::saveModel(const arp::CFGSIGNMODEL &model, const QString &operatorName,
                          QString *error) {
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    if (model.SIGNID <= 0) {
        setError(error, tr("标志牌模板编号必须大于 0"));
        return false;
    }
    const QString name = fitUtf8(model.SIGNNAME.trimmed(), kSignTextBytes);
    if (name.isEmpty()) {
        setError(error, tr("标志牌模板名称不能为空"));
        return false;
    }
    const QString desc = fitUtf8(model.SIGNDES.trimmed(), kSignTextBytes);
    const QString fontFace = fitUtf8(model.FONTFACENAME.trimmed(), kSignTextBytes);
    const DbParam bmp =
        model.BMPIMAGE.isEmpty() ? DbParam::nullParam() : DbParam::bytes(model.BMPIMAGE);
    QString user = fitUtf8(operatorName.trimmed(), kSignTextBytes);
    if (user.isEmpty()) {
        user = QStringLiteral("system");
    }

    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    const bool ownTx = m_db->supportsTransactions() && !m_db->inTransaction();
    const int maxAttempts = ownTx ? 6 : 1;
    qint64 version = 0;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        QString attemptErr;
        db::Transaction tx(m_db);
        if (ownTx && !tx.begin(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        QList<DbRow> existing;
        QList<DbParam> key;
        key << sql::integerParam(model.SIGNID);
        if (!m_db->queryRows(
                QStringLiteral("SELECT \"SIGNID\" FROM \"CFGSIGNMODEL\" WHERE \"SIGNID\" = ?"),
                key, &existing, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        bool wrote = false;
        const bool inserting = existing.isEmpty();
        if (inserting) {
            const QString insert = QStringLiteral(
                "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\", \"BMPIMAGE\", "
                "\"SIGNDES\", \"COLOR\", \"BACKCOLOR\", \"TEXTPOS\", \"FONTPOINTSIZE\", "
                "\"FONTWEIGHT\", \"FONTORIENTATION\", \"FONTITALIC\", \"FONTUNDERLINE\", "
                "\"FONTFACENAME\") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
            QList<DbParam> params;
            params << sql::integerParam(model.SIGNID) << sql::textParam(name)
                   << sql::integerParam(model.BANOBJECT) << sql::integerParam(model.BANTYPE)
                   << sql::integerParam(model.ORGSIZEX) << sql::integerParam(model.ORGSIZEY)
                   << sql::integerParam(model.SHOWTYPE) << bmp << sql::textParam(desc)
                   << sql::integerParam(model.COLOR) << sql::integerParam(model.BACKCOLOR)
                   << sql::integerParam(model.TEXTPOS) << sql::integerParam(model.FONTPOINTSIZE)
                   << sql::integerParam(model.FONTWEIGHT)
                   << sql::integerParam(model.FONTORIENTATION)
                   << sql::integerParam(model.FONTITALIC) << sql::integerParam(model.FONTUNDERLINE)
                   << sql::textParam(fontFace);
            wrote = m_db->execParams(insert, params, &attemptErr);
        } else {
            const QString update = QStringLiteral(
                "UPDATE \"CFGSIGNMODEL\" SET \"SIGNNAME\" = ?, \"BANOBJECT\" = ?, "
                "\"BANTYPE\" = ?, \"ORGSIZEX\" = ?, \"ORGSIZEY\" = ?, \"SHOWTYPE\" = ?, "
                "\"BMPIMAGE\" = ?, \"SIGNDES\" = ?, \"COLOR\" = ?, \"BACKCOLOR\" = ?, "
                "\"TEXTPOS\" = ?, \"FONTPOINTSIZE\" = ?, \"FONTWEIGHT\" = ?, "
                "\"FONTORIENTATION\" = ?, \"FONTITALIC\" = ?, \"FONTUNDERLINE\" = ?, "
                "\"FONTFACENAME\" = ? WHERE \"SIGNID\" = ?");
            QList<DbParam> params;
            params << sql::textParam(name) << sql::integerParam(model.BANOBJECT)
                   << sql::integerParam(model.BANTYPE) << sql::integerParam(model.ORGSIZEX)
                   << sql::integerParam(model.ORGSIZEY) << sql::integerParam(model.SHOWTYPE) << bmp
                   << sql::textParam(desc) << sql::integerParam(model.COLOR)
                   << sql::integerParam(model.BACKCOLOR) << sql::integerParam(model.TEXTPOS)
                   << sql::integerParam(model.FONTPOINTSIZE) << sql::integerParam(model.FONTWEIGHT)
                   << sql::integerParam(model.FONTORIENTATION)
                   << sql::integerParam(model.FONTITALIC) << sql::integerParam(model.FONTUNDERLINE)
                   << sql::textParam(fontFace) << sql::integerParam(model.SIGNID);
            wrote = m_db->execParams(update, params, &attemptErr);
        }
        if (!wrote) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        operate::OnlineModifyRequest modReq;
        modReq.summary = inserting ? tr("新增标志牌模板 %1：%2").arg(model.SIGNID).arg(name)
                                   : tr("修改标志牌模板 %1：%2").arg(model.SIGNID).arg(name);
        modReq.modifyUser = user;
        modReq.saveUser = user;
        modReq.source = operate::OnlineModifySourceDbConfig;
        modReq.changes.append(inserting
                                  ? operate::OnlineModifyChange::insert(
                                        QStringLiteral("CFGSIGNMODEL"), model.SIGNID)
                                  : operate::OnlineModifyChange::update(
                                        QStringLiteral("CFGSIGNMODEL"), model.SIGNID));

        operate::OnlineModifyLog modLog(m_db);
        if (!modLog.commit(modReq, &version, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        if (ownTx && !tx.commit(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        break;
    }

    if (!m_db->inTransaction()) {
        notifySignsCommitted(version);
    }
    return true;
}

bool SignStore::listActiveSigns(QList<arp::HISSIGNDATA> *out, QString *error) const {
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    return loadActiveSigns(*m_db, out, error);
}

bool SignStore::listActiveSignsForEquip(qint64 EQUIPID, QList<arp::HISSIGNDATA> *out,
                                        QString *error) const {
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    if (out == nullptr) {
        setError(error, tr("在线挂牌出参为空"));
        return false;
    }
    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    QList<DbRow> rows;
    QList<DbParam> params;
    params << sql::integerParam(EQUIPID);
    const QString statement =
        historySelect(*m_db)
        + QStringLiteral("WHERE \"EQUIPID\" = ? AND \"SIGNONLINE\" <> 0 AND \"OVERTIME\" IS NULL "
                         "ORDER BY \"ID\"");
    if (!m_db->queryRows(statement, params, &rows, error)) {
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        out->append(historySignOf(rows.at(i)));
    }
    return true;
}

bool SignStore::placeSign(const PlaceSignRequest &request, PlaceSignResult *out, QString *error) {
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    if (request.EQUIPID <= 0) {
        setError(error, tr("挂牌设备标识无效"));
        return false;
    }
    const QString person = fitUtf8(request.CREATEPERSON.trimmed(), kSignTextBytes);
    if (person.isEmpty()) {
        setError(error, tr("挂牌人不能为空"));
        return false;
    }
    const QString picName = fitUtf8(request.PICNAME.trimmed(), kSignTextBytes);
    const bool writePic = !picName.isEmpty();

    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    const bool ownTx = m_db->supportsTransactions() && !m_db->inTransaction();
    const int maxAttempts = ownTx ? 8 : 1;

    arp::HISSIGNDATA his;
    arp::SIGNDATA pic;
    qint64 version = 0;

    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        QString attemptErr;
        db::Transaction tx(m_db);
        if (ownTx && !tx.begin(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        // 先在事务内获取跨连接写锁，再查询模板与 MAX(ID)，防止无主键 HISSIGNDATA 并发撞号。
        if (!acquireSignWriteLock(m_db, request.MODELID, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        QList<arp::CFGSIGNMODEL> models;
        if (!loadModels(*m_db, &models, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        const arp::CFGSIGNMODEL *foundModel = nullptr;
        for (int i = 0; i < models.size(); ++i) {
            if (models.at(i).SIGNID == request.MODELID) {
                foundModel = &models.at(i);
                break;
            }
        }
        if (foundModel == nullptr) {
            setError(error, tr("找不到标志牌模板 %1").arg(request.MODELID));
            return false;
        }
        const arp::CFGSIGNMODEL model = *foundModel;

        qint64 maxHisId = 0;
        if (!sql::maxOf(m_db, QStringLiteral("\"HISSIGNDATA\""), QStringLiteral("\"ID\""),
                        &maxHisId, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        qint64 maxPicId = 0;
        if (writePic &&
            !sql::maxOf(m_db, QStringLiteral("\"SIGNDATA\""), QStringLiteral("\"LOCALID\""),
                        &maxPicId, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        his = arp::HISSIGNDATA();
        his.ID = maxHisId + 1;
        his.MODELID = model.SIGNID;
        his.EQUIPID = request.EQUIPID;
        his.POINTX = request.POINTX;
        his.POINTY = request.POINTY;
        his.SIZEX = request.SIZEX > 0 ? request.SIZEX : model.ORGSIZEX;
        his.SIZEY = request.SIZEY > 0 ? request.SIZEY : model.ORGSIZEY;
        his.CREATEPERSON = person;
        his.CREATETIME = sql::nowToSecond();
        his.SIGNONLINE = 1;

        pic = arp::SIGNDATA();
        if (writePic) {
            pic.LOCALID = maxPicId + 1;
            pic.REMOTEID = 0;
            pic.SIGNINDEX = his.ID;
            pic.PICNAME = picName;
            pic.SIGNTYPE = model.SIGNID;
            pic.POINTX = request.POINTX;
            pic.POINTY = request.POINTY;
            pic.TEXTCOLOR = model.COLOR;
            pic.BACKCOLOR = model.BACKCOLOR;
            const QString display =
                request.TEXTNAME.trimmed().isEmpty() ? model.SIGNNAME : request.TEXTNAME.trimmed();
            pic.TEXTNAME = fitUtf8(display, kSignTextBytes);
            pic.SHOWTEXT = 1;
            pic.NOACTIVE = 0;
        }

        const QString slot = sql::dateSlot(*m_db);
        const QString insertHis =
            QStringLiteral(
                "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", \"POINTX\", "
                "\"POINTY\", \"SIZEX\", \"SIZEY\", \"CREATEPERSON\", \"CREATETIME\", "
                "\"OVERPERSON\", \"OVERTIME\", \"SIGNONLINE\") "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, %1, NULL, NULL, ?)")
                .arg(slot);
        QList<DbParam> hisParams;
        hisParams << sql::integerParam(his.ID) << sql::integerParam(his.MODELID)
                  << sql::integerParam(his.EQUIPID) << sql::integerParam(his.POINTX)
                  << sql::integerParam(his.POINTY) << sql::integerParam(his.SIZEX)
                  << sql::integerParam(his.SIZEY) << sql::textParam(his.CREATEPERSON)
                  << sql::dateParam(his.CREATETIME) << sql::integerParam(his.SIGNONLINE);
        if (!m_db->execParams(insertHis, hisParams, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        // 二次核验 HISSIGNDATA.ID 无撞号（防御非事务驱动或异常隔离级别）。
        QList<DbRow> dupRows;
        QList<DbParam> idParam;
        idParam << sql::integerParam(his.ID);
        if (!m_db->queryRows(
                QStringLiteral("SELECT COUNT(*) FROM \"HISSIGNDATA\" WHERE \"ID\" = ?"), idParam,
                &dupRows, &attemptErr) ||
            dupRows.isEmpty() || dupRows.first().isEmpty() ||
            dupRows.first().first().toInteger() != 1) {
            if (attemptErr.isEmpty()) {
                attemptErr = tr("并发挂牌编号冲突（ID=%1），重试未果").arg(his.ID);
            }
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }

        if (writePic) {
            const QString insertPic = QStringLiteral(
                "INSERT INTO \"SIGNDATA\" (\"LOCALID\", \"REMOTEID\", \"SIGNINDEX\", \"PICNAME\", "
                "\"SIGNTYPE\", \"POINTX\", \"POINTY\", \"TEXTCOLOR\", \"BACKCOLOR\", "
                "\"TEXTNAME\", \"SHOWTEXT\", \"NOACTIVE\") "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
            QList<DbParam> picParams;
            picParams << sql::integerParam(pic.LOCALID) << sql::integerParam(pic.REMOTEID)
                      << sql::integerParam(pic.SIGNINDEX) << sql::textParam(pic.PICNAME)
                      << sql::integerParam(pic.SIGNTYPE) << sql::integerParam(pic.POINTX)
                      << sql::integerParam(pic.POINTY) << sql::integerParam(pic.TEXTCOLOR)
                      << sql::integerParam(pic.BACKCOLOR) << sql::textParam(pic.TEXTNAME)
                      << sql::integerParam(pic.SHOWTEXT) << sql::integerParam(pic.NOACTIVE);
            if (!m_db->execParams(insertPic, picParams, &attemptErr)) {
                if (!ownTx || attempt + 1 == maxAttempts) {
                    setError(error, attemptErr);
                    return false;
                }
                QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
                continue;
            }
        }

        operate::OnlineModifyRequest modReq;
        modReq.summary = tr("设备 %1 挂牌：%2").arg(his.EQUIPID).arg(model.SIGNNAME.trimmed());
        modReq.modifyUser = person;
        modReq.saveUser = person;
        modReq.source = operate::OnlineModifySourcePicture;
        modReq.changes.append(
            operate::OnlineModifyChange::insert(QStringLiteral("HISSIGNDATA"), his.ID));
        if (writePic) {
            modReq.changes.append(
                operate::OnlineModifyChange::insert(QStringLiteral("SIGNDATA"), pic.LOCALID));
        }

        operate::OnlineModifyLog modLog(m_db);
        if (!modLog.commit(modReq, &version, &attemptErr)) {
            if (!ownTx || attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        if (ownTx && !tx.commit(&attemptErr)) {
            if (attempt + 1 == maxAttempts) {
                setError(error, attemptErr);
                return false;
            }
            QThread::msleep(static_cast<unsigned long>(3 * (attempt + 1)));
            continue;
        }
        break;
    }

    if (!m_db->inTransaction()) {
        notifySignsCommitted(version);
    }
    if (out != nullptr) {
        out->historyRow = his;
        out->wrotePictureSign = writePic;
        out->pictureRow = pic;
        out->configVersion = version;
    }
    return true;
}

bool SignStore::removeSign(qint64 signHistoryId, const QString &OVERPERSON, int *remainingOnEquip,
                           QString *error) {
    RemoveSignRequest req;
    req.signHistoryId = signHistoryId;
    req.OVERPERSON = OVERPERSON;
    req.requireSamePersonOrSupervisor = false;
    return removeSign(req, remainingOnEquip, error);
}

bool SignStore::removeSign(const RemoveSignRequest &request, int *remainingOnEquip,
                           QString *error) {
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    if (request.signHistoryId <= 0) {
        setError(error, tr("挂牌记录编号无效"));
        return false;
    }
    const QString person = fitUtf8(request.OVERPERSON.trimmed(), kSignTextBytes);
    if (person.isEmpty()) {
        setError(error, tr("摘牌人不能为空"));
        return false;
    }
    const QString supervisor = fitUtf8(request.supervisorName.trimmed(), kSignTextBytes);

    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    QList<DbRow> rows;
    QList<DbParam> key;
    key << sql::integerParam(request.signHistoryId);
    if (!m_db->queryRows(historySelect(*m_db) + QStringLiteral("WHERE \"ID\" = ?"), key, &rows,
                         error)) {
        return false;
    }
    if (rows.isEmpty()) {
        setError(error, tr("找不到挂牌记录 %1").arg(request.signHistoryId));
        return false;
    }
    const arp::HISSIGNDATA current = historySignOf(rows.first());
    if (current.SIGNONLINE == 0 || current.OVERTIME.isValid()) {
        setError(error, tr("挂牌记录 %1 已经摘除").arg(request.signHistoryId));
        return false;
    }
    const QString creator = current.CREATEPERSON.trimmed();
    const bool samePerson = creator.isEmpty() || creator == person;
    if (request.requireSamePersonOrSupervisor && !samePerson) {
        if (supervisor.isEmpty()) {
            setError(error, tr("原挂牌人为「%1」，非本人摘牌须填写监护人/值长确认").arg(creator));
            return false;
        }
        if (supervisor == person) {
            setError(error, tr("代摘牌确认的监护人不能与摘牌人相同"));
            return false;
        }
    }

    QList<DbRow> picRows;
    if (!m_db->queryRows(
            QStringLiteral("SELECT \"LOCALID\" FROM \"SIGNDATA\" "
                           "WHERE \"SIGNINDEX\" = ? AND \"NOACTIVE\" = 0"),
            key, &picRows, error)) {
        return false;
    }

    operate::OnlineModifyRequest modReq;
    modReq.summary =
        (!samePerson && !supervisor.isEmpty())
            ? tr("设备 %1 代摘牌（记录 %2，原挂牌人：%3，监护确认：%4）")
                  .arg(current.EQUIPID)
                  .arg(request.signHistoryId)
                  .arg(creator, supervisor)
            : tr("设备 %1 摘牌（记录 %2）").arg(current.EQUIPID).arg(request.signHistoryId);
    modReq.modifyUser = person;
    modReq.saveUser = supervisor.isEmpty() ? person : supervisor;
    modReq.source = operate::OnlineModifySourcePicture;
    modReq.changes.append(
        operate::OnlineModifyChange::update(QStringLiteral("HISSIGNDATA"), request.signHistoryId));
    for (int i = 0; i < picRows.size(); ++i) {
        if (!picRows.at(i).isEmpty()) {
            modReq.changes.append(operate::OnlineModifyChange::update(
                QStringLiteral("SIGNDATA"), picRows.at(i).first().toInteger()));
        }
    }

    const qint64 signHistoryId = request.signHistoryId;
    const QDateTime overTime = sql::nowToSecond();
    db::Database *db = m_db;
    qint64 version = 0;
    operate::OnlineModifyLog modLog(db);
    const bool committed = modLog.commit(
        modReq,
        [db, signHistoryId, &person, &overTime](QString *applyError) -> bool {
            const QString slot = sql::dateSlot(*db);
            const QString updateHis =
                QStringLiteral(
                    "UPDATE \"HISSIGNDATA\" SET \"OVERPERSON\" = ?, \"OVERTIME\" = %1, "
                    "\"SIGNONLINE\" = 0 WHERE \"ID\" = ? AND \"SIGNONLINE\" <> 0 "
                    "AND \"OVERTIME\" IS NULL")
                    .arg(slot);
            QList<DbParam> hisParams;
            hisParams << sql::textParam(person) << sql::dateParam(overTime)
                      << sql::integerParam(signHistoryId);
            qint64 affected = 0;
            if (!db->execParams(updateHis, hisParams, &affected, applyError)) {
                return false;
            }
            if (affected == 0) {
                if (applyError != nullptr) {
                    *applyError =
                        QCoreApplication::translate("arp::wf::SignStore", "挂牌记录 %1 已被摘除")
                            .arg(signHistoryId);
                }
                return false;
            }
            QList<DbParam> picParams;
            picParams << sql::integerParam(signHistoryId);
            return db->execParams(
                QStringLiteral("UPDATE \"SIGNDATA\" SET \"NOACTIVE\" = 1 "
                               "WHERE \"SIGNINDEX\" = ? AND \"NOACTIVE\" = 0"),
                picParams, applyError);
        },
        &version, error);
    if (!committed) {
        return false;
    }

    if (!m_db->inTransaction()) {
        notifySignsCommitted(version);
    }
    if (remainingOnEquip != nullptr) {
        QList<arp::HISSIGNDATA> left;
        if (!listActiveSignsForEquip(current.EQUIPID, &left, error)) {
            return false;
        }
        *remainingOnEquip = left.size();
    }
    return true;
}

bool SignStore::removeSignsForEquip(qint64 EQUIPID, qint64 MODELID, const QString &OVERPERSON,
                                    const QString &supervisorName, int *removedCount,
                                    int *remainingOnEquip, QString *error) {
    if (removedCount != nullptr) {
        *removedCount = 0;
    }
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    if (EQUIPID <= 0) {
        setError(error, tr("设备编号无效"));
        return false;
    }
    const QString person = fitUtf8(OVERPERSON.trimmed(), kSignTextBytes);
    if (person.isEmpty()) {
        setError(error, tr("摘牌人不能为空"));
        return false;
    }
    const QString supervisor = fitUtf8(supervisorName.trimmed(), kSignTextBytes);

    std::lock_guard<std::recursive_mutex> locker(signStoreWriteMutex());
    QList<arp::HISSIGNDATA> active;
    if (!listActiveSignsForEquip(EQUIPID, &active, error)) {
        return false;
    }
    QList<qint64> targetIds;
    QString foreignCreator;
    for (int i = 0; i < active.size(); ++i) {
        if (MODELID <= 0 || active.at(i).MODELID == MODELID) {
            targetIds.append(active.at(i).ID);
            const QString creator = active.at(i).CREATEPERSON.trimmed();
            if (foreignCreator.isEmpty() && !creator.isEmpty() && creator != person) {
                foreignCreator = creator;
            }
        }
    }
    if (targetIds.isEmpty()) {
        if (remainingOnEquip != nullptr) {
            *remainingOnEquip = active.size();
        }
        return true;
    }
    if (!foreignCreator.isEmpty()) {
        if (supervisor.isEmpty()) {
            setError(error,
                     tr("原挂牌人为「%1」，非本人摘牌须填写监护人/值长确认").arg(foreignCreator));
            return false;
        }
        if (supervisor == person) {
            setError(error, tr("代摘牌确认的监护人不能与摘牌人相同"));
            return false;
        }
    }

    QList<qint64> picIds;
    for (int i = 0; i < targetIds.size(); ++i) {
        QList<DbRow> picRows;
        QList<DbParam> key;
        key << sql::integerParam(targetIds.at(i));
        if (!m_db->queryRows(
                QStringLiteral("SELECT \"LOCALID\" FROM \"SIGNDATA\" "
                               "WHERE \"SIGNINDEX\" = ? AND \"NOACTIVE\" = 0"),
                key, &picRows, error)) {
            return false;
        }
        for (int j = 0; j < picRows.size(); ++j) {
            if (!picRows.at(j).isEmpty()) {
                picIds.append(picRows.at(j).first().toInteger());
            }
        }
    }

    operate::OnlineModifyRequest modReq;
    modReq.summary = MODELID > 0
                         ? tr("操作票批量摘牌：设备 %1 模板 %2（共 %3 块）")
                               .arg(EQUIPID)
                               .arg(MODELID)
                               .arg(targetIds.size())
                         : tr("操作票批量摘牌：设备 %1 全部牌（共 %2 块）")
                               .arg(EQUIPID)
                               .arg(targetIds.size());
    modReq.modifyUser = person;
    modReq.saveUser = supervisor.isEmpty() ? person : supervisor;
    modReq.source = operate::OnlineModifySourcePicture;
    for (int i = 0; i < targetIds.size(); ++i) {
        modReq.changes.append(
            operate::OnlineModifyChange::update(QStringLiteral("HISSIGNDATA"), targetIds.at(i)));
    }
    for (int i = 0; i < picIds.size(); ++i) {
        modReq.changes.append(
            operate::OnlineModifyChange::update(QStringLiteral("SIGNDATA"), picIds.at(i)));
    }

    const QDateTime overTime = sql::nowToSecond();
    db::Database *db = m_db;
    qint64 version = 0;
    int removed = 0;
    operate::OnlineModifyLog modLog(db);
    const bool committed = modLog.commit(
        modReq,
        [db, &targetIds, &person, &overTime, &removed](QString *applyError) -> bool {
            const QString slot = sql::dateSlot(*db);
            const QString updateHis =
                QStringLiteral(
                    "UPDATE \"HISSIGNDATA\" SET \"OVERPERSON\" = ?, \"OVERTIME\" = %1, "
                    "\"SIGNONLINE\" = 0 WHERE \"ID\" = ? AND \"SIGNONLINE\" <> 0 "
                    "AND \"OVERTIME\" IS NULL")
                    .arg(slot);
            const QString updatePic = QStringLiteral(
                "UPDATE \"SIGNDATA\" SET \"NOACTIVE\" = 1 "
                "WHERE \"SIGNINDEX\" = ? AND \"NOACTIVE\" = 0");
            for (int i = 0; i < targetIds.size(); ++i) {
                QList<DbParam> hisParams;
                hisParams << sql::textParam(person) << sql::dateParam(overTime)
                          << sql::integerParam(targetIds.at(i));
                qint64 affected = 0;
                if (!db->execParams(updateHis, hisParams, &affected, applyError)) {
                    return false;
                }
                if (affected > 0) {
                    removed += static_cast<int>(affected);
                }
                QList<DbParam> picParams;
                picParams << sql::integerParam(targetIds.at(i));
                if (!db->execParams(updatePic, picParams, applyError)) {
                    return false;
                }
            }
            return true;
        },
        &version, error);
    if (!committed) {
        return false;
    }

    if (!m_db->inTransaction()) {
        notifySignsCommitted(version);
    }
    if (removedCount != nullptr) {
        *removedCount = removed;
    }
    if (remainingOnEquip != nullptr) {
        QList<arp::HISSIGNDATA> left;
        if (!listActiveSignsForEquip(EQUIPID, &left, error)) {
            return false;
        }
        *remainingOnEquip = left.size();
    }
    return true;
}

}  // namespace wf
}  // namespace arp
