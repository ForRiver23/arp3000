#include "arp/canvas/picture_store.h"

#include "arp/canvas/canvas_document.h"
#include "arp/canvas/picture_records.h"
#include "arp/db/database.h"

#include <QCoreApplication>

namespace arp {
namespace canvas {

namespace {

using arp::DbParam;
using arp::DbRow;
using arp::DbValue;

QString trStore(const char *text)
{
    return QCoreApplication::translate("arp::canvas::PictureStore", text);
}

void setError(QString *error, const QString &text)
{
    if (error != nullptr) {
        *error = text;
    }
}

qint64 numberOf(const DbValue &value) { return value.isNull() ? 0 : value.text().toLongLong(); }

/* 清单的一行：PICID、PICFILENAME、SITEID、PICTYPE、SCENEFILEINFO.PICNAME、QTCONTENT 是否为空。 */
PictureEntry entryOf(const DbRow &row)
{
    PictureEntry entry;
    entry.picId = numberOf(row.value(0));
    entry.fileName = row.value(1).isNull() ? QString() : row.value(1).text().trimmed();
    entry.siteId = numberOf(row.value(2));
    entry.picType = numberOf(row.value(3));
    const QString sceneName = row.value(4).isNull() ? QString() : row.value(4).text().trimmed();
    entry.name = sceneName.isEmpty() ? entry.fileName : sceneName;
    if (entry.name.isEmpty()) {
        entry.name = trStore("画面 %1").arg(entry.picId);
    }
    entry.hasContent = numberOf(row.value(5)) != 0;
    return entry;
}

/* 是否存过用 IS NULL 判，不取 BLOB 长度：各库取 BLOB 长度的写法不同。 */
const char kListColumns[] =
    "SELECT p.\"PICID\", p.\"PICFILENAME\", p.\"SITEID\", p.\"PICTYPE\", s.\"PICNAME\", "
    "CASE WHEN p.\"QTCONTENT\" IS NULL THEN 0 ELSE 1 END "
    "FROM \"PICFILEINFO\" p LEFT JOIN \"SCENEFILEINFO\" s ON s.\"PICID\" = p.\"PICID\" ";

} // namespace

bool listPictures(arp::db::Database &db, QList<PictureEntry> *out, QString *error)
{
    QList<DbRow> rows;
    const QString sql = QLatin1String(kListColumns) + QStringLiteral("ORDER BY p.\"PICID\"");
    if (!db.queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        out->append(entryOf(rows.at(i)));
    }
    return true;
}

bool loadPicture(arp::db::Database &db, qint64 picId, CanvasDocument *document, PictureEntry *entry,
                 QString *error)
{
    QList<DbParam> params;
    params.append(DbParam::integerParam(picId));
    QList<DbRow> rows;
    const QString sql = QLatin1String(kListColumns) + QStringLiteral("WHERE p.\"PICID\" = ?");
    if (!db.queryRows(sql, params, &rows, error)) {
        return false;
    }
    if (rows.isEmpty()) {
        setError(error, trStore("画面 %1 不存在").arg(picId));
        return false;
    }
    const PictureEntry known = entryOf(rows.first());
    if (entry != nullptr) {
        *entry = known;
    }
    QList<DbRow> content;
    if (!db.queryRows(
            QStringLiteral("SELECT \"PICVERSIONINFO\", \"QTCONTENT\" FROM \"PICFILEINFO\" "
                           "WHERE \"PICID\" = ?"),
            params, &content, error)) {
        return false;
    }
    if (content.isEmpty()) {
        setError(error, trStore("画面 %1 不存在").arg(picId));
        return false;
    }
    PicFileInfo pic;
    SceneFileInfo scene;
    PicEngineerInfo engineer;
    pic.picId = picId;
    pic.picFileName = known.fileName;
    pic.picVersionInfo = content.first().value(0).text();
    pic.siteId = known.siteId;
    pic.picType = known.picType;
    pic.qtContent =
        content.first().value(1).isNull() ? QByteArray() : content.first().value(1).bytes();
    scene.picId = picId;
    scene.picName = known.name;
    scene.siteId = known.siteId;
    scene.picType = known.picType;
    QString reason;
    if (!document->loadFromRecords(pic, scene, engineer, &reason)) {
        setError(error, trStore("画面「%1」的内容读不出来：%2").arg(known.name, reason));
        return false;
    }
    return true;
}

} // namespace canvas
} // namespace arp
