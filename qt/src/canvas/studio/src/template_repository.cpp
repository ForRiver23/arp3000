#include "arp/canvas/template_repository.h"

#include "arp/canvas/scene_data.h"
#include "arp/db/database.h"
#include "arp/operate/online_modify.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"

#include <QCoreApplication>
#include <QDateTime>

#include <limits>

namespace arp {
namespace canvas {

namespace {

QString trTemplate(const char *text) {
    return QCoreApplication::translate("arp::canvas::TemplateRepository", text);
}

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

qint64 numberOf(const DbValue &value) { return value.toInteger(); }

QString nowText() {
    return QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

const char kObjectName[] = "arp.canvas.templateRepository";

/* 模板里的图元不带现场的东西：数据关联在绑点表里，本来就不复制；这里再清掉设备号、决策信号、
 * 隐藏关联、双网和新能源元件的点、曲线的遥测、信号表格各行的信号，只留图形、样式和文字。 */
Element stripped(Element element) {
    element.equipId = 0;
    element.decision.signalId = 0;
    element.decision.signalKind = PointTableKind::RtDigital;
    element.hideLink = PointBinding();
    element.netAYxId = 0;
    element.netBYxId = 0;
    element.auxYcId = 0;
    element.chart.analogSignalId = 0;
    element.chart.linkId = 0;
    element.chart.dayStoreId = 0;
    for (int c = 0; c < element.chart.style.curves.size(); ++c) {
        element.chart.style.curves[c].signalId = 0;
        element.chart.style.curves[c].signalName.clear();
    }
    // 信号表格各行关联的信号也是现场的，模板里只留列和行数。
    element.table.rows.clear();
    element.locked = false;
    return element;
}

}  // namespace

const qint64 TemplateRepository::kTemplateGroup;
const qint64 TemplateRepository::kTemplateFileType;
const qint64 TemplateRepository::kFirstGraId;

TemplateRepository *TemplateRepository::of(arp::studio::StudioContext *context) {
    TemplateRepository *found =
        context->findChild<TemplateRepository *>(QLatin1String(kObjectName));
    if (found == nullptr) {
        found = new TemplateRepository(context);
        QString error;
        if (!found->refresh(&error)) {
            context->report(arp::studio::MessageLevel::Error, trTemplate("图形组态"), error);
        }
    }
    return found;
}

TemplateRepository::TemplateRepository(arp::studio::StudioContext *context)
    : QObject(context), m_context(context) {
    setObjectName(QLatin1String(kObjectName));
    if (m_context != nullptr && m_context->store() != nullptr) {
        connect(m_context->store(), &arp::studio::StudioStore::databaseChanged, this,
                [this](arp::db::Database *) {
                    m_entries.clear();
                    refresh(nullptr);
                });
    }
}

arp::db::Database *TemplateRepository::database() const { return m_context->database(); }

QList<TemplateEntry> TemplateRepository::templates() const { return m_entries; }

TemplateEntry TemplateRepository::entry(qint64 graId) const {
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).graId == graId) {
            return m_entries.at(i);
        }
    }
    return TemplateEntry();
}

bool TemplateRepository::refresh(QString *error) {
    arp::db::Database *db = database();
    if (db == nullptr) {
        emit changed();
        return true;
    }
    QList<DbRow> rows;
    QList<DbParam> params;
    params << DbParam::integerParam(kTemplateGroup);
    if (!db->queryRows(
            QStringLiteral(
                "SELECT s.\"GRAID\", s.\"GRANAME\", s.\"FILEID\", f.\"FILECONTENT\" "
                "FROM \"SYMBOLFILEINFO\" s LEFT JOIN \"FILECONF\" f "
                "ON f.\"FILEID\" = s.\"FILEID\" WHERE s.\"GRPID\" = ? ORDER BY s.\"GRAID\""),
            params, &rows, error)) {
        return false;
    }
    QList<TemplateEntry> entries;
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        TemplateEntry entry;
        entry.graId = numberOf(row.value(0));
        entry.name = row.value(1).isNull() ? QString() : row.value(1).text();
        entry.fileId = numberOf(row.value(2));
        entry.content = row.value(3).isNull() ? QByteArray() : row.value(3).bytes();
        entries.append(entry);
    }
    m_entries = entries;
    emit changed();
    return true;
}

