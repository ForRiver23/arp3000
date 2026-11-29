#include "arp/wf/sign_store.h"

#include "sql_support.h"

#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"
#include "arp/operate/online_modify.h"
#include "arp/rtdb/rtdb_mng.h"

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

void publishVersionIfAttached(qint64 version) {
    if (version > 0 && rtdb::RtdbMng::instance().isOpen()) {
        rtdb::RtdbMng::instance().publishConfigVersion(version);
    }
}

}  // namespace

SignStore::SignStore(db::Database *db) : m_db(db) {}

bool SignStore::loadModels(db::Database &db, QList<arp::CFGSIGNMODEL> *out, QString *error) {
    if (out == nullptr) {
        setError(error, QCoreApplication::translate("arp::wf::SignStore", "标志牌模板出参为空"));
        return false;
    }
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
    QList<DbRow> existing;
    QList<DbParam> key;
    key << sql::integerParam(model.SIGNID);
    if (!m_db->queryRows(QStringLiteral("SELECT \"SIGNID\" FROM \"CFGSIGNMODEL\" WHERE \"SIGNID\" = ?"),
                         key, &existing, error)) {
        return false;
    }
    const QString desc = fitUtf8(model.SIGNDES.trimmed(), kSignTextBytes);
    const QString fontFace = fitUtf8(model.FONTFACENAME.trimmed(), kSignTextBytes);
    const DbParam bmp =
        model.BMPIMAGE.isEmpty() ? DbParam::nullParam() : DbParam::bytes(model.BMPIMAGE);

    if (existing.isEmpty()) {
        const QString insert = QStringLiteral(
            "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", \"BANTYPE\", "
            "\"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\", \"BMPIMAGE\", \"SIGNDES\", \"COLOR\", "
            "\"BACKCOLOR\", \"TEXTPOS\", \"FONTPOINTSIZE\", \"FONTWEIGHT\", \"FONTORIENTATION\", "
            "\"FONTITALIC\", \"FONTUNDERLINE\", \"FONTFACENAME\") "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
        QList<DbParam> params;
        params << sql::integerParam(model.SIGNID) << sql::textParam(name)
               << sql::integerParam(model.BANOBJECT) << sql::integerParam(model.BANTYPE)
               << sql::integerParam(model.ORGSIZEX) << sql::integerParam(model.ORGSIZEY)
               << sql::integerParam(model.SHOWTYPE) << bmp << sql::textParam(desc)
               << sql::integerParam(model.COLOR) << sql::integerParam(model.BACKCOLOR)
               << sql::integerParam(model.TEXTPOS) << sql::integerParam(model.FONTPOINTSIZE)
               << sql::integerParam(model.FONTWEIGHT) << sql::integerParam(model.FONTORIENTATION)
               << sql::integerParam(model.FONTITALIC) << sql::integerParam(model.FONTUNDERLINE)
               << sql::textParam(fontFace);
        return m_db->execParams(insert, params, error);
    }

    const QString update = QStringLiteral(
        "UPDATE \"CFGSIGNMODEL\" SET \"SIGNNAME\" = ?, \"BANOBJECT\" = ?, \"BANTYPE\" = ?, "
        "\"ORGSIZEX\" = ?, \"ORGSIZEY\" = ?, \"SHOWTYPE\" = ?, \"BMPIMAGE\" = ?, \"SIGNDES\" = ?, "
        "\"COLOR\" = ?, \"BACKCOLOR\" = ?, \"TEXTPOS\" = ?, \"FONTPOINTSIZE\" = ?, "
        "\"FONTWEIGHT\" = ?, \"FONTORIENTATION\" = ?, \"FONTITALIC\" = ?, \"FONTUNDERLINE\" = ?, "
        "\"FONTFACENAME\" = ? WHERE \"SIGNID\" = ?");
    QList<DbParam> params;
    params << sql::textParam(name) << sql::integerParam(model.BANOBJECT)
           << sql::integerParam(model.BANTYPE) << sql::integerParam(model.ORGSIZEX)
           << sql::integerParam(model.ORGSIZEY) << sql::integerParam(model.SHOWTYPE) << bmp
           << sql::textParam(desc) << sql::integerParam(model.COLOR)
           << sql::integerParam(model.BACKCOLOR) << sql::integerParam(model.TEXTPOS)
           << sql::integerParam(model.FONTPOINTSIZE) << sql::integerParam(model.FONTWEIGHT)
           << sql::integerParam(model.FONTORIENTATION) << sql::integerParam(model.FONTITALIC)
           << sql::integerParam(model.FONTUNDERLINE) << sql::textParam(fontFace)
           << sql::integerParam(model.SIGNID);
    return m_db->execParams(update, params, error);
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
    QList<arp::CFGSIGNMODEL> models;
    if (!loadModels(*m_db, &models, error)) {
        return false;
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
    if (!sql::maxOf(m_db, QStringLiteral("\"HISSIGNDATA\""), QStringLiteral("\"ID\""), &maxHisId,
                    error)) {
        return false;
    }
    const QString picName = fitUtf8(request.PICNAME.trimmed(), kSignTextBytes);
    const bool writePic = !picName.isEmpty();
    qint64 maxPicId = 0;
    if (writePic
        && !sql::maxOf(m_db, QStringLiteral("\"SIGNDATA\""), QStringLiteral("\"LOCALID\""),
                       &maxPicId, error)) {
        return false;
    }

    arp::HISSIGNDATA his;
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

    arp::SIGNDATA pic;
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

    operate::OnlineModifyRequest modReq;
    modReq.summary =
        tr("设备 %1 挂牌：%2").arg(his.EQUIPID).arg(model.SIGNNAME.trimmed());
    modReq.modifyUser = person;
    modReq.saveUser = person;
    modReq.source = operate::OnlineModifySourcePicture;
    modReq.changes.append(operate::OnlineModifyChange::insert(QStringLiteral("HISSIGNDATA"), his.ID));
    if (writePic) {
        modReq.changes.append(
            operate::OnlineModifyChange::insert(QStringLiteral("SIGNDATA"), pic.LOCALID));
    }

    db::Database *db = m_db;
    qint64 version = 0;
    operate::OnlineModifyLog modLog(db);
    const bool committed = modLog.commit(
        modReq,
        [db, &his, writePic, &pic](QString *applyError) -> bool {
            const QString slot = sql::dateSlot(*db);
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
            if (!db->execParams(insertHis, hisParams, applyError)) {
                return false;
            }
            if (!writePic) {
                return true;
            }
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
            return db->execParams(insertPic, picParams, applyError);
        },
        &version, error);
    if (!committed) {
        return false;
    }

    publishVersionIfAttached(version);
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
    if (m_db == nullptr) {
        setError(error, tr("数据库未打开"));
        return false;
    }
    if (signHistoryId <= 0) {
        setError(error, tr("挂牌记录编号无效"));
        return false;
    }
    const QString person = fitUtf8(OVERPERSON.trimmed(), kSignTextBytes);
    if (person.isEmpty()) {
        setError(error, tr("摘牌人不能为空"));
        return false;
    }

    QList<DbRow> rows;
    QList<DbParam> key;
    key << sql::integerParam(signHistoryId);
    if (!m_db->queryRows(historySelect(*m_db) + QStringLiteral("WHERE \"ID\" = ?"), key, &rows,
                         error)) {
        return false;
    }
    if (rows.isEmpty()) {
        setError(error, tr("找不到挂牌记录 %1").arg(signHistoryId));
        return false;
    }
    const arp::HISSIGNDATA current = historySignOf(rows.first());
    if (current.SIGNONLINE == 0 || current.OVERTIME.isValid()) {
        setError(error, tr("挂牌记录 %1 已经摘除").arg(signHistoryId));
        return false;
    }

    QList<DbRow> picRows;
    if (!m_db->queryRows(
            QStringLiteral("SELECT \"LOCALID\" FROM \"SIGNDATA\" "
                           "WHERE \"SIGNINDEX\" = ? AND \"NOACTIVE\" = 0"),
            key, &picRows, error)) {
        return false;
    }

    operate::OnlineModifyRequest modReq;
    modReq.summary = tr("设备 %1 摘牌（记录 %2）").arg(current.EQUIPID).arg(signHistoryId);
    modReq.modifyUser = person;
    modReq.saveUser = person;
    modReq.source = operate::OnlineModifySourcePicture;
    modReq.changes.append(
        operate::OnlineModifyChange::update(QStringLiteral("HISSIGNDATA"), signHistoryId));
    for (int i = 0; i < picRows.size(); ++i) {
        if (!picRows.at(i).isEmpty()) {
            modReq.changes.append(operate::OnlineModifyChange::update(
                QStringLiteral("SIGNDATA"), picRows.at(i).first().toInteger()));
        }
    }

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

    publishVersionIfAttached(version);
    if (remainingOnEquip != nullptr) {
        QList<arp::HISSIGNDATA> left;
        if (!listActiveSignsForEquip(current.EQUIPID, &left, error)) {
            return false;
        }
        *remainingOnEquip = left.size();
    }
    return true;
}

}  // namespace wf
}  // namespace arp
