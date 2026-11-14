#include "arp/canvas/picture_repository.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/db/database.h"
#include "arp/operate/online_modify.h"
#include "arp/studio/studio_context.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>

namespace arp {
namespace canvas {

namespace {

QString trRepo(const char *text) {
    return QCoreApplication::translate("arp::canvas::PictureRepository", text);
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

bool isSqlite(const arp::db::Database *db) {
    return db->driver().compare(QLatin1String("sqlite"), Qt::CaseInsensitive) == 0;
}

/* LASTSAVETIME 是 DATE：Oracle、达梦用 TO_DATE 指定格式，SQLite 直接存文本。 */
QString dateMark(const arp::db::Database *db) {
    return isSqlite(db) ? QStringLiteral("?") : QStringLiteral("TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')");
}

QString nowText() {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

qint64 numberOf(const DbValue &value) {
    return value.isNull() ? 0 : value.text().toLongLong();
}

const char kObjectName[] = "arp.canvas.pictureRepository";

// 接线图文件头：「APIC」和文件格式版本。画面内容本身的版本在 QTCONTENT 里。
const quint32 kFileMagic = 0x41504943;
const quint32 kFileVersion = 1;

}  // namespace

PictureRepository *PictureRepository::of(arp::studio::StudioContext *context) {
    PictureRepository *found = context->findChild<PictureRepository *>(QLatin1String(kObjectName));
    if (found == nullptr) {
        found = new PictureRepository(context);
        QString error;
        if (!found->refresh(&error)) {
            context->report(arp::studio::MessageLevel::Error, trRepo("图形组态"), error);
        }
    }
    return found;
}

PictureRepository::PictureRepository(arp::studio::StudioContext *context)
    : QObject(context), m_context(context), m_lastPolicyRowId(0) {
    setObjectName(QLatin1String(kObjectName));
}

arp::db::Database *PictureRepository::database() const {
    return m_context->database();
}

void PictureRepository::seedMemory() {
    if (!m_memory.isEmpty()) {
        return;
    }
    CanvasDocument sample;
    MockCanvasData::fillSampleDocument(&sample);
    sample.syncQtContentFromScene();
    PictureEntry entry;
    entry.picId = 1;
    entry.name = trRepo("合成主接线图");
    entry.siteId = 1;
    m_entries.append(entry);
    m_memory.insert(entry.picId, sample.picFile().qtContent);
}

bool PictureRepository::refresh(QString *error) {
    arp::db::Database *db = database();
    if (db == nullptr) {
        seedMemory();
        emit changed();
        return true;
    }
    QList<DbRow> rows;
    const QString sql = QStringLiteral(
        "SELECT p.\"PICID\", p.\"PICFILENAME\", p.\"SITEID\", p.\"PICTYPE\", s.\"PICNAME\" "
        "FROM \"PICFILEINFO\" p LEFT JOIN \"SCENEFILEINFO\" s ON s.\"PICID\" = p.\"PICID\" "
        "ORDER BY p.\"PICID\"");
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    m_entries.clear();
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        PictureEntry entry;
        entry.picId = numberOf(row.value(0));
        const QString sceneName = row.value(4).isNull() ? QString() : row.value(4).text().trimmed();
        entry.name = sceneName.isEmpty() ? row.value(1).text().trimmed() : sceneName;
        entry.siteId = numberOf(row.value(2));
        entry.picType = numberOf(row.value(3));
        if (entry.name.isEmpty()) {
            entry.name = trRepo("画面 %1").arg(entry.picId);
        }
        m_entries.append(entry);
    }
    emit changed();
    return true;
}

QList<PictureEntry> PictureRepository::pictures() const {
    return m_entries;
}

PictureEntry PictureRepository::entry(qint64 picId) const {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).picId == picId) {
            return m_entries.at(i);
        }
    }
    return PictureEntry();
}

bool PictureRepository::load(qint64 picId, CanvasDocument *document, QString *error) const {
    PicFileInfo pic;
    SceneFileInfo scene;
    PicEngineerInfo engineer;
    const PictureEntry known = entry(picId);
    pic.picId = picId;
    scene.picId = picId;
    scene.picName = known.name;
    scene.siteId = known.siteId;
    arp::db::Database *db = database();
    if (db == nullptr) {
        if (!m_memory.contains(picId)) {
            setError(error, trRepo("画面 %1 不存在").arg(picId));
            return false;
        }
        pic.qtContent = m_memory.value(picId);
        pic.siteId = known.siteId;
        return document->loadFromRecords(pic, scene, engineer, error);
    }
    QList<DbParam> params;
    params.append(DbParam::integerParam(picId));
    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT \"PICFILENAME\", \"PICVERSIONINFO\", \"SITEID\", \"PICTYPE\", "
                                      "\"QTCONTENT\" FROM \"PICFILEINFO\" WHERE \"PICID\" = ?"),
                       params, &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        setError(error, trRepo("画面 %1 不存在").arg(picId));
        return false;
    }
    const DbRow &row = rows.first();
    pic.picFileName = row.value(0).text();
    pic.picVersionInfo = row.value(1).text();
    pic.siteId = numberOf(row.value(2));
    pic.picType = numberOf(row.value(3));
    pic.qtContent = row.value(4).isNull() ? QByteArray() : row.value(4).bytes();
    scene.picType = pic.picType;
    return document->loadFromRecords(pic, scene, engineer, error);
}

