#ifndef ARP_CANVAS_TEMPLATE_REPOSITORY_H
#define ARP_CANVAS_TEMPLATE_REPOSITORY_H

#include "arp/canvas/studio_export.h"

#include "arp/canvas/scene_edit.h"

#include <QByteArray>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

#include <functional>

namespace arp {
namespace db {
class Database;
}
namespace operate {
struct OnlineModifyChange;
}
namespace studio {
class StudioContext;
}
}  // namespace arp

namespace arp {
namespace canvas {

class CanvasSceneData;

/* 一个模板图元：GRAID、名称和内容（一段画面数据：图元和它们之间的连线，左上角在原点）。 */
struct TemplateEntry {
    qint64 graId = 0;
    QString name;
    qint64 fileId = 0;
    QByteArray content;
};

/*
 * 模板图元（用户 2026-11-17「需要允许自行使用基础图元组合图元」）：画面上选几个基本图形或图元存成
 * 模板，放在组态导航「模板」页签里，以后拖到别的画面上整组放下。不新建表：
 *   - SYMBOLFILEINFO 一行：GRAID（90001 起往上编）、GRANAME 模板名、GRATYPE 0、
 *     GRPID 7（模板组）、FILEID；
 *   - FILECONF 一行：FILEID、FILENAME 模板名、FILETYPE 7（模板内容，本程序的约定）、FILEVERSION 1、
 *     FILECONTENT 模板内容（画面内容的格式）、LASTMODIFYTIME。
 * 新建、改名、删除各记一个在线修改版本（来源画面）。没接库时模板只放在内存里（自检、离线演示）。
 */
class ARP_CANVAS_STUDIO_EXPORT TemplateRepository : public QObject {
    Q_OBJECT
public:
    static const qint64 kTemplateGroup = 7;
    static const qint64 kTemplateFileType = 7;
    static const qint64 kFirstGraId = 90001;

    static TemplateRepository *of(arp::studio::StudioContext *context);

    QList<TemplateEntry> templates() const;
    TemplateEntry entry(qint64 graId) const;
    bool refresh(QString *error);
    /* 把 source 里这些图元（和两端都在其中的连线）存成模板：挪到左上角为原点，不带数据关联、
     * 设备号、决策信号这些和现场点有关的东西，只留图形和样式。没有可存的图元或名称为空时失败。 */
    bool create(const QString &name, const CanvasSceneData &source, const QStringList &ids,
                qint64 *graId, QString *error);
    bool rename(qint64 graId, const QString &name, QString *error);
    bool remove(qint64 graId, QString *error);

    /* 模板内容里的图元和连线，作为一段剪贴内容（放进画面时用 pasteClip 换新号）。 */
    static bool clipOf(const TemplateEntry &entry, SceneClip *clip, QString *error);
    /* create 存的内容：选中的图元去掉现场关联后挪到原点。 */
    static QByteArray buildContent(const CanvasSceneData &source, const QStringList &ids);

signals:
    void changed();

private:
    explicit TemplateRepository(arp::studio::StudioContext *context);
    arp::db::Database *database() const;
    qint64 nextGraId() const;
    bool commitChange(const QString &summary,
                      const QVector<arp::operate::OnlineModifyChange> &changes,
                      const std::function<bool(QString *)> &apply, QString *error);

    arp::studio::StudioContext *m_context;
    QList<TemplateEntry> m_entries;
};

}  // namespace canvas
}  // namespace arp

#endif