QByteArray TemplateRepository::buildContent(const SceneData &source, const QStringList &ids) {
    const SceneClip clip = copyElements(source, ids);
    SceneData data;
    data.ensureDefaultLayers();
    const QString layer = data.layers().first().id;
    qreal left = std::numeric_limits<qreal>::max();
    qreal top = std::numeric_limits<qreal>::max();
    for (int i = 0; i < clip.elements.size(); ++i) {
        left = qMin(left, clip.elements.at(i).x);
        top = qMin(top, clip.elements.at(i).y);
    }
    for (int i = 0; i < clip.elements.size(); ++i) {
        Element element = stripped(clip.elements.at(i));
        element.x -= left;
        element.y -= top;
        element.layerId = layer;
        data.elements().append(element);
    }
    for (int i = 0; i < clip.wires.size(); ++i) {
        Wire wire = clip.wires.at(i);
        wire.layerId = layer;
        data.wires().append(wire);
    }
    return data.elements().isEmpty() ? QByteArray() : data.toQtContent();
}

bool TemplateRepository::clipOf(const TemplateEntry &entry, SceneClip *clip, QString *error) {
    SceneData data;
    if (entry.content.isEmpty() || !data.loadFromQtContent(entry.content, error)) {
        setError(error, trTemplate("模板「%1」的内容读不出来").arg(entry.name));
        return false;
    }
    clip->elements = data.elements();
    clip->wires = data.wires();
    clip->bindings.clear();
    return !clip->elements.isEmpty();
}

qint64 TemplateRepository::nextGraId() const {
    qint64 best = kFirstGraId - 1;
    for (int i = 0; i < m_entries.size(); ++i) {
        best = qMax(best, m_entries.at(i).graId);
    }
    arp::db::Database *db = database();
    QList<DbRow> rows;
    QString ignored;
    if (db != nullptr &&
        db->queryRows(QStringLiteral("SELECT MAX(\"GRAID\") FROM \"SYMBOLFILEINFO\""),
                      QList<DbParam>(), &rows, &ignored) &&
        !rows.isEmpty() && !rows.first().isEmpty() && !rows.first().value(0).isNull()) {
        best = qMax(best, numberOf(rows.first().value(0)));
    }
    return best + 1;
}

bool TemplateRepository::create(const QString &name, const SceneData &source,
                                const QStringList &ids, qint64 *graId, QString *error) {
    const QString title = name.trimmed();
    if (title.isEmpty()) {
        setError(error, trTemplate("模板要有名称"));
        return false;
    }
    TemplateEntry entry;
    entry.content = buildContent(source, ids);
    if (entry.content.isEmpty()) {
        setError(error, trTemplate("没有选中可存成模板的图元"));
        return false;
    }
    entry.graId = nextGraId();
    entry.name = title;
    arp::db::Database *db = database();
    if (db == nullptr) {
        entry.fileId = entry.graId;
        m_entries.append(entry);
        if (graId != nullptr) {
            *graId = entry.graId;
        }
        emit changed();
        return true;
    }
    QList<DbRow> rows;
    if (!db->queryRows(QStringLiteral("SELECT MAX(\"FILEID\") FROM \"FILECONF\""), QList<DbParam>(),
                       &rows, error)) {
        return false;
    }
    entry.fileId =
        (rows.isEmpty() || rows.first().isEmpty() ? 0 : numberOf(rows.first().value(0))) + 1;
    QVector<arp::operate::OnlineModifyChange> changes;
    changes.append(
        arp::operate::OnlineModifyChange::insert(QStringLiteral("FILECONF"), entry.fileId));
    changes.append(
        arp::operate::OnlineModifyChange::insert(QStringLiteral("SYMBOLFILEINFO"), entry.graId));
    const bool ok = commitChange(
        trTemplate("新建模板：%1").arg(title), changes,
        [db, entry](QString *why) {
            QList<DbParam> file;
            file << DbParam::integerParam(entry.fileId) << DbParam::integerParam(1)
                 << DbParam::integerParam(kTemplateFileType) << DbParam::text(entry.name)
                 << DbParam::bytes(entry.content) << DbParam::text(nowText());
            QList<DbParam> symbol;
            symbol << DbParam::integerParam(entry.graId) << DbParam::text(entry.name)
                   << DbParam::integerParam(entry.fileId) << DbParam::integerParam(0)
                   << DbParam::integerParam(kTemplateGroup);
            return db->execParams(
                       QStringLiteral("INSERT INTO \"FILECONF\" (\"FILEID\", \"FILEVERSION\", "
                                      "\"FILETYPE\", \"FILENAME\", \"FILECONTENT\", "
                                      "\"LASTMODIFYTIME\") VALUES (?, ?, ?, ?, ?, ") +
                           db->dialect().dateSlot() + QStringLiteral(")"),
                       file, why) &&
                   db->execParams(
                       QStringLiteral("INSERT INTO \"SYMBOLFILEINFO\" (\"GRAID\", \"GRANAME\", "
                                      "\"FILEID\", \"GRATYPE\", \"GRPID\") VALUES (?, ?, ?, ?, ?)"),
                       symbol, why);
        },
        error);
    if (!ok) {
        return false;
    }
    if (graId != nullptr) {
        *graId = entry.graId;
    }
    return refresh(error);
}