bool PictureRepository::save(CanvasDocument *document, QString *error) {
    document->syncQtContentFromScene();
    const qint64 picId = document->picFile().picId;
    arp::db::Database *db = database();
    if (db == nullptr) {
        m_memory.insert(picId, document->picFile().qtContent);
        return true;
    }
    QList<PolicyWrite> policies;
    if (!collectPolicies(document->sceneData(), &policies, error)) {
        return false;
    }
    QVector<arp::operate::OnlineModifyChange> changes;
    changes.append(arp::operate::OnlineModifyChange::update(QStringLiteral("PICFILEINFO"), picId));
    for (int i = 0; i < policies.size(); ++i) {
        const PolicyWrite &policy = policies.at(i);
        changes.append(policy.exists ? arp::operate::OnlineModifyChange::update(
                                           QStringLiteral("SYMBOLGRPPOLICYINFO"), policy.id)
                                     : arp::operate::OnlineModifyChange::insert(
                                           QStringLiteral("SYMBOLGRPPOLICYINFO"), policy.id));
    }
    QList<DbParam> params;
    params.append(DbParam::bytes(document->picFile().qtContent));
    params.append(DbParam::text(nowText()));
    params.append(DbParam::integerParam(picId));
    return commitChange(
        trRepo("画面保存：%1").arg(entry(picId).name), changes,
        [this, db, params, policies](QString *why) {
            return db->execParams(QStringLiteral("UPDATE \"PICFILEINFO\" SET \"QTCONTENT\" = ?, "
                                                 "\"LASTSAVETIME\" = ") +
                                      dateMark(db) + QStringLiteral(" WHERE \"PICID\" = ?"),
                                  params, why) &&
                   writePolicies(policies, why);
        },
        error);
}

/* 画面里改过的策略：每个 policyRowId 一条，查这一行在不在（在就改 REMARK，不在就新加）。 */
bool PictureRepository::collectPolicies(const CanvasSceneData &scene, QList<PolicyWrite> *writes,
                                        QString *error) const {
    arp::db::Database *db = database();
    QSet<qint64> seen;
    const QList<CanvasElement> &elements = scene.elements();
    for (int i = 0; i < elements.size(); ++i) {
        const ElementDecisionConfig &decision = elements.at(i).decision;
        if (decision.remark.isEmpty() || decision.policyRowId <= 0 ||
            seen.contains(decision.policyRowId)) {
            continue;
        }
        seen.insert(decision.policyRowId);
        QList<DbRow> rows;
        QList<DbParam> key;
        key << DbParam::integerParam(decision.policyRowId);
        if (!db->queryRows(
                QStringLiteral("SELECT \"ID\" FROM \"SYMBOLGRPPOLICYINFO\" WHERE \"ID\" = ?"), key,
                &rows, error)) {
            return false;
        }
        PolicyWrite write;
        write.id = decision.policyRowId;
        write.grpId = decision.GRPID;
        write.polId = decision.POLID;
        write.remark = decision.remark;
        write.exists = !rows.isEmpty();
        writes->append(write);
    }
    return true;
}

/* 策略写回 SYMBOLGRPPOLICYINFO：有这一行就改 REMARK，没有就新加一行。绑定参数，不拼值。 */
bool PictureRepository::writePolicies(const QList<PolicyWrite> &writes, QString *error) {
    arp::db::Database *db = database();
    for (int i = 0; i < writes.size(); ++i) {
        const PolicyWrite &write = writes.at(i);
        QList<DbParam> params;
        if (!write.exists) {
            params << DbParam::integerParam(write.id) << DbParam::integerParam(write.grpId)
                   << DbParam::integerParam(write.polId) << DbParam::text(write.remark);
            if (!db->execParams(
                    QStringLiteral(
                        "INSERT INTO \"SYMBOLGRPPOLICYINFO\" (\"ID\", \"GRPID\", \"POLID\", "
                        "\"REMARK\") VALUES (?, ?, ?, ?)"),
                    params, error)) {
                return false;
            }
            continue;
        }
        params << DbParam::text(write.remark) << DbParam::integerParam(write.id);
        if (!db->execParams(
                QStringLiteral(
                    "UPDATE \"SYMBOLGRPPOLICYINFO\" SET \"REMARK\" = ? WHERE \"ID\" = ?"),
                params, error)) {
            return false;
        }
    }
    return true;
}

