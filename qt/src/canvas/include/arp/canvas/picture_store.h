#ifndef ARP_CANVAS_PICTURE_STORE_H
#define ARP_CANVAS_PICTURE_STORE_H

#include "arp/canvas/export.h"

#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace db {
class Database;
}
} // namespace arp

namespace arp {
namespace canvas {

class CanvasDocument;

/* 画面清单里的一项：PICFILEINFO 一行。
 * name：优先取 SCENEFILEINFO.PICNAME，其次 PICFILEINFO.PICFILENAME。
 * fileName：PICFILEINFO.PICFILENAME，挂牌（SIGNDATA.PICNAME）按它对画面。
 * hasContent：QTCONTENT 有内容，也就是在组态工具里存过；
 *   只有 NS3000 原格式（PICCONTENT）的画面，运行画面画不出来。 */
struct PictureEntry {
    qint64 picId = 0;
    QString name;
    QString fileName;
    qint64 siteId = 0;
    qint64 picType = 0;
    bool hasContent = false;
};

/* 组态工具与运行画面共用的画面读取，只读，经 arp::db::Database 用绑定参数查。 */
ARP_CANVAS_EXPORT bool listPictures(arp::db::Database &db, QList<PictureEntry> *out, QString *error);

/* 按 PICID 读画面内容（QTCONTENT，arp_canvas 的格式）解进 document，entry 带回这一行的清单信息
 * （可以为空指针）。画面不存在或内容解不开时返回假，error 写给运行和维护人员看的原因。
 * 没有存过（hasContent 为假）时照样返回真、document 是空画面：组态工具从空白开始画；
 * 运行画面看 entry->hasContent 自己提示。 */
ARP_CANVAS_EXPORT bool loadPicture(arp::db::Database &db, qint64 picId, CanvasDocument *document, PictureEntry *entry,
                 QString *error);

} // namespace canvas
} // namespace arp

#endif