bool TemplateRepository::rename(qint64 graId, const QString &name, QString *error) {
    const QString title = name.trimmed();
    const TemplateEntry found = entry(graId);
    if (found.graId <= 0 || title.isEmpty()) {
        setError(error, trTemplate("模板 %1 不存在或名称为空").arg(graId));
        return false;
    }
    arp::db::Database *db = database();
    if (db == nullptr) {
        for (int i = 0; i < m_entries.size(); ++i) {
            if (m_entries.at(i).graId == graId) {
                m_entries[i].name = title;
            }
        }
        emit changed();
        return true;
    }
    QVector<arp::operate::OnlineModifyChange> changes;
    changes.append(
        arp::operate::OnlineModifyChange::update(QStringLiteral("SYMBOLFILEINFO"), graId));
    changes.append(
        arp::operate::OnlineModifyChange::update(QStringLiteral("FILECONF"), found.fileId));
    const bool ok = commitChange(
        trTemplate("模板改名：%1").arg(title), changes,
        [db, found, title](QString *why) {
            QList<DbParam> symbol;
            symbol << DbParam::text(title) << DbParam::integerParam(found.graId);
            QList<DbParam> file;
            file << DbParam::text(title) << DbParam::integerParam(found.fileId);
            return db->execParams(
                       QStringLiteral(
                           "UPDATE \"SYMBOLFILEINFO\" SET \"GRANAME\" = ? WHERE \"GRAID\" = ?"),
                       symbol, why) &&
                   db->execParams(
                       QStringLiteral(
                           "UPDATE \"FILECONF\" SET \"FILENAME\" = ? WHERE \"FILEID\" = ?"),
                       file, why);
        },
        error);
    return ok && refresh(error);
}

bool TemplateRepository::remove(qint64 graId, QString *error) {
    const TemplateEntry found = entry(graId);
    if (found.graId <= 0) {
        setError(error, trTemplate("模板 %1 不存在").arg(graId));
        return false;
    }
    arp::db::Database *db = database();
    if (db == nullptr) {
        for (int i = m_entries.size() - 1; i >= 0; --i) {
            if (m_entries.at(i).graId == graId) {
                m_entries.removeAt(i);
            }
        }
        emit changed();
        return true;
    }
    QVector<arp::operate::OnlineModifyChange> changes;
    changes.append(
        arp::operate::OnlineModifyChange::remove(QStringLiteral("SYMBOLFILEINFO"), graId));
    changes.append(
        arp::operate::OnlineModifyChange::remove(QStringLiteral("FILECONF"), found.fileId));
    const bool ok = commitChange(
        trTemplate("删除模板：%1").arg(found.name), changes,
        [db, found](QString *why) {
            QList<DbParam> symbol;
            symbol << DbParam::integerParam(found.graId);
            QList<DbParam> file;
            file << DbParam::integerParam(found.fileId);
            return db->execParams(
                       QStringLiteral("DELETE FROM \"SYMBOLFILEINFO\" WHERE \"GRAID\" = ?"), symbol,
                       why) &&
                   db->execParams(QStringLiteral("DELETE FROM \"FILECONF\" WHERE \"FILEID\" = ?"),
                                  file, why);
        },
        error);
    return ok && refresh(error);
}

bool TemplateRepository::commitChange(const QString &summary,
                                      const QVector<arp::operate::OnlineModifyChange> &changes,
                                      const std::function<bool(QString *)> &apply, QString *error) {
    const arp::ui::Session &session = m_context->session();
    const QString user = session.isLoggedIn() ? session.userName() : trTemplate("组态工具");
    arp::operate::OnlineModifyRequest request;
    request.summary = summary;
    request.modifyUser = user;
    request.saveUser = user;
    request.source = arp::operate::OnlineModifySourcePicture;
    request.changes = changes;
    arp::operate::OnlineModifyLog log(database());
    return log.commit(request, apply, nullptr, error);
}

}  // namespace canvas
}  // namespace arp