/* 改画面的写库都经在线修改统一入口：数据改动与版本记录在一个事务里，任何一步失败整体回滚。
 * 修改人取组态工具当前登录的用户（能改画面的一定已经登录）。 */
bool PictureRepository::commitChange(const QString &summary,
                                     const QVector<arp::operate::OnlineModifyChange> &changes,
                                     const std::function<bool(QString *)> &apply, QString *error) {
    const arp::ui::Session &session = m_context->session();
    const QString user = session.isLoggedIn() ? session.userName() : trRepo("组态工具");
    arp::operate::OnlineModifyRequest request;
    request.summary = summary;
    request.modifyUser = user;
    request.saveUser = user;
    request.source = arp::operate::OnlineModifySourcePicture;
    request.changes = changes;
    arp::operate::OnlineModifyLog log(database());
    return log.commit(request, apply, nullptr, error);
}

qint64 PictureRepository::nextPolicyRowId(const CanvasSceneData &scene) const {
    qint64 best = m_lastPolicyRowId;
    const QList<CanvasElement> &elements = scene.elements();
    for (int i = 0; i < elements.size(); ++i) {
        best = qMax(best, elements.at(i).decision.policyRowId);
    }
    arp::db::Database *db = database();
    QList<DbRow> rows;
    QString error;
    if (db != nullptr &&
        db->queryRows(QStringLiteral("SELECT MAX(\"ID\") FROM \"SYMBOLGRPPOLICYINFO\""),
                      QList<DbParam>(), &rows, &error) &&
        !rows.isEmpty() && !rows.first().isEmpty() && !rows.first().value(0).isNull()) {
        best = qMax(best, numberOf(rows.first().value(0)));
    }
    m_lastPolicyRowId = best + 1;
    return m_lastPolicyRowId;
}

qint64 PictureRepository::nextId() const {
    qint64 best = 0;
    for (int i = 0; i < m_entries.size(); ++i) {
        best = qMax(best, m_entries.at(i).picId);
    }
    return best + 1;
}

bool PictureRepository::insert(qint64 picId, const QString &name, qint64 siteId, const QByteArray &content,
                               QString *error) {
    arp::db::Database *db = database();
    if (db == nullptr) {
        PictureEntry entry;
        entry.picId = picId;
        entry.name = name;
        entry.siteId = siteId;
        m_entries.append(entry);
        m_memory.insert(picId, content);
        emit changed();
        return true;
    }
    QList<DbParam> pic;
    pic << DbParam::integerParam(picId) << DbParam::text(name) << DbParam::text(nowText())
        << DbParam::integerParam(siteId) << DbParam::integerParam(0) << DbParam::bytes(content);
    QList<DbParam> scene;
    scene << DbParam::integerParam(picId) << DbParam::text(name) << DbParam::integerParam(0)
          << DbParam::integerParam(siteId);
    QVector<arp::operate::OnlineModifyChange> changes;
    changes << arp::operate::OnlineModifyChange::insert(QStringLiteral("PICFILEINFO"), picId)
            << arp::operate::OnlineModifyChange::insert(QStringLiteral("SCENEFILEINFO"), picId);
    const bool ok = commitChange(
        trRepo("新建画面：%1").arg(name), changes,
        [db, pic, scene](QString *why) {
            return db->execParams(QStringLiteral("INSERT INTO \"PICFILEINFO\" (\"PICID\", \"PICFILENAME\", "
                                                 "\"LASTSAVETIME\", \"SITEID\", \"PICTYPE\", "
                                                 "\"QTCONTENT\") VALUES (?, ?, ") +
                                      dateMark(db) + QStringLiteral(", ?, ?, ?)"),
                                  pic, why) &&
                   db->execParams(QStringLiteral("INSERT INTO \"SCENEFILEINFO\" (\"PICID\", \"PICNAME\", "
                                                 "\"PICTYPE\", \"SITEID\") VALUES (?, ?, ?, ?)"),
                                  scene, why);
        },
        error);
    return ok && refresh(error);
}

bool PictureRepository::create(const QString &name, qint64 siteId, qint64 *picId, QString *error) {
    if (name.trimmed().isEmpty()) {
        setError(error, trRepo("画面名称不能为空"));
        return false;
    }
    CanvasDocument blank;
    blank.sceneData().ensureDefaultLayers();
    blank.syncQtContentFromScene();
    const qint64 id = nextId();
    if (!insert(id, name.trimmed(), siteId, blank.picFile().qtContent, error)) {
        return false;
    }
    if (picId != nullptr) {
        *picId = id;
    }
    return true;
}

