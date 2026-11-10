#include "picture_repository.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/mock_canvas_data.h"
#include "arp/db/database.h"
#include "arp/studio/studio_context.h"

#include <QCoreApplication>
#include <QDateTime>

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
    : QObject(context), m_context(context) {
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
    QList<DbParam> params;
    params.append(DbParam::bytes(document->picFile().qtContent));
    params.append(DbParam::text(nowText()));
    params.append(DbParam::integerParam(picId));
    return db->execParams(QStringLiteral("UPDATE \"PICFILEINFO\" SET \"QTCONTENT\" = ?, \"LASTSAVETIME\" = ") +
                              dateMark(db) + QStringLiteral(" WHERE \"PICID\" = ?"),
                          params, error);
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
    if (!db->execParams(QStringLiteral("INSERT INTO \"PICFILEINFO\" (\"PICID\", \"PICFILENAME\", \"LASTSAVETIME\", "
                                       "\"SITEID\", \"PICTYPE\", \"QTCONTENT\") VALUES (?, ?, ") +
                            dateMark(db) + QStringLiteral(", ?, ?, ?)"),
                        pic, error)) {
        return false;
    }
    QList<DbParam> scene;
    scene << DbParam::integerParam(picId) << DbParam::text(name) << DbParam::integerParam(0)
          << DbParam::integerParam(siteId);
    if (!db->execParams(QStringLiteral("INSERT INTO \"SCENEFILEINFO\" (\"PICID\", \"PICNAME\", \"PICTYPE\", "
                                       "\"SITEID\") VALUES (?, ?, ?, ?)"),
                        scene, error)) {
        return false;
    }
    return refresh(error);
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
    if (!db->execParams(QStringLiteral("UPDATE \"PICFILEINFO\" SET \"PICFILENAME\" = ? WHERE \"PICID\" = ?"), params,
                        error) ||
        !db->execParams(QStringLiteral("UPDATE \"SCENEFILEINFO\" SET \"PICNAME\" = ? WHERE \"PICID\" = ?"), params,
                        error)) {
        return false;
    }
    return refresh(error);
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
    if (!db->execParams(QStringLiteral("DELETE FROM \"SCENEFILEINFO\" WHERE \"PICID\" = ?"), params, error) ||
        !db->execParams(QStringLiteral("DELETE FROM \"PICFILEINFO\" WHERE \"PICID\" = ?"), params, error)) {
        return false;
    }
    return refresh(error);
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

}  // namespace canvas
}  // namespace arp
