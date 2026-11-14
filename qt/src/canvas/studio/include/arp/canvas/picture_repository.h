#ifndef ARP_CANVAS_PICTURE_REPOSITORY_H
#define ARP_CANVAS_PICTURE_REPOSITORY_H

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QVector>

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

class CanvasDocument;
class CanvasSceneData;

/* 画面清单里的一项：PICFILEINFO 一行，名称优先取 SCENEFILEINFO.PICNAME，其次 PICFILEINFO.PICFILENAME。 */
struct PictureEntry {
    qint64 picId = 0;
    QString name;
    qint64 siteId = 0;
    qint64 picType = 0;
};

/*
 * 组态工具里的画面读写。接库时经 arp::db::Database 用绑定参数读写 PICFILEINFO 与 SCENEFILEINFO；
 * 每次改库经在线修改统一入口（arp::operate::OnlineModifyLog）提交：画面行的改动与版本记录在一个事务里，
 * 主备节点照版本同步（docs/data/online-modify.md）。
 * 画面内容写 QTCONTENT（arp_canvas 的格式），PICCONTENT 是 NS3000 原格式，不改写。
 * 没接库时用内存里的合成画面（MockCanvasData 的样例），修改不写库。
 * 每个 StudioContext 一份（of()），画面清单变化时发出 changed()。
 */
class PictureRepository : public QObject {
    Q_OBJECT
public:
    static PictureRepository *of(arp::studio::StudioContext *context);

    QList<PictureEntry> pictures() const;
    PictureEntry entry(qint64 picId) const;
    bool refresh(QString *error);

    bool load(qint64 picId, CanvasDocument *document, QString *error) const;
    /* 保存画面内容；画面里改过的显示策略（ElementDecisionConfig::remark）一并写回
     * SYMBOLGRPPOLICYINFO 的 policyRowId 那一行（ID、GRPID、POLID、REMARK），没有这一行就新加。 */
    bool save(CanvasDocument *document, QString *error);
    /* 新策略行的 ID：库里 SYMBOLGRPPOLICYINFO.ID 和这幅画面里用到的都不重。 */
    qint64 nextPolicyRowId(const CanvasSceneData &scene) const;
    bool create(const QString &name, qint64 siteId, qint64 *picId, QString *error);
    bool rename(qint64 picId, const QString &name, QString *error);
    bool remove(qint64 picId, QString *error);
    bool duplicate(qint64 picId, const QString &name, qint64 *newId, QString *error);

    /* 接线图文件（*.arppic）：画面名称加 QTCONTENT 原样，换库、换站时搬画面用。
     * 导入时先按 arp_canvas 的格式解一遍，解不开的文件不入库；导入的画面取新的 PICID，挂到 siteId 下。 */
    bool exportToFile(qint64 picId, const QString &path, QString *error) const;
    bool importFromFile(const QString &path, qint64 siteId, qint64 *picId, QString *error);

signals:
    void changed();

private:
    explicit PictureRepository(arp::studio::StudioContext *context);

    arp::db::Database *database() const;
    void seedMemory();
    bool insert(qint64 picId, const QString &name, qint64 siteId, const QByteArray &content, QString *error);
    qint64 nextId() const;
    /* 画面里要写回的一条策略：policyRowId 那一行有没有，决定新加还是改。 */
    struct PolicyWrite {
        qint64 id;
        qint64 grpId;
        qint64 polId;
        QString remark;
        bool exists;
    };
    bool collectPolicies(const CanvasSceneData &scene, QList<PolicyWrite> *writes, QString *error) const;
    bool writePolicies(const QList<PolicyWrite> &writes, QString *error);
    bool commitChange(const QString &summary,
                      const QVector<arp::operate::OnlineModifyChange> &changes,
                      const std::function<bool(QString *)> &apply, QString *error);

    arp::studio::StudioContext *m_context;
    QList<PictureEntry> m_entries;
    QHash<qint64, QByteArray> m_memory;
    /* 没接库时记下用过的策略行号，免得两幅画面取到同一个。 */
    mutable qint64 m_lastPolicyRowId;
};

}  // namespace canvas
}  // namespace arp

#endif