bool PictureRepository::rename(qint64 picId, const QString &name, QString *error) {
    const QString text = name.trimmed();
    if (text.isEmpty()) {
        setError(error, trRepo("画面名称不能为空"));
        return false;
    }
    arp::db::Database *db = database();
    if (db == nullptr) {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (m_entries.at(i).picId == picId) {
                m_entries[i].name = text;
            }
        }
        emit changed();
        return true;
    }
    QList<DbParam> params;
    params << DbParam::text(text) << DbParam::integerParam(picId);
    QVector<arp::operate::OnlineModifyChange> changes;
    changes << arp::operate::OnlineModifyChange::update(QStringLiteral("PICFILEINFO"), picId)
            << arp::operate::OnlineModifyChange::update(QStringLiteral("SCENEFILEINFO"), picId);
    const bool ok = commitChange(
        trRepo("画面改名：%1").arg(text), changes,
        [db, params](QString *why) {
            return db->execParams(QStringLiteral("UPDATE \"PICFILEINFO\" SET \"PICFILENAME\" = ? "
                                                 "WHERE \"PICID\" = ?"),
                                  params, why) &&
                   db->execParams(QStringLiteral("UPDATE \"SCENEFILEINFO\" SET \"PICNAME\" = ? "
                                                 "WHERE \"PICID\" = ?"),
                                  params, why);
        },
        error);
    return ok && refresh(error);
}

bool PictureRepository::remove(qint64 picId, QString *error) {
    arp::db::Database *db = database();
    if (db == nullptr) {
        for (int i = m_entries.size() - 1; i >= 0; --i) {
            if (m_entries.at(i).picId == picId) {
                m_entries.removeAt(i);
            }
        }
        m_memory.remove(picId);
        emit changed();
        return true;
    }
    QList<DbParam> params;
    params << DbParam::integerParam(picId);
    QVector<arp::operate::OnlineModifyChange> changes;
    changes << arp::operate::OnlineModifyChange::remove(QStringLiteral("SCENEFILEINFO"), picId)
            << arp::operate::OnlineModifyChange::remove(QStringLiteral("PICFILEINFO"), picId);
    const bool ok = commitChange(
        trRepo("删除画面：%1").arg(entry(picId).name), changes,
        [db, params](QString *why) {
            return db->execParams(QStringLiteral("DELETE FROM \"SCENEFILEINFO\" WHERE \"PICID\" = ?"),
                                  params, why) &&
                   db->execParams(QStringLiteral("DELETE FROM \"PICFILEINFO\" WHERE \"PICID\" = ?"),
                                  params, why);
        },
        error);
    return ok && refresh(error);
}

bool PictureRepository::duplicate(qint64 picId, const QString &name, qint64 *newId, QString *error) {
    CanvasDocument source;
    if (!load(picId, &source, error)) {
        return false;
    }
    source.syncQtContentFromScene();
    const qint64 id = nextId();
    if (!insert(id, name.trimmed(), entry(picId).siteId, source.picFile().qtContent, error)) {
        return false;
    }
    if (newId != nullptr) {
        *newId = id;
    }
    return true;
}

bool PictureRepository::exportToFile(qint64 picId, const QString &path, QString *error) const {
    CanvasDocument source;
    if (!load(picId, &source, error)) {
        return false;
    }
    source.syncQtContentFromScene();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        setError(error, trRepo("无法写入 %1：%2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    QDataStream out(&file);
    out.setVersion(QDataStream::Qt_5_6);
    out << kFileMagic << kFileVersion << entry(picId).name << source.picFile().qtContent;
    if (out.status() != QDataStream::Ok || !file.commit()) {
        setError(error, trRepo("无法写入 %1：%2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    return true;
}

bool PictureRepository::importFromFile(const QString &path, qint64 siteId, qint64 *picId, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        setError(error, trRepo("无法读取 %1：%2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    QDataStream in(&file);
    in.setVersion(QDataStream::Qt_5_6);
    quint32 magic = 0;
    quint32 version = 0;
    QString name;
    QByteArray content;
    in >> magic >> version >> name >> content;
    if (in.status() != QDataStream::Ok || magic != kFileMagic || version != kFileVersion) {
        setError(error, trRepo("%1 不是接线图文件").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    CanvasSceneData scene;
    QString why;
    if (!scene.loadFromQtContent(content, &why)) {
        setError(error, trRepo("%1 的画面内容解不开：%2").arg(QDir::toNativeSeparators(path), why));
        return false;
    }
    if (name.trimmed().isEmpty()) {
        name = QFileInfo(path).completeBaseName();
    }
    const qint64 id = nextId();
    if (!insert(id, name.trimmed(), siteId, content, error)) {
        return false;
    }
    if (picId != nullptr) {
        *picId = id;
    }
    return true;
}

}  // namespace canvas
}  // namespace arp
